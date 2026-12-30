#pragma once

#include "pat/sim/army/commands.hpp"

#include <optional>

namespace pat::sim::army::advisor {

/// Called after the advisor finds a visible uprising with no available response.
/// Purely proposes one affordable minimum regular crown infantry army.
[[nodiscard]] std::optional<cmd::RaiseArmy>
crown_reinforcement(const World&, const CommandContent&, ProvinceId visible_target);

/// Called for a missing first/second front contingent without a visible uprising or ready regular.
/// Uses the front minimum, crown spending limits and supply through training/weekly dispatch.
[[nodiscard]] std::optional<cmd::RaiseArmy> crown_front_replacement(const World&, const CommandContent&);

}  // namespace pat::sim::army::advisor
