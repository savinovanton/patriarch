#pragma once

#include "pat/sim/command.hpp"
#include "pat/ui/council_review.hpp"

#include <optional>

namespace pat::core {
class StringInterner;
}

namespace pat::loc {
class Localizer;
}

namespace pat::game {

struct CouncilDecision {
    ui::CouncilReview review;
    std::optional<sim::Command> command;
};

/// A read-only review of the player's exact choice. The command must be validated again at its tick.
[[nodiscard]] CouncilDecision council_decision(const loc::Localizer& loc,
                                               const sim::World& world,
                                               const sim::SuccessionRules& rules,
                                               sim::DynastyId dynasty,
                                               ui::CouncilChoice choice,
                                               const core::StringInterner* names = nullptr);

}  // namespace pat::game
