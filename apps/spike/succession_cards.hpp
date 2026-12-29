#pragma once

#include "pat/game/event_view.hpp"
#include "pat/sim/command.hpp"
#include "pat/ui/event_window.hpp"

#include <cstdint>
#include <optional>
#include <vector>

namespace pat::content {
struct ScenarioDefinition;
}

namespace pat::sim::events {
class EventSet;
}

namespace pat::spike {

enum class SuccessionBeat { Council, Education, Review, Outcome };

/// Return the most recent council crossed since the last frame (or since restoring a save).
[[nodiscard]] std::optional<SuccessionBeat> council_due(std::int32_t previous, std::int32_t day);

struct SuccessionCard {
    SuccessionBeat beat = SuccessionBeat::Council;
    ui::EventSnapshot snapshot;
    bool story = false;  ///< A pending event from the simulation's event queue.
    // Indexed by the displayed option. Disabled story options and scripted dismissals have no command.
    std::vector<std::optional<sim::Command>> commands;
};

[[nodiscard]] std::optional<sim::Command> appointment(const sim::World& world, sim::CharacterId heir);

[[nodiscard]] SuccessionCard
succession_card(const loc::Localizer& loc, const sim::World& world, SuccessionBeat beat);

/// Captured strings and world must outlive the returned name resolvers.
[[nodiscard]] game::EventOptionNames story_names(const loc::Localizer& loc,
                                    const sim::World& world,
                                    const content::ScenarioDefinition* campaign);

[[nodiscard]] std::optional<SuccessionCard> pending_succession_event(const loc::Localizer& loc,
                                                                     const sim::World& world,
                                                                     const sim::events::EventSet* set,
                                                                     const content::ScenarioDefinition* campaign = nullptr,
                                                                     std::optional<std::uint32_t> requested = {},
                                                                     const sim::MarriageRules* marriage = nullptr,
                                                                     bool developer_mode = false);

}  // namespace pat::spike
