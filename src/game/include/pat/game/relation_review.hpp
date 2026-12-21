#pragma once

#include "pat/sim/command.hpp"
#include "pat/ui/relation_review.hpp"

#include <optional>
#include <string>

namespace pat::core {
class StringInterner;
}

namespace pat::loc {
class Localizer;
}

namespace pat::game {

struct RelationDecision {
    ui::RelationReview review;
    std::optional<sim::Command> command;
};

/// Read-only review of the player's choice. For a gift, `a` is the recipient and `b` is empty.
/// A zero gift amount selects the active minimum for the chosen currency. A command still needs validation.
[[nodiscard]] RelationDecision relation_decision(const loc::Localizer& loc,
                                                 const sim::World& world,
                                                 sim::DynastyId actor,
                                                 ui::FamilyId a,
                                                 ui::FamilyId b,
                                                 ui::RelationChoice choice,
                                                 const sim::CommandContent& content = {},
                                                 const core::StringInterner* names = nullptr);

/// Formats an accepted review after the simulation has applied its command.
[[nodiscard]] std::string relation_receipt(const loc::Localizer& loc, const ui::RelationReview& accepted);

}  // namespace pat::game
