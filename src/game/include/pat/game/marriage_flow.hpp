#pragma once

#include "pat/loc/localizer.hpp"
#include "pat/sim/command.hpp"
#include "pat/ui/action_feedback.hpp"
#include "pat/ui/agenda_panel.hpp"
#include "pat/ui/family_id.hpp"
#include "pat/ui/negotiation_snapshot.hpp"

#include <cstdint>
#include <optional>

namespace pat::game {

/// Board 05 for a player-controlled member and the chosen match. Reads the world without changing it.
[[nodiscard]] std::optional<ui::ActionReview> marriage_review(const loc::Localizer& loc,
                                                              const sim::World& world,
                                                              const sim::MarriageRules& rules,
                                                              ui::FamilyId member,
                                                              ui::FamilyId match,
                                                              bool dispensation,
                                                              std::uint64_t revision,
                                                              const sim::FaithPolicy* faith = nullptr);

/// Revalidate against the current world and revision. The caller submits the returned ordinary command.
[[nodiscard]] std::optional<sim::Command> confirm_marriage_review(const sim::World& world,
                                                                  const sim::MarriageRules& rules,
                                                                  ui::FamilyId member,
                                                                  ui::FamilyId match,
                                                                  bool dispensation,
                                                                  std::uint64_t revision,
                                                                  const ui::ActionRequest& request,
                                                                  const sim::FaithPolicy* faith = nullptr);

/// Board 07 for a negotiation view scoped to the player house.
[[nodiscard]] ui::AgendaSnapshot marriage_agenda(const ui::NegotiationStateView& view);

}  // namespace pat::game
