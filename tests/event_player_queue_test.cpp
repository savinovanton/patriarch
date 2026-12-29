// E11-T12: the queue of the player (docs/dev/event-engine.md sections 8.4, 10.1...10.3, 10.5): the commands
// ChooseEventOption, DeferEvent and SetEventSettings, the choice of the AI by `ai_chance`, the monthly limit
// of windows (EVT-A5), the order of the queue, the notifications, the autopause; a save with a waiting
// window continues like an uninterrupted run, a replay with ChooseEventOption reproduces it (EVT-A8).

#include "pat/sim/ai/rules.hpp"
#include "pat/sim/ai/tables.hpp"
#include "pat/sim/command.hpp"
#include "pat/sim/command_log.hpp"
#include "pat/sim/events/catalog.hpp"
#include "pat/sim/events/dispatch.hpp"
#include "pat/sim/events/event_set.hpp"
#include "pat/sim/events/event_systems.hpp"
#include "pat/sim/save.hpp"
#include "pat/sim/simulation.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "event_compile_fixture.hpp"
#include "state_sections_fixture.hpp"
#include "world_fixture.hpp"

using namespace pat::sim;
using namespace pat::sim::events;
using pat::core::ByteReader;
using pat::core::ByteWriter;
using pat::core::StringId;

namespace {

Scope ch(CharacterId id) {
    return Scope::make(ScopeKind::Character, id.value());
}

constexpr Date kStart = Date::from_ymd(1703, 1, 1);
constexpr DynastyId kPlayer{0};
constexpr DynastyId kAi{1};

/// House 0 (the player) has 12 people, ids 0...11 (monthly slots: days 1...12); house 1 (the AI) has 4,
/// ids 12...15 (days 13...16).
struct Setup {
    World world{kStart, 9};
    std::vector<CharacterId> a;
    std::vector<CharacterId> b;

    explicit Setup(bool with_player = true) {
        REQUIRE(world.enable_dynasty_mode());
        for (std::uint32_t d = 0; d < 2; ++d) {
            REQUIRE(world.create_dynasty(StringId(10 + d)) == DynastyId(d));
            for (int k = 0; k < (d == 0 ? 12 : 4); ++k) {
                CharacterInit init;
                init.dynasty = DynastyId(d);
                init.sex = k % 2 == 0 ? Sex::Male : Sex::Female;
                init.birth_date = Date::from_ymd(1660 + k, 1 + k % 12, 1);
                const CharacterId id = world.create_character(init);
                REQUIRE(id.valid());
                (d == 0 ? a : b).push_back(id);
            }
            REQUIRE(world.set_dynasty_head(DynastyId(d), (d == 0 ? a : b).front()));
        }
        if (with_player) {
            pat::test::start_game(world, kPlayer);  // E30-T03: GameSetup names the player
        }
    }
    void enable_agent() {
        REQUIRE(world.enable_ai(ai::Difficulty::Realistic, 0));
        ai::Agent agent;
        agent.dynasty = kAi;
        agent.due = world.today();
        REQUIRE(world.set_ai_agent(agent));
    }
    void flag(CharacterId who, std::string_view name) {
        REQUIRE(world.set_event_flag(ch(who), event_key(name)));
    }
};

constexpr const char* kEvents = R"(
event "q.ask" {
    scope = character
    type = personal
    category = general
    on = monthly_pulse
    trigger = { has_flag = ask }
    immediate = { remove_flag = ask }
    option "yes" {
        ai_chance = 0
        effect = { set_flag = said_yes }
    }
    option "no" {
        ai_chance = 10
        trigger = { has_flag = may_refuse }
        effect = { set_flag = said_no }
    }
    after = { change_variable = { name = answers  add = 1 } }
}

event "q.flood" {
    scope = character
    type = personal
    category = general
    on = monthly_pulse
    once = scope
    trigger = { has_flag = flood }
    option "a" { effect = { set_flag = flood_a } }
    option "b" { effect = { set_flag = flood_b } }
}

event "q.stubborn" {
    scope = character
    type = personal
    category = general
    on = monthly_pulse
    once = scope
    demotable = no
    trigger = { has_flag = stubborn }
    option "a" { effect = { set_flag = stubborn_a } }
}

event "q.note" {
    scope = character
    type = personal
    category = general
    display = notification
    group_key = q_notes
    on = monthly_pulse
    once = scope
    trigger = { has_flag = note }
    option "first" { effect = { set_flag = note_first } }
    option "second" {
        default = yes
        effect = { set_flag = note_second }
    }
}

event "q.news1" {
    scope = realm
    type = imperial
    category = general
    display = notification
    urgency = critical
    group_key = q_news
    on = on_game_start
    trigger = { has_global_flag = news }
    option "a" { }
    option "b" {
        default = yes
        effect = { set_global_flag = news_b1 }
    }
}

event "q.news2" {
    scope = realm
    type = imperial
    category = general
    display = notification
    group_key = q_news
    on = on_game_start
    trigger = { has_global_flag = news }
    option "a" { }
    option "b" {
        default = yes
        effect = { set_global_flag = news_b2 }
    }
}

event "q.secret" {
    scope = character
    type = hidden
    category = general
    on = monthly_pulse
    once = scope
    trigger = { has_flag = secret }
    immediate = { set_flag = secret_done }
    after = { set_flag = secret_after }
}

event "q.critical" {
    scope = realm
    type = imperial
    category = general
    display = modal
    urgency = critical
    priority = 0
    on = on_game_start
    trigger = { has_global_flag = order }
    option "ok" { }
}

event "q.high" {
    scope = realm
    type = imperial
    category = general
    display = modal
    urgency = important
    priority = 50
    on = on_game_start
    trigger = { has_global_flag = order }
    option "ok" { }
}

event "q.low" {
    scope = realm
    type = imperial
    category = general
    display = modal
    urgency = important
    priority = 10
    on = on_game_start
    trigger = { has_global_flag = order }
    option "ok" { }
}

event "q.info" {
    scope = realm
    type = imperial
    category = general
    display = modal
    urgency = info
    priority = 90
    autopause = never
    on = on_game_start
    trigger = { has_global_flag = order }
    option "ok" { }
}
)";

