#include "pat/content/names_content.hpp"
#include "pat/game/event_option_view.hpp"
#include "pat/sim/command_log.hpp"
#include "pat/sim/economy/ledger.hpp"
#include "pat/sim/events/ai.hpp"
#include "pat/sim/events/dispatch.hpp"
#include "pat/sim/events/effects.hpp"
#include "pat/sim/events/event_systems.hpp"
#include "pat/sim/events/realm_effects.hpp"
#include "pat/sim/marriage_rules.hpp"
#include "pat/sim/simulation.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <memory>
#include <string_view>

#include "event_compile_fixture.hpp"
#include "ui_loc_fixture.hpp"
#include "world_fixture.hpp"

namespace {

using namespace pat::sim;
namespace ev = pat::sim::events;
using economy::AccountRef;

constexpr auto kStart = Date::from_ymd(1703, 1, 1);

struct Scenario {
    World world{kStart, 7};
    DynastyId house;
    CharacterId head;
    ev::Scope scope;
    ev::Catalog catalog = ev::Catalog::standard();

    explicit Scenario(economy::Kopecks initial_money = 5'000, Date today = kStart, bool is_crown = false)
        : world(today, 7) {
        REQUIRE(world.enable_dynasty_mode());
        house = world.create_dynasty(pat::core::StringId(1));
        CharacterInit init;
        init.dynasty = house;
        init.birth_date = Date::from_ymd(1663, 1, 1);
        head = world.create_character(init);
        REQUIRE(world.set_dynasty_head(house, head));
        REQUIRE(world.enable_economy(is_crown ? house : DynastyId{}));
        REQUIRE(world.set_initial_treasury(AccountRef::of(house), initial_money));
        world.add_honor(house, 22);
        scope = ev::Scope::make(ev::ScopeKind::Character, head.value());
    }

    ev::Instance instance(std::string_view id) const {
        ev::Instance row;
        row.event_key = ev::event_key(id);
        row.recipient = house;
        row.scope = scope;
        return row;
    }
};

const auto kOutcome = R"(
event "t.follow_up" {
    scope = character
    type = personal
    category = general
    on = on_birth
    option "ok" { }
}
)";

ev::EventSet compile(const ev::Catalog& catalog, std::string_view options, std::string_view fields = {}) {
    auto c = pat::event_fixture::compile_event_files(
        {{"events/tooltip_fixture.pd", pat::event_fixture::character_event(fields, options) + kOutcome}},
        {},
        catalog);
    INFO(c.all_errors());
    REQUIRE(c.ok());
    return std::move(*c.set);
}

}  // namespace

