#include "pat/core/hash_stream.hpp"
#include "pat/sim/army/tables.hpp"
#include "pat/sim/world.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include "army/battle_io.hpp"
#include "sorted_rows.hpp"
#include "state_sections.hpp"

// E16-T03. Version-1 sections 96..102 of the armies and the war (docs/dev/army-model.md section 14.1) and
// the extended hash parts 50..56, one per section. A section whose content is the default is not written
// and its hash part is 0 (ADR-0006 D6/D7), so a world without armies saves and hashes exactly as before
// schema 18. One emitter defines both the little-endian file fields and the FNV byte representation (the
// pattern of world_crisis_io.cpp). Loading writes raw rows (the public mutators check today's state,
// whereas a save is a snapshot); here only the shape of a row, the known enumerations, the bounds and the
// strict order of the keys are checked. References, dates, values, counters, dynasty mode and the derived
// indexes are checked by World::check_invariants() once every section has been read (A-1..A-14).
//
// Layout (every table is `u32 rows | rows x row`, keys strictly ascending; the meta is one bare row):
//   96 army_meta     u8 enabled | u32 capital, crown_manpower, next_army, next_siege, next_report,
//                    incident_cursor, quota_cursor | i32 last_upkeep, last_front                      37 B
//   97 armies        {u32 id, u8 owner_kind, u32 owner, u8 tag, u8 pos_kind, u32 province, u32 to,
//                    i32 arrive_on, u32 home, 4 x u32 comp, u8 quality, u8 experience, i32 morale,
//                    i32 supply, u8 arrears, u32 commander, u8 flags, i32 ready_on, i32 levy_until,
//                    u8 front, u16 battles, u16 wins, i32 raised_on}                                  76 B
//   98 army_orders   {u32 army, u8 count, count x {u8 kind, u32 target}, u8 path_len, u8 path_pos,
//                    path_len x u16}                                                    12 ... 129 B
//   99 fortresses    {u32 province, u8 level, u8 holder, u32 garrison, u32 garrison_max, u16 stores,
//                    u16 wall, i32 rebel_cooldown, i32 levy_cooldown}                                 26 B
//  100 sieges        {u32 id, u32 province, u8 kind, u32 besieger, u32 lead_army, i32 started,
//                    i32 last_week, u16 progress, u8 stage, u8 assault, u32 loss_besieger,
//                    u32 loss_garrison}                                                               37 B
//  101 fronts        fronts {u8 front, u8 state, i32 since, i32 pressure, i32 enemy, i32 fatigue,
//                    i8 band, u32 losses, i32 call_since}, 27 B; then the contributions {u8 front,
//                    u32 dynasty, i32 points, u32 losses, i32 since, u8 flags}, 18 B
//  102 battle_log    ring: {u32 seq, i32 date, u32 province, u8 kind, u8 winner, i16 x, u16 p_win,
//                    u16 roll, u32 retreat_to, u32 siege, 2 x side}, 256 B; a side is {u32 army,
//                    u8 owner_kind, u32 owner, u32 commander, u8 fate, 4 x u32 comp_before,
//                    4 x u32 losses, i64 base_power, 4 x i32 counter, 7 x i32 mult, i64 power,
//                    i32 morale_before, i32 morale_after}, 114 B
//  102 v2 appends commander wounds: u32 rows | {u32 commander, i32 until}, 8 B per row.
//         Empty wounds retain the v1 body and hash; section 103 remains reserved.

