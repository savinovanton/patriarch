#pragma once

#include "pat/sim/army/rules.hpp"
#include "pat/sim/date.hpp"
#include "pat/sim/entity_ids.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

// World-owned state of the armies and the war (E16-T02, docs/dev/army-model.md sections 3, 4 and 13,
// ADR-0012 D2/D3): the ArmyMeta singleton, the armies, their orders, the fortresses, the sieges, the fronts
// with the contributions of the houses and the ring of battle reports. Every table is declared here at
// once so that the logic of E16-T06 and later does not change the layout. A world whose armies are not
// enabled (ArmyMeta::enabled == 0) has the default state and hashes as before. World owns every mutation
// and every bound and reference check; these types contain no rules. Sections 96...102 and the hash parts
// 50...56 are E16-T03 (src/sim/world_army_io.cpp); the commands and systems are E16-T06 and later.

namespace pat::sim::army {

using ArmyId = std::uint32_t;   ///< 0 is invalid; ids grow and are never reused
using SiegeId = std::uint32_t;  ///< 0 is invalid; ids grow and are never reused
using ReportSeq = std::uint32_t;

// ---- bounds (sections 3, 4, 8.3) -------------------------------------------------------------------------

/// Armies in the world (GDD 06 section 3.1; the balance limit limits.world may only be lower).
inline constexpr std::size_t kMaxArmies = 300;
/// Largest army the engine holds (the balance limit limits.max_size may only be lower).
inline constexpr std::uint32_t kMaxArmySize = 40'000;
inline constexpr std::size_t kMaxFortresses = 64;
inline constexpr std::size_t kMaxSieges = 32;
/// Front slots: 1 North (M1), 2...4 reserved for E32.
inline constexpr std::uint8_t kFrontCount = 4;
inline constexpr std::uint8_t kNorthFront = 1;
inline constexpr std::size_t kMaxFrontContributions = 32;
inline constexpr std::size_t kBattleLogRing = 64;
/// Orders queued per army; the first is the current one.
inline constexpr std::size_t kMaxQueuedOrders = 3;
/// Steps of a stored path (a longer route is replanned on the way).
inline constexpr std::size_t kMaxPathSteps = 24;
inline constexpr std::uint8_t kMaxQuality = 100;
inline constexpr std::int32_t kMaxMoraleX100 = 10'000;  ///< also supply, pressure, enemy, fatigue
inline constexpr std::uint8_t kMaxFortressLevel = 5;
inline constexpr std::uint16_t kMaxWallPm = 1000;
inline constexpr std::uint16_t kPermille = 1000;

// ---- enumerations (numeric values are stable: the E16-T03 save stores them) ------------------------------

/// Who owns an army. Bloc (E18) is forbidden in M1.
enum class OwnerKind : std::uint8_t { None = 0, Crown = 1, Dynasty = 2, Rebels = 3, Bloc = 4 };
inline constexpr std::uint8_t kLastOwnerKindM1 = 3;

/// 5...8 are reserved (cossacks, streltsy, garrison, mercenaries).
enum class ArmyTag : std::uint8_t { None = 0, Regular = 1, Levy = 2, Guard = 3, Insurgents = 4 };
inline constexpr std::uint8_t kLastArmyTag = 4;

enum class PosKind : std::uint8_t { None = 0, InProvince = 1, OnEdge = 2, OnFront = 3 };
inline constexpr std::uint8_t kLastPosKind = 3;

enum class OrderKind : std::uint8_t { None = 0, Move = 1, Siege = 2 };
inline constexpr std::uint8_t kLastOrderKind = 2;

enum class FrontState : std::uint8_t { None = 0, Peace = 1, Tension = 2, War = 3, Truce = 4 };
inline constexpr std::uint8_t kLastFrontState = 4;

enum class FortHolder : std::uint8_t { None = 0, Owner = 1, Rebels = 2 };
inline constexpr std::uint8_t kLastFortHolder = 2;

enum class SiegeStage : std::uint8_t { None = 0, Investing = 1, Breached = 2, Starving = 3 };
inline constexpr std::uint8_t kLastSiegeStage = 3;

enum class BattleKind : std::uint8_t { None = 0, Field = 1, Assault = 2, Relief = 3 };
inline constexpr std::uint8_t kLastBattleKind = 3;

/// Fate of a commander after a battle.
enum class CommanderFate : std::uint8_t { Unharmed = 0, Wounded = 1, Killed = 2 };
inline constexpr std::uint8_t kLastCommanderFate = 2;

/// Army::flags.
inline constexpr std::uint8_t kArmyUnreliable = 1U << 0;  ///< pay arrears: takes no orders
inline constexpr std::uint8_t kArmyTraining = 1U << 1;    ///< until ready_on
inline constexpr std::uint8_t kArmyResting = 1U << 2;     ///< after the front, until ready_on
inline constexpr std::uint8_t kArmyFlagMask = kArmyUnreliable | kArmyTraining | kArmyResting;

/// FrontContribution::call_flags.
inline constexpr std::uint8_t kCallSuspicionCharged = 1U << 0;  ///< the neglect was punished this quarter
inline constexpr std::uint8_t kCallFlagMask = kCallSuspicionCharged;

/// Indexes of BattleSide::mult_pm (section 4.7).
enum class BattleMult : std::uint8_t {
    Quality = 0,
    Experience = 1,
    Morale = 2,
    Supply = 3,
    Terrain = 4,
    Fortification = 5,
    Commander = 6,
};
inline constexpr std::size_t kBattleMultCount = 7;

using Composition = std::array<std::uint32_t, kBranchCount>;

/// People of a composition (never overflows: four u32 summed in u64).
[[nodiscard]] constexpr std::uint64_t army_size(const Composition& comp) noexcept {
    std::uint64_t total = 0;
    for (const std::uint32_t n : comp) {
        total += n;
    }
    return total;
}

/// The same winter months apply to field attrition and weekly siege losses.
[[nodiscard]] constexpr bool is_winter(Date date) noexcept {
    const auto month = date.month();
    return month == 12 || month <= 2;
}

/// The side of an army or a siege: the crown, a house or the rebels.
struct Owner {
    OwnerKind kind = OwnerKind::None;
    DynastyId dynasty;  ///< only for OwnerKind::Dynasty

