#pragma once
#include "pat/sim/army/tables.hpp"

#include <memory>
#include <vector>

namespace pat::sim::cmd {
inline constexpr std::uint8_t kRaiseArmyFree = 1;
struct RaiseArmy {
    army::OwnerKind owner_kind = army::OwnerKind::Dynasty;
    DynastyId dynasty;
    ProvinceId province;
    army::ArmyTag tag = army::ArmyTag::Regular;
    army::Composition comp{};
    CharacterId commander;
    std::uint8_t flags = 0;
    bool operator==(const RaiseArmy&) const = default;
};
enum class ArmyDisbandReason : std::uint8_t { Owner = 1, Expired, Defeated, Dissolved, Event };
struct DisbandArmy {
    army::ArmyId army = 0;
    ArmyDisbandReason reason = ArmyDisbandReason::Owner;
    bool operator==(const DisbandArmy&) const = default;
};
struct MergeArmies {
    army::ArmyId into = 0, from = 0;
    bool operator==(const MergeArmies&) const = default;
};
struct SplitArmy {
    army::ArmyId army = 0;
    army::Composition comp{};
    CharacterId commander;
    bool operator==(const SplitArmy&) const = default;
};
struct AssignCommander {
    army::ArmyId army = 0;
    CharacterId character;
    bool operator==(const AssignCommander&) const = default;
};
struct OrderMove {
    army::ArmyId army = 0;
    ProvinceId target;
    std::uint8_t append = 0;
    bool operator==(const OrderMove&) const = default;
};
struct OrderSiege {
    army::ArmyId army = 0;
    ProvinceId province;
    std::uint8_t mode = 1;
    bool operator==(const OrderSiege&) const = default;
};
struct AssignToFront {
    army::ArmyId army = 0;
    std::uint8_t front = army::kNorthFront;
    bool operator==(const AssignToFront&) const = default;
};
enum class FrontRecall : std::uint8_t { Owner = 1, Peace = 2 };
struct RecallFromFront {
    army::ArmyId army = 0;
    FrontRecall reason = FrontRecall::Owner;
    bool operator==(const RecallFromFront&) const = default;
};
enum class FrontStep : std::uint8_t { State = 1, Monthly = 2, Adjust = 3 };
enum class FrontReason : std::uint16_t { Project = 1, Event = 2, Scenario = 3, Threshold = 4 };
struct SetFrontState {
    std::uint8_t front = army::kNorthFront;
    FrontStep kind = FrontStep::State;
    army::FrontState state = army::FrontState::Peace;
    FrontReason reason = FrontReason::Project;
    std::int32_t pressure = 0, enemy = 0, fatigue = 0;
    std::uint32_t losses = 0;
    std::int8_t crossed = 0;
    bool operator==(const SetFrontState&) const = default;
};
inline constexpr std::uint8_t kFortLevel = 1, kFortHolder = 2, kFortGarrison = 4, kFortStores = 8,
                              kFortWalls = 16, kFortAll = 31;
struct SetFortress {
    ProvinceId province;
    std::uint8_t level = 0;
    army::FortHolder holder = army::FortHolder::Owner;
    std::uint32_t garrison = 0;
    std::uint16_t stores_days = 0, wall_pm = army::kMaxWallPm;
    std::uint8_t mask = 0;
    bool operator==(const SetFortress&) const = default;
};
struct SiegeLoss {
    army::ArmyId army = 0;
    army::Composition loss{};
    bool operator==(const SiegeLoss&) const = default;
};
enum class SiegeStep : std::uint8_t { Start = 1, Weekly = 2, Assault = 3, End = 4 };
enum class SiegeEnd : std::uint8_t { None = 0, Capitulation = 1, Assault = 2, Relief = 3, Abandoned = 4 };
struct AdvanceSiege {
    army::SiegeId siege = 0;
    ProvinceId province;
    SiegeStep step = SiegeStep::Weekly;
    std::uint16_t progress_pm = 0, wall_pm = army::kMaxWallPm, stores_days = 0;
    army::SiegeStage stage = army::SiegeStage::Investing;
    std::uint32_t garrison_loss = 0;
    SiegeEnd end_kind = SiegeEnd::None;
    std::vector<SiegeLoss> losses;
    bool operator==(const AdvanceSiege&) const = default;
};
struct SpawnInsurgents {
    ProvinceId province;
    std::uint32_t incident_seq = 0;
    army::Composition comp{};
    std::uint8_t quality = 0;
    std::uint8_t capture_fortress = 0;
    bool operator==(const SpawnInsurgents&) const = default;
};

enum class ArmyStepKind : std::uint8_t { Depart = 1, Arrive = 2, Ready = 3, RestEnd = 4 };
struct StepArmy {
    army::ArmyId army = 0;
    ArmyStepKind kind = ArmyStepKind::Depart;
    ProvinceId to;
    Date arrive_on = kNoDate;
    std::int32_t supply_x100 = 0;
    bool operator==(const StepArmy&) const = default;
};
struct ResolveBattle {
    std::shared_ptr<const army::BattleReport> report;
    bool operator==(const ResolveBattle& other) const {
        return report == other.report || (report && other.report && *report == *other.report);
    }
};
inline constexpr std::size_t kMaxAttritionEntries = 8;
enum class AttritionReason : std::uint8_t { Supply = 1, Pay = 2, Front = 3, Event = 4, Coup = 5 };
struct AttritionEntry {
    army::ArmyId army = 0;
    army::Composition loss{};
    std::int32_t morale_delta = 0;
    /// Normal receipts carry closing stock. For Event this is a signed change, so a story
    /// cannot rewind another system's supply or overwrite pay arrears at settlement.
    std::int32_t supply_x100 = 0;
    std::uint8_t flags_set = 0;
    std::uint8_t flags_clear = 0;
    std::uint8_t arrears = 0;
    bool operator==(const AttritionEntry&) const = default;
};
struct ApplyArmyAttrition {
    ProvinceId province;
    AttritionReason reason = AttritionReason::Supply;
    std::vector<AttritionEntry> entries;
    bool operator==(const ApplyArmyAttrition&) const = default;
};
}  // namespace pat::sim::cmd