std::shared_ptr<const EventSet> compiled_set() {
    static const std::shared_ptr<const EventSet> set = [] {
        auto c = pat::event_fixture::compile_event_files({{"events/q.pd", kEvents}}, {}, Catalog::standard());
        INFO(c.all_errors());
        REQUIRE(c.ok());
        return std::make_shared<const EventSet>(std::move(*c.set));
    }();
    return set;
}

std::size_t outcomes(const World& world, std::string_view id, HistoryOutcome outcome) {
    const EventKey key = event_key(id);
    return static_cast<std::size_t>(
        std::ranges::count_if(world.event_state().history, [&](const HistoryEntry& h) {
            return h.event_key == key && h.outcome == outcome;
        }));
}

std::vector<Instance> instances_of(const World& world, std::string_view id) {
    std::vector<Instance> out;
    for (const Instance& row : world.event_state().queue) {
        if (row.event_key == event_key(id)) {
            out.push_back(row);
        }
    }
    return out;
}

bool has(const World& world, CharacterId who, std::string_view flag) {
    return world.has_event_flag(ch(who), event_key(flag));
}

struct Run {
    Simulation sim;
    std::shared_ptr<Dispatcher> dispatcher;

    explicit Run(World world, std::shared_ptr<const EventSet> events = compiled_set())
        : sim(std::move(world)) {
        dispatcher = install_event_systems(sim, std::move(events), Catalog::standard());
    }
    /// Runs until the day before `date`, so that a command submitted now is applied on `date`.
    void run_until(Date date) {
        while (sim.world().today() + 1 < date) {
            (void)sim.tick();
        }
    }
    /// Submits and ticks once; the outcome of the command in the log.
    Rejection answer(const Command& command) {
        REQUIRE(sim.submit(command));
        (void)sim.tick();
        const auto& entries = sim.command_log().entries();
        REQUIRE_FALSE(entries.empty());
        return entries.back().outcome;
    }
};

}  // namespace

TEST_CASE("player queue: the commands of E11-T12 round-trip through bytes, a bad player count is refused") {
    cmd::SetEventSettings settings;
    settings.frequency_permille = 2000;
    settings.anchors_enabled = 0;
    settings.player_count = 2;
    settings.players = {DynastyId(3), DynastyId(1), DynastyId(), DynastyId()};
    const std::vector<Command> commands{
        Command{DynastyId(4), cmd::ChooseEventOption{77, 2}},
        Command{DynastyId(4), cmd::DeferEvent{78}},
        Command{DynastyId(), settings},
    };
    for (const Command& c : commands) {
        ByteWriter out;
        write_command(out, c);
        ByteReader in(out.data());
        Command back;
        REQUIRE(read_command(in, back));
        CHECK(in.at_end());
        CHECK(back == c);
    }
    CHECK(type_of(commands[0]) == CommandType::ChooseEventOption);
    CHECK(static_cast<int>(CommandType::ChooseEventOption) == 96);
    CHECK(static_cast<int>(CommandType::DeferEvent) == 97);
    CHECK(static_cast<int>(CommandType::SetEventSettings) == 99);
    CHECK(to_string(CommandType::DeferEvent) == "DeferEvent");

    ByteWriter bad;
    write_command_tag(bad, 99);
    bad.u32(0);  // the system
    bad.u16(1000);
    bad.u8(1);
    bad.u8(5);  // five players
    for (int i = 0; i < 5; ++i) {
        bad.u32(static_cast<std::uint32_t>(i));
    }
    ByteReader in(bad.data());
    Command ignored;
    CHECK_FALSE(read_command(in, ignored));
}

