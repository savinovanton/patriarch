#include "pat/content/succession_events.hpp"

#include "pat/content/event_content.hpp"
#include "pat/content/session_assembly.hpp"
#include "pat/core/assert.hpp"
#include "pat/sim/events/event_systems.hpp"

#include <memory>
#include <utility>

#include "succession_peace_pd.hpp"

namespace pat::content {

void install_succession_events(sim::Simulation& simulation, const SessionContent& content) {
    namespace events = sim::events;
    static const auto catalog = events::Catalog::standard();
    static const auto set = []() -> std::shared_ptr<const events::EventSet> {
        data::MemorySource source("succession.v3");
        source.add("events/quarrel/peace.pd", kSuccessionPeacePd);
        auto compiled = load_event_content(source, catalog);
        if (!compiled) {
            PAT_VERIFY(compiled.has_value(),
                       "invalid built-in succession events: {}",
                       format_errors(compiled.error()));
            return {};
        }
        return std::make_shared<const events::EventSet>(std::move(compiled).value().set);
    }();
    if (!set) {
        return;
    }

    events::DispatchConfig config;
    config.traits = content.traits;
    config.economy = content.economy_rules;
    config.marriage = content.marriage_rules;
    (void)sim::install_event_systems(simulation, set, catalog, std::move(config));
}

}  // namespace pat::content
