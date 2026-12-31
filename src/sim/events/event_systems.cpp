#include "pat/sim/events/event_systems.hpp"

#include "pat/sim/simulation.hpp"

#include <utility>

namespace pat::sim {

namespace {

class EventsDispatchSystem final : public System {
public:
    explicit EventsDispatchSystem(std::shared_ptr<events::Dispatcher> dispatcher)
        : dispatcher_(std::move(dispatcher)) {}

    [[nodiscard]] std::string_view name() const override { return "events.dispatch"; }
    [[nodiscard]] Cadence cadence() const override { return Cadence::Daily; }
    void run(World& world, TickContext& context) override {
        dispatcher_->run(world,
                         context.applied_commands,
                         &context.budget,
                         context.office_changes,
                         context.servant_changes,
                         context.favor_changes,
                         context.feud_changes,
                         context.plot_changes,
                         context.investigation_changes,
                         context.ai_changes,
                         context.siege_ends,
                         context.rebel_ends,
                         context.front_state_changes,
                         context.army_changes,
                         context.religion_changes
                             ? std::span<const religion::LogEntry>(*context.religion_changes)
                             : std::span<const religion::LogEntry>{});
        for (const Command& command : dispatcher_->commands()) {
            context.emit(command);  // the effects of `immediate`, applied at the next tick boundary
        }
    }
    void on_state_restored(const World& world) override { dispatcher_->rebaseline(world); }

private:
    std::shared_ptr<events::Dispatcher> dispatcher_;
};

}  // namespace

std::unique_ptr<System> make_events_dispatch_system(std::shared_ptr<events::Dispatcher> dispatcher) {
    return std::make_unique<EventsDispatchSystem>(std::move(dispatcher));
}

std::shared_ptr<events::Dispatcher> install_event_systems(Simulation& simulation,
                                                          std::shared_ptr<const events::EventSet> set,
                                                          events::Catalog catalog,
                                                          events::DispatchConfig config) {
    config.succession = simulation.succession_rules();
    if (!config.crisis)
        config.crisis = simulation.crisis_rules();
    if (!config.army)
        config.army = simulation.army_rules();
    if (!config.army_routes)
        config.army_routes = simulation.army_routes();
    if (!config.religion)
        config.religion = simulation.religion_rules();
    if (!config.court) {
        config.court = simulation.court_rules();
    }
    auto dispatcher = std::make_shared<events::Dispatcher>(set, std::move(catalog), std::move(config));
    simulation.set_event_dispatcher(std::move(set), dispatcher);
    dispatcher->rebaseline(simulation.world());
    simulation.add_system(make_events_dispatch_system(dispatcher));
    return dispatcher;
}

}  // namespace pat::sim
