#include "pat/core/hash_stream.hpp"
#include "pat/sim/diplomacy/tables.hpp"
#include "pat/sim/world.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include "sorted_rows.hpp"
#include "state_sections.hpp"

// E15-T03. Version-1 sections 112..118 of the diplomacy (docs/dev/diplomacy-model.md section 17.1) and the
// extended hash part 62 `Diplomacy`. A section whose content is the default is not written, and a world
// whose diplomacy is the default state (off) has the part 0, outside `total` (ADR-0006 D6/D7), so a world
// without diplomacy saves and hashes exactly as before schema 20. One emitter defines both the
// little-endian file fields and the FNV byte representation (the pattern of world_ai_io.cpp). Loading writes
// raw rows (the public mutators check today's state, whereas a save is a snapshot); here only the shape of a
// row, the known enumerations, the bounds and the strict order of the keys are checked. References, dates,
// values, counters, the rows a treaty needs and the other invariants D-0..D-7 belong to
// World::check_invariants() once every section has been read. The derived indexes of E15-T05 and later
// (offers by answer day, treaties by end day, rows of a house) are never saved.
//
// Layout (every table is `u32 rows | rows x row`, keys strictly ascending; the meta is one bare row):
//   112 dipl_meta       u8 enabled, flags | u32 next_treaty_id, next_offer_id, log_seq, signed, broken,
//                       refused, expired                                                              30 B
//   113 dipl_relations  {u32 a, u32 b, u8 trust, u8 flags, i32 gift_ready, i32 propose_ready,
//                       i32 created}                                                                  22 B
//   114 dipl_mods       {u32 a, u32 b, u8 slot, u16 reason, i16 initial, u8 months_total, u8 months_left,
//                       i32 since}                                                                    19 B
//   115 dipl_treaties   {u32 id, u8 kind, u32 a, u32 b, i32 start, i32 end, i64 amount_kop, u32 claimant,
//                       u32 person_a, u32 person_b, u8 flags}                                         42 B
//   116 dipl_offers     {u32 id, u8 kind, u32 from, u32 to, u16 months, i64 amount_kop, u8 depositor,
//                       u32 claimant, u32 treaty, u8 favor_kind, i32 created, i32 answer_on, u8 round}  42 B
//   117 dipl_favors     {u32 debtor, u32 creditor, u8 count, i32 since}                               13 B
//   118 dipl_log        {u32 seq, i32 date, u8 kind, u32 a, u32 b, u32 ref, u16 param, 3 x u16 top}   29 B
//                       (at most 64 records, ascending seq: the ring)
//
// Hash part 62 (diplomacy-model.md section 17.2): the FNV hash of the sub-hashes of the sections 112..118 in
// the order of the ids, each sub-hash over the body of the section, an absent section contributing 0 (the
// pattern of the economy and of the game). Every column of every table is in the bytes.

