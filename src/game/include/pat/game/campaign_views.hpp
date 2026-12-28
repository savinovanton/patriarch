#pragma once

#include "pat/sim/command.hpp"
#include "pat/sim/entity_ids.hpp"
#include "pat/ui/campaign_views.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace pat::content {
struct ScenarioDefinition;
}

namespace pat::core {
class StringInterner;
}

namespace pat::loc {
class Localizer;
}

namespace pat::sim {
class World;
struct SuccessionRules;
}  // namespace pat::sim

namespace pat::sim::events {
class EventSet;
}

namespace pat::sim::game {
struct GameRules;
}

namespace pat::game {

struct CampaignViewNames {
    const core::StringInterner* names = nullptr;
    const sim::events::EventSet* events = nullptr;
    std::function<std::string(sim::DynastyId)> house;
    const content::ScenarioDefinition* campaign = nullptr;
};

/// Custom names, the scenario title and the standard house name, in that order.
[[nodiscard]] std::string campaign_house_display_name(const loc::Localizer& loc,
                                                      const sim::World& world,
                                                      sim::DynastyId id,
                                                      const CampaignViewNames& names);

/// The current goals and the available selections for each slot.
[[nodiscard]] ui::GoalView
build_goal_view(const loc::Localizer& loc, const sim::World& world, const sim::game::GameRules& rules);

/// Validate the visible slot and goal against the same snapshot used for the overview.
[[nodiscard]] std::optional<sim::Command> campaign_goal_order(const sim::World& world,
                                                              const sim::game::GameRules& rules,
                                                              std::uint8_t slot,
                                                              std::string_view key);

/// FinalOutcome::None means the campaign has no ending to display.
[[nodiscard]] ui::FinalScreenView build_final_screen_view(const loc::Localizer& loc,
                                                          const sim::World& world,
                                                          const sim::game::GameRules& rules,
                                                          std::span<const sim::DynastyId> scored,
                                                          const sim::SuccessionRules& succession,
                                                          const CampaignViewNames& names = {});

}  // namespace pat::game
