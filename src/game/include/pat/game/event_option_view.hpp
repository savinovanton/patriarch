#pragma once

#include "pat/game/event_text.hpp"
#include "pat/sim/events/option_preview.hpp"
#include "pat/ui/event_window.hpp"

#include <cstddef>
#include <functional>
#include <optional>
#include <span>
#include <string>

namespace pat::data {
class ContentRegistry;
}

namespace pat::content {
struct ScenarioDefinition;
}

namespace pat::game {

struct EventOptionNames {
    const data::ContentRegistry* registry = nullptr;  ///< resolves references such as traits and buildings
    std::function<std::string(sim::events::Scope)> scope_name;
    std::span<const loc::Arg> text_args;
    EventEntityResolver entity;
    bool developer_mode = false;  ///< permits AI goals, attention, tiers and commitments in tooltips
    const content::ScenarioDefinition* campaign = nullptr;
};

/// One option for the event window. Nullopt means its visibility condition is false or the option no
/// longer exists. The function only reads the world, queue and event definitions.
[[nodiscard]] std::optional<ui::EventOptionView> explain_option(const loc::Localizer& loc,
                                                                const sim::events::TriggerEnv& env,
                                                                const sim::events::Catalog& catalog,
                                                                const sim::events::EventSet& set,
                                                                const sim::events::Instance& instance,
                                                                std::size_t index,
                                                                const EventOptionNames& names = {});

}  // namespace pat::game