TEST_CASE("event option tooltip: private AI requirements are generic outside developer mode") {
    Scenario fixture;
    REQUIRE(fixture.world.enable_ai(ai::Difficulty::Realistic, 0));
    ai::Agent agent;
    agent.dynasty = fixture.house;
    agent.due = kStart;
    REQUIRE(fixture.world.set_ai_agent(agent));
    ai::Goal goal;
    goal.dynasty = fixture.house;
    goal.goal = ai::GoalKind::GainOffice;
    goal.flags = ai::kGoalCurrent;
    goal.utility = 271;
    goal.held_since = kStart;
    REQUIRE(fixture.world.set_ai_goal(goal));
    const auto set = compile(fixture.catalog, R"(
        option "goal" { trigger { dynasty = { has_ai_goal = prepare_plot } } }
        option "utility" { trigger { dynasty = { ai_goal_utility.gain_office >= 913 } } }
        option "tier" { trigger { dynasty = { ai_tier = 1 } } }
        option "agent" { trigger { dynasty = { is_ai_agent = no } } }
    )");
    // Authored events have at most four options. Exercise all seven private conditions.
    const auto more = compile(fixture.catalog, R"(
        option "attention" { trigger { dynasty = { ai_attention >= 99 } } }
        option "commitment" { trigger { dynasty = { ai_committed_to = prepare_plot } } }
        option "negated" { trigger { dynasty = { not = { has_ai_goal = gain_office } } } }
    )");
    const auto row = fixture.instance("t.ev");
    const auto env = ev::DispatchConfig{}.trigger_env(fixture.world);
    const auto& loc = pat::test::ui_localizer();
    for (std::size_t i = 0; i < 7; ++i) {
        CAPTURE(i);
        const auto ordinary =
            pat::game::explain_option(loc, env, fixture.catalog, i < 4 ? set : more, row, i % 4);
        REQUIRE(ordinary);
        CHECK_FALSE(ordinary->available);
        CHECK(ordinary->unavailable_reason == loc.format("tooltip.event.unavailable"));
        REQUIRE(ordinary->consequences.lines.size() == 1);
        CHECK(ordinary->consequences.lines.front() == ordinary->unavailable_reason);
        CHECK(ordinary->consequences.terms.empty());
    }
    pat::game::EventOptionNames developer;
    developer.developer_mode = true;
    const auto dev_goal = pat::game::explain_option(loc, env, fixture.catalog, set, row, 0, developer);
    const auto dev_utility = pat::game::explain_option(loc, env, fixture.catalog, set, row, 1, developer);
    REQUIRE(dev_goal);
    REQUIRE(dev_utility);
    CHECK(dev_goal->unavailable_reason == "Требуется: цель ИИ рода «Подготовить заговор»");
    CHECK(dev_utility->unavailable_reason ==
          "Требуется: полезность цели ИИ «Получить должность» не менее 913 (сейчас 271)");
}

TEST_CASE("event option tooltip: public AI labels are localized and internal effects require dev") {
    Scenario fixture;
    REQUIRE(fixture.world.enable_ai(ai::Difficulty::Realistic, 0));
    ai::Agent agent;
    agent.dynasty = fixture.house;
    agent.due = kStart;
    REQUIRE(fixture.world.set_ai_agent(agent));
    const auto body = pat::event_fixture::character_event({}, R"(
        option "archetype" { trigger { dynasty = { has_ai_archetype = loyalist } } }
        option "effects" { effect { dynasty = {
            set_ai_tier = { tier = 1 days = 90 }
            add_ai_goal_bias = { goal = prepare_plot value = 200 days = 180 }
            set_ai_archetype = loyalist
        } } }
    )") + R"(
        event "t.realm" {
            scope = realm type = imperial category = general on = monthly_pulse
            option "difficulty" { trigger { ai_difficulty >= 3 } }
            option "proposals" { trigger { ai_may_propose_to_player = yes } }
        }
    )";
    const auto compiled =
        pat::event_fixture::compile_event_files({{"events/ai_tooltip.pd", body}}, {}, fixture.catalog);
    INFO(compiled.all_errors());
    REQUIRE(compiled.ok());
    const auto& set = *compiled.set;
    MarriageRules marriage;
    marriage.matchmaker.ai_may_propose_to_player = false;
    auto env = ev::DispatchConfig{}.trigger_env(fixture.world);
    env.marriage = &marriage;
    const auto row = fixture.instance("t.ev");
    auto realm = fixture.instance("t.realm");
    realm.scope = ev::Scope::make(ev::ScopeKind::Realm, 0);
    auto loc = pat::test::load_alpha_localizer();
    pat::game::EventOptionNames developer;
    developer.developer_mode = true;
    for (const auto* language : {"ru", "en"}) {
        CAPTURE(language);
        const std::string_view languages[]{language, "ru"};
        loc.set_chain(languages);
        const auto archetype = pat::game::explain_option(loc, env, fixture.catalog, set, row, 0);
        const auto difficulty = pat::game::explain_option(loc, env, fixture.catalog, set, realm, 0);
        const auto proposals = pat::game::explain_option(loc, env, fixture.catalog, set, realm, 1);
        const auto ordinary = pat::game::explain_option(loc, env, fixture.catalog, set, row, 1);
        const auto dev = pat::game::explain_option(loc, env, fixture.catalog, set, row, 1, developer);
        REQUIRE(archetype);
        REQUIRE(difficulty);
        REQUIRE(proposals);
        REQUIRE(ordinary);
        REQUIRE(dev);
        CHECK(archetype->unavailable_reason ==
              loc.format("tooltip.trigger.has_ai_archetype.fail",
                         {pat::loc::Arg("archetype", loc.format("ai.archetype.loyalist"))}));
        CHECK(difficulty->unavailable_reason ==
              loc.format(
                  "tooltip.trigger.ai_difficulty.fail",
                  {pat::loc::Arg("need",
                                 loc.format("tooltip.cmp.ge",
                                            {pat::loc::Arg("value", loc.format("ai.difficulty.ruthless"))})),
                   pat::loc::Arg("have", loc.format("ai.difficulty.realistic"))}));
        CHECK(proposals->unavailable_reason == loc.format("tooltip.trigger.ai_may_propose_to_player.fail"));
        REQUIRE(ordinary->consequences.terms.size() == 1);
        CHECK(ordinary->consequences.terms[0].label ==
              loc.format("tooltip.effect.set_ai_archetype",
                         {pat::loc::Arg("archetype", loc.format("ai.archetype.loyalist"))}));
        REQUIRE(dev->consequences.terms.size() == 3);
        CHECK(dev->consequences.terms[1].label.find(loc.format("ai.goal.prepare_plot")) != std::string::npos);
        CHECK(dev->consequences.terms[1].label.find("prepare_plot") == std::string::npos);
        CHECK(dev->consequences.terms[1].label.find("[[") == std::string::npos);
    }
}

