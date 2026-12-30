#pragma once

#include "pat/sim/army/command_types.hpp"

namespace pat::sim::army::attrition {

/// The same loss and minimum-size rules apply on the march, during an investment and on payday.
[[nodiscard]] Army after_losses(const ArmyRules&, Army, const Composition&) noexcept;

/// The same receipt is used by subsequent systems on this tick and by the next command boundary.
/// A unit below its minimum is marked None and must be removed before subsequent losses.
[[nodiscard]] Army aftermath(const ArmyRules&,
                             Army,
                             const cmd::AttritionEntry&,
                             cmd::AttritionReason reason = cmd::AttritionReason::Supply) noexcept;

}  // namespace pat::sim::army::attrition
