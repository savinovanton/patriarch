#include "pat/core/hash_stream.hpp"
#include "pat/sim/crisis/tables.hpp"
#include "pat/sim/world.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include "sorted_rows.hpp"
#include "state_sections.hpp"

// E12-T03. Version-1 sections 72..78 of the throne crisis (docs/dev/throne-crisis-model.md section 13.1)
// and the extended hash parts 42..48, one per section. A section whose content is the default is not
// written and its hash part is 0 (ADR-0006 D6/D7), so a world without a crisis saves and hashes exactly as
// before schema 16. One emitter defines both the little-endian file fields and the FNV byte representation
// (the pattern of world_court_io.cpp). Loading writes raw rows (the public mutators check today's state,
// whereas a save is a snapshot); here only the shape of a row, the known enumerations, the bounds and the
// strict order of the keys are checked. References, dates, values, counters, dynasty mode and the derived
// indexes are checked by World::check_invariants() once every section has been read (C-1..C-15).
//
// Layout (every table is `u32 rows | rows x row`, keys strictly ascending; the Realm is one bare row):
//   72 realm          u8 enabled | u32 throne_house, line_house, emperor | i32 reign_start,
//   interregnum_since,
//                     interregnum_until | u8 interregnum_reason | i32 stability, delta | 9 x i32 contrib |
//                     9 x i32 target | 8 x u16 reason | i32 last_calc | u8 band, phase, max_phase |
//                     i32 phase_since | i32 war_fatigue, church_conflict, external_pressure | i32 purge_heat
//                     | u8 flags | i32 authority | u8 illness | i32 illness_since, protect_until | 3 x {u8
//                     project, i8 level, i32 since, i32 progress} | i32 agenda_date | i16 agenda_noise | u32
//                     purge_target | i32 guard_control, guard_shift | u32 quota_cursor, incident_cursor,
//                     next_plot_id, next_denunciation_id, next_log_seq
//   73 suspicion      {u32 dynasty, i32 value, u8 band, i32 since}
//   74 throne         claims {u32 claimant, u32 house, u8 basis, i32 pressed, u8 flags}; then the support
//                     {u32 house, u32 claimant, i32 since}
//   75 plots          plots {u32 id, u8 kind, u8 state, u32 organizer, u32 organizer_char, u32 candidate,
//                     u32 target, i32 created, i32 decision, i32 readiness, i32 secrecy, i32 exposure,
//                     u8 known}; then the members {u32 plot, u32 character, u32 dynasty, u8 role, i32 joined,
//                     5 x i16 contrib}
//   76 denunciations  {u32 id, u32 denouncer, u32 accused, u32 plot, i32 filed, i32 resolve_on}
//   77 stances        {u32 dynasty, u8 stance, i32 loyalty, i32 since, i32 last_review}
//   78 coup_log       ring {u32 seq, u32 plot, i32 date, u32 organizer, u32 candidate, u32 target, u8
//   outcome,
//                     u8 severity, u16 roll, u16 p_success, u16 p_partial, 9 x i32 terms}

