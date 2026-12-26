#include "pat/sim/events/character_effects.hpp"
#include "pat/sim/events/dispatch.hpp"
#include "pat/sim/events/effects.hpp"
#include "pat/sim/events/event_systems.hpp"
#include "pat/sim/events/option_preview.hpp"
#include "pat/sim/game/score.hpp"
#include "pat/sim/simulation.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "event_compile_fixture.hpp"
#include "world_fixture.hpp"

using namespace pat::sim;
using namespace pat::sim::events;

namespace {

constexpr std::string_view kEvent = "test.key_decision";

pat::event_fixture::Compiled compile(std::string_view options, std::string_view fields = {}) {
    return pat::event_fixture::compile_event_files(
        {{"events/key_decision_test.pd", pat::event_fixture::character_event(fields, options, kEvent)}},
        {},
        Catalog::standard());
}

std::shared_ptr<EventSet> test_set(std::string_view options, std::string_view fields = {}) {
    auto compiled = compile(options, fields);
    INFO(compiled.all_errors());
    REQUIRE(compiled.ok());
    auto set = std::make_shared<EventSet>(std::move(*compiled.set));
    for (auto& event : set->events) {
        event.on.clear();
    }
    return set;
}

struct Scenario {
    World world{Date::from_ymd(1703, 1, 1), 19};
    DynastyId house;
    CharacterId head;

    explicit Scenario(bool player = true) {
        REQUIRE(world.enable_dynasty_mode());
        house = world.create_dynasty(pat::core::StringId(0));
        REQUIRE(house.valid());
        CharacterInit init;
        init.birth_date = Date::from_ymd(1670, 1, 1);
        init.dynasty = house;
        head = world.create_character(init);
        REQUIRE(head.valid());
        REQUIRE(world.set_dynasty_head(house, head));
        if (player) {
            pat::test::start_game(world, house);
        }
    }

    [[nodiscard]] Scope scope() const { return Scope::make(ScopeKind::Character, head.value()); }

    void fire(Dispatcher& dispatcher) {
        const std::array requests{
            LoggedCommand{world.today(),
                          CommandSource::External,
                          Rejection::None,
                          {kDeveloperActor, cmd::FireEvent{event_key(kEvent), scope(), true}}}};
        dispatcher.run(world, requests);
    }

    InstanceId choose(std::uint8_t option) {
        REQUIRE(world.event_state().queue.size() == 1);
        const auto instance = world.event_state().queue.front().instance;
        const Command choice{house, cmd::ChooseEventOption{instance, option}};
        REQUIRE(validate(world, choice).has_value());
        apply(world, choice);
        return instance;
    }
};

}  // namespace

TEST_CASE("event key decision: the compiler requires a literal weight from 1 through 9") {
    const auto catalog = Catalog::standard();
    const auto* entry = catalog.find(NameSpace::Effect, "record_key_decision");
    REQUIRE(entry != nullptr);
    CHECK(entry->code == 2520);

    const auto accepted = compile(R"(
        option "min" { effect = { record_key_decision = { weight = 1 } } }
        option "max" { effect = { record_key_decision = { weight = 9 } } }
    )");
    INFO(accepted.all_errors());
    REQUIRE(accepted.ok());

    const auto rejected = compile(R"(
        option "zero" { effect = { record_key_decision = { weight = 0 } } }
        option "ten" { effect = { record_key_decision = { weight = 10 } } }
        option "fraction" { effect = { record_key_decision = { weight = 2.5 } } }
        option "expression" { effect = { record_key_decision = { weight = age } } }
        option "absent" { effect = { record_key_decision = { } } }
        option "scalar" { effect = { record_key_decision = 5 } }
    )");
    CHECK_FALSE(rejected.ok());
    CHECK(std::ranges::count(rejected.codes(), pat::data::ErrorCode::EventBadArgument) == 6);
}