namespace pat::sim {
namespace {

using detail::read_date;
using detail::read_enum;
using detail::write_date;

constexpr std::size_t kMetaBytes = 2 + 7 * 4;
constexpr std::size_t kRelationRowBytes = 4 + 4 + 1 + 1 + 3 * 4;
constexpr std::size_t kModRowBytes = 4 + 4 + 1 + 2 + 2 + 1 + 1 + 4;
constexpr std::size_t kTreatyRowBytes = 4 + 1 + 4 + 4 + 4 + 4 + 8 + 3 * 4 + 1;
constexpr std::size_t kOfferRowBytes = 4 + 1 + 4 + 4 + 2 + 8 + 1 + 4 + 4 + 1 + 4 + 4 + 1;
constexpr std::size_t kFavorRowBytes = 4 + 4 + 1 + 4;
constexpr std::size_t kLogRecordBytes = 4 + 4 + 1 + 4 + 4 + 4 + 2 + 3 * 2;

// The widths of the layout of diplomacy-model.md section 17.1 (a change is a new schema).
static_assert(kMetaBytes == 30 && kRelationRowBytes == 22 && kModRowBytes == 19 && kTreatyRowBytes == 42 &&
              kOfferRowBytes == 42 && kFavorRowBytes == 13 && kLogRecordBytes == 29);

constexpr std::uint16_t kFirstSection = detail::kSectionDiplMeta;
constexpr std::uint16_t kLastSection = detail::kSectionDiplLog;
static_assert(kLastSection - kFirstSection + 1 == 7);

// ---- writers (file and hash) --------------------------------------------------------------------------

template <class Sink>
void write_meta(Sink& out, const diplomacy::Meta& m) {
    out.u8(m.enabled);
    out.u8(m.flags);
    out.u32(m.next_treaty_id);
    out.u32(m.next_offer_id);
    out.u32(m.log_seq);
    out.u32(m.signed_count);
    out.u32(m.broken);
    out.u32(m.refused);
    out.u32(m.expired);
}

template <class Sink>
void write_row(Sink& out, const diplomacy::RelationRow& row) {
    out.u32(row.a.value());
    out.u32(row.b.value());
    out.u8(row.trust);
    out.u8(row.flags);
    write_date(out, row.gift_ready);
    write_date(out, row.propose_ready);
    write_date(out, row.created);
}

template <class Sink>
void write_row(Sink& out, const diplomacy::RelationMod& row) {
    out.u32(row.a.value());
    out.u32(row.b.value());
    out.u8(row.slot);
    out.u16(row.reason);
    detail::write_i16(out, row.initial);
    out.u8(row.months_total);
    out.u8(row.months_left);
    write_date(out, row.since);
}

template <class Sink>
void write_row(Sink& out, const diplomacy::TreatyRow& row) {
    out.u32(row.id);
    out.u8(static_cast<std::uint8_t>(row.kind));
    out.u32(row.a.value());
    out.u32(row.b.value());
    write_date(out, row.start);
    write_date(out, row.end);
    out.i64(row.amount_kop);
    out.u32(row.claimant.value());
    out.u32(row.person_a.value());
    out.u32(row.person_b.value());
    out.u8(row.flags);
}

template <class Sink>
void write_row(Sink& out, const diplomacy::OfferRow& row) {
    out.u32(row.id);
    out.u8(static_cast<std::uint8_t>(row.kind));
    out.u32(row.from.value());
    out.u32(row.to.value());
    out.u16(row.months);
    out.i64(row.amount_kop);
    out.u8(row.depositor);
    out.u32(row.claimant.value());
    out.u32(row.treaty);
    out.u8(static_cast<std::uint8_t>(row.favor_kind));
    write_date(out, row.created);
    write_date(out, row.answer_on);
    out.u8(row.round);
}

template <class Sink>
void write_row(Sink& out, const diplomacy::FavorRow& row) {
    out.u32(row.debtor.value());
    out.u32(row.creditor.value());
    out.u8(row.count);
    write_date(out, row.since);
}

template <class Sink>
void write_row(Sink& out, const diplomacy::LogEntry& row) {
    out.u32(row.seq);
    write_date(out, row.date);
    out.u8(static_cast<std::uint8_t>(row.kind));
    out.u32(row.a.value());
    out.u32(row.b.value());
    out.u32(row.ref);
    out.u16(row.param);
    for (const std::uint16_t code : row.top) {
        out.u16(code);
    }
}

template <class Sink, class Rows>
void write_rows(Sink& out, const Rows& rows) {
    out.u32(static_cast<std::uint32_t>(rows.size()));
    for (const auto& row : rows) {
        write_row(out, row);
    }
}

template <class Sink>
void write_body(Sink& out, std::uint16_t id, const diplomacy::State& state) {
    switch (id) {
        case detail::kSectionDiplMeta:
            write_meta(out, state.meta);
            break;
        case detail::kSectionDiplRelations:
            write_rows(out, state.relations);
            break;
        case detail::kSectionDiplMods:
            write_rows(out, state.mods);
            break;
        case detail::kSectionDiplTreaties:
            write_rows(out, state.treaties);
            break;
        case detail::kSectionDiplOffers:
            write_rows(out, state.offers);
            break;
        case detail::kSectionDiplFavors:
            write_rows(out, state.favors);
            break;
        case detail::kSectionDiplLog:
            write_rows(out, state.log);
            break;
        default:
            break;
    }
}

// ---- readers ------------------------------------------------------------------------------------------

bool read_meta(core::ByteReader& in, diplomacy::Meta& m) {
    m.enabled = in.u8();
    m.flags = in.u8();
    m.next_treaty_id = in.u32();
    m.next_offer_id = in.u32();
    m.log_seq = in.u32();
    m.signed_count = in.u32();
    m.broken = in.u32();
    m.refused = in.u32();
    m.expired = in.u32();
    return in.ok() && m.enabled <= 1 && (m.flags & ~diplomacy::kMetaFlagMask) == 0 && m.next_treaty_id != 0 &&
           m.next_offer_id != 0;
}

bool read_row(core::ByteReader& in, diplomacy::RelationRow& row) {
    row.a = DynastyId(in.u32());
    row.b = DynastyId(in.u32());
    row.trust = in.u8();
    row.flags = in.u8();
    row.gift_ready = read_date(in);
    row.propose_ready = read_date(in);
    row.created = read_date(in);
    return in.ok() && row.a.valid() && row.b.valid() && row.trust <= diplomacy::kMaxTrust &&
           (row.flags & ~diplomacy::kRelationFlagMask) == 0;
}

bool read_row(core::ByteReader& in, diplomacy::RelationMod& row) {
    row.a = DynastyId(in.u32());
    row.b = DynastyId(in.u32());
    row.slot = in.u8();
    row.reason = in.u16();
    row.initial = detail::read_i16(in);
    row.months_total = in.u8();
    row.months_left = in.u8();
    row.since = read_date(in);
    return in.ok() && row.a.valid() && row.b.valid() && row.slot < diplomacy::kMaxModsPerRelation;
}

bool read_row(core::ByteReader& in, diplomacy::TreatyRow& row) {
    row.id = in.u32();
    const bool known = read_enum(in, row.kind, 1, diplomacy::kLastTreatyKind);
    row.a = DynastyId(in.u32());
    row.b = DynastyId(in.u32());
    row.start = read_date(in);
    row.end = read_date(in);
    row.amount_kop = in.i64();
    row.claimant = CharacterId(in.u32());
    row.person_a = CharacterId(in.u32());
    row.person_b = CharacterId(in.u32());
    row.flags = in.u8();
    return in.ok() && known && row.id != 0 && row.a.valid() && row.b.valid();
}

bool read_row(core::ByteReader& in, diplomacy::OfferRow& row) {
    row.id = in.u32();
    const std::uint8_t kind = in.u8();
    row.kind = static_cast<diplomacy::OfferKind>(kind);
    row.from = DynastyId(in.u32());
    row.to = DynastyId(in.u32());
    row.months = in.u16();
    row.amount_kop = in.i64();
    row.depositor = in.u8();
    row.claimant = CharacterId(in.u32());
    row.treaty = in.u32();
    bool known = read_enum(in, row.favor_kind, 0, diplomacy::kLastFavorKind);
    row.created = read_date(in);
    row.answer_on = read_date(in);
    row.round = in.u8();
    known = known && ((kind >= 1 && kind <= diplomacy::kLastTreatyKind) ||
                      row.kind == diplomacy::OfferKind::Favor || row.kind == diplomacy::OfferKind::Dissolve);
    return in.ok() && known && row.id != 0 && row.from.valid() && row.to.valid();
}

bool read_row(core::ByteReader& in, diplomacy::FavorRow& row) {
    row.debtor = DynastyId(in.u32());
    row.creditor = DynastyId(in.u32());
    row.count = in.u8();
    row.since = read_date(in);
    return in.ok() && row.debtor.valid() && row.creditor.valid();
}

bool read_row(core::ByteReader& in, diplomacy::LogEntry& row) {
    row.seq = in.u32();
    row.date = read_date(in);
    const bool known = read_enum(in, row.kind, 1, diplomacy::kLastLogKind);
    row.a = DynastyId(in.u32());
    row.b = DynastyId(in.u32());
    row.ref = in.u32();
    row.param = in.u16();
    for (std::uint16_t& code : row.top) {
        code = in.u16();
    }
    return in.ok() && known && row.seq != 0 && row.a.valid() && row.b.valid();
}

template <class Rows, class Projection>
bool read_rows(
    core::ByteReader& in, Rows& rows, std::size_t limit, std::size_t row_bytes, Projection projection) {
    return detail::read_ordered_rows(
        in, rows, limit, row_bytes, projection, [](core::ByteReader& reader, auto& row) {
            return read_row(reader, row);
        });
}

std::uint32_t treaty_id(const diplomacy::TreatyRow& row) {
    return row.id;
}

std::uint32_t offer_id(const diplomacy::OfferRow& row) {
    return row.id;
}

std::uint32_t log_seq(const diplomacy::LogEntry& row) {
    return row.seq;
}

}  // namespace

bool World::dipl_section_present(std::uint16_t id) const {
    const diplomacy::State& d = diplomacy_;
    switch (id) {
        case detail::kSectionDiplMeta:
            return !(d.meta == diplomacy::Meta{});
        case detail::kSectionDiplRelations:
            return !d.relations.empty();
        case detail::kSectionDiplMods:
            return !d.mods.empty();
        case detail::kSectionDiplTreaties:
            return !d.treaties.empty();
        case detail::kSectionDiplOffers:
            return !d.offers.empty();
        case detail::kSectionDiplFavors:
            return !d.favors.empty();
        case detail::kSectionDiplLog:
            return !d.log.empty();
        default:
            return false;
    }
}

void World::dipl_write_sections(std::vector<StateSection>& sections) const {
    for (std::uint16_t id = kFirstSection; id <= kLastSection; ++id) {
        if (dipl_section_present(id)) {
            StateSection section{id, 1, {}};
            write_body(section.body, id, diplomacy_);
            sections.push_back(std::move(section));
        }
    }
}

const char* World::dipl_read_section(std::uint16_t id, core::ByteReader& in) {
    diplomacy::State& d = diplomacy_;
    switch (id) {
        case detail::kSectionDiplMeta: {
            diplomacy::Meta meta;
            if (!read_meta(in, meta)) {
                return "invalid dipl_meta section";
            }
            d.meta = meta;
            break;
        }
        case detail::kSectionDiplRelations: {
            std::vector<diplomacy::RelationRow> rows;
            if (!read_rows(
                    in, rows, diplomacy::kMaxRelationRows, kRelationRowBytes, &diplomacy::RelationRow::key)) {
                return "invalid dipl_relations section";
            }
            d.relations = std::move(rows);
            break;
        }
        case detail::kSectionDiplMods: {
            std::vector<diplomacy::RelationMod> rows;
            if (!read_rows(in,
                           rows,
                           diplomacy::kMaxRelationRows * diplomacy::kMaxModsPerRelation,
                           kModRowBytes,
                           &diplomacy::RelationMod::key)) {
                return "invalid dipl_mods section";
            }
            d.mods = std::move(rows);
            break;
        }
        case detail::kSectionDiplTreaties: {
            std::vector<diplomacy::TreatyRow> rows;
            if (!read_rows(in, rows, diplomacy::kMaxTreaties, kTreatyRowBytes, treaty_id)) {
                return "invalid dipl_treaties section";
            }
            d.treaties = std::move(rows);
            break;
        }
        case detail::kSectionDiplOffers: {
            std::vector<diplomacy::OfferRow> rows;
            if (!read_rows(in, rows, diplomacy::kMaxOffers, kOfferRowBytes, offer_id)) {
                return "invalid dipl_offers section";
            }
            d.offers = std::move(rows);
            break;
        }
        case detail::kSectionDiplFavors: {
            std::vector<diplomacy::FavorRow> rows;
            if (!read_rows(in, rows, diplomacy::kMaxFavorRows, kFavorRowBytes, &diplomacy::FavorRow::key)) {
                return "invalid dipl_favors section";
            }
            d.favors = std::move(rows);
            break;
        }
        case detail::kSectionDiplLog: {
            std::vector<diplomacy::LogEntry> rows;
            if (!read_rows(in, rows, diplomacy::kLogRing, kLogRecordBytes, log_seq)) {
                return "invalid dipl_log section";
            }
            d.log = std::move(rows);
            break;
        }
        default:
            return "unknown diplomacy section";
    }
    return in.ok() && in.at_end() ? nullptr : "a diplomacy section is truncated or has extra bytes";
}

std::uint64_t World::dipl_hash_part() const {
    // Part 62 (diplomacy-model.md section 17.2): FNV of the sub-hashes of the sections 112..118 in the order
    // of the ids, a missing section contributing 0. A world whose diplomacy is the default state (off) is 0
    // (outside `total`).
    if (diplomacy_ == diplomacy::State{}) {
        return 0;
    }
    core::HashStream part;
    for (std::uint16_t id = kFirstSection; id <= kLastSection; ++id) {
        std::uint64_t sub = 0;
        if (dipl_section_present(id)) {
            core::HashStream hash;
            write_body(hash, id, diplomacy_);
            sub = hash.value();
        }
        part.u64(sub);
    }
    return detail::nonzero(part.value());
}

}  // namespace pat::sim