TEST_CASE("event option tooltip: AI weights with private inputs require developer mode") {
    Scenario fixture;
    const auto set = compile(fixture.catalog, R"(
        option "public" { ai_chance = 13 }
        option "private_predicate" { ai_chance = {
            base = 10
            if = { limit = { dynasty = { is_ai_agent = yes } } add = 5 }
        } }
        option "private_value" { ai_chance = { base = 10 add = dynasty.ai_attention } }
    )");
    const auto row = fixture.instance("t.ev");
    const auto env = ev::DispatchConfig{}.trigger_env(fixture.world);
    const auto& loc = pat::test::ui_localizer();
    pat::game::EventOptionNames developer;
    developer.developer_mode = true;
    for (std::size_t i = 0; i < 3; ++i) {
        CAPTURE(i);
        const auto ordinary = pat::game::explain_option(loc, env, fixture.catalog, set, row, i);
        const auto dev = pat::game::explain_option(loc, env, fixture.catalog, set, row, i, developer);
        REQUIRE(ordinary);
        REQUIRE(dev);
        REQUIRE(dev->consequences.terms.size() == 1);
        CHECK(dev->consequences.terms[0].label == loc.format("tooltip.event.ai_weight"));
        if (i == 0) {
            REQUIRE(ordinary->consequences.terms.size() == 1);
            CHECK(ordinary->consequences.terms[0].value == dev->consequences.terms[0].value);
        } else {
            CHECK(ordinary->consequences.terms.empty());
        }
    }
}

