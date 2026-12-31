#pragma once

#include "pat/game/economy_view.hpp"
#include "pat/sim/command.hpp"
#include "pat/ui/treasury_window.hpp"

#include <optional>

namespace pat::game {

struct TreasuryContext {
    const loc::Localizer& loc;
    const sim::World& world;
    sim::DynastyId actor;
    const sim::economy::EconomyRules& rules;
    const EconomyViewOptions& options;
};

/// The estate inspector and the order list must grant access to exactly the same holdings.
[[nodiscard]] bool
can_manage_estate(const sim::World& world, sim::DynastyId actor, sim::ProvinceId province) noexcept;

/// Price, refusal and command all describe one immutable snapshot.
struct TreasuryPreview {
    ui::TreasuryView view;
    std::optional<sim::Command> command;
};

[[nodiscard]] TreasuryPreview preview_treasury(const TreasuryContext& context,
                                               ui::TreasurySelection selection);

}  // namespace pat::game
