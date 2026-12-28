#include "pat/sim/events/event_systems.hpp"
#include "pat/sim/save.hpp"
#include "pat/sim/simulation.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <memory>
#include <string>
#include <variant>

#include "ai_fixture.hpp"
#include "event_compile_fixture.hpp"

namespace {
using namespace pat::sim;
using namespace pat::sim::events;
using pat::test::dynasty_ai::Fixture;
constexpr DynastyId kHouse{1};
constexpr auto kOffice = ai::GoalKind::GainOffice;

const Occurrence& only(const Dispatcher& dispatcher, std::uint16_t code) {
    const auto& rows = dispatcher.occurrences();
    REQUIRE(std::ranges::count(rows, code, &Occurrence::action) == 1);
    const auto& row = *std::ranges::find(rows, code, &Occurrence::action);
    REQUIRE(row.root_count == 1);
    CHECK(row.roots[0] == Scope::make(ScopeKind::Dynasty, kHouse.value()));
    return row;
}

std::shared_ptr<const EventSet> examples(const Catalog& catalog) {
    auto source = pat::court_fixture::shipped_text("events/c11.pd.example");
    REQUIRE(source.starts_with("format_version = 1\n"));
    // The compile fixture provides the format header itself.
    source.erase(0, source.find('\n') + 1);
    auto compiled =
        pat::event_fixture::compile_event_files({{"events/c11.pd", std::move(source)}}, {}, catalog);
    INFO(compiled.all_errors());
    REQUIRE(compiled.ok());
    return std::make_shared<const EventSet>(std::move(*compiled.set));
}

TEST_CASE("event AI actions: signal numbers and a command guard for an event bias") {
    const auto catalog = Catalog::standard();
    for (auto code : {action::kAiGoalChanged, action::kAiTierChanged, action::kAiArchetypeChanged}) {
        const auto* hook = catalog.find_on_action_code(code);
        REQUIRE(hook != nullptr);
        CHECK_FALSE(hook->dormant);
    }
    CHECK(catalog.find_on_action_code(149) == nullptr);
    Fixture f;
    cmd::AdjustAgentGoal order{kHouse, static_cast<std::uint8_t>(kOffice), 500, f.world.today() + 180};
    CHECK_FALSE(validate(f.world, Command{{}, order}, f.content()).has_value());
    f.enable();
    const auto hash = f.world.compute_hash();
    CHECK_FALSE(validate(f.world, Command{kHouse, order}, f.content()).has_value());
    for (const int value : {-501, 501}) {
        auto wrong = order;
        wrong.bias_pm = value;
        CHECK_FALSE(validate(f.world, Command{{}, wrong}, f.content()).has_value());
    }
    auto wrong = order;
    wrong.goal = 0;
    CHECK_FALSE(validate(f.world, Command{{}, wrong}, f.content()).has_value());
    wrong.goal = ai::kLastGoalKind + 1;
    CHECK_FALSE(validate(f.world, Command{{}, wrong}, f.content()).has_value());
    wrong = order;
    wrong.until = f.world.today();
    CHECK_FALSE(validate(f.world, Command{{}, wrong}, f.content()).has_value());
    wrong = order;
    wrong.dynasty = DynastyId(2);
    CHECK_FALSE(validate(f.world, Command{{}, wrong}, f.content()).has_value());
    CHECK(f.world.compute_hash() == hash);
    f.execute({{}, order});
    const auto* goal = f.world.find_ai_goal(kHouse, kOffice);
    REQUIRE(goal != nullptr);
    CHECK(goal->flags == 0);
    CHECK(goal->bias_pm == 500);
    CHECK(goal->bias_until == order.until);
    order.bias_pm = -150;
    order.until = f.world.today() + 10;
    f.execute({{}, order});
    goal = f.world.find_ai_goal(kHouse, kOffice);
    REQUIRE(goal != nullptr);
    CHECK(goal->bias_pm == -150);
    CHECK(goal->bias_until == order.until);
    order.bias_pm = 0;
    f.execute({{}, order});
    CHECK(f.world.find_ai_goal(kHouse, kOffice)->bias_until == kNoDate);
}

TEST_CASE("event AI actions: a decision reaches C11, its delayed effect survives save and replay") {
    Fixture f;
    f.enable();
    const auto catalog = Catalog::standard();
    const auto set = examples(catalog);
    cmd::AgentDeliberated selection;
    selection.dynasty = kHouse;
    selection.next_due = f.world.today() + 7;
    selection.ap_month = f.world.today();
    ai::Goal goal;
    goal.dynasty = kHouse;
    goal.goal = kOffice;
    goal.utility = 320;
    goal.flags = ai::kGoalCurrent;
    goal.held_since = f.world.today();
    selection.goals.push_back(goal);

    Simulation live(f.world);
    const auto dispatcher = install_event_systems(live, set, catalog);
    live.restore_state(f.world, {Command{{}, selection}});
    REQUIRE(live.tick().internal_commands.rejected == 0);
    CHECK(only(*dispatcher, action::kAiGoalChanged).param == static_cast<int>(kOffice));
    const auto* first = live.world().find_ai_goal(kHouse, kOffice);
    REQUIRE(first != nullptr);
    CHECK(first->bias_pm == 0);
    const auto pending = live.pending_internal();
    REQUIRE(std::ranges::count_if(pending, [](const Command& c) {
                return std::holds_alternative<cmd::AdjustAgentGoal>(c.payload);
            }) == 1);
    const auto until = live.world().today() + 180;
    auto loaded = deserialize_save(serialize_save(live.world(), pending));
    REQUIRE(loaded.has_value());
    Simulation restored(f.world);
    const auto again = install_event_systems(restored, set, catalog);
    restored.restore_state(std::move(loaded.value().world), std::move(loaded.value().pending_internal));
    REQUIRE(live.tick().internal_commands.rejected == 0);
    REQUIRE(restored.tick().internal_commands.rejected == 0);
    CHECK(live.world().compute_hash() == restored.world().compute_hash());
    const auto* result = restored.world().find_ai_goal(kHouse, kOffice);
    REQUIRE(result != nullptr);
    CHECK(result->bias_pm == 200);
    CHECK(result->bias_until == until);
    CHECK(result->utility == 320);
    CHECK(result->held_since == goal.held_since);
    CHECK(std::ranges::count(again->occurrences(), action::kAiGoalChanged, &Occurrence::action) == 0);
}

TEST_CASE("event AI actions: the new head is bound and a tier order acts the following day") {
    Fixture f;
    f.enable();
    const auto catalog = Catalog::standard();
    const auto set = examples(catalog);
    cmd::ConfigureAgent change{kHouse, ai::AgentKind::Dynasty, HouseAiMode::Agent, 3};
    f.execute({{}, change});
    change.archetype = ai::Archetype::Steward;
    Simulation sim(f.world);
    const auto dispatcher = install_event_systems(sim, set, catalog);
    sim.restore_state(f.world, {Command{{}, change}, Command{{}, change}});
    REQUIRE(sim.tick().internal_commands.rejected == 0);
    const auto& hook = only(*dispatcher, action::kAiArchetypeChanged);
    CHECK(hook.param ==
          256 * static_cast<int>(ai::Archetype::Ambitious) + static_cast<int>(ai::Archetype::Steward));
    CHECK(hook.provided[0] == Scope::make(ScopeKind::Character, 1));
    CHECK(sim.world().find_ai_agent(kHouse)->tier == 3);
    const auto until = sim.world().today() + 30;
    REQUIRE(sim.tick().internal_commands.rejected == 0);
    CHECK(only(*dispatcher, action::kAiTierChanged).param == 3 * 256 + 1);
    CHECK(sim.world().find_ai_agent(kHouse)->tier == 1);
    CHECK(sim.world().find_ai_agent(kHouse)->tier_until == until);
    CHECK(sim.world().check_invariants().empty());
}
}  // namespace