namespace pat::sim {
namespace {

using detail::enum_in;
using detail::read_date;
using detail::read_enum;
using detail::read_i16;
using detail::read_i8;
using detail::write_date;
using detail::write_i16;
using detail::write_i8;

constexpr std::size_t kMetaBytes = 1 + 7 * 4 + 2 * 4;
constexpr std::size_t kArmyRowBytes = 4 + 1 + 4 + 1 + 1 + 3 * 4 + 4 + 4 * army::kBranchCount + 1 + 1 + 2 * 4 +
                                      1 + 4 + 1 + 2 * 4 + 1 + 2 * 2 + 4;
constexpr std::size_t kOrderItemBytes = 1 + 4;
constexpr std::size_t kMinOrderRowBytes = 4 + 1 + kOrderItemBytes + 2;
constexpr std::size_t kFortressRowBytes = 4 + 1 + 1 + 2 * 4 + 2 * 2 + 2 * 4;
constexpr std::size_t kSiegeRowBytes = 4 + 4 + 1 + 4 + 4 + 2 * 4 + 2 + 1 + 1 + 2 * 4;
constexpr std::size_t kFrontRowBytes = 1 + 1 + 4 * 4 + 1 + 4 + 4;
constexpr std::size_t kContributionRowBytes = 1 + 4 + 4 + 4 + 4 + 1;
constexpr std::size_t kSideBytes = 4 + 1 + 4 + 4 + 1 + 2 * 4 * army::kBranchCount + 8 +
                                   4 * army::kBranchCount + 4 * army::kBattleMultCount + 8 + 2 * 4;
constexpr std::size_t kReportRowBytes = 4 + 4 + 4 + 1 + 1 + 2 + 2 + 2 + 4 + 4 + 2 * kSideBytes;
constexpr std::size_t kWoundRowBytes = 4 + 4;

// The widths of the layout of army-model.md section 14.1 (a change is a new schema).
static_assert(kMetaBytes == 37 && kArmyRowBytes == 76 && kFortressRowBytes == 26 && kSiegeRowBytes == 37 &&
              kFrontRowBytes == 27 && kContributionRowBytes == 18 && kSideBytes == 114 &&
              kReportRowBytes == 256);

constexpr std::uint16_t kFirstSection = detail::kSectionArmyMeta;
constexpr std::uint16_t kLastSection = detail::kSectionBattleLog;

// ---- writers (file and hash) --------------------------------------------------------------------------

template <class Sink>
void write_meta(Sink& out, const army::Meta& m) {
    out.u8(m.enabled);
    out.u32(m.capital.value());
    out.u32(m.crown_manpower);
    out.u32(m.next_army_id);
    out.u32(m.next_siege_id);
    out.u32(m.next_report_seq);
    out.u32(m.incident_cursor);
    out.u32(m.quota_cursor);
    write_date(out, m.last_upkeep);
    write_date(out, m.last_front);
}

template <class Sink>
void write_row(Sink& out, const army::Army& row) {
    out.u32(row.id);
    out.u8(static_cast<std::uint8_t>(row.owner_kind));
    out.u32(row.owner.value());
    out.u8(static_cast<std::uint8_t>(row.tag));
    out.u8(static_cast<std::uint8_t>(row.pos_kind));
    out.u32(row.province.value());
    out.u32(row.to.value());
    write_date(out, row.arrive_on);
    out.u32(row.home.value());
    for (const std::uint32_t people : row.comp) {
        out.u32(people);
    }
    out.u8(row.quality);
    out.u8(row.experience);
    out.i32(row.morale_x100);
    out.i32(row.supply_x100);
    out.u8(row.pay_arrears_months);
    out.u32(row.commander.value());
    out.u8(row.flags);
    write_date(out, row.ready_on);
    write_date(out, row.levy_until);
    out.u8(row.front);
    out.u16(row.battles);
    out.u16(row.wins);
    write_date(out, row.raised_on);
}

template <class Sink>
void write_row(Sink& out, const army::Orders& row) {
    out.u32(row.army);
    out.u8(row.count);
    for (std::size_t i = 0; i < row.count && i < row.items.size(); ++i) {
        out.u8(static_cast<std::uint8_t>(row.items[i].kind));
        out.u32(row.items[i].target.value());
    }
    out.u8(row.path_len);
    out.u8(row.path_pos);
    for (std::size_t i = 0; i < row.path_len && i < row.path.size(); ++i) {
        out.u16(row.path[i]);
    }
}

template <class Sink>
void write_row(Sink& out, const army::Fortress& row) {
    out.u32(row.province.value());
    out.u8(row.level);
    out.u8(static_cast<std::uint8_t>(row.holder));
    out.u32(row.garrison);
    out.u32(row.garrison_max);
    out.u16(row.stores_days);
    out.u16(row.wall_pm);
    write_date(out, row.rebel_cooldown_until);
    write_date(out, row.levy_cooldown_until);
}

template <class Sink>
void write_row(Sink& out, const army::Siege& row) {
    out.u32(row.id);
    out.u32(row.province.value());
    out.u8(static_cast<std::uint8_t>(row.besieger_kind));
    out.u32(row.besieger.value());
    out.u32(row.lead_army);
    write_date(out, row.started);
    write_date(out, row.last_week);
    out.u16(row.progress_pm);
    out.u8(static_cast<std::uint8_t>(row.stage));
    out.u8(row.assault_ordered);
    out.u32(row.losses_besieger);
    out.u32(row.losses_garrison);
}

template <class Sink>
void write_row(Sink& out, const army::Front& row) {
    out.u8(row.front);
    out.u8(static_cast<std::uint8_t>(row.state));
    write_date(out, row.state_since);
    out.i32(row.pressure_x100);
    out.i32(row.enemy_x100);
    out.i32(row.fatigue_x100);
    write_i8(out, row.band);
    out.u32(row.losses_month);
    write_date(out, row.call_since);
}

template <class Sink>
void write_row(Sink& out, const army::FrontContribution& row) {
    out.u8(row.front);
    out.u32(row.dynasty.value());
    out.i32(row.points_x100);
    out.u32(row.losses);
    write_date(out, row.since);
    out.u8(row.call_flags);
}

template <class Sink>
void write_side(Sink& out, const army::BattleSide& side) {
    out.u32(side.army);
    out.u8(static_cast<std::uint8_t>(side.owner_kind));
    out.u32(side.owner.value());
    out.u32(side.commander.value());
    out.u8(static_cast<std::uint8_t>(side.fate));
    for (const std::uint32_t people : side.comp_before) {
        out.u32(people);
    }
    for (const std::uint32_t people : side.losses) {
        out.u32(people);
    }
    out.i64(side.base_power);
    for (const std::int32_t pm : side.counter_pm) {
        out.i32(pm);
    }
    for (const std::int32_t pm : side.mult_pm) {
        out.i32(pm);
    }
    out.i64(side.power);
    out.i32(side.morale_before);
    out.i32(side.morale_after);
}

template <class Sink>
void write_row(Sink& out, const army::BattleReport& row) {
    out.u32(row.seq);
    write_date(out, row.date);
    out.u32(row.province.value());
    out.u8(static_cast<std::uint8_t>(row.kind));
    out.u8(row.winner_side);
    write_i16(out, row.x);
    out.u16(row.p_win_pm);
    out.u16(row.roll);
    out.u32(row.retreat_to.value());
    out.u32(row.siege);
    for (const army::BattleSide& side : row.sides) {
        write_side(out, side);
    }
}

template <class Sink>
void write_row(Sink& out, const army::CommanderWound& row) {
    out.u32(row.commander.value());
    write_date(out, row.until);
}

template <class Sink, class Rows>
void write_rows(Sink& out, const Rows& rows) {
    out.u32(static_cast<std::uint32_t>(rows.size()));
    for (const auto& row : rows) {
        write_row(out, row);
    }
}

template <class Sink>
void write_body(Sink& out, std::uint16_t id, const army::State& state, bool include_wounds = true) {
    switch (id) {
        case detail::kSectionArmyMeta:
            write_meta(out, state.meta);
            break;
        case detail::kSectionArmies:
            write_rows(out, state.armies);
            break;
        case detail::kSectionArmyOrders:
            write_rows(out, state.orders);
            break;
        case detail::kSectionFortresses:
            write_rows(out, state.fortresses);
            break;
        case detail::kSectionSieges:
            write_rows(out, state.sieges);
            break;
        case detail::kSectionFronts:
            write_rows(out, state.fronts);
            write_rows(out, state.contributions);
            break;
        case detail::kSectionBattleLog:
            write_rows(out, state.battle_log);
            if (include_wounds && !state.wounds.empty())
                write_rows(out, state.wounds);
            break;
        default:
            break;
    }
}

// ---- readers ------------------------------------------------------------------------------------------

bool read_meta(core::ByteReader& in, army::Meta& m) {
    m.enabled = in.u8();
    m.capital = ProvinceId(in.u32());
    m.crown_manpower = in.u32();
    m.next_army_id = in.u32();
    m.next_siege_id = in.u32();
    m.next_report_seq = in.u32();
    m.incident_cursor = in.u32();
    m.quota_cursor = in.u32();
    m.last_upkeep = read_date(in);
    m.last_front = read_date(in);
    return in.ok() && m.enabled <= 1 && m.next_army_id != 0 && m.next_siege_id != 0 && m.next_report_seq != 0;
}

bool read_row(core::ByteReader& in, army::Army& row) {
    row.id = in.u32();
    bool known = read_enum(in, row.owner_kind, 1, army::kLastOwnerKindM1);
    row.owner = DynastyId(in.u32());
    known = read_enum(in, row.tag, 1, army::kLastArmyTag) && known;
    known = read_enum(in, row.pos_kind, 1, army::kLastPosKind) && known;
    row.province = ProvinceId(in.u32());
    row.to = ProvinceId(in.u32());
    row.arrive_on = read_date(in);
    row.home = ProvinceId(in.u32());
    for (std::uint32_t& people : row.comp) {
        people = in.u32();
    }
    row.quality = in.u8();
    row.experience = in.u8();
    row.morale_x100 = in.i32();
    row.supply_x100 = in.i32();
    row.pay_arrears_months = in.u8();
    row.commander = CharacterId(in.u32());
    row.flags = in.u8();
    row.ready_on = read_date(in);
    row.levy_until = read_date(in);
    row.front = in.u8();
    row.battles = in.u16();
    row.wins = in.u16();
    row.raised_on = read_date(in);
    return in.ok() && known && row.id != 0;
}

bool read_row(core::ByteReader& in, army::Orders& row) {
    row.army = in.u32();
    row.count = in.u8();
    if (!in.ok() || row.count < 1 || row.count > army::kMaxQueuedOrders) {
        return false;
    }
    bool known = true;
    for (std::size_t i = 0; i < row.count; ++i) {
        known = read_enum(in, row.items[i].kind, 1, army::kLastOrderKind) && known;
        row.items[i].target = ProvinceId(in.u32());
    }
    row.path_len = in.u8();
    row.path_pos = in.u8();
    if (!in.ok() || row.path_len > army::kMaxPathSteps) {
        return false;
    }
    for (std::size_t i = 0; i < row.path_len; ++i) {
        row.path[i] = in.u16();
    }
    return in.ok() && known && row.army != 0;
}

bool read_row(core::ByteReader& in, army::Fortress& row) {
    row.province = ProvinceId(in.u32());
    row.level = in.u8();
    const bool known = read_enum(in, row.holder, 1, army::kLastFortHolder);
    row.garrison = in.u32();
    row.garrison_max = in.u32();
    row.stores_days = in.u16();
    row.wall_pm = in.u16();
    row.rebel_cooldown_until = read_date(in);
    row.levy_cooldown_until = read_date(in);
    return in.ok() && known;
}

bool read_row(core::ByteReader& in, army::Siege& row) {
    row.id = in.u32();
    row.province = ProvinceId(in.u32());
    bool known = read_enum(in, row.besieger_kind, 1, army::kLastOwnerKindM1);
    row.besieger = DynastyId(in.u32());
    row.lead_army = in.u32();
    row.started = read_date(in);
    row.last_week = read_date(in);
    row.progress_pm = in.u16();
    known = read_enum(in, row.stage, 1, army::kLastSiegeStage) && known;
    row.assault_ordered = in.u8();
    row.losses_besieger = in.u32();
    row.losses_garrison = in.u32();
    return in.ok() && known && row.id != 0;
}

bool read_row(core::ByteReader& in, army::Front& row) {
    row.front = in.u8();
    const bool known = read_enum(in, row.state, 1, army::kLastFrontState);
    row.state_since = read_date(in);
    row.pressure_x100 = in.i32();
    row.enemy_x100 = in.i32();
    row.fatigue_x100 = in.i32();
    row.band = read_i8(in);
    row.losses_month = in.u32();
    row.call_since = read_date(in);
    return in.ok() && known;
}

bool read_row(core::ByteReader& in, army::FrontContribution& row) {
    row.front = in.u8();
    row.dynasty = DynastyId(in.u32());
    row.points_x100 = in.i32();
    row.losses = in.u32();
    row.since = read_date(in);
    row.call_flags = in.u8();
    return in.ok();
}

bool read_side(core::ByteReader& in, army::BattleSide& side) {
    side.army = in.u32();
    bool known = read_enum(in, side.owner_kind, 1, army::kLastOwnerKindM1);
    side.owner = DynastyId(in.u32());
    side.commander = CharacterId(in.u32());
    known = read_enum(in, side.fate, 0, army::kLastCommanderFate) && known;
    for (std::uint32_t& people : side.comp_before) {
        people = in.u32();
    }
    for (std::uint32_t& people : side.losses) {
        people = in.u32();
    }
    side.base_power = in.i64();
    for (std::int32_t& pm : side.counter_pm) {
        pm = in.i32();
    }
    for (std::int32_t& pm : side.mult_pm) {
        pm = in.i32();
    }
    side.power = in.i64();
    side.morale_before = in.i32();
    side.morale_after = in.i32();
    return in.ok() && known;
}

bool read_row(core::ByteReader& in, army::BattleReport& row) {
    row.seq = in.u32();
    row.date = read_date(in);
    row.province = ProvinceId(in.u32());
    bool known = read_enum(in, row.kind, 1, army::kLastBattleKind);
    row.winner_side = in.u8();
    row.x = read_i16(in);
    row.p_win_pm = in.u16();
    row.roll = in.u16();
    row.retreat_to = ProvinceId(in.u32());
    row.siege = in.u32();
    for (army::BattleSide& side : row.sides) {
        known = read_side(in, side) && known;
    }
    return in.ok() && known && row.seq != 0;
}

bool read_row(core::ByteReader& in, army::CommanderWound& row) {
    row.commander = CharacterId(in.u32());
    row.until = read_date(in);
    return in.ok() && row.commander.valid();
}

template <class Rows, class Projection>
bool read_rows(
    core::ByteReader& in, Rows& rows, std::size_t limit, std::size_t row_bytes, Projection projection) {
    return detail::read_ordered_rows(
        in, rows, limit, row_bytes, projection, [](core::ByteReader& reader, auto& row) {
            return read_row(reader, row);
        });
}

}  // namespace

void detail::write_battle_report(core::ByteWriter& out, const army::BattleReport& report) {
    write_row(out, report);
}

bool detail::read_battle_report(core::ByteReader& in, army::BattleReport& report) {
    return read_row(in, report);
}

bool World::army_section_present(std::uint16_t id) const {
    const army::State& a = army_;
    switch (id) {
        case detail::kSectionArmyMeta:
            return !(a.meta == army::Meta{});
        case detail::kSectionArmies:
            return !a.armies.empty();
        case detail::kSectionArmyOrders:
            return !a.orders.empty();
        case detail::kSectionFortresses:
            return !a.fortresses.empty();
        case detail::kSectionSieges:
            return !a.sieges.empty();
        case detail::kSectionFronts:
            return !a.fronts.empty() || !a.contributions.empty();
        case detail::kSectionBattleLog:
            return !a.battle_log.empty() || !a.wounds.empty();
        default:
            return false;
    }
}

void World::army_write_sections(std::vector<StateSection>& sections) const {
    for (std::uint16_t id = kFirstSection; id <= kLastSection; ++id) {
        if (army_section_present(id)) {
            const std::uint16_t version = id == detail::kSectionBattleLog && !army_.wounds.empty() ? 2 : 1;
            StateSection section{id, version, {}};
            write_body(section.body, id, army_);
            sections.push_back(std::move(section));
        }
    }
}

const char* World::army_read_section(std::uint16_t id, core::ByteReader& in, std::uint16_t version) {
    army::State& a = army_;
    switch (id) {
        case detail::kSectionArmyMeta: {
            army::Meta meta;
            if (!read_meta(in, meta)) {
                return "invalid army_meta section";
            }
            a.meta = meta;
            break;
        }
        case detail::kSectionArmies: {
            std::vector<army::Army> rows;
            if (!read_rows(in, rows, army::kMaxArmies, kArmyRowBytes, &army::Army::id)) {
                return "invalid armies section";
            }
            a.armies = std::move(rows);
            break;
        }
        case detail::kSectionArmyOrders: {
            std::vector<army::Orders> rows;
            if (!read_rows(in, rows, army::kMaxArmies, kMinOrderRowBytes, &army::Orders::army)) {
                return "invalid army_orders section";
            }
            a.orders = std::move(rows);
            break;
        }
        case detail::kSectionFortresses: {
            std::vector<army::Fortress> rows;
            if (!read_rows(in, rows, army::kMaxFortresses, kFortressRowBytes, &army::Fortress::province)) {
                return "invalid fortresses section";
            }
            a.fortresses = std::move(rows);
            break;
        }
        case detail::kSectionSieges: {
            std::vector<army::Siege> rows;
            if (!read_rows(in, rows, army::kMaxSieges, kSiegeRowBytes, &army::Siege::id)) {
                return "invalid sieges section";
            }
            a.sieges = std::move(rows);
            break;
        }
        case detail::kSectionFronts: {
            std::vector<army::Front> fronts;
            std::vector<army::FrontContribution> contributions;
            if (!read_rows(in, fronts, army::kFrontCount, kFrontRowBytes, &army::Front::front) ||
                !read_rows(in,
                           contributions,
                           army::kMaxFrontContributions,
                           kContributionRowBytes,
                           &army::FrontContribution::key)) {
                return "invalid fronts section";
            }
            a.fronts = std::move(fronts);
            a.contributions = std::move(contributions);
            break;
        }
        case detail::kSectionBattleLog: {
            std::vector<army::BattleReport> rows;
            if (!read_rows(in, rows, army::kBattleLogRing, kReportRowBytes, &army::BattleReport::seq)) {
                return "invalid battle_log section";
            }
            a.battle_log = std::move(rows);
            if (version == 2) {
                std::vector<army::CommanderWound> wounds;
                if (!read_rows(in,
                               wounds,
                               characters_.ids.capacity(),
                               kWoundRowBytes,
                               &army::CommanderWound::commander)) {
                    return "invalid commander wounds in battle_log section";
                }
                a.wounds = std::move(wounds);
            } else {
                for (const auto& report : a.battle_log)
                    record_commander_wounds(report);
            }
            break;
        }
        default:
            return "unknown army section";
    }
    return in.ok() && in.at_end() ? nullptr : "an army section is truncated or has extra bytes";
}

std::array<std::uint64_t, 7> World::army_hash_parts() const {
    // Parts 50..56 (army-model.md section 14.2): one section each, in the order of the ids. A part
    // without content is 0 (outside `total`); part 57 is reserved.
    std::array<std::uint64_t, 7> parts{};
    for (std::uint16_t id = kFirstSection; id <= kLastSection; ++id) {
        if (!army_section_present(id)) {
            continue;
        }
        core::HashStream hash;
        // Reports already hash recoverable wounds. Hash explicit deadlines when the
        // bounded log no longer contains enough information to reconstruct them.
        write_body(hash, id, army_, id == detail::kSectionBattleLog && wounds_require_hash());
        parts[id - kFirstSection] = detail::nonzero(hash.value());
    }
    return parts;
}

}  // namespace pat::sim
