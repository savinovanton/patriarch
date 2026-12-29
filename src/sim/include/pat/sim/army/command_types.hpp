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
