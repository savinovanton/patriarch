#pragma once

#include "pat/loc/localizer.hpp"
#include "pat/sim/command.hpp"
#include "pat/ui/action_feedback.hpp"

#include <optional>

namespace pat::game {

/// Localized command refusal. An optional treasury explanation supplies the cost breakdown for an
/// envoy rejected for insufficient funds.
[[nodiscard]] ui::Explanation command_rejection_explanation(const loc::Localizer& loc,
                                                            sim::CommandType command,
                                                            const sim::CommandError& error,
                                                            const ui::Explanation* shortage = nullptr);

/// Build a receipt after successful application. Capture expected_id from the family's next
/// negotiation ID immediately before applying the validated command.
[[nodiscard]] std::optional<ui::ActionReceipt> marriage_envoy_receipt(const loc::Localizer& loc,
                                                                      const sim::World& world,
                                                                      const sim::Command& command,
                                                                      sim::family::NegotiationId expected_id);

}  // namespace pat::game
