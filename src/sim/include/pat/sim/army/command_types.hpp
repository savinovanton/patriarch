#pragma once
#include "pat/sim/army/tables.hpp"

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
}  // namespace pat::sim::cmd
