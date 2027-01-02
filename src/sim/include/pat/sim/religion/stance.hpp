#pragma once

#include "pat/sim/command.hpp"
#include "pat/sim/economy/breakdown.hpp"

#include <vector>

namespace pat::sim {
struct TickContext;

namespace religion {

/// The two M1 transitions and scripted stance changes share one target-faith mapping.
[[nodiscard]] const StanceCost* stance_cost(const ReligionRules& rules, FaithStance target);

/// Terms 21801–21804 are hundredths of points. Term 21805 labels the projected cooldown date
/// returned through cooldown_until and contributes zero points.
[[nodiscard]] economy::Breakdown faith_stance_preview(const World& world,
                                                      DynastyId house,
                                                      FaithStance target,
                                                      const ReligionRules& rules,
                                                      bool court_enabled = true,
                                                      Date* cooldown_until = nullptr);

void stance_transitions(World& world, TickContext& context, const ReligionRules& rules);

/// The command processor calls this after accepting 221, then applies the returned commands in order.
[[nodiscard]] std::vector<Command>
stance_followups(const World& world, const cmd::ApplyFaithStance& command, const CommandContent& content);

}  // namespace religion
}  // namespace pat::sim