TEST_CASE("event option tooltip: event-level formulas hide private AI inputs outside developer mode") {
    Scenario fixture;
    REQUIRE(fixture.world.enable_ai(ai::Difficulty::Realistic, 0));
    ai::Agent agent;
    agent.dynasty = fixture.house;
    agent.due = kStart;
    agent.ap = 37;
    REQUIRE(fixture.world.set_ai_agent(agent));
    struct Formula {
        std::string_view id, fields, label;
        bool private_input;
    };
    const Formula formulas[]{
        {"t.public_weight",
         R"(weight = { base = 10 if = { limit = { age > 30 } add = 5 } })",
         "tooltip.event.pool_weight",
         false},
        {"t.private_weight_value",
         R"(weight = { base = 10 add = dynasty.ai_attention })",
         "tooltip.event.pool_weight",
         true},
        {"t.private_weight_predicate",
         R"(weight = { base = 10 if = { limit = { dynasty = { is_ai_agent = yes } } add = 5 } })",
         "tooltip.event.pool_weight",
         true},
        {"t.public_chance",
         R"(chance = { base = 10 if = { limit = { age > 30 } add = 5 } })",
         "tooltip.event.firing_chance",
         false},
        {"t.private_chance_value",
         R"(chance = { base = 10 add = dynasty.ai_attention })",
         "tooltip.event.firing_chance",
         true},
        {"t.private_chance_predicate",
         R"(chance = { base = 10 if = { limit = { dynasty = { is_ai_agent = yes } } add = 5 } })",
         "tooltip.event.firing_chance",
         true},
        {"t.public_mtth",
         R"(mean_time_to_happen = { months = 6 modifier = { factor = 0.5 trigger = { age > 30 } } })",
         "tooltip.event.pulse.monthly",
         false},
        {"t.private_mtth",
         R"(mean_time_to_happen = { months = 6 modifier = { factor = 0.5 trigger = { dynasty = { has_ai_goal = gain_office } } } })",
         "tooltip.event.pulse.monthly",
         true},
    };
    std::string body;
    for (const auto& formula : formulas)
        body += pat::event_fixture::character_event(formula.fields, R"(option "ok" { })", formula.id);
    const auto compiled = pat::event_fixture::compile_event_files(
        {{"events/private_formula_tooltip.pd", body}}, {}, fixture.catalog);
    INFO(compiled.all_errors());
    REQUIRE(compiled.ok());
    const auto env = ev::DispatchConfig{}.trigger_env(fixture.world);
    const auto& loc = pat::test::ui_localizer();
    pat::game::EventOptionNames developer;
    developer.developer_mode = true;
    for (const auto& formula : formulas) {
        CAPTURE(formula.id);
        const auto row = fixture.instance(formula.id);
        const auto ordinary = pat::game::explain_option(loc, env, fixture.catalog, *compiled.set, row, 0);
        const auto dev =
            pat::game::explain_option(loc, env, fixture.catalog, *compiled.set, row, 0, developer);
        REQUIRE(ordinary);
        REQUIRE(dev);
        REQUIRE(dev->consequences.terms.size() == 1);
        CHECK(dev->consequences.terms.front().label == loc.format(formula.label));
        if (formula.private_input) {
            CHECK(ordinary->consequences.terms.empty());
        } else {
            REQUIRE(ordinary->consequences.terms.size() == 1);
            CHECK(ordinary->consequences.terms.front().label == dev->consequences.terms.front().label);
            CHECK(ordinary->consequences.terms.front().value == dev->consequences.terms.front().value);
            CHECK(ordinary->consequences.terms.front().terms.size() ==
                  dev->consequences.terms.front().terms.size());
        }
    }
}

TEST_CASE("event option tooltip: a required court office is named only for a specific type") {
    Scenario fixture;
    const auto body = pat::event_fixture::character_event({}, R"(
        option "any" { trigger { has_office = yes } }
        option "named" { trigger { has_office = orderly } }
    )");
    const auto compiled =
        pat::event_fixture::compile_event_files({{"events/office.pd", body}}, {}, fixture.catalog, true);
    INFO(compiled.all_errors());
    REQUIRE(compiled.ok());
    const auto& loc = pat::test::ui_localizer();
    const auto row = fixture.instance("t.ev");
    const auto env = ev::DispatchConfig{}.trigger_env(fixture.world);
    const auto any = pat::game::explain_option(loc, env, fixture.catalog, *compiled.set, row, 0);
    const auto named = pat::game::explain_option(loc, env, fixture.catalog, *compiled.set, row, 1);
    REQUIRE(any);
    REQUIRE(named);
    CHECK(any->unavailable_reason == "Требуется: занимать должность");
    CHECK(named->unavailable_reason == "Требуется: занимать должность «Денщик»");
}