namespace pat::sim {
namespace {

using detail::enum_in;
using detail::read_date;
using detail::read_i16;
using detail::read_i8;
using detail::write_i16;
using detail::write_i8;

constexpr std::size_t kAgendaItemBytes = 1 + 1 + 4 + 4;
constexpr std::size_t kRealmBytes = 1 + 3 * 4 + 3 * 4 + 1 + 2 * 4 + 2 * 4 * crisis::kStabilitySlots +
                                    2 * crisis::kComponentCount + 4 + 3 + 4 + 3 * 4 + 4 + 1 + 4 + 1 + 2 * 4 +
                                    kAgendaItemBytes * crisis::kProjectCount + 4 + 2 + 4 + 2 * 4 + 5 * 4;
constexpr std::size_t kSuspicionRowBytes = 4 + 4 + 1 + 4;
constexpr std::size_t kClaimRowBytes = 4 + 4 + 1 + 4 + 1;
constexpr std::size_t kSupportRowBytes = 4 + 4 + 4;
constexpr std::size_t kPlotRowBytes = 4 + 1 + 1 + 4 * 4 + 5 * 4 + 1;
constexpr std::size_t kMemberRowBytes = 4 + 4 + 4 + 1 + 4 + 2 * crisis::kContributionKinds;
constexpr std::size_t kDenunciationRowBytes = 6 * 4;
constexpr std::size_t kStanceRowBytes = 4 + 1 + 3 * 4;
constexpr std::size_t kCoupLogRowBytes = 6 * 4 + 1 + 1 + 3 * 2 + 4 * crisis::kCoupTerms;

// The widths of the layout of throne-crisis-model.md section 13.1 (a change is a new schema).
static_assert(kRealmBytes == 231 && kPlotRowBytes == 43 && kMemberRowBytes == 27 && kCoupLogRowBytes == 68);

constexpr std::uint16_t kFirstSection = detail::kSectionRealm;
constexpr std::uint16_t kLastSection = detail::kSectionCoupLog;

// ---- writers (file and hash) --------------------------------------------------------------------------

template <class Sink>
void write_date(Sink& out, Date date) {
    out.i32(date.days());
}

template <class Sink>
void write_realm(Sink& out, const crisis::Realm& r) {
    out.u8(r.enabled);
    out.u32(r.throne_house.value());
    out.u32(r.line_house.value());
    out.u32(r.emperor.value());
    write_date(out, r.reign_start);
    write_date(out, r.interregnum_since);
    write_date(out, r.interregnum_until);
    out.u8(static_cast<std::uint8_t>(r.interregnum_reason));
    out.i32(r.stability_x100);
    out.i32(r.stability_delta_x100);
    for (const std::int32_t value : r.contrib_x100) {
        out.i32(value);
    }
    for (const std::int32_t value : r.target_x100) {
        out.i32(value);
    }
    for (const std::uint16_t code : r.reason) {
        out.u16(code);
    }
    write_date(out, r.last_calc);
    out.u8(r.band);
    out.u8(r.phase);
    out.u8(r.max_phase);
    write_date(out, r.phase_since);
    out.i32(r.war_fatigue_x100);
    out.i32(r.church_conflict_x100);
    out.i32(r.external_pressure_x100);
    out.i32(r.purge_heat_x100);
    out.u8(r.flags);
    out.i32(r.authority_x100);
    out.u8(static_cast<std::uint8_t>(r.illness));
    write_date(out, r.illness_since);
    write_date(out, r.protect_until);
    for (const crisis::AgendaItem& item : r.agenda) {
        out.u8(item.project);
        write_i8(out, item.level);
        write_date(out, item.since);
        out.i32(item.progress_x100);
    }
    write_date(out, r.agenda_date);
    write_i16(out, r.agenda_noise_pm);
    out.u32(r.purge_target.value());
    out.i32(r.guard_control_x100);
    out.i32(r.guard_shift_x100);
    out.u32(r.quota_cursor);
    out.u32(r.incident_cursor);
    out.u32(r.next_plot_id);
    out.u32(r.next_denunciation_id);
    out.u32(r.next_log_seq);
}

template <class Sink>
void write_row(Sink& out, const crisis::Suspicion& row) {
    out.u32(row.dynasty.value());
    out.i32(row.value_x100);
    out.u8(row.band);
    write_date(out, row.since);
}

template <class Sink>
void write_row(Sink& out, const crisis::Claim& row) {
    out.u32(row.claimant.value());
    out.u32(row.house.value());
    out.u8(static_cast<std::uint8_t>(row.basis));
    write_date(out, row.pressed);
    out.u8(row.flags);
}

template <class Sink>
void write_row(Sink& out, const crisis::ClaimSupport& row) {
    out.u32(row.house.value());
    out.u32(row.claimant.value());
    write_date(out, row.since);
}

template <class Sink>
void write_row(Sink& out, const crisis::Plot& row) {
    out.u32(row.id);
    out.u8(static_cast<std::uint8_t>(row.kind));
    out.u8(static_cast<std::uint8_t>(row.state));
    out.u32(row.organizer.value());
    out.u32(row.organizer_char.value());
    out.u32(row.candidate.value());
    out.u32(row.target.value());
    write_date(out, row.created);
    write_date(out, row.decision);
    out.i32(row.readiness_x100);
    out.i32(row.secrecy_x100);
    out.i32(row.exposure_x100);
    out.u8(row.known);
}

template <class Sink>
void write_row(Sink& out, const crisis::PlotMember& row) {
    out.u32(row.plot);
    out.u32(row.character.value());
    out.u32(row.dynasty.value());
    out.u8(static_cast<std::uint8_t>(row.role));
    write_date(out, row.joined);
    for (const std::int16_t points : row.contrib) {
        write_i16(out, points);
    }
}

template <class Sink>
void write_row(Sink& out, const crisis::Denunciation& row) {
    out.u32(row.id);
    out.u32(row.denouncer.value());
    out.u32(row.accused.value());
    out.u32(row.plot);
    write_date(out, row.filed);
    write_date(out, row.resolve_on);
}

template <class Sink>
void write_row(Sink& out, const crisis::StanceRow& row) {
    out.u32(row.dynasty.value());
    out.u8(static_cast<std::uint8_t>(row.stance));
    out.i32(row.loyalty_x100);
    write_date(out, row.since);
    write_date(out, row.last_review);
}

template <class Sink>
void write_row(Sink& out, const crisis::CoupLogEntry& row) {
    out.u32(row.seq);
    out.u32(row.plot);
    write_date(out, row.date);
    out.u32(row.organizer.value());
    out.u32(row.candidate.value());
    out.u32(row.target.value());
    out.u8(static_cast<std::uint8_t>(row.outcome));
    out.u8(row.severity);
    out.u16(row.roll);
    out.u16(row.p_success);
    out.u16(row.p_partial);
    for (const std::int32_t term : row.terms) {
        out.i32(term);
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
void write_body(Sink& out, std::uint16_t id, const crisis::State& state) {
    switch (id) {
        case detail::kSectionRealm:
            write_realm(out, state.realm);
            break;
        case detail::kSectionSuspicion:
            write_rows(out, state.suspicion);
            break;
        case detail::kSectionThrone:
            write_rows(out, state.claims);
            write_rows(out, state.support);
            break;
        case detail::kSectionPlots:
            write_rows(out, state.plots);
            write_rows(out, state.members);
            break;
        case detail::kSectionDenunciations:
            write_rows(out, state.denunciations);
            break;
        case detail::kSectionStances:
            write_rows(out, state.stances);
            break;
        case detail::kSectionCoupLog:
            write_rows(out, state.coup_log);
            break;
        default:
            break;
    }
}

// ---- readers ------------------------------------------------------------------------------------------

/// Reads a one-byte enumeration; false for a value outside [first, last].
template <class Enum>
bool read_enum(core::ByteReader& in, Enum& value, std::uint8_t first, std::uint8_t last) {
    const std::uint8_t raw = in.u8();
    value = static_cast<Enum>(raw);
    return enum_in(raw, first, last);
}

bool read_realm(core::ByteReader& in, crisis::Realm& r) {
    r.enabled = in.u8();
    r.throne_house = DynastyId(in.u32());
    r.line_house = DynastyId(in.u32());
    r.emperor = CharacterId(in.u32());
    r.reign_start = read_date(in);
    r.interregnum_since = read_date(in);
    r.interregnum_until = read_date(in);
    bool known = read_enum(in, r.interregnum_reason, 0, crisis::kLastInterregnumReason);
    r.stability_x100 = in.i32();
    r.stability_delta_x100 = in.i32();
    for (std::int32_t& value : r.contrib_x100) {
        value = in.i32();
    }
    for (std::int32_t& value : r.target_x100) {
        value = in.i32();
    }
    for (std::uint16_t& code : r.reason) {
        code = in.u16();
    }
    r.last_calc = read_date(in);
    r.band = in.u8();
    r.phase = in.u8();
    r.max_phase = in.u8();
    r.phase_since = read_date(in);
    r.war_fatigue_x100 = in.i32();
    r.church_conflict_x100 = in.i32();
    r.external_pressure_x100 = in.i32();
    r.purge_heat_x100 = in.i32();
    r.flags = in.u8();
    r.authority_x100 = in.i32();
    known = read_enum(in, r.illness, 0, crisis::kLastIllness) && known;
    r.illness_since = read_date(in);
    r.protect_until = read_date(in);
    for (crisis::AgendaItem& item : r.agenda) {
        item.project = in.u8();
        item.level = read_i8(in);
        item.since = read_date(in);
        item.progress_x100 = in.i32();
    }
    r.agenda_date = read_date(in);
    r.agenda_noise_pm = read_i16(in);
    r.purge_target = DynastyId(in.u32());
    r.guard_control_x100 = in.i32();
    r.guard_shift_x100 = in.i32();
    r.quota_cursor = in.u32();
    r.incident_cursor = in.u32();
    r.next_plot_id = in.u32();
    r.next_denunciation_id = in.u32();
    r.next_log_seq = in.u32();
    return in.ok() && known && r.enabled <= 1 && r.phase <= crisis::kMaxPhase &&
           r.max_phase <= crisis::kMaxPhase;
}

bool read_row(core::ByteReader& in, crisis::Suspicion& row) {
    row.dynasty = DynastyId(in.u32());
    row.value_x100 = in.i32();
    row.band = in.u8();
    row.since = read_date(in);
    return in.ok();
}

bool read_row(core::ByteReader& in, crisis::Claim& row) {
    row.claimant = CharacterId(in.u32());
    row.house = DynastyId(in.u32());
    const bool known = read_enum(in, row.basis, 1, crisis::kLastClaimBasis);
    row.pressed = read_date(in);
    row.flags = in.u8();
    return in.ok() && known;
}

bool read_row(core::ByteReader& in, crisis::ClaimSupport& row) {
    row.house = DynastyId(in.u32());
    row.claimant = CharacterId(in.u32());
    row.since = read_date(in);
    return in.ok();
}

bool read_row(core::ByteReader& in, crisis::Plot& row) {
    row.id = in.u32();
    bool known = read_enum(in, row.kind, 1, crisis::kLastPlotKind);
    known = read_enum(in, row.state, 1, crisis::kLastPlotState) && known;
    row.organizer = DynastyId(in.u32());
    row.organizer_char = CharacterId(in.u32());
    row.candidate = CharacterId(in.u32());
    row.target = CharacterId(in.u32());
    row.created = read_date(in);
    row.decision = read_date(in);
    row.readiness_x100 = in.i32();
    row.secrecy_x100 = in.i32();
    row.exposure_x100 = in.i32();
    row.known = in.u8();
    return in.ok() && known && row.id != 0;
}

bool read_row(core::ByteReader& in, crisis::PlotMember& row) {
    row.plot = in.u32();
    row.character = CharacterId(in.u32());
    row.dynasty = DynastyId(in.u32());
    const bool known = read_enum(in, row.role, 1, crisis::kLastPlotRole);
    row.joined = read_date(in);
    for (std::int16_t& points : row.contrib) {
        points = read_i16(in);
    }
    return in.ok() && known;
}

bool read_row(core::ByteReader& in, crisis::Denunciation& row) {
    row.id = in.u32();
    row.denouncer = DynastyId(in.u32());
    row.accused = DynastyId(in.u32());
    row.plot = in.u32();
    row.filed = read_date(in);
    row.resolve_on = read_date(in);
    return in.ok() && row.id != 0;
}

bool read_row(core::ByteReader& in, crisis::StanceRow& row) {
    row.dynasty = DynastyId(in.u32());
    const bool known = read_enum(in, row.stance, 1, crisis::kLastStance);
    row.loyalty_x100 = in.i32();
    row.since = read_date(in);
    row.last_review = read_date(in);
    return in.ok() && known;
}

bool read_row(core::ByteReader& in, crisis::CoupLogEntry& row) {
    row.seq = in.u32();
    row.plot = in.u32();
    row.date = read_date(in);
    row.organizer = DynastyId(in.u32());
    row.candidate = CharacterId(in.u32());
    row.target = CharacterId(in.u32());
    const bool known = read_enum(in, row.outcome, 1, crisis::kLastCoupOutcome);
    row.severity = in.u8();
    row.roll = in.u16();
    row.p_success = in.u16();
    row.p_partial = in.u16();
    for (std::int32_t& term : row.terms) {
        term = in.i32();
    }
    return in.ok() && known && row.seq != 0;
}

template <class Rows, class Projection>
bool read_rows(
    core::ByteReader& in, Rows& rows, std::size_t limit, std::size_t row_bytes, Projection projection) {
    return detail::read_ordered_rows(
        in, rows, limit, row_bytes, projection, [](core::ByteReader& reader, auto& row) {
            return read_row(reader, row);
        });
}

std::pair<crisis::PlotId, CharacterId> member_key(const crisis::PlotMember& row) {
    return {row.plot, row.character};
}

}  // namespace

bool World::crisis_section_present(std::uint16_t id) const {
    const crisis::State& c = crisis_;
    switch (id) {
        case detail::kSectionRealm:
            return !(c.realm == crisis::Realm{});
        case detail::kSectionSuspicion:
            return !c.suspicion.empty();
        case detail::kSectionThrone:
            return !c.claims.empty() || !c.support.empty();
        case detail::kSectionPlots:
            return !c.plots.empty() || !c.members.empty();
        case detail::kSectionDenunciations:
            return !c.denunciations.empty();
        case detail::kSectionStances:
            return !c.stances.empty();
        case detail::kSectionCoupLog:
            return !c.coup_log.empty();
        default:
            return false;
    }
}

void World::crisis_write_sections(std::vector<StateSection>& sections) const {
    for (std::uint16_t id = kFirstSection; id <= kLastSection; ++id) {
        if (crisis_section_present(id)) {
            StateSection section{id, 1, {}};
            write_body(section.body, id, crisis_);
            sections.push_back(std::move(section));
        }
    }
}

const char* World::crisis_read_section(std::uint16_t id, core::ByteReader& in) {
    crisis::State& c = crisis_;
    switch (id) {
        case detail::kSectionRealm: {
            crisis::Realm realm;
            if (!read_realm(in, realm)) {
                return "invalid realm section";
            }
            c.realm = realm;
            break;
        }
        case detail::kSectionSuspicion: {
            std::vector<crisis::Suspicion> rows;
            if (!read_rows(
                    in, rows, crisis::kMaxSuspicionRows, kSuspicionRowBytes, &crisis::Suspicion::dynasty)) {
                return "invalid suspicion section";
            }
            c.suspicion = std::move(rows);
            break;
        }
        case detail::kSectionThrone: {
            std::vector<crisis::Claim> claims;
            std::vector<crisis::ClaimSupport> support;
            if (!read_rows(in, claims, crisis::kMaxClaims, kClaimRowBytes, &crisis::Claim::claimant) ||
                !read_rows(
                    in, support, crisis::kMaxClaimSupport, kSupportRowBytes, &crisis::ClaimSupport::house)) {
                return "invalid throne section";
            }
            c.claims = std::move(claims);
            c.support = std::move(support);
            break;
        }
        case detail::kSectionPlots: {
            std::vector<crisis::Plot> plots;
            std::vector<crisis::PlotMember> members;
            if (!read_rows(in, plots, crisis::kMaxPlots, kPlotRowBytes, &crisis::Plot::id) ||
                !read_rows(in, members, crisis::kMaxPlotMembers, kMemberRowBytes, member_key)) {
                return "invalid plots section";
            }
            c.plots = std::move(plots);
            c.members = std::move(members);
            break;
        }
        case detail::kSectionDenunciations: {
            std::vector<crisis::Denunciation> rows;
            if (!read_rows(
                    in, rows, crisis::kMaxDenunciations, kDenunciationRowBytes, &crisis::Denunciation::id)) {
                return "invalid denunciations section";
            }
            c.denunciations = std::move(rows);
            break;
        }
        case detail::kSectionStances: {
            std::vector<crisis::StanceRow> rows;
            if (!read_rows(in, rows, crisis::kMaxStances, kStanceRowBytes, &crisis::StanceRow::dynasty)) {
                return "invalid stances section";
            }
            c.stances = std::move(rows);
            break;
        }
        case detail::kSectionCoupLog: {
            std::vector<crisis::CoupLogEntry> rows;
            if (!read_rows(in, rows, crisis::kCoupLogRing, kCoupLogRowBytes, &crisis::CoupLogEntry::seq)) {
                return "invalid coup log section";
            }
            c.coup_log = std::move(rows);
            break;
        }
        default:
            return "unknown crisis section";
    }
    return in.ok() && in.at_end() ? nullptr : "a crisis section is truncated or has extra bytes";
}

std::array<std::uint64_t, 7> World::crisis_hash_parts() const {
    // Parts 42..48 (throne-crisis-model.md section 13.2): one section each, in the order of the ids.
    // A part without content is 0 (outside `total`); part 49 is reserved.
    std::array<std::uint64_t, 7> parts{};
    for (std::uint16_t id = kFirstSection; id <= kLastSection; ++id) {
        if (!crisis_section_present(id)) {
            continue;
        }
        core::HashStream hash;
        write_body(hash, id, crisis_);
        parts[id - kFirstSection] = detail::nonzero(hash.value());
    }
    return parts;
}

}  // namespace pat::sim
