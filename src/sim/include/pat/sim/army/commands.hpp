#pragma once
#include "pat/sim/command.hpp"

#include <concepts>
#include <cstddef>

namespace pat::sim {
class Simulation;
}
namespace pat::sim::army {
// Stable army-model section 8.3 ids. 10 is unissued; money reuses CannotAfford (43).
enum class ArmyDenial : std::uint16_t {
    None = 0,
    ArmyOff = 1,
    UnknownArmy = 2,
    NotOwner = 3,
    NotSystem = 4,
    WorldArmyLimit = 5,
    OwnerArmyLimit = 6,
    SizeTooSmall = 7,
    SizeTooLarge = 8,
    NoManpower = 9,
    TagNotAllowed = 11,
    UnknownProvince = 12,
    NotOwnProvince = 13,
    LevyCooldown = 14,
    LevyNoNobles = 15,
    Training = 16,
    Unreliable = 17,
    NotIdle = 18,
    DifferentProvince = 19,
    DifferentOwner = 20,
    CommanderInvalid = 21,
    CommanderUnknown = 22,
    CommanderBusy = 23,
    CommanderNotOffice = 24,
    NoPath = 25,
    ForeignTerritory = 26,
    WarForbidden = 27,
    NoHostileFortress = 28,
    FrontNotWar = 29,
    FrontMinSize = 30,
    AlreadyOnFront = 31,
    NotOnFront = 32,
    SiegeExists = 33,
    AssaultNotReady = 34,
    RebelsNotOrderable = 35,
    InsurgentLimit = 36,
    TableFull = 37,
    EmptyArmy = 38,
    Resting = 39,
    BadArgument = 40,
    CannotAfford = 43
};
struct Denial {
    ArmyDenial code = ArmyDenial::None;
    std::int64_t a = 0, b = 0;
    bool operator==(const Denial&) const = default;
};
using Denials = std::vector<Denial>;
/// Include successful musters of this owner already queued for the same boundary.
void check_capacity(const World&, const ArmyRules&, Owner, Denials&, std::size_t reserved = 0);
[[nodiscard]] std::uint64_t minimum_army_size(const ArmyRules&, ArmyTag);
struct RaisePlan {
    Composition comp{};
    ProvinceId province;
    std::vector<ProvinceId> levy_sources;
    std::int64_t equipment_kop = 0;
    std::int32_t training_days = 0;
};
// One calculation serves validation, apply, AI and presentation. No mutation or random draws.
[[nodiscard]] RaisePlan plan_raise(const World&, const ArmyRules&, const cmd::RaiseArmy&);
[[nodiscard]] Denials check_commander(const World&,
                                      const ArmyRules&,
                                      const CourtRules*,
                                      Owner,
                                      CharacterId,
                                      ArmyId except = 0,
                                      ArmyTag tag = ArmyTag::Regular);
[[nodiscard]] Denials
check_raise(const World&, const ArmyRules&, const CourtRules*, DynastyId, const cmd::RaiseArmy&);
[[nodiscard]] Denials check_disband(const World&, const ArmyRules&, DynastyId, const cmd::DisbandArmy&);
[[nodiscard]] Denials check_merge(const World&, const ArmyRules&, DynastyId, const cmd::MergeArmies&);
[[nodiscard]] Denials
check_split(const World&, const ArmyRules&, const CourtRules*, DynastyId, const cmd::SplitArmy&);
[[nodiscard]] Denials
check_assign(const World&, const ArmyRules&, const CourtRules*, DynastyId, const cmd::AssignCommander&);
[[nodiscard]] core::Result<void, CommandError> verdict(const Denials&);
/// Validate the same route, ownership and queue limit used by execution.
[[nodiscard]] Denials
check_move(const World&, const ArmyRules&, const Routes*, DynastyId, const cmd::OrderMove&);
/// Daily expiry and training/rest transitions. Both systems remain opt-in until T20.
void install_army_muster_system(Simulation&);
void install_army_movement_system(Simulation&);
// System actors require an internal source even for commands also issued by houses.
[[nodiscard]] bool requires_internal(const Command&);

template <class T>
concept ArmyCommand = std::same_as<T, cmd::RaiseArmy> || std::same_as<T, cmd::DisbandArmy> ||
                      std::same_as<T, cmd::MergeArmies> || std::same_as<T, cmd::SplitArmy> ||
                      std::same_as<T, cmd::AssignCommander> || std::same_as<T, cmd::OrderMove> ||
                      std::same_as<T, cmd::StepArmy> || std::same_as<T, cmd::ResolveBattle> ||
                      std::same_as<T, cmd::ApplyArmyAttrition> || std::same_as<T, cmd::OrderSiege> ||
                      std::same_as<T, cmd::AdvanceSiege> || std::same_as<T, cmd::SpawnInsurgents> ||
                      std::same_as<T, cmd::SetFortress> || std::same_as<T, cmd::AssignToFront> ||
                      std::same_as<T, cmd::RecallFromFront> || std::same_as<T, cmd::SetFrontState>;
/// Pass the same tick journal into inline disbandments. A direct application outside a
/// tick need not collect event changes.
struct UnitJournal {
    CommandChanges* changes = nullptr;
    std::size_t index = 0;

    void raised(const Army&) const;
    void disbanded(const Army&, cmd::ArmyDisbandReason) const;
    void unreliable(const Army&) const;
};

#define PAT_ARMY_VALIDATOR(T)                                                                                \
    [[nodiscard]] core::Result<void, CommandError> validate_command(                                         \
        const World&, DynastyId, const cmd::T&, const CommandContent&);
#define PAT_ARMY_COMMAND_API(T)                                                                              \
    PAT_ARMY_VALIDATOR(T)                                                                                    \
    void apply_command(World&, const cmd::T&, const CommandContent&);
#define PAT_ARMY_JOURNAL_API(T)                                                                              \
    PAT_ARMY_VALIDATOR(T)                                                                                    \
    void apply_command(World&, const cmd::T&, const CommandContent&, UnitJournal = {});
PAT_ARMY_COMMAND_API(RaiseArmy)
PAT_ARMY_JOURNAL_API(DisbandArmy)
PAT_ARMY_COMMAND_API(MergeArmies)
PAT_ARMY_COMMAND_API(SplitArmy)
PAT_ARMY_COMMAND_API(AssignCommander)
PAT_ARMY_COMMAND_API(OrderMove)
PAT_ARMY_COMMAND_API(StepArmy)
PAT_ARMY_JOURNAL_API(ResolveBattle)
PAT_ARMY_JOURNAL_API(ApplyArmyAttrition)
PAT_ARMY_COMMAND_API(OrderSiege)
PAT_ARMY_JOURNAL_API(AdvanceSiege)
PAT_ARMY_COMMAND_API(SpawnInsurgents)
PAT_ARMY_COMMAND_API(SetFortress)
PAT_ARMY_COMMAND_API(AssignToFront)
PAT_ARMY_COMMAND_API(RecallFromFront)
PAT_ARMY_JOURNAL_API(SetFrontState)
#undef PAT_ARMY_JOURNAL_API
#undef PAT_ARMY_COMMAND_API
#undef PAT_ARMY_VALIDATOR
}  // namespace pat::sim::army