TEST_CASE("event option tooltip: gifts render kopecks and influence hundredths in the selected unit") {
    Scenario fixture;
    const auto set = compile(fixture.catalog, R"(
        option "gifts" {
            text = "tooltip.event.consequences"
            effect = { dynasty = {
                gift_to_member = { recipient = root pay = money amount = 1250 }
                gift_to_member = { recipient = root pay = influence amount = 1250 }
            } }
        }
    )");
    const auto& loc = pat::test::ui_localizer();
    const auto row = fixture.instance("t.ev");
    const ev::DispatchConfig config;
    const auto env = config.trigger_env(fixture.world);
    const auto tooltip = pat::game::explain_option(loc, env, fixture.catalog, set, row, 0);
    REQUIRE(tooltip);
    const auto& terms = tooltip->consequences.terms;
    REQUIRE(terms.size() == 2);
    CHECK(terms[0].label.ends_with("12,50 ₽ (деньги)"));
    CHECK(terms[1].label.ends_with("12,5 (влияние)"));
}

TEST_CASE("event option tooltip: stable consequences agree with issued commands and timer") {
    Scenario fixture;
    const auto set = compile(fixture.catalog, R"(
        option "pay" {
            text = "tooltip.event.consequences"
            effect = {
                if = {
                    limit = { age >= 30 }
                    dynasty = { change_honor = -5.9  pay = 12.50 }
                }
                else = { dynasty = { change_honor = 10 } }
                hidden_effect = { set_flag = hidden }
                trigger_event = { id = t.follow_up  months = 2 }
            }
        }
    )");
    const auto& loc = pat::test::ui_localizer();
    const auto row = fixture.instance("t.ev");
    const ev::DispatchConfig config;
    const ev::TriggerEnv env = config.trigger_env(fixture.world);
    const auto before = fixture.world.compute_hash().total;
    const auto tooltip = pat::game::explain_option(loc, env, fixture.catalog, set, row, 0);
    REQUIRE(tooltip);
    CHECK(tooltip->available);
    CHECK(tooltip->detail == "−12,50 ₽");
    const auto& explanation = tooltip->consequences;
    CHECK(explanation.label == "Последствия выбора");
    REQUIRE(explanation.terms.size() == 3);
    CHECK(explanation.terms[0].label == "Честь рода −5");
    CHECK(explanation.terms[1].label == "Казна рода: −12,50 ₽");
    CHECK(explanation.terms[2].label == "Запустится событие «t.follow_up» через 60 дней");
    CHECK(fixture.world.compute_hash().total == before);

    const auto& event = *set.find(row.event_key);
    ev::WorldVmHost host(fixture.world, fixture.catalog, env);
    ev::RunOptions options;
    options.kind = ev::Kind::Effect;
    options.root = row.scope;
    ev::Vm vm;
    const auto run = vm.run(*event.options[0].effect, host, options);
    REQUIRE(run.ok);
    ev::EffectEnv effect_env;
    effect_env.triggers = env;
    std::vector<Command> cmds;
    REQUIRE(ev::effects_to_commands(effect_env, run.commands, cmds) == 2);
    for (const Command& command : cmds) {
        REQUIRE(validate(fixture.world, command));
        apply(fixture.world, command);
    }
    CHECK(fixture.world.dynasties().honor[fixture.house.index()] == 17);
    CHECK(fixture.world.treasury(AccountRef::of(fixture.house)) == 3'750);
    ev::StateOpContext context;
    context.world = &fixture.world;
    context.set = &set;
    context.event = &event;
    ev::StateOpReport report;
    apply_state_ops(context, run.state_ops, report);
    REQUIRE(fixture.world.event_state().timers.size() == 1);
    CHECK(fixture.world.event_state().timers.front().due == kStart + 60);
}

TEST_CASE("event option tooltip: the relevant failed leaf and the MTTH breakdown use current values") {
    Scenario fixture;
    const auto set =
        compile(fixture.catalog,
                R"(
        option "conditional" {
            text = "tooltip.event.consequences"
            trigger = {
                or = { age < 20  age > 30 }
                dynasty = { honor >= 30 }
            }
            effect = { dynasty = { change_honor = 1 } }
        }
        option "negated" {
            text = "tooltip.event.consequences"
            trigger = { not = { age > 30 } }
        }
        option "hidden" {
            text = "tooltip.event.consequences"
            show_if = { age < 20 }
        }
    )",
                R"(mean_time_to_happen = { months = 6 modifier = { factor = 0.5 trigger = { age > 30 } } })");
    const auto& loc = pat::test::ui_localizer();
    const auto row = fixture.instance("t.ev");
    const auto env = ev::DispatchConfig{}.trigger_env(fixture.world);
    const auto before = fixture.world.compute_hash().total;
    const auto blocked = pat::game::explain_option(loc, env, fixture.catalog, set, row, 0);
    REQUIRE(blocked);
    CHECK_FALSE(blocked->available);
    CHECK(blocked->unavailable_reason == "Требуется: честь рода не менее 30 (сейчас 22)");
    REQUIRE(blocked->consequences.terms.size() == 2);
    const auto& mtth = blocked->consequences.terms[1];
    CHECK(mtth.label == "Вероятность за месяц");
    CHECK(mtth.value == "33,3334 %");
    CHECK(mtth.note == "Базовый интервал: 180 дней");
    REQUIRE(mtth.terms.size() == 2);
    CHECK(mtth.terms[0].value == "+16,6667 %");
    CHECK(mtth.terms[1].value == "+16,6667 %");

    const auto negated = pat::game::explain_option(loc, env, fixture.catalog, set, row, 1);
    REQUIRE(negated);
    CHECK_FALSE(negated->available);
    CHECK(negated->unavailable_reason == "Требуется: возраст не более 30 (сейчас 40)");
    CHECK_FALSE(pat::game::explain_option(loc, env, fixture.catalog, set, row, 2));
    CHECK(fixture.world.compute_hash().total == before);
}