    [[nodiscard]] bool operator==(const Owner&) const = default;
};

/// Hostile sides fight when they meet (section 1.1 D10, D23): in M1 the rebels against everyone else;
/// the crown and the houses never fight each other.
[[nodiscard]] constexpr bool hostile(const Owner& a, const Owner& b) noexcept {
    return (a.kind == OwnerKind::Rebels) != (b.kind == OwnerKind::Rebels);
}

// ---- ArmyMeta (section 4.1) ------------------------------------------------------------------------------

struct Meta {
    std::uint8_t enabled = 0;  ///< set by the scenario (World::enable_army)
    ProvinceId capital;        ///< the place of the guard; invalid: none (F7)
    std::uint32_t crown_manpower = 0;
    ArmyId next_army_id = 1;
    SiegeId next_siege_id = 1;
    ReportSeq next_report_seq = 1;
    std::uint32_t incident_cursor = 0;  ///< next unconsumed economy IncidentLog seq (zero-based)
    std::uint32_t quota_cursor = 0;     ///< next unconsumed economy QuotaOutcomeRing seq (zero-based)
    Date last_upkeep = kNoDate;
    Date last_front = kNoDate;

    [[nodiscard]] bool operator==(const Meta&) const = default;
};

// ---- ArmyTable (section 4.2) -----------------------------------------------------------------------------

struct Army {
    ArmyId id = 0;
    OwnerKind owner_kind = OwnerKind::None;
    DynastyId owner;  ///< invalid for the crown and the rebels
    ArmyTag tag = ArmyTag::None;
    PosKind pos_kind = PosKind::None;
    ProvinceId province;       ///< where it stands; the start of the edge; where it left for the front
    ProvinceId to;             ///< only OnEdge
    Date arrive_on = kNoDate;  ///< only OnEdge
    ProvinceId home;           ///< where it was raised
    Composition comp{};
    std::uint8_t quality = 0;
    std::uint8_t experience = 0;
    std::int32_t morale_x100 = 0;
    std::int32_t supply_x100 = 0;
    std::uint8_t pay_arrears_months = 0;
    CharacterId commander;  ///< invalid: none
    std::uint8_t flags = 0;
    Date ready_on = kNoDate;    ///< end of training or rest (with kArmyTraining / kArmyResting)
    Date levy_until = kNoDate;  ///< only ArmyTag::Levy
    std::uint8_t front = 0;     ///< 0 none; only OnFront
    std::uint16_t battles = 0;
    std::uint16_t wins = 0;
    Date raised_on = kNoDate;