TEST_CASE("event key decision: a queued choice links the actual chronicle command once") {
    auto set = test_set(R"(
        option "record" {
            effect = {
                dynasty = { record_chronicle = { key = chronicle.test_choice a = root } }
                record_key_decision = { weight = 7 }
                record_key_decision = { weight = 9 }
            }
        }
    )",
                        R"(
        immediate = { record_key_decision = { weight = 1 } }
        after = { record_key_decision = { weight = 2 } }
    )");
    Scenario scenario;
    const auto catalog = Catalog::standard();
    Dispatcher dispatcher(set, catalog);
    scenario.fire(dispatcher);
    CHECK(dispatcher.key_decisions().empty());
    CHECK(dispatcher.commands().empty());

    const auto* def = set->find(event_key(kEvent));
    REQUIRE(def != nullptr);
    TriggerEnv env;
    env.world = &scenario.world;
    const auto preview = preview_option(env, catalog, *set, *def, 0, scenario.scope());
    CHECK_FALSE(preview.effect_aborted);
    CHECK(std::ranges::any_of(preview.effects.events(), [](const PreviewEvent& line) {
        return line.type == PreviewEvent::Type::Line && line.code == kEffRecordKeyDecision;
    }));

    const auto instance = scenario.choose(0);
    REQUIRE(instance == 0);  // The first player choice is distinct from an automatic resolution.
    dispatcher.run(scenario.world, {});
    REQUIRE(dispatcher.key_decisions().size() == 1);
    REQUIRE(dispatcher.commands().size() == 1);
    const auto* chronicle = std::get_if<cmd::RecordChronicle>(&dispatcher.commands().front().payload);
    REQUIRE(chronicle != nullptr);
    const auto& marker = dispatcher.key_decisions().front();
    CHECK(marker.instance == instance);
    CHECK(marker.event == event_key(kEvent));
    CHECK(marker.option == 0);
    CHECK(marker.weight == 7);
    CHECK(marker.subject == scenario.head);
    CHECK(marker.chronicle_param == chronicle->param);
    CHECK(marker.chronicle_param != 0);
    dispatcher.rebaseline(scenario.world);
    CHECK(dispatcher.key_decisions().empty());
    dispatcher.run(scenario.world, {});
    CHECK(dispatcher.key_decisions().empty());
    CHECK(dispatcher.commands().empty());
}

TEST_CASE("event key decision: only successful player options can produce a marker") {
    constexpr std::string_view kOptions = R"(
        option "record" {
            default = yes
            trigger = { has_flag = eligible }
            effect = { record_key_decision = { weight = 5 } }
        }
        option "unmarked" { }
    )";
    constexpr std::string_view kAfter = R"(
        after = {
            record_key_decision = { weight = 3 }
            record_key_decision = { weight = 8 }
        }
    )";
    auto set = test_set(kOptions, kAfter);
    auto event = std::ranges::find(set->events, event_key(kEvent), &EventDef::key);
    REQUIRE(event != set->events.end());
    bool player = true;
    bool queued = true;
    bool revoked = false;
    bool aborted = false;
    std::uint8_t option = 0;
    SUBCASE("hidden event resolved by AI") {
        event->type = EventType::Hidden;
        queued = false;
    }
    SUBCASE("notification default") {
        event->display = Display::Notification;
        queued = false;
    }
    SUBCASE("AI house") {
        player = false;
        queued = false;
    }
    SUBCASE("revalidation failed") {
        revoked = true;
    }
    SUBCASE("after rolled back") {
        set->settings.max_commands = 1;
        aborted = true;
    }
    SUBCASE("unmarked choice, with markers only in after") {
        option = 1;
    }

    Scenario scenario(player);
    REQUIRE(scenario.world.set_event_flag(scenario.scope(), event_key("eligible")));
    Dispatcher dispatcher(set, Catalog::standard());
    scenario.fire(dispatcher);
    CHECK(dispatcher.key_decisions().empty());
    if (queued) {
        const auto instance = scenario.choose(option);
        if (revoked) {
            REQUIRE(scenario.world.clear_event_flag(scenario.scope(), event_key("eligible")));
        }
        dispatcher.run(scenario.world, {});
        CHECK(dispatcher.key_decisions().empty());
        CHECK(dispatcher.commands().empty());
        if (revoked) {
            const auto* row = scenario.world.find_event_instance(instance);
            REQUIRE(row != nullptr);
            CHECK(row->state == InstanceState::Pending);
        }
    }
    if (aborted) {
        REQUIRE_FALSE(scenario.world.event_state().history.empty());
        CHECK(scenario.world.event_state().history.back().outcome == HistoryOutcome::Aborted);
    }
}

