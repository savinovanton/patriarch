#pragma once

#include "pat/sim/command.hpp"
#include "pat/sim/crisis_rules.hpp"
#include "pat/sim/economy/breakdown.hpp"

#include <memory>
#include <optional>

namespace pat::sim {
class System;
namespace crisis {

/// The next review, independent of the schedule. A missing row never enrolls a background house.
[[nodiscard]] std::optional<cmd::SetStance> calculate_stance(const World& world,
                                                             const CrisisRules& rules,
                                                             DynastyId dynasty,
                                                             const CourtRules* court = nullptr,
                                                             economy::Breakdown* explanation = nullptr);

/// Daily driver of the staggered monthly reviews, in dynasty order.
[[nodiscard]] std::unique_ptr<System> make_stance_system(std::shared_ptr<const CrisisRules> rules);

[[nodiscard]] core::Result<void, CommandError>
validate_realm_command(const World& world, DynastyId actor, const cmd::SetStance& command);
void apply_realm_command(World& world, const cmd::SetStance& command);

}  // namespace crisis
}  // namespace pat::sim
