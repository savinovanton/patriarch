#include "pat/core/hash_stream.hpp"
#include "pat/sim/religion/tables.hpp"
#include "pat/sim/world.hpp"

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include "state_sections.hpp"

// E31-T03. Version 1 of sections 120..123 and hash part 63. Section 120 is the 21-byte
// metadata row followed by the 67-byte Church row. Each table section starts with a u32 count,
// followed by packed rows in ascending key order. The same emitter feeds the file and section
// subhashes. Full row and cross-section invariants are checked after the world is restored.

namespace pat::sim {
namespace {

using detail::read_date;
using detail::write_date;

constexpr std::size_t kDynastyRowBytes = 4 + 2 + 2 * 4 + 2 * 4 + 1 + 3 * 4 + 3 + 4;
constexpr std::size_t kProvinceRowBytes = 4 + religion::kMaxShareSlots * (1 + 2 + 2) + 2;
constexpr std::size_t kLogRowBytes = 4 + 4 + 1 + 4 + 2 * 4;
static_assert(kDynastyRowBytes == 42 && kProvinceRowBytes == 26 && kLogRowBytes == 21);

constexpr std::uint16_t kFirstSection = detail::kSectionRelMeta;
constexpr std::uint16_t kLastSection = detail::kSectionRelLog;
static_assert(kLastSection - kFirstSection + 1 == 4);

template <class Sink>
void write_meta(Sink& out, const religion::ReligionMeta& row) {
    out.u8(row.enabled);
    out.u8(row.official_faith);
    out.u32(row.log_seq);
    out.u32(row.stance_changes);
    out.u32(row.councils);
    out.u32(row.vetoes);
    out.u16(row.ob_avg_pm);
    out.u8(row.default_faith);
}

template <class Sink>
void write_church(Sink& out, const religion::ChurchState& row) {
    out.u8(static_cast<std::uint8_t>(row.head_form));
    out.u16(row.head_key);
    write_date(out, row.head_since);
    out.i32(row.authority_x100);
    out.i32(row.unity_x100);
    out.i32(row.dependence_x100);
    out.i64(row.wealth_kop);
    out.u8(static_cast<std::uint8_t>(row.agenda));
    write_date(out, row.agenda_since);
    out.u8(static_cast<std::uint8_t>(row.policy));
    write_date(out, row.policy_locked_until);
    out.i32(row.veto_heat_x100);
    out.i32(row.conflict_sent_x100);
    out.u8(static_cast<std::uint8_t>(row.council_stage));
    out.u8(static_cast<std::uint8_t>(row.council_form));
    write_date(out, row.council_opened);
    write_date(out, row.council_due);
    write_date(out, row.council_ready);
    out.i32(row.council_pressure_x100);
    out.i32(row.council_support_x100);
}

template <class Sink>
void write_row(Sink& out, const religion::DynastyFaithRow& row) {
    out.u32(row.dynasty.value());
    out.u8(row.faith);
    out.u8(static_cast<std::uint8_t>(row.stance));
    out.i32(row.favor_x100);
    out.i32(row.month_gain_x100);
    write_date(out, row.since);
    write_date(out, row.cooldown_until);
    out.u8(row.pending_target);
    write_date(out, row.pending_since);
    write_date(out, row.pending_due);
    write_date(out, row.donate_ready);
    out.u8(row.council_donated);
    out.u8(row.sub);
    out.u8(row.hidden);
    write_date(out, row.locked_until);
}

template <class Sink>
void write_row(Sink& out, const religion::ProvinceFaithRow& row) {
    out.u32(row.province.value());
    for (const std::uint8_t faith : row.faith) {
        out.u8(faith);
    }
    for (const std::uint16_t share : row.share_pm) {
        out.u16(share);
    }
    for (const std::int16_t carry : row.carry) {
        detail::write_i16(out, carry);
    }
    out.u8(row.band);
    out.u8(row.flags);
}

template <class Sink>
void write_row(Sink& out, const religion::LogEntry& row) {
    out.u32(row.seq);
    write_date(out, row.date);
    out.u8(static_cast<std::uint8_t>(row.kind));
    out.u32(row.subject);
    out.i32(row.a);
    out.i32(row.b);
}

template <class Sink, class Rows>
void write_rows(Sink& out, const Rows& rows) {
    out.u32(static_cast<std::uint32_t>(rows.size()));
    for (const auto& row : rows) {
        write_row(out, row);
    }
}

template <class Sink>
void write_body(Sink& out, std::uint16_t id, const religion::State& state) {
    switch (id) {
        case detail::kSectionRelMeta:
            write_meta(out, state.meta);
            write_church(out, state.church);
            break;
        case detail::kSectionRelDynasties:
            write_rows(out, state.dynasties);
            break;
        case detail::kSectionRelProvinces:
            write_rows(out, state.provinces);
            break;
        case detail::kSectionRelLog:
            write_rows(out, state.log);
            break;
        default:
            break;
    }
}

void read_meta(core::ByteReader& in, religion::ReligionMeta& row) {
    row.enabled = in.u8();
    row.official_faith = in.u8();
    row.log_seq = in.u32();
    row.stance_changes = in.u32();
    row.councils = in.u32();
    row.vetoes = in.u32();
    row.ob_avg_pm = in.u16();
    row.default_faith = in.u8();
}

void read_church(core::ByteReader& in, religion::ChurchState& row) {
    row.head_form = static_cast<religion::HeadForm>(in.u8());
    row.head_key = in.u16();
    row.head_since = read_date(in);
    row.authority_x100 = in.i32();
    row.unity_x100 = in.i32();
    row.dependence_x100 = in.i32();
    row.wealth_kop = in.i64();
    row.agenda = static_cast<religion::ChurchAgenda>(in.u8());
    row.agenda_since = read_date(in);
    row.policy = static_cast<religion::ChurchPolicy>(in.u8());
    row.policy_locked_until = read_date(in);
    row.veto_heat_x100 = in.i32();
    row.conflict_sent_x100 = in.i32();
    row.council_stage = static_cast<religion::CouncilStage>(in.u8());
    row.council_form = static_cast<religion::HeadForm>(in.u8());
    row.council_opened = read_date(in);
    row.council_due = read_date(in);
    row.council_ready = read_date(in);
    row.council_pressure_x100 = in.i32();
    row.council_support_x100 = in.i32();
}

void read_row(core::ByteReader& in, religion::DynastyFaithRow& row) {
    row.dynasty = DynastyId(in.u32());
    row.faith = in.u8();
    row.stance = static_cast<religion::FaithStance>(in.u8());
    row.favor_x100 = in.i32();
    row.month_gain_x100 = in.i32();
    row.since = read_date(in);
    row.cooldown_until = read_date(in);
    row.pending_target = in.u8();
    row.pending_since = read_date(in);
    row.pending_due = read_date(in);
    row.donate_ready = read_date(in);
    row.council_donated = in.u8();
    row.sub = in.u8();
    row.hidden = in.u8();
    row.locked_until = read_date(in);
}

void read_row(core::ByteReader& in, religion::ProvinceFaithRow& row) {
    row.province = ProvinceId(in.u32());
    for (std::uint8_t& faith : row.faith) {
        faith = in.u8();
    }
    for (std::uint16_t& share : row.share_pm) {
        share = in.u16();
    }
    for (std::int16_t& carry : row.carry) {
        carry = detail::read_i16(in);
    }
    row.band = in.u8();
    row.flags = in.u8();
}

void read_row(core::ByteReader& in, religion::LogEntry& row) {
    row.seq = in.u32();
    row.date = read_date(in);
    row.kind = static_cast<religion::LogKind>(in.u8());
    row.subject = in.u32();
    row.a = in.i32();
    row.b = in.i32();
}

template <class Rows, class Projection>
bool read_rows(core::ByteReader& in, Rows& rows, std::size_t limit, std::size_t row_bytes, Projection key) {
    Rows loaded;
    const auto read = [](core::ByteReader& reader, auto& row) {
        read_row(reader, row);
        return reader.ok();
    };
    if (!detail::read_ordered_rows(in, loaded, limit, row_bytes, key, read) || loaded.empty()) {
        return false;
    }
    rows = std::move(loaded);
    return true;
}

}  // namespace

bool World::religion_section_present(std::uint16_t id) const {
    if (!religion_enabled()) {
        return false;
    }
    switch (id) {
        case detail::kSectionRelMeta:
            return true;
        case detail::kSectionRelDynasties:
            return !religion_.dynasties.empty();
        case detail::kSectionRelProvinces:
            return !religion_.provinces.empty();
        case detail::kSectionRelLog:
            return !religion_.log.empty();
        default:
            return false;
    }
}

void World::religion_write_sections(std::vector<StateSection>& sections) const {
    for (std::uint16_t id = kFirstSection; id <= kLastSection; ++id) {
        if (religion_section_present(id)) {
            StateSection section{id, 1, {}};
            write_body(section.body, id, religion_);
            sections.push_back(std::move(section));
        }
    }
}

const char* World::religion_read_section(std::uint16_t id, core::ByteReader& in) {
    switch (id) {
        case detail::kSectionRelMeta: {
            religion::ReligionMeta meta;
            religion::ChurchState church;
            read_meta(in, meta);
            read_church(in, church);
            if (!in.ok() || meta.enabled != 1 || meta.default_faith == 0) {
                return "invalid rel_meta section";
            }
            religion_.meta = meta;
            religion_.church = church;
            return nullptr;
        }
        case detail::kSectionRelDynasties:
            return read_rows(in,
                             religion_.dynasties,
                             dynasties().size(),
                             kDynastyRowBytes,
                             &religion::DynastyFaithRow::dynasty)
                       ? nullptr
                       : "invalid rel_dynasties section";
        case detail::kSectionRelProvinces:
            return read_rows(in,
                             religion_.provinces,
                             provinces().size(),
                             kProvinceRowBytes,
                             &religion::ProvinceFaithRow::province)
                       ? nullptr
                       : "invalid rel_provinces section";
        case detail::kSectionRelLog:
            return read_rows(
                       in, religion_.log, religion::kMaxLogEntries, kLogRowBytes, &religion::LogEntry::seq)
                       ? nullptr
                       : "invalid rel_log section";
        default:
            return "unknown religion section";
    }
}

std::uint64_t World::religion_hash_part() const {
    if (!religion_enabled()) {
        return 0;
    }
    core::HashStream part;
    for (std::uint16_t id = kFirstSection; id <= kLastSection; ++id) {
        std::uint64_t sub = 0;
        if (religion_section_present(id)) {
            core::HashStream hash;
            write_body(hash, id, religion_);
            sub = hash.value();
        }
        part.u64(sub);
    }
    return detail::nonzero(part.value());
}

}  // namespace pat::sim