TEST_CASE("event key decision: simulation records the external choice once before the chronicle note") {
    const auto set = test_set(R"(
        option "unmarked" { }
        option "record" {
            effect = {
                dynasty = { record_chronicle = { key = chronicle.test_choice a = root } }
                record_key_decision = { weight = 7 }
            }
        }
    )");
    Scenario scenario;
    CharacterInit init;
    init.birth_date = Date::from_ymd(1680, 1, 1);
    init.dynasty = scenario.house;
    const auto subject = scenario.world.create_character(init);
    REQUIRE(subject.valid());
    const auto scope = Scope::make(ScopeKind::Character, subject.value());
    const auto player = scenario.house;

    SimulationConfig config;
    config.game_rules = std::make_shared<const game::GameRules>();
    Simulation sim(std::move(scenario.world), config);
    const auto dispatcher = install_event_systems(sim, set, Catalog::standard());
    sim.set_developer_mode(true);

    const auto answer = [&](std::uint8_t option) {
        REQUIRE(sim.submit({kDeveloperActor, cmd::FireEvent{event_key(kEvent), scope, true}}));
        REQUIRE(sim.tick().external_commands.applied == 1);
        REQUIRE(sim.world().event_state().queue.size() == 1);
        const auto instance = sim.world().event_state().queue.front().instance;
        REQUIRE(sim.submit({player, cmd::ChooseEventOption{instance, option}}));
        const auto& tick = sim.tick();
        REQUIRE(tick.external_commands.applied == 1);
        CHECK(sim.world().event_state().queue.empty());
        return tick.date;
    };
    const auto is_receipt = [](const LoggedCommand& entry) {
        return type_of(entry.command) == CommandType::RecordKeyDecision;
    };
    const auto param = chronicle_event_param(event_key("chronicle.test_choice"));
    const auto is_note = [&](const ChronicleEntry& entry) {
        return entry.kind == ChronicleKind::Note && entry.a == subject && entry.param == param;
    };

    const auto choice_date = answer(1);
    const auto& rows = sim.world().game().decisions;
    REQUIRE(rows.size() == 1);
    const auto row = rows.front();
    CHECK(row.date == choice_date);
    CHECK(row.tag == static_cast<std::uint16_t>(CommandType::ChooseEventOption));
    CHECK(row.arg == subject.value());
    CHECK(row.event == event_key(kEvent));
    CHECK(row.chronicle_param == param);
    CHECK(row.option == 1);
    CHECK(row.weight == 7);
    REQUIRE(dispatcher->key_decisions().size() == 1);
    CHECK(dispatcher->key_decisions().front().chronicle_param == param);
    CHECK(std::ranges::none_of(sim.world().chronicle(player), is_note));

    const auto entries = sim.command_log().entries();
    CHECK(std::ranges::any_of(entries, [&](const LoggedCommand& entry) {
        return entry.accepted() && entry.source == CommandSource::External && entry.command.actor == player &&
               entry.date == choice_date && type_of(entry.command) == CommandType::ChooseEventOption;
    }));
    REQUIRE(std::ranges::count_if(entries, is_receipt) == 1);
    const auto receipt = std::ranges::find_if(entries, is_receipt);
    CHECK(receipt->accepted());
    CHECK(receipt->source == CommandSource::Internal);
    CHECK_FALSE(receipt->command.actor.valid());
    CHECK(receipt->date == choice_date);
    const cmd::RecordKeyDecision expected{
        row.tag, row.arg, static_cast<std::uint32_t>(row.event), row.option, row.weight};
    CHECK(std::get<cmd::RecordKeyDecision>(receipt->command.payload) == expected);

    CHECK(sim.tick().date == choice_date + 1);
    CHECK(std::ranges::count_if(sim.world().chronicle(player), is_note) == 1);
    CHECK(std::ranges::count_if(sim.command_log().entries(), is_receipt) == 1);

    (void)answer(0);
    REQUIRE(sim.world().game().decisions.size() == 1);
    CHECK(sim.world().game().decisions.front() == row);
    CHECK(std::ranges::count_if(sim.command_log().entries(), is_receipt) == 1);
}