TEST_CASE("player queue: SetEventSettings sets the frequency, the players come from GameSetup only") {
    Setup s(false);
    cmd::SetEventSettings c;
    c.frequency_permille = 2000;
    CHECK(validate(s.world, Command{DynastyId(), c}).has_value());
    CHECK(validate(s.world, Command{kPlayer, c}).error().reason == Rejection::NotAuthorized);  // no game
    apply(s.world, Command{DynastyId(), c});
    CHECK(s.world.event_state().meta.frequency_permille == 2000);

    // E30-T03 (game-start-model.md section 6.5): any listed player is refused with PlayerListMoved.
    const auto moved = static_cast<std::uint16_t>(pat::sim::game::GameDenial::PlayerListMoved);
    cmd::SetEventSettings listed = c;
    listed.player_count = 1;
    listed.players[0] = kPlayer;
    CHECK(validate(s.world, Command{DynastyId(), listed}).error().reason == Rejection::InvalidArgument);
    CHECK(validate(s.world, Command{DynastyId(), listed}).error().code == moved);
    cmd::SetEventSettings stray = c;
    stray.players[2] = kAi;
    CHECK(validate(s.world, Command{DynastyId(), stray}).error().code == moved);

    pat::test::start_game(s.world, kPlayer);
    cmd::SetEventSettings slower = c;
    slower.frequency_permille = 500;
    CHECK(validate(s.world, Command{kPlayer, slower}).has_value());
    CHECK(validate(s.world, Command{kAi, slower}).error().reason == Rejection::NotAuthorized);
    CHECK(validate(s.world, Command{kPlayer, listed}).error().code == moved);
    cmd::SetEventSettings odd = c;
    odd.frequency_permille = 700;  // not among the choices of the set
    const CommandContent content{nullptr, nullptr, nullptr, nullptr, nullptr, &compiled_set()->settings};
    CHECK(validate(s.world, Command{DynastyId(), odd}, content).error().reason == Rejection::InvalidArgument);
    CHECK(validate(s.world, Command{DynastyId(), odd}).has_value());  // no settings: the range only
}

TEST_CASE("player queue: choose_by_ai_chance draws once and follows the weights") {
    OptionChoice choice;
    choice.count = 3;
    choice.avail_mask = 0b110;
    choice.weight = {100, 0, 30, 0};
    pat::core::Pcg32 a(5, 1);
    pat::core::Pcg32 b(5, 1);
    int third = 0;
    for (int i = 0; i < 200; ++i) {
        const std::uint8_t o = choose_by_ai_chance(choice, a);
        CHECK(o == 2);  // option 0 is not available, option 1 weighs nothing
        third += o == 2 ? 1 : 0;
        (void)b.bounded(30);  // exactly one draw per decision
    }
    CHECK(third == 200);
    CHECK(a.next_u32() == b.next_u32());

    choice.weight = {0, 0, 0, 0};  // every weight 0: the first available option, and still one draw
    pat::core::Pcg32 c(6, 1);
    pat::core::Pcg32 d(6, 1);
    CHECK(choose_by_ai_chance(choice, c) == 1);
    (void)d.bounded(1);
    CHECK(c.next_u32() == d.next_u32());

    choice.avail_mask = 0;  // nothing available: no option, no draw
    CHECK(choose_by_ai_chance(choice, c) == kNoOption);
    CHECK(c.next_u32() == d.next_u32());
}

TEST_CASE("player queue: the AI chooses for its own houses by ai_chance, hidden events are never shown") {
    Setup s;
    const CharacterId refuser = s.b[1];   // id 13, slot day 14
    const CharacterId obedient = s.b[2];  // id 14, slot day 15
    s.flag(refuser, "ask");
    s.flag(refuser, "may_refuse");
    s.flag(obedient, "ask");
    s.flag(s.a[3], "secret");  // the player's house, but hidden
    Run r(std::move(s.world));
    r.sim.run_days(20);
    const World& w = r.sim.world();
    CHECK(has(w, refuser, "said_no"));  // weight 10 against 0
    CHECK_FALSE(has(w, refuser, "said_yes"));
    CHECK(has(w, obedient, "said_yes"));  // the only available option, weight 0
    CHECK(w.event_var(ch(refuser), event_key("answers")) == pat::core::Fixed64::from_int(1));  // `after`
    CHECK(w.event_var(ch(obedient), event_key("answers")) == pat::core::Fixed64::from_int(1));
    CHECK(has(w, s.a[3], "secret_done"));
    CHECK(has(w, s.a[3], "secret_after"));  // no options: `after` runs at the launch
    CHECK(outcomes(w, "q.secret", HistoryOutcome::Fired) == 1);
    CHECK(w.event_state().queue.empty());
    CHECK(outcomes(w, "q.ask", HistoryOutcome::Fired) == 2);
    const auto fired = std::ranges::find_if(w.event_state().history, [&](const HistoryEntry& h) {
        return h.event_key == event_key("q.ask") && h.scope == ch(refuser);
    });
    REQUIRE(fired != w.event_state().history.end());
    CHECK(fired->option == 1);
}