    [[nodiscard]] Owner side() const noexcept { return {owner_kind, owner}; }
    [[nodiscard]] std::uint64_t size() const noexcept { return army_size(comp); }
    [[nodiscard]] bool expired(Date today) const noexcept {
        return tag == ArmyTag::Levy && levy_until <= today;
    }
    [[nodiscard]] bool operator==(const Army&) const = default;
};

// ---- OrderTable (section 4.3) ----------------------------------------------------------------------------

struct OrderItem {
    OrderKind kind = OrderKind::None;
    ProvinceId target;

    [[nodiscard]] bool operator==(const OrderItem&) const = default;
};

/// At most one row per army; no row: the army stands. Slots past `count` and `path_len` stay default.
struct Orders {
    ArmyId army = 0;
    std::uint8_t count = 0;  ///< 1...kMaxQueuedOrders
    std::array<OrderItem, kMaxQueuedOrders> items{};
    std::uint8_t path_len = 0;
    std::uint8_t path_pos = 0;                        ///< 0...path_len
    std::array<std::uint16_t, kMaxPathSteps> path{};  ///< province indices up to the current target

    [[nodiscard]] bool operator==(const Orders&) const = default;
};

// ---- FortressTable (section 4.4) -------------------------------------------------------------------------

/// A row exists only for a province with a fortress or with an active cooldown.
struct Fortress {
    ProvinceId province;
    std::uint8_t level = 0;  ///< 0 (ostrog)...kMaxFortressLevel
    FortHolder holder = FortHolder::Owner;
    std::uint32_t garrison = 0;
    std::uint32_t garrison_max = 0;
    std::uint16_t stores_days = 0;
    std::uint16_t wall_pm = kMaxWallPm;
    Date rebel_cooldown_until = kNoDate;
    Date levy_cooldown_until = kNoDate;

    /// A levy or suppression date can occupy a row even if no fort was ever built.
    /// A level-zero ostrog with a garrison capacity remains a real fortress.
    [[nodiscard]] bool cooldown_only() const noexcept {
        return (rebel_cooldown_until != kNoDate || levy_cooldown_until != kNoDate) &&
               holder == FortHolder::Owner && level == 0 && garrison_max == 0 && stores_days == 0 &&
               wall_pm == kMaxWallPm;
    }

    [[nodiscard]] bool operator==(const Fortress&) const = default;
};

// ---- SiegeTable (section 4.5) ----------------------------------------------------------------------------

struct Siege {
    static constexpr std::uint8_t kAssaultOrdered = 1;
    static constexpr std::uint8_t kAssaultRepulsed = 2;

    SiegeId id = 0;
    ProvinceId province;  ///< at most one siege per province
    OwnerKind besieger_kind = OwnerKind::None;
    DynastyId besieger;  ///< only OwnerKind::Dynasty
    ArmyId lead_army = 0;
    Date started = kNoDate;
    Date last_week = kNoDate;       ///< the last weekly step; kNoDate before the first
    std::uint16_t progress_pm = 0;  ///< 1000: capitulation
    SiegeStage stage = SiegeStage::Investing;
    std::uint8_t assault_ordered = 0;  ///< 0: idle, 1: queued, 2: repulsed on last_week
    std::uint32_t losses_besieger = 0;
    std::uint32_t losses_garrison = 0;

    [[nodiscard]] Date assault_retry_on() const noexcept {
        return assault_ordered == kAssaultRepulsed ? last_week + 7 : kNoDate;
    }
    [[nodiscard]] bool assault_recovering(Date date) const noexcept {
        return assault_ordered == kAssaultRepulsed && date < assault_retry_on();
    }
    [[nodiscard]] Owner side() const noexcept { return {besieger_kind, besieger}; }
    [[nodiscard]] bool operator==(const Siege&) const = default;
};

// ---- FrontTable and the contributions of the houses (section 4.6) ----------------------------------------

struct Front {
    std::uint8_t front = 0;  ///< 1...kFrontCount
    FrontState state = FrontState::Peace;
    Date state_since = kNoDate;
    std::int32_t pressure_x100 = 0;
    std::int32_t enemy_x100 = 0;
    std::int32_t fatigue_x100 = 0;
    std::int8_t band = 0;  ///< -1, 0, +1
    std::uint32_t losses_month = 0;
    Date call_since = kNoDate;  ///< kNoDate: no call for a contingent