TEST_CASE("event option tooltip: random-list weights and mutually exclusive payments") {
    Scenario fixture{5'000, kStart - 1};
    auto set = std::make_shared<const ev::EventSet>(compile(fixture.catalog, R"(
        option "funded" {
            text = "tooltip.event.consequences"
            effect = { dynasty = {
                random_list = {
                    30 = { receive = 50  pay = 100 }
                    35 = { modifier = { factor = 2 trigger = { honor > 20 } }  pay = 50 }
                    0 = { pay = 9999 }
                }
            } }
        }
        option "unfunded" {
            text = "tooltip.event.consequences"
            effect = { dynasty = {
                random_list = {
                    30 = { pay = 90 }
                    70 = { receive = 100  pay = 60 }
                }
            } }
        }
    )"));
    pat::test::start_game(fixture.world, fixture.house);
    Simulation simulation(std::move(fixture.world));
    REQUIRE(install_event_systems(simulation, set, fixture.catalog));
    (void)simulation.tick();
    const World& world = simulation.world();
    REQUIRE(world.event_state().queue.size() == 1);
    const auto row = world.event_state().queue.front();
    CHECK(row.avail_mask == 1);
    const auto env = ev::DispatchConfig{}.trigger_env(world);
    const auto before = world.compute_hash().total;
    const auto& loc = pat::test::ui_localizer();
    const auto funded = pat::game::explain_option(loc, env, fixture.catalog, *set, row, 0);
    REQUIRE(funded);
    CHECK(funded->available);
    REQUIRE(funded->consequences.terms.size() == 1);
    const auto& branches = funded->consequences.terms.front().terms;
    REQUIRE(branches.size() == 2);
    CHECK(branches[0].label == "С вероятностью 30 %");
    CHECK(branches[1].label == "С вероятностью 70 %");
    REQUIRE(branches[0].terms.size() == 2);
    CHECK(branches[0].terms[0].label == "Казна рода: +50 ₽");
    CHECK(branches[0].terms[1].label == "Казна рода: −100 ₽");
    CHECK(funded->detail.empty());

    const auto unfunded = pat::game::explain_option(loc, env, fixture.catalog, *set, row, 1);
    REQUIRE(unfunded);
    CHECK_FALSE(unfunded->available);
    CHECK(unfunded->unavailable_reason == "Не хватает 40 ₽");
    CHECK(world.compute_hash().total == before);

    REQUIRE(simulation.submit(Command{fixture.house, cmd::ChooseEventOption{row.instance, 0}}));
    (void)simulation.tick();
    (void)simulation.tick();
    std::vector<economy::Kopecks> applied;
    for (const auto& entry : simulation.command_log().entries()) {
        if (const auto* money = std::get_if<cmd::PostEventMoney>(&entry.command.payload)) {
            REQUIRE(entry.accepted());
            applied.push_back(money->ledger == economy::LedgerCode::EventIncome ? money->amount_kop
                                                                                : -money->amount_kop);
        }
    }
    const std::vector<economy::Kopecks> first{5'000, -10'000};
    const std::vector<economy::Kopecks> second{-5'000};
    CHECK((applied == first || applied == second));
    CHECK(world.treasury(AccountRef::of(fixture.house)) == 0);
}

TEST_CASE("event option tooltip: a scope saved only in a random branch does not hard-block payment") {
    Scenario fixture{0};
    const auto set = compile(fixture.catalog, R"(
        option "uncertain" {
            text = "tooltip.event.consequences"
            effect = {
                random = { chance = 50  dynasty = { save_scope_as = picked } }
                scope.picked = { pay = 100 }
            }
        }
    )");
    const auto row = fixture.instance("t.ev");
    const auto env = ev::DispatchConfig{}.trigger_env(fixture.world);
    const auto tooltip =
        pat::game::explain_option(pat::test::ui_localizer(), env, fixture.catalog, set, row, 0);
    REQUIRE(tooltip);
    CHECK(tooltip->available);
    CHECK(tooltip->detail.empty());
    CHECK(tooltip->consequences.terms.empty());
    REQUIRE(tooltip->consequences.lines.size() == 1);
    CHECK(tooltip->consequences.lines.front() == "Часть последствий зависит от случайно выбранной цели");

    ev::Vm vm;
    ev::WorldVmHost host(fixture.world, fixture.catalog, env);
    const auto& option = set.find(row.event_key)->options[0];
    CHECK(ev::option_payment_shortfall(env, set.settings, vm, host, *option.effect, row.scope, {}) == 0);
}

TEST_CASE("event option tooltip: payment checks use the crown's resolved account") {
    Scenario fixture{5'000, kStart, true};
    const auto other = fixture.world.create_dynasty(pat::core::StringId(2));
    REQUIRE(fixture.world.set_initial_treasury(AccountRef::of(other), 5'000));
    const auto pay = [](DynastyId house, economy::Kopecks amount) -> Command {
        return {DynastyId{}, cmd::PostEventMoney{house, amount, economy::LedgerCode::EventExpense}};
    };
    const Command receive{DynastyId{}, cmd::PostEventMoney{other, 2'000, economy::LedgerCode::EventIncome}};
    const std::vector<Command> funded{
        pay(other, 2'000), pay(fixture.house, 6'000), pay(fixture.house, 6'000)};
    const std::vector<Command> unfunded{receive, pay(fixture.house, 6'000)};
    CHECK(ev::payment_shortfall(fixture.world, fixture.house, funded) == 0);
    CHECK(ev::payment_shortfall(fixture.world, fixture.house, unfunded) == 3'000);
}

TEST_CASE("event option tooltip: Russian catalog templates and English AI templates are complete") {
    const auto loc = pat::test::load_alpha_localizer();
    const auto catalog = ev::Catalog::standard();
    for (const auto& entry : catalog.entries()) {
        CAPTURE(entry.name);
        const bool ai_entry =
            (entry.code >= ev::kTrigHasAiArchetype && entry.code <= ev::kTrigAiMayProposeToPlayer) ||
            (entry.code >= ev::kEffSetAiTier && entry.code <= ev::kEffSetAiArchetype);
        switch (entry.space) {
            case ev::NameSpace::Predicate:
                CHECK(loc.contains("ru", ev::tooltip_not_key(entry)));
                if (ai_entry)
                    CHECK(loc.contains("en", ev::tooltip_not_key(entry)));
                [[fallthrough]];
            case ev::NameSpace::Value:
                CHECK(loc.contains("ru", ev::tooltip_fail_key(entry)));
                if (ai_entry)
                    CHECK(loc.contains("en", ev::tooltip_fail_key(entry)));
                [[fallthrough]];
            case ev::NameSpace::Effect:
            case ev::NameSpace::StateOp:
                CHECK(loc.contains("ru", ev::tooltip_key(entry)));
                if (ai_entry)
                    CHECK(loc.contains("en", ev::tooltip_key(entry)));
                break;
            default:
                break;
        }
    }
}

TEST_CASE("event text: bridge reuses authored person keys and binds saved scopes without mutating world") {
    const pat::data::DirectorySource source(PATRIARCH_DATA_DIR);
    auto loaded = pat::data::load_content(source, pat::data::content_schemas());
    REQUIRE(loaded.ok());
    auto pools = pat::content::build_name_pools(loaded.registry);
    REQUIRE(pools.has_value());
    const auto id = [&](std::string_view name) {
        const auto found = loaded.registry.ids().find(name);
        REQUIRE(found.has_value());
        return *found;
    };
    World world{kStart, 7};
    REQUIRE(world.enable_dynasty_mode());
    const auto house = world.create_dynasty(id("menshikov"));
    CharacterInit father_init;
    father_init.dynasty = house;
    father_init.name = id("petr");
    father_init.birth_date = Date::from_ymd(1640, 1, 1);
    const auto father = world.create_character(father_init);
    CharacterInit child;
    child.dynasty = house;
    child.father = father;
    child.name = id("ivan");
    child.birth_date = Date::from_ymd(1670, 1, 1);
    const auto actor = world.create_character(child);
    child.name = id("anna");
    child.sex = Sex::Female;
    const auto sister = world.create_character(child);
    const auto resolve = [&](ev::Scope scope) {
        return pat::game::event_entity(world, loaded.registry, pools.value(), scope);
    };
    ev::EventDef event;
    event.saved_names = {"sister"};
    ev::Instance instance;
    instance.scope = ev::Scope::make(ev::ScopeKind::Character, actor.value());
    instance.saved_count = 1;
    instance.saved[0] = {ev::saved_name_key("sister"),
                         ev::Scope::make(ev::ScopeKind::Character, sister.value())};
    const auto before = world.compute_hash().total;
    const auto args = pat::game::event_text_args(event, instance, resolve, instance.saved[0].scope);
    // Use real forms through Localizer, the same provider as the event option path.
    pat::data::MemorySource extra("event texts");
    extra.add("loc/ru/test.pd", R"(format_version = 1
bridge = "{actor:case(dat)}; {sister:case(dat)}; {speaker:sex(он|она)}"
)");
    const pat::data::ContentSource* roots[]{&source, &extra};
    auto localized = pat::loc::load_localization(roots);
    REQUIRE(localized.ok());
    CHECK(localized.localizer.format("bridge", std::span(args.data(), args.size())) ==
          "Ивану Петровичу Меншикову; Анне Петровне Меншиковой; она");
    CHECK(world.compute_hash().total == before);
}