TEST_CASE("player queue: installed AI rules record event receipts before and after dispatcher installation") {
    for (const bool rules_first : {false, true}) {
        for (const bool reload : {false, true}) {
            INFO("rules_first=" << rules_first << ", reload=" << reload);
            Setup s(false);
            const CharacterId agent_actor = s.b[1];     // id 13, monthly slot day 14
            const CharacterId ordinary_actor = s.a[1];  // id 1, monthly slot day 2
            for (const auto actor : {agent_actor, ordinary_actor}) {
                s.flag(actor, "ask");
                s.flag(actor, "may_refuse");
            }
            s.enable_agent();
            Simulation sim(std::move(s.world));
            const auto rules = std::make_shared<const ai::AiRules>(ai::AiRules::defaults());
            if (rules_first)
                sim.set_ai_rules(rules);
            const auto dispatcher = install_event_systems(sim, compiled_set(), Catalog::standard());
            REQUIRE(dispatcher);
            if (!rules_first)
                sim.set_ai_rules(rules);
            std::uint8_t expected_option = 1;
            if (reload) {
                sim.set_developer_mode(true);
                auto replacement = std::make_shared<EventSet>(*compiled_set());
                const auto event = std::ranges::find(replacement->events, "q.ask", &EventDef::id);
                REQUIRE(event != replacement->events.end());
                std::swap(event->options[0], event->options[1]);
                REQUIRE(sim.reload_events(replacement));
                expected_option = 0;
            }
            sim.run_days(20);
            const auto& world = sim.world();
            for (const auto actor : {agent_actor, ordinary_actor}) {
                CHECK(has(world, actor, "said_no"));
                CHECK_FALSE(has(world, actor, "said_yes"));
            }
            const auto receipts = world.ai_log_of(kAi);
            REQUIRE(receipts.size() == 1);
            CHECK(receipts.front().dynasty == kAi);
            CHECK(receipts.front().date == Date::from_ymd(1703, 1, 14));
            CHECK(receipts.front().tag == static_cast<std::uint16_t>(CommandType::ChooseEventOption));
            CHECK(receipts.front().reason == 350 + expected_option);
            CHECK(receipts.front().object == event_key("q.ask"));
            CHECK(world.ai_log_of(kPlayer).empty());
            const auto fired = std::ranges::find_if(world.event_state().history, [&](const HistoryEntry& h) {
                return h.event_key == event_key("q.ask") && h.scope == ch(agent_actor);
            });
            REQUIRE(fired != world.event_state().history.end());
            CHECK(fired->option == expected_option);
        }
    }
}

TEST_CASE("player queue: an active goal changes weights identically across a save between two AI answers") {
    Setup s(false);
    for (const auto actor : {s.b[1], s.b[3]}) {
        s.flag(actor, "ask");
        s.flag(actor, "may_refuse");
    }
    s.enable_agent();
    ai::Goal goal;
    goal.dynasty = kAi;
    goal.goal = ai::GoalKind::GainOffice;
    goal.flags = ai::kGoalCurrent;
    goal.utility = 1000;
    goal.held_since = s.world.today();
    REQUIRE(s.world.set_ai_goal(goal));
    auto rules = std::make_shared<ai::AiRules>(ai::AiRules::defaults());
    // A signature refers to an emitted gameplay effect, not to an E11 state operation such as set_flag.
    // Compile the actual option so both the command and its delayed application cross the save boundary.
    rules->event_goal_signatures = {{"change_stress", goal.goal, 200}};
    std::string source(kEvents);
    const auto at = source.find("set_flag = said_no");
    REQUIRE(at != std::string::npos);
    source.insert(at, "change_stress = 1 ");
    auto compiled =
        pat::event_fixture::compile_event_files({{"events/q.pd", source}}, {}, Catalog::standard());
    INFO(compiled.all_errors());
    REQUIRE(compiled.ok());
    const auto events = std::make_shared<const EventSet>(std::move(*compiled.set));
    Run first(std::move(s.world), events);
    first.sim.set_ai_rules(rules);
    first.run_until(Date::from_ymd(1703, 1, 15));
    REQUIRE(first.sim.world().ai_log_of(kAi).size() == 1);
    REQUIRE(std::ranges::any_of(first.sim.pending_internal(), [](const Command& action) {
        return type_of(action) == CommandType::AdjustStress;
    }));
    auto loaded = deserialize_save(serialize_save(first.sim.world(), first.sim.pending_internal()));
    REQUIRE(loaded.has_value());
    Run resumed(Setup(false).world, events);
    resumed.sim.set_ai_rules(rules);
    resumed.sim.restore_state(std::move(loaded.value().world), std::move(loaded.value().pending_internal));
    for (auto* run : {&first, &resumed}) {
        run->sim.run_days(5);
        const auto entries = run->sim.world().ai_log_of(kAi);
        REQUIRE(entries.size() == 2);
        for (const auto& entry : entries) {
            CHECK(entry.goal == static_cast<std::uint8_t>(goal.goal));
            CHECK(entry.object == event_key("q.ask"));
            CHECK(entry.top[1].value == 1200);
            CHECK(entry.top[2].value == 12 * 256);
        }
    }
    CHECK(first.sim.world().compute_hash() == resumed.sim.world().compute_hash());
}