    [[nodiscard]] bool operator==(const Front&) const = default;
};

struct FrontContribution {
    std::uint8_t front = 0;
    DynastyId dynasty;
    std::int32_t points_x100 = 0;  ///< service points since the last reward, >= 0
    std::uint32_t losses = 0;
    Date since = kNoDate;
    std::uint8_t call_flags = 0;

    [[nodiscard]] std::pair<std::uint8_t, DynastyId> key() const noexcept { return {front, dynasty}; }
    [[nodiscard]] bool operator==(const FrontContribution&) const = default;
};

// ---- BattleLog (section 4.7) -----------------------------------------------------------------------------

struct BattleSide {
    ArmyId army = 0;  ///< may have been removed since
    OwnerKind owner_kind = OwnerKind::None;
    DynastyId owner;
    CharacterId commander;
    CommanderFate fate = CommanderFate::Unharmed;
    Composition comp_before{};
    Composition losses{};  ///< never above comp_before
    std::int64_t base_power = 0;
    std::array<std::int32_t, kBranchCount> counter_pm{};
    std::array<std::int32_t, kBattleMultCount> mult_pm{};
    std::int64_t power = 0;
    std::int32_t morale_before = 0;
    std::int32_t morale_after = 0;

    [[nodiscard]] bool operator==(const BattleSide&) const = default;
};

/// The report is built from this record, never recomputed: what is shown is what was applied.
struct BattleReport {
    ReportSeq seq = 0;
    Date date = kNoDate;
    ProvinceId province;
    BattleKind kind = BattleKind::Field;
    std::uint8_t winner_side = 0;  ///< 0 the attacker, 1 the defender
    std::int16_t x = 0;
    std::uint16_t p_win_pm = 0;
    std::uint16_t roll = 0;  ///< d0, 0...999
    ProvinceId retreat_to;   ///< of the loser; invalid: destroyed or nowhere
    SiegeId siege = 0;       ///< 0: not part of a siege
    std::array<BattleSide, 2> sides{};

    [[nodiscard]] bool operator==(const BattleReport&) const = default;
};

// ---- the state and its derived indexes -------------------------------------------------------------------

/// Command eligibility outlives the battle log. The battle day is day zero.
inline constexpr std::int32_t kCommanderRecoveryDays = 30;
struct CommanderWound {
    CharacterId commander;
    Date until = kNoDate;  ///< first day the officer can command again
    [[nodiscard]] bool operator==(const CommanderWound&) const = default;
};

struct State {
    Meta meta;
    std::vector<Army> armies;                      ///< by id
    std::vector<Orders> orders;                    ///< by army
    std::vector<Fortress> fortresses;              ///< by province
    std::vector<Siege> sieges;                     ///< by id
    std::vector<Front> fronts;                     ///< by front
    std::vector<FrontContribution> contributions;  ///< by (front, dynasty)
    std::vector<BattleReport> battle_log;          ///< ring, ascending seq
    std::vector<CommanderWound> wounds;            ///< active, by character id

    [[nodiscard]] bool operator==(const State&) const = default;
};

/// Derived from State (section 4.8). Never saved, hashed or compared; World rebuilds it after a load
/// (World::rebuild_army_indexes) and keeps it in step with every mutation. The path cache of the A* search
/// is pat::sim::army::PathCache and lives with the caller, not here.
struct Indexes {
    std::vector<std::pair<ProvinceId, ArmyId>> by_province;  ///< InProvince armies, sorted
    std::vector<ArmyId> moving;                              ///< OnEdge armies, ascending
    std::vector<ProvinceId> contested;                       ///< provinces with hostile sides, ascending

    [[nodiscard]] bool operator==(const Indexes&) const = default;
};

}  // namespace pat::sim::army
