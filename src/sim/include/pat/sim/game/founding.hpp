#pragma once

#include "pat/sim/command.hpp"
#include "pat/sim/conception.hpp"
#include "pat/sim/world.hpp"

#include <array>
#include <string>
#include <vector>

namespace pat::sim::game {

inline constexpr int kFoundingAge = 30;
inline constexpr std::int64_t kFoundingTreasuryKop = 42000;

/// Day-zero data resolved by the scenario. Keep it with SimulationConfig for replay as well.
/// Indices in the founding command refer to the scenario's pools, never process-local handles.
struct FoundingRules {
    std::string scenario_key;
    Goal default_goal = Goal::Survive;
    std::vector<DynastyId> playable;
    std::vector<ProvinceId> foundable_provinces;
    std::vector<std::string> reserved_names;
    BirthContent birth;
    std::vector<std::array<std::uint16_t, kTraitSlots>> looks;
    core::StringId custom_name;
    std::uint16_t coat_count = 1;
    /// Versioned M1 initialization: estates inherit house policies and unspecified piety is neutral.
    bool inherited_opening = false;

    [[nodiscard]] core::Fixed32 opening_piety() const noexcept {
        return inherited_opening ? core::Fixed32::from_int(50) : core::Fixed32::zero();
    }
};

[[nodiscard]] CharacterId create_founding_family(World& world,
                                                 DynastyId dynasty,
                                                 const cmd::FoundDynasty& command,
                                                 const FoundingRules& rules);

[[nodiscard]] core::Result<void, CommandError> validate_start(const World& world,
                                                              DynastyId actor,
                                                              const cmd::SetPlayerDynasty& command,
                                                              const CommandContent& content);
[[nodiscard]] core::Result<void, CommandError> validate_start(const World& world,
                                                              DynastyId actor,
                                                              const cmd::FoundDynasty& command,
                                                              const CommandContent& content);
void apply_start(World& world, const cmd::SetPlayerDynasty& command, const FoundingRules& rules);
void apply_start(World& world, const cmd::FoundDynasty& command, const FoundingRules& rules);

}  // namespace pat::sim::game