TEST_CASE("player queue: EVT-A5, a choice applies once, a stale or foreign choice is refused") {
    Setup s;
    const CharacterId who = s.a[4];  // id 4, slot day 5
    s.flag(who, "ask");
    Run r(std::move(s.world));
    r.run_until(Date::from_ymd(1703, 1, 6));
    const World& w = r.sim.world();
    REQUIRE(instances_of(w, "q.ask").size() == 1);
    const Instance row = instances_of(w, "q.ask").front();
    CHECK(row.state == InstanceState::Pending);
    CHECK(row.recipient == kPlayer);
    CHECK(row.avail_mask == 0b01);  // "no" needs may_refuse
    CHECK((row.flags & kInstanceAutopause) != 0);
    CHECK((row.flags & kInstanceCounted) != 0);
    CHECK(autopause_pending(w));
    CHECK(player_queue(w, kPlayer) == std::vector<InstanceId>{row.instance});
    CHECK(outcomes(w, "q.ask", HistoryOutcome::Fired) == 0);  // written when it resolves
    CHECK_FALSE(has(w, who, "said_yes"));

    CHECK(r.answer(Command{kPlayer, cmd::ChooseEventOption{row.instance, 1}}) == Rejection::InvalidArgument);
    CHECK(r.answer(Command{kAi, cmd::ChooseEventOption{row.instance, 0}}) == Rejection::NotAuthorized);
    CHECK(r.answer(Command{kPlayer, cmd::ChooseEventOption{row.instance, 0}}) == Rejection::None);
    CHECK(has(r.sim.world(), who, "said_yes"));
    CHECK(r.sim.world().event_var(ch(who), event_key("answers")) == pat::core::Fixed64::from_int(1));
    CHECK(r.sim.world().event_state().queue.empty());
    CHECK_FALSE(autopause_pending(r.sim.world()));
    CHECK(r.answer(Command{kPlayer, cmd::ChooseEventOption{row.instance, 0}}) == Rejection::UnknownEntity);
    r.sim.run_days(10);
    CHECK(r.sim.world().event_var(ch(who), event_key("answers")) == pat::core::Fixed64::from_int(1));
    REQUIRE(outcomes(r.sim.world(), "q.ask", HistoryOutcome::Fired) == 1);
    CHECK(r.sim.world().event_state().history.back().option == 0);
}

TEST_CASE("player queue: developer FireEvent opens a modal for the GameSetup player") {
    Setup setup;
    const CharacterId character = setup.a.front();
    Run run(std::move(setup.world));
    run.sim.set_developer_mode(true);
    REQUIRE(run.answer(Command{kDeveloperActor, cmd::FireEvent{event_key("q.ask"), ch(character), true}}) ==
            Rejection::None);
    const auto queue = instances_of(run.sim.world(), "q.ask");
    REQUIRE(queue.size() == 1);
    CHECK(queue.front().recipient == kPlayer);
    CHECK(queue.front().scope == ch(character));
    CHECK(queue.front().state == InstanceState::Pending);
}

TEST_CASE("player queue: the option is checked again when the choice is resolved") {
    Setup s;
    const CharacterId who = s.a[2];  // slot day 3
    s.flag(who, "ask");
    s.flag(who, "may_refuse");
    World world = std::move(s.world);
    Dispatcher d(compiled_set(), Catalog::standard());
    d.rebaseline(world);
    while (world.event_state().queue.empty() && world.today() < Date::from_ymd(1703, 2, 1)) {
        (void)world.advance_day();
        d.run(world, {});
    }
    REQUIRE(world.event_state().queue.size() == 1);
    Instance row = world.event_state().queue.front();
    CHECK(row.avail_mask == 0b11);
    const Command choice{kPlayer, cmd::ChooseEventOption{row.instance, 1}};
    REQUIRE(validate(world, choice).has_value());
    apply(world, choice);
    CHECK(world.find_event_instance(row.instance)->state == InstanceState::Chosen);
    REQUIRE(world.clear_event_flag(ch(who), event_key("may_refuse")));  // the condition is gone
    (void)world.advance_day();
    d.run(world, {});
    const Instance* again = world.find_event_instance(row.instance);
    REQUIRE(again != nullptr);
    CHECK(again->state == InstanceState::Pending);
    CHECK(again->option == kNoOption);
    CHECK(again->avail_mask == 0b01);
    CHECK_FALSE(has(world, who, "said_no"));
    CHECK(world.check_invariants().empty());
}

