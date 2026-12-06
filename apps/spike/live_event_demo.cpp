#include "live_event_demo.hpp"

#include "pat/content/event_content.hpp"
#include "pat/data/content_source.hpp"
#include "pat/sim/demo_scenario.hpp"
#include "pat/sim/events/dev_console.hpp"

#include <utility>

namespace pat::spike {
namespace ev = sim::events;

core::Result<std::unique_ptr<sim::SimulationRunner>> LiveEventDemo::start(const std::filesystem::path& data,
                                                                          const loc::Localizer& loc,
                                                                          std::uint64_t seed,
                                                                          std::uint32_t provinces,
                                                                          sim::Speed after_demo) {
    using Result = core::Result<std::unique_ptr<sim::SimulationRunner>>;
    const pat::data::DirectorySource source(data);
    pat::content::EventBuildOptions options;
    options.has_loc_key = [&](std::string_view key) { return loc.resolves(key); };
    auto content = pat::content::load_event_content(source, catalog_, options);
    if (!content) {
        return Result::err({1, pat::content::format_errors(content.error())});
    }
    set_ = std::make_shared<const ev::EventSet>(std::move(content.value().set));

    sim::World world = sim::demo::make_world({seed, 14, provinces, 8});
    head_ = world.dynasties().head[player_.index()];
    sim::game::Setup setup;
    setup.scenario_key = "spike-event-demo";
    setup.start_date = world.today();
    setup.player = player_;
    if (!world.enable_dynasty_mode() || !world.create_game(setup, sim::game::Goal::Survive)) {
        return Result::err({1, "cannot create the player dynasty for the event demo"});
    }
    world.set_character_health(head_, core::Fixed32::from_int(55));
    world.set_character_stress(head_, core::Fixed32::from_int(25));
    sim::Simulation simulation(std::move(world));
    sim::demo::install_systems(simulation);
    if (!sim::install_event_systems(simulation, set_, catalog_)) {
        return Result::err({1, "cannot install the event systems for the event demo"});
    }
    simulation.set_developer_mode(true);
    const auto scope = ev::Scope::make(ev::ScopeKind::Character, head_.value());
    for (const std::string_view id : {"spike.illness", "spike.council"}) {
        if (!simulation.submit(
                {sim::kDeveloperActor, sim::cmd::FireEvent{ev::event_key(id), scope, false}})) {
            return Result::err({1, "cannot queue the initial demo events"});
        }
    }
    (void)simulation.tick();
    if (ev::player_queue(simulation.world(), player_).size() != 2) {
        return Result::err({1, "the demo did not produce two player offers"});
    }
    simulation.set_developer_mode(false);
    after_demo_ = after_demo;
    auto runner = std::make_unique<sim::SimulationRunner>(std::move(simulation));
    runner->start();
    return Result::ok(std::move(runner));
}

bool LiveEventDemo::refresh(sim::SimulationRunner& runner,
                            const sim::World& snapshot,
                            const loc::Localizer& loc) {
    const std::int64_t tick = snapshot.calendar().tick_count();
    if (tick == observed_tick_) {
        return false;
    }
    observed_tick_ = tick;
    const bool submitted = settle_at_.has_value();
    if (settle_at_ && tick < *settle_at_) {
        return false;
    }
    settle_at_.reset();
    const auto env = ev::DispatchConfig{}.trigger_env(snapshot);
    auto queue = game::build_event_queue(loc, env, catalog_, *set_, player_);
    if (queue.modal.empty()) {
        const bool had_window = shown_.has_value();
        shown_.reset();
        if (submitted) {
            runner.set_speed(after_demo_);
        }
        return had_window;
    }
    if (!submitted && shown_ && shown_->instance == queue.modal.front().instance) {
        return false;
    }
    // A rejected/stale option leaves this instance pending. Rebuild from the new snapshot
    // and let the player choose again before advancing to any later offer.
    shown_ = std::move(queue.modal.front());
    return true;
}

bool LiveEventDemo::choose(sim::SimulationRunner& runner, std::size_t position) {
    if (!shown_ || settle_at_) {
        return false;
    }
    const auto command = game::choose_command(*shown_, position);
    if (!command || !runner.submit(*command)) {
        return false;
    }
    // The first day resolves the choice; its command effects land at the next boundary.
    // Wait for that snapshot before showing another offer, without raising the paused speed.
    settle_at_ = observed_tick_ + 2;
    runner.step(2);
    return true;
}

}  // namespace pat::spike