TEST_CASE("player queue: EVT-A5, at most the monthly limit of windows, the rest is demoted or deferred") {
    Setup s;
    for (std::size_t k = 1; k <= 10; ++k) {  // ids 1...10: slots on days 2...11 of January
        s.flag(s.a[k], "flood");
    }
    Run r(std::move(s.world));
    r.run_until(Date::from_ymd(1703, 1, 20));
    const World& w = r.sim.world();
    const auto limit = static_cast<std::size_t>(compiled_set()->settings.modal_per_month);
    REQUIRE(limit == 6);
    CHECK(instances_of(w, "q.flood").size() == limit);
    CHECK(w.event_state().meta.modal_count == limit);
    CHECK(w.event_state().meta.modal_month == 1703 * 12);
    CHECK(outcomes(w, "q.flood", HistoryOutcome::Demoted) == 10 - limit);
    CHECK(outcomes(w, "q.flood", HistoryOutcome::Fired) == 0);
    // the first six (by launch order) wait; the demoted ones were decided by the AI and written to the
    // journal
    for (std::size_t k = 1; k <= 10; ++k) {
        const bool decided = has(w, s.a[k], "flood_a") || has(w, s.a[k], "flood_b");
        CHECK(decided == (k > limit));
    }
    const auto demoted = std::ranges::count_if(w.event_state().journal, [](const JournalEntry& e) {
        return e.kind == JournalKind::Demoted && e.key == event_key("q.flood") && e.recipient == kPlayer;
    });
    CHECK(demoted == static_cast<std::ptrdiff_t>(10 - limit));
    CHECK(r.dispatcher->stats().demoted == 0);  // the counters are of the last pass only
}

TEST_CASE("player queue: an excess window that may not be demoted waits for the next month") {
    Setup s;
    for (std::size_t k = 1; k <= 6; ++k) {
        s.flag(s.a[k], "flood");  // days 2...7: the six windows of January
    }
    s.flag(s.a[8], "stubborn");  // day 9: over the limit
    Run r(std::move(s.world));
    r.run_until(Date::from_ymd(1703, 1, 20));
    {
        const World& w = r.sim.world();
        REQUIRE(instances_of(w, "q.stubborn").size() == 1);
        const Instance row = instances_of(w, "q.stubborn").front();
        CHECK(row.state == InstanceState::Deferred);
        CHECK(row.defer_until == Date::from_ymd(1703, 2, 1));
        CHECK((row.flags & kInstanceCounted) == 0);
        CHECK(outcomes(w, "q.stubborn", HistoryOutcome::Demoted) == 0);
        const Rejection refused =
            validate(w, Command{kPlayer, cmd::ChooseEventOption{row.instance, 0}}).error().reason;
        CHECK(refused == Rejection::InvalidState);
    }
    r.run_until(Date::from_ymd(1703, 2, 3));
    const World& w = r.sim.world();
    const Instance row = instances_of(w, "q.stubborn").front();
    CHECK(row.state == InstanceState::Pending);
    CHECK((row.flags & kInstanceCounted) != 0);
    CHECK(w.event_state().meta.modal_month == 1703 * 12 + 1);
    CHECK(w.event_state().meta.modal_count == 1);
}

TEST_CASE("player queue: critical first, then priority, critical windows are outside the limit") {
    Setup s;
    REQUIRE(s.world.set_event_flag(Scope{ScopeKind::Realm, 0}, event_key("order")));
    Meta meta = s.world.event_state().meta;
    meta.modal_month = 1703 * 12;
    meta.modal_count = 5;  // one window left in January
    REQUIRE(s.world.set_event_meta(meta));
    Run r(std::move(s.world));
    (void)r.sim.tick();  // on_game_start
    const World& w = r.sim.world();
    const std::vector<InstanceId> order = player_queue(w, kPlayer);
    REQUIRE(order.size() == 2);
    CHECK(w.find_event_instance(order[0])->event_key == event_key("q.critical"));
    CHECK((w.find_event_instance(order[0])->flags & kInstanceCounted) == 0);
    CHECK(w.find_event_instance(order[1])->event_key == event_key("q.high"));  // the last window
    CHECK(outcomes(w, "q.low", HistoryOutcome::Demoted) == 1);
    CHECK(outcomes(w, "q.info", HistoryOutcome::Demoted) == 1);
    CHECK(w.event_state().meta.modal_count == 6);
}

TEST_CASE("player queue: DeferEvent brings the window back after defer_days, at most defer_max times") {
    Setup s;
    const CharacterId who = s.a[1];  // slot day 2
    s.flag(who, "ask");
    Run r(std::move(s.world));
    r.run_until(Date::from_ymd(1703, 1, 3));
    const EventSettings& settings = compiled_set()->settings;
    REQUIRE(instances_of(r.sim.world(), "q.ask").size() == 1);
    const InstanceId id = instances_of(r.sim.world(), "q.ask").front().instance;
    for (int round = 0; round < settings.defer_max; ++round) {
        CHECK(r.answer(Command{kPlayer, cmd::DeferEvent{id}}) == Rejection::None);
        const Instance* row = r.sim.world().find_event_instance(id);
        REQUIRE(row != nullptr);
        CHECK(row->state == InstanceState::Deferred);
        CHECK(row->defer_until == r.sim.world().today() + settings.defer_days);
        CHECK_FALSE(autopause_pending(r.sim.world()));
        r.sim.run_days(settings.defer_days);
        CHECK(r.sim.world().find_event_instance(id)->state == InstanceState::Pending);
    }
    CHECK(r.answer(Command{kPlayer, cmd::DeferEvent{id}}) == Rejection::InvalidState);
    CHECK(r.sim.world().event_state().meta.modal_count == 1);  // a deferral takes no new window
    CHECK(r.answer(Command{kPlayer, cmd::ChooseEventOption{id, 0}}) == Rejection::None);
    CHECK(has(r.sim.world(), who, "said_yes"));
}

TEST_CASE("player queue: notifications resolve their default option and group in the journal") {
    const auto journal_rows = [](const World& w, std::string_view group) {
        std::vector<JournalEntry> rows;
        for (const JournalEntry& e : w.event_state().journal) {
            if (e.key == event_key(group)) {
                rows.push_back(e);
            }
        }
        return rows;
    };
    SUBCASE("two notifications of one group, recipient and day are one row with a count") {
        Setup s;
        REQUIRE(s.world.set_event_flag(Scope{ScopeKind::Realm, 0}, event_key("news")));
        Run r(std::move(s.world));
        (void)r.sim.tick();  // on_game_start
        const World& w = r.sim.world();
        CHECK(w.has_event_flag(Scope{ScopeKind::Realm, 0}, event_key("news_b1")));
        CHECK(w.has_event_flag(Scope{ScopeKind::Realm, 0}, event_key("news_b2")));
        CHECK(w.event_state().queue.empty());
        const std::vector<JournalEntry> rows = journal_rows(w, "q_news");
        REQUIRE(rows.size() == 1);
        CHECK(rows[0].recipient == kPlayer);
        CHECK(rows[0].kind == JournalKind::Notify);
        CHECK(rows[0].b == 1);  // the default option
        CHECK(rows[0].param == 2);
        CHECK(rows[0].urgency == static_cast<std::uint8_t>(Urgency::Critical));
        CHECK(outcomes(w, "q.news1", HistoryOutcome::Fired) == 1);
        CHECK(outcomes(w, "q.news2", HistoryOutcome::Fired) == 1);
    }
    SUBCASE("on other days they are separate rows; the AI's houses get none") {
        Setup s;
        for (std::size_t k = 0; k < 3; ++k) {
            s.flag(s.b[k], "note");
        }
        s.flag(s.a[5], "note");
        s.flag(s.a[6], "note");
        Run r(std::move(s.world));
        r.run_until(Date::from_ymd(1703, 1, 20));
        const World& w = r.sim.world();
        CHECK(has(w, s.a[5], "note_second"));
        CHECK(has(w, s.a[6], "note_second"));
        CHECK(has(w, s.b[0], "note_second") != has(w, s.b[0], "note_first"));  // the AI chose
        const std::vector<JournalEntry> rows = journal_rows(w, "q_notes");
        REQUIRE(rows.size() == 2);
        CHECK(rows[0].a == static_cast<std::int32_t>(s.a[5].value()));
        CHECK(rows[0].param == 1);
        CHECK(outcomes(w, "q.note", HistoryOutcome::Fired) == 5);
        JournalEntry foreign = rows[0];
        foreign.recipient = kAi;
        World copy = w;
        CHECK_FALSE(copy.update_event_journal(foreign));
    }
}

TEST_CASE("player queue: EVT-A8, a save with a waiting window continues like an uninterrupted run") {
    const auto start = [] {
        Setup s;
        s.flag(s.a[4], "ask");
        s.flag(s.b[1], "ask");
        s.flag(s.b[1], "may_refuse");
        for (std::size_t k = 6; k <= 11; ++k) {
            s.flag(s.a[k], "flood");
        }
        return std::move(s.world);
    };
    const Date answer_day = Date::from_ymd(1703, 2, 20);
    const auto choose = [](Run& r) {
        const auto rows = instances_of(r.sim.world(), "q.ask");
        REQUIRE(rows.size() == 1);
        CHECK(r.answer(Command{kPlayer, cmd::ChooseEventOption{rows.front().instance, 0}}) ==
              Rejection::None);
    };

    Run whole(start());
    whole.run_until(answer_day);
    choose(whole);
    whole.sim.run_days(60);
    const std::uint64_t reference = whole.sim.world().compute_hash().total;
    CHECK(has(whole.sim.world(), Setup{}.a[4], "said_yes"));

    Run first(start());
    first.run_until(Date::from_ymd(1703, 1, 25));
    REQUIRE(instances_of(first.sim.world(), "q.ask").size() == 1);  // the window waits in the save
    auto loaded = pat::test::load_state(pat::test::state_bytes(first.sim.world()));
    REQUIRE(loaded.has_value());
    Run second(Setup{}.world);
    std::vector<Command> pending(first.sim.pending_internal().begin(), first.sim.pending_internal().end());
    second.sim.restore_state(std::move(loaded).value(), std::move(pending));
    second.run_until(answer_day);
    choose(second);
    second.sim.run_days(60);
    CHECK(second.sim.world().compute_hash().total == reference);
    CHECK(second.sim.world().event_state() == whole.sim.world().event_state());

    // two runs with one seed: one sequence of events and of choices of the AI
    Run again(start());
    again.run_until(answer_day);
    choose(again);
    again.sim.run_days(60);
    CHECK(again.sim.world().event_state().history == whole.sim.world().event_state().history);
}

TEST_CASE("player queue: EVT-A8, a replay of the log with ChooseEventOption reproduces the run") {
    const auto start = [] {
        Setup s;
        s.flag(s.a[3], "ask");
        s.flag(s.a[3], "may_refuse");
        s.flag(s.b[0], "ask");
        return std::move(s.world);
    };
    Run original(start());
    original.run_until(Date::from_ymd(1703, 1, 15));
    const auto rows = instances_of(original.sim.world(), "q.ask");
    REQUIRE(rows.size() == 1);
    REQUIRE(original.answer(Command{kPlayer, cmd::ChooseEventOption{rows.front().instance, 1}}) ==
            Rejection::None);
    original.sim.run_days(40);
    CHECK(has(original.sim.world(), Setup{}.a[3], "said_no"));

    auto log = CommandLog::deserialize(original.sim.command_log().serialize());
    REQUIRE(log.has_value());
    Run replay(start());
    while (replay.sim.world().today() < original.sim.world().today()) {
        const Date next = replay.sim.world().today() + 1;
        for (const Command& c : log.value().external_commands_on(next)) {
            REQUIRE(replay.sim.submit(c));
        }
        (void)replay.sim.tick();
    }
    CHECK(replay.sim.world().compute_hash() == original.sim.world().compute_hash());
    CHECK(replay.sim.world().event_state() == original.sim.world().event_state());
}

TEST_CASE("event journal: acknowledgement is scoped to the player and survives save and replay") {
    const auto start = [] {
        Setup s;  // kPlayer plays (GameSetup, E30-T03); kAi is an AI house without a journal
        REQUIRE(s.world.create_dynasty(StringId(12)) == DynastyId(2));
        REQUIRE(s.world.set_event_flag(Scope{ScopeKind::Realm, 0}, event_key("news")));
        return std::move(s.world);
    };
    Run original(start());
    (void)original.sim.tick();
    const auto rows =
        player_journal(original.sim.world(), kPlayer, {JournalKind::Notify, Urgency::Critical, true});
    REQUIRE(rows.size() == 1);
    CHECK(autopause_pending(original.sim.world()));
    CHECK(player_journal(original.sim.world(), kPlayer, {JournalKind::Rumor}).empty());
    CHECK(player_journal(original.sim.world(), kPlayer, {.urgency = Urgency::Info}).empty());
    CHECK(player_journal(original.sim.world(), kAi).empty());
    const std::uint32_t through = original.sim.world().event_state().meta.next_journal_seq - 1;
    CHECK(original.answer(Command{{}, cmd::AcknowledgeJournal{through}}) == Rejection::NotAuthorized);
    CHECK(original.answer(Command{DynastyId(2), cmd::AcknowledgeJournal{through}}) ==
          Rejection::NotAuthorized);
    CHECK(original.answer(Command{kPlayer, cmd::AcknowledgeJournal{through + 1}}) ==
          Rejection::InvalidArgument);
    CHECK(original.answer(Command{kPlayer, cmd::AcknowledgeJournal{through}}) == Rejection::None);
    CHECK(original.answer(Command{kPlayer, cmd::AcknowledgeJournal{through}}) == Rejection::None);
    const auto read_rows = player_journal(original.sim.world(), kPlayer);
    REQUIRE(read_rows.size() == 1);
    CHECK(read_rows[0].read());
    CHECK(player_journal(original.sim.world(), kPlayer, {.unread_only = true}).empty());
    CHECK_FALSE(autopause_pending(original.sim.world()));
    CHECK(original.answer(Command{kAi, cmd::AcknowledgeJournal{through}}) == Rejection::NotAuthorized);

    const auto saved = pat::test::load_state(pat::test::state_bytes(original.sim.world()));
    REQUIRE(saved.has_value());
    CHECK(saved.value().event_state().journal == original.sim.world().event_state().journal);
    CHECK(saved.value().compute_hash() == original.sim.world().compute_hash());

    const auto log = CommandLog::deserialize(original.sim.command_log().serialize());
    REQUIRE(log.has_value());
    CHECK(static_cast<std::uint16_t>(CommandType::AcknowledgeJournal) == 98);
    CHECK(to_string(CommandType::AcknowledgeJournal) == "AcknowledgeJournal");
    Run replay(start());
    while (replay.sim.world().today() < original.sim.world().today()) {
        const Date next = replay.sim.world().today() + 1;
        for (const Command& command : log.value().external_commands_on(next)) {
            REQUIRE(replay.sim.submit(command));
        }
        (void)replay.sim.tick();
    }
    CHECK(replay.sim.world().event_state().journal == original.sim.world().event_state().journal);
    CHECK(replay.sim.world().compute_hash() == original.sim.world().compute_hash());
}
