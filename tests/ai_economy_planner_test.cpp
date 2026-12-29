#include "pat/sim/ai/budget.hpp"
#include "pat/sim/ai/command_sink.hpp"
#include "pat/sim/ai/court_planner.hpp"
#include "pat/sim/ai/economy_planner.hpp"
#include "pat/sim/court/ai.hpp"
#include "pat/sim/court_rules.hpp"
#include "pat/sim/economy/construction.hpp"
#include "pat/sim/economy/forecast.hpp"
#include "pat/sim/economy/loans.hpp"
#include "pat/sim/economy/policy.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "ai_fixture.hpp"
#include "economy_fixture.hpp"

namespace {
using namespace pat::sim;
using pat::core::Fixed32;
namespace runtime = pat::sim::ai::runtime;
constexpr DynastyId kHouse(1);
constexpr ProvinceId kProvince(1);
constexpr economy::Kopecks kMonthlyCost = 20'000;

struct Scene : pat::test::dynasty_ai::Fixture {
    economy::EconomyRules economy = pat::test::frozen_admin_rules();

    explicit Scene(economy::Kopecks treasury = 70'000) {
        // Two legal projects with different returns; neither depends on proposed balance prices.
        economy.buildings.count = 2;
        auto& mill = economy.buildings.defs[0];
        mill.cost_kop = 40'000;
        mill.build_days = 30;
        auto& improved = economy.buildings.defs[1];
        improved = mill;
        improved.slot = 4;
        improved.cost_kop = 50'000;
        improved.output_permille[economy::kGrainGood] = 2000;
        economy::bind_policy_levels(world, economy);
        REQUIRE(world.set_dynasty_tax_policy(kHouse, 3));
        prepare(kProvince);
        REQUIRE(world.set_initial_treasury(economy::AccountRef::of(kHouse), treasury));
        REQUIRE(world.post_money(economy::AccountRef::of(kHouse),
                                 economy::LedgerCode::HoldingIncome,
                                 kMonthlyCost) == kMonthlyCost);
        REQUIRE(world.post_money(economy::AccountRef::of(kHouse),
                                 economy::LedgerCode::CourtUpkeep,
                                 -kMonthlyCost) == -kMonthlyCost);
        for (auto& level : rules.difficulty)
            level.noise_pm = 0;
        REQUIRE(world.enable_ai(ai::Difficulty::Realistic, 0));
        ai::Agent agent;
        agent.dynasty = kHouse;
        agent.mode = HouseAiMode::Agent;
        agent.base_tier = agent.tier = 1;
        agent.due = world.today();
        REQUIRE(world.set_ai_agent(agent));
    }

    void prepare(ProvinceId province) {
        world.set_province_development(province, 4);
        REQUIRE(world.set_group_size(province, economy::Group::Peasants, 8000));
        auto columns = world.economy_columns_mut();
        columns.slots_total[province.value()] = 3;
        columns.capacity[province.value() * economy::kMaxGoods + economy::kGrainGood] =
            Fixed32::from_int(200);
        columns.control[province.value()] = Fixed32::from_int(70);
        for (std::size_t group = 0; group < economy::kGroupCount; ++group)
            columns.mood[province.value() * economy::kGroupCount + group] = Fixed32::from_int(50);
    }

    CommandContent content() const { return {.economy = &economy, .ai = &rules}; }
};

struct Pass {
    CommandContent content;
    ai::AiView view;
    WorkBudget budget;
    runtime::DecisionLogWriter log;
    runtime::TickReservations reservations;
    std::vector<Command> commands;
    runtime::CommandSink sink;
    runtime::PassContext context;

    explicit Pass(const Scene& scene, std::uint64_t quota = 100'000, std::uint16_t allowance = ai::kMaxAp)
        : content(scene.content()), view(scene.world, kHouse, scene.rules, nullptr, nullptr, &content),
          log(budget, scene.rules.budget),
          sink(scene.world, kHouse, content, reservations, commands, log, allowance),
          context{view, scene.rules, budget, sink, log} {
        budget.reset(quota);
        context.goal_ap = allowance;
    }
};

std::vector<ai::EstateChoice> builds(const ai::AiView& view) {
    auto choices = view.estate_choices(view.goal_facts());
    std::erase_if(choices, [](const auto& choice) {
        return !std::holds_alternative<cmd::StartConstruction>(choice.order);
    });
    return choices;
}

economy::TreasuryForecast forecast(const Scene& scene) {
    const economy::StaticPriceSource prices(scene.economy.production);
    return economy::forecast_treasury(
        scene.world, scene.economy, prices, {}, economy::AccountRef::of(kHouse));
}

std::vector<ai::EstateChoice> financing(const ai::AiView& view) {
    auto choices = view.estate_choices(view.goal_facts());
    std::erase_if(choices, [](const auto& choice) {
        return !std::holds_alternative<cmd::TakeLoan>(choice.order) &&
               !std::holds_alternative<cmd::RepayLoan>(choice.order);
    });
    return choices;
}

struct Result {
    std::vector<Command> commands;
    std::vector<ai::LogEntry> log;
    std::uint64_t wu = 0;
    bool operator==(const Result&) const = default;
};

Result run(const Scene& scene, bool cached) {
    Pass pass(scene);
    runtime::PlannerRegistry planners;
    REQUIRE(planners.add(std::make_unique<runtime::EconomyPlanner>(cached)));
    runtime::DynastyAgent agent(std::move(planners));
    runtime::Knowledge knowledge;
    runtime::PlanFrame frame;
    frame.started = scene.world.today();
    const auto hash = scene.world.compute_hash();
    agent.perceive(pass.context, knowledge);
    REQUIRE(agent.survey(pass.context, knowledge, frame) == runtime::StepResult::Done);
    runtime::GoalSet goals;
    agent.deliberate(pass.context, knowledge, goals);
    CHECK(std::ranges::any_of(goals, [](const auto& goal) { return goal.goal == ai::GoalKind::GrowWealth; }));
    CHECK(agent.act(pass.context, goals, frame) == runtime::StepResult::Done);
    agent.explain(pass.context, frame);
    CHECK(scene.world.compute_hash() == hash);
    return {pass.commands, {pass.log.entries().begin(), pass.log.entries().end()}, pass.budget.used()};
}
}  // namespace

TEST_CASE("ai economy: one profitable project per province uses the shared payback quote") {
    Scene scene;
    const auto second = scene.world.create_province({}, kHouse, Fixed32::from_int(100));
    REQUIRE(second.valid());
    scene.prepare(second);
    Pass pass(scene);
    const auto facts = pass.view.goal_facts();
    CHECK(facts.treasury == 70'000);
    CHECK(facts.monthly_cost == kMonthlyCost);
    CHECK_FALSE(pass.view.administrator_order());
    CHECK(scene.world.economy().quotas.size() == 0);
    const economy::StaticPriceSource prices(scene.economy.production);
    CHECK(economy::forecast_treasury(scene.world, scene.economy, prices, {}, economy::AccountRef::of(kHouse))
              .monthly_net >= 0);
    const auto hash = scene.world.compute_hash();
    const auto choices = builds(pass.view);
    REQUIRE(choices.size() == 2);
    const auto baseline = economy::construction_payback(scene.world, scene.economy, kProvince, 1);
    const auto best = economy::construction_payback(scene.world, scene.economy, kProvince, 4);
    REQUIRE(best.monthly_gain_kop > 0);
    REQUIRE(best.months < baseline.months);
    for (std::size_t index = 0; index < choices.size(); ++index) {
        const auto province = index == 0 ? kProvince : second;
        const auto& choice = choices[index];
        CHECK(choice.order == CommandPayload(cmd::StartConstruction{province, 4}));
        CHECK(choice.assessment.object == ai::object_key(ai::ObjKind::Province, province.value()));
        CHECK(choice.goal == ai::GoalKind::GrowWealth);
        CHECK(choice.months == best.months);
        CHECK(choice.monthly_gain == best.monthly_gain_kop);
        CHECK(choice.payment == 50'000);
        CHECK(choice.reserve >= kMonthlyCost);
        CHECK(facts.treasury - choice.payment >= choice.reserve);
        CHECK(choice.assessment.cost.loss == 0);
        CHECK(validate(scene.world, Command{kHouse, choice.order}, scene.content(), CommandSource::Internal));
    }
    CHECK(builds(pass.view)[0].order == choices[0].order);
    CHECK(scene.world.compute_hash() == hash);
}

TEST_CASE("ai economy: cached and direct DynastyAgent passes issue identical commands and receipts") {
    Scene scene;
    const auto cached = run(scene, true);
    const auto direct = run(scene, false);
    CHECK(cached == direct);
    CHECK(run(scene, true) == cached);
    REQUIRE(cached.commands.size() == 1);
    CHECK(cached.commands[0] == Command{kHouse, cmd::StartConstruction{kProvince, 4}});
    const auto detail = std::ranges::find(cached.log, std::uint16_t{250}, &ai::LogEntry::reason);
    REQUIRE(detail != cached.log.end());
    CHECK(detail->object == ai::object_key(ai::ObjKind::Province, kProvince.value()));
    const auto estimate = economy::construction_payback(scene.world, scene.economy, kProvince, 4);
    CHECK(std::ranges::find(detail->top, ai::TopTerm{19111, 50'000}) != detail->top.end());
    CHECK(std::ranges::find(detail->top,
                            ai::TopTerm{19112, static_cast<std::int32_t>(estimate.monthly_gain_kop)}) !=
          detail->top.end());
    CHECK(std::ranges::find(detail->top, ai::TopTerm{19113, estimate.months}) != detail->top.end());
    std::uint64_t receipted = 0;
    for (const auto& entry : cached.log)
        receipted += entry.wu;
    CHECK(receipted == cached.wu);
}

TEST_CASE("ai economy: construction excludes full, illegal, unprofitable and unaffordable sites") {
    Scene scene;
    SUBCASE("no free slot") {
        scene.world.economy_columns_mut().slots_total[kProvince.value()] = 0;
    }
    SUBCASE("requirements reject both projects") {
        for (int index = 0; index < scene.economy.buildings.count; ++index)
            scene.economy.buildings.defs[static_cast<std::size_t>(index)].min_development = 10;
    }
    SUBCASE("no positive net income") {
        scene.world.economy_columns_mut()
            .capacity[kProvince.value() * economy::kMaxGoods + economy::kGrainGood] = {};
    }
    SUBCASE("construction would consume the monthly reserve") {
        scene.economy.buildings.defs[0].cost_kop = 60'000;
        scene.economy.buildings.defs[1].cost_kop = 65'000;
    }
    Pass pass(scene);
    CHECK(builds(pass.view).empty());
    runtime::EconomyPlanner planner;
    auto facts = pass.view.goal_facts();
    runtime::PlanFrame frame;
    CHECK(planner.survey(pass.context, facts, frame) != runtime::StepResult::NeedMoreBudget);
    CHECK(facts.payback_months == 0);
    CHECK(planner.step(pass.context, ai::GoalKind::GrowWealth, frame) == runtime::StepResult::Nothing);
    CHECK(pass.commands.empty());
}

TEST_CASE("ai economy: missing rules and unmanaged viewers expose no construction opportunities") {
    Scene scene;
    const CommandContent empty;
    const ai::AiView missing(scene.world, kHouse, scene.rules, nullptr, nullptr, &empty);
    CHECK(missing.estate_choices(missing.goal_facts()).empty());
    CHECK(missing.estate_work() == 0);
    const World plain(Date::from_ymd(1703, 1, 1), 123);
    const auto content = scene.content();
    const ai::AiView absent(plain, kHouse, scene.rules, nullptr, nullptr, &content);
    CHECK(absent.estate_choices(absent.goal_facts()).empty());
    CHECK(absent.estate_work() == 0);
    REQUIRE(scene.world.remove_ai_agent(kHouse));
    Pass unmanaged(scene);
    CHECK(unmanaged.view.estate_choices(unmanaged.view.goal_facts()).empty());
    CHECK(unmanaged.view.estate_work() == 0);
}

TEST_CASE("ai economy: WU deferral stores keys and resumes against a fresh construction price") {
    Scene scene;
    runtime::EconomyPlanner planner;
    runtime::PlanFrame frame;
    {
        Pass pass(scene);
        const auto work = pass.view.estate_work();
        REQUIRE(work > 0);
        pass.budget.reset(work - 1);
        auto facts = pass.view.goal_facts();
        CHECK(planner.survey(pass.context, facts, frame) == runtime::StepResult::NeedMoreBudget);
        CHECK(pass.budget.used() == 0);
        CHECK_FALSE(pass.context.estates.has_value());
        CHECK(pass.context.quotes.empty());
        CHECK((frame.step & runtime::kSurveyStep) != 0);
        pass.budget.reset(work);
        CHECK(planner.survey(pass.context, facts, frame) == runtime::StepResult::Done);
        CHECK(pass.budget.used() == work);
        pass.context.ratings[ai::goal_index(ai::GoalKind::GrowWealth)] = {1000, 1000};
        CHECK(planner.step(pass.context, ai::GoalKind::GrowWealth, frame) == runtime::StepResult::Done);
        CHECK(pass.budget.used() == work);
        const auto* quote = pass.context.quoted(frame.best_key, CommandType::StartConstruction);
        REQUIRE(quote != nullptr);
        CHECK(quote->payment == 50'000);
    }
    // Same typed object remains, but its old quote cannot cross the snapshot boundary.
    scene.economy.buildings.defs[0].cost_kop = 80'000;
    scene.economy.buildings.defs[1].cost_kop = 90'000;
    (void)scene.world.advance_day();
    Pass resumed(scene, 0);
    CHECK(planner.step(resumed.context, ai::GoalKind::GrowWealth, frame) ==
          runtime::StepResult::NeedMoreBudget);
    CHECK(resumed.context.quotes.empty());
    resumed.budget.reset(resumed.view.estate_work());
    CHECK(planner.step(resumed.context, ai::GoalKind::GrowWealth, frame) == runtime::StepResult::Nothing);
    CHECK(resumed.budget.used() == resumed.view.estate_work());
    CHECK_FALSE(planner.materialize(resumed.view,
                                    ai::GoalKind::GrowWealth,
                                    ai::object_key(ai::ObjKind::Province, kProvince.value()),
                                    CommandType::StartConstruction));
    CHECK(resumed.context.quotes.empty());
    CHECK(resumed.commands.empty());
}

TEST_CASE("ai economy: a saved court quote leaves room for the resumed atomic survey without carry") {
    Scene scene;
    CourtRules court = CourtRules::defaults();
    // A qualified candidate keeps this budget test independent of crown self-nominations.
    scene.world.set_character_skill(
        scene.world.dynasties().head[kHouse.index()], Skill::Martial, Fixed32::from_int(20));
    court.balance.min_utility = 0;
    court.balance.ai_min_utility = 0;
    scene.world.add_honor(kHouse, 300);
    const auto vacancy = scene.world.add_court_vacancy({.type = 2,
                                                        .opened = scene.world.today(),
                                                        .decide_by = scene.world.today() + 30,
                                                        .previous_holder = {}});
    REQUIRE(vacancy);
    const auto seat = ai::object_key(ai::ObjKind::Vacancy, *vacancy);
    const auto family =
        ai::object_key(ai::ObjKind::Person, scene.world.dynasties().head[kHouse.index()].value());
    scene.rules.budget.carry_pm = 0;
    scene.rules.budget.construction_wu = 100;
    scene.rules.goals.office_base = 1000;
    scene.rules.goals.office_per_holding = 0;
    scene.rules.goals.min_utility = 0;
    runtime::CourtPlanner court_planner;
    runtime::EconomyPlanner economy_planner;
    runtime::PlanFrame frame;
    frame.dynasty = kHouse;
    frame.started = scene.world.today();
    std::uint64_t initial_work = 0;
    {
        Pass pass(scene);
        pass.content.court = &court;
        initial_work = pass.view.estate_work();
        const auto fixed = ai::pass_overhead(scene.rules.budget) + scene.rules.budget.emit_wu +
                           2 * scene.rules.budget.log_wu;
        scene.rules.budget.quota_wu = static_cast<std::int32_t>(fixed + initial_work);
        pass.budget.reset(scene.rules.budget.quota_wu);
        REQUIRE(pass.budget.try_spend(ai::pass_overhead(scene.rules.budget)));
        auto facts = pass.view.goal_facts();
        REQUIRE(court_planner.survey(pass.context, facts, frame) == runtime::StepResult::Done);
        pass.context.shortlist[static_cast<std::size_t>(ai::PlannerId::Dynasty) - 1] = ai::Candidate{
            family, static_cast<std::uint16_t>(CommandType::SendMarriageEnvoy), 1000, false, false, {}};
        REQUIRE(economy_planner.survey(pass.context, facts, frame) == runtime::StepResult::NeedMoreBudget);
        CHECK(frame.cursor == seat);
        CHECK(frame.best_key == family);
        CHECK_FALSE(pass.context.estates);
        REQUIRE(scene.world.set_ai_frame(frame));
    }
    (void)scene.world.advance_day();
    bool still_open = true;
    bool competitive = true;
    SUBCASE("the original petition still qualifies") {}
    SUBCASE("the vacancy was filled while paused") {
        REQUIRE(scene.world.remove_court_vacancy(*vacancy));
        still_open = false;
    }
    SUBCASE("the seat is still legal but has no utility on resumption") {
        scene.rules.goals.office_base = 0;
        competitive = false;
    }
    Pass resumed(scene, scene.rules.budget.quota_wu);
    resumed.content.court = &court;
    CHECK(resumed.view.office_bid(*vacancy).has_value() == still_open);
    REQUIRE(resumed.budget.try_spend(ai::pass_overhead(scene.rules.budget)));
    auto facts = resumed.view.goal_facts();
    const auto expected =
        still_open && competitive ? runtime::StepResult::Done : runtime::StepResult::Nothing;
    REQUIRE(court_planner.survey(resumed.context, facts, frame) == expected);
    CHECK(frame.cursor == seat);
    CHECK(frame.best_key == family);
    CHECK(resumed.view.estate_work() < initial_work);
    CHECK(economy_planner.survey(resumed.context, facts, frame) == runtime::StepResult::Done);
    REQUIRE(resumed.context.estates);
    CHECK(std::ranges::any_of(*resumed.context.estates, [](const auto& choice) {
        return std::holds_alternative<cmd::StartConstruction>(choice.order);
    }));
    const auto& restored = resumed.context.shortlist[static_cast<std::size_t>(ai::PlannerId::Court) - 1];
    if (still_open && competitive) {
        REQUIRE(restored);
        CHECK(restored->object == seat);
    } else {
        CHECK_FALSE(restored);
        CHECK(resumed.commands.empty());
    }
    CHECK(resumed.budget.used() <= static_cast<std::uint64_t>(scene.rules.budget.quota_wu));
    CHECK(frame.planner == ai::PlannerId::None);
    // The reserved restoration fee belongs only to an unfinished opportunity survey.
    frame = *scene.world.find_ai_frame(kHouse);
    frame.step = 0;
    REQUIRE(scene.world.set_ai_frame(frame));
    CHECK(resumed.view.estate_work() == initial_work);
}

TEST_CASE("ai economy: borrowing covers only a strictly negative next-month balance") {
    Scene scene(0);
    REQUIRE(scene.world.set_slot_building(kProvince, 0, 1));
    scene.economy.buildings.defs[0].upkeep_kop_month = 1'000'000;
    REQUIRE(forecast(scene).monthly_net < 0);
    const auto monthly_shortfall = -forecast(scene).monthly_net;
    economy::Kopecks next_balance = -1;
    SUBCASE("one kopeck shortage") {}
    SUBCASE("zero balance") {
        next_balance = 0;
    }
    SUBCASE("positive balance despite negative monthly net") {
        next_balance = 1;
    }
    const auto treasury = monthly_shortfall + next_balance;
    REQUIRE(scene.world.post_money(
                economy::AccountRef::of(kHouse), economy::LedgerCode::Adjustment, treasury) == treasury);
    REQUIRE(forecast(scene).balance.front() == next_balance);
    Pass pass(scene);
    const auto hash = scene.world.compute_hash();
    const auto choices = financing(pass.view);
    if (next_balance < 0) {
        REQUIRE(choices.size() == 1);
        CHECK(choices[0].order == CommandPayload(cmd::TakeLoan{1}));
        CHECK(choices[0].payment == 0);
        CHECK(choices[0].assessment.cost.loss == 0);
        CHECK(validate(
            scene.world, Command{kHouse, choices[0].order}, scene.content(), CommandSource::Internal));
        runtime::EconomyPlanner planner;
        runtime::PlanFrame frame;
        auto facts = pass.view.goal_facts();
        CHECK(planner.survey(pass.context, facts, frame) == runtime::StepResult::Done);
        CHECK_FALSE(facts.investment);
        CHECK(ai::factors(ai::GoalKind::GrowWealth, scene.rules.goals, facts).minimum_base == 0);
    } else {
        CHECK(choices.empty());
    }
    CHECK(scene.world.compute_hash() == hash);
}

TEST_CASE("ai economy: borrowing uses E9 limits and stops below bankruptcy") {
    Scene scene(1);
    REQUIRE(scene.world.set_slot_building(kProvince, 0, 1));
    scene.economy.buildings.defs[0].upkeep_kop_month = 1'000'000;
    scene.economy.loans.base_limit_kop = 123;
    scene.economy.loans.per_honor_kop = 0;
    SUBCASE("authoritative credit limit") {}
    SUBCASE("bankruptcy threshold is the tighter cap") {
        scene.economy.loans.bankruptcy_threshold_kop = 100;
        scene.economy.loans.bankruptcy_exit_kop = 50;
    }
    Pass pass(scene);
    REQUIRE(forecast(scene).balance.front() < -123);
    const auto choices = financing(pass.view);
    REQUIRE(choices.size() == 1);
    const auto amount = std::get<cmd::TakeLoan>(choices[0].order).amount_kop;
    CHECK(amount == std::min(economy::loan_limit(scene.world, scene.economy.loans, kHouse),
                             scene.economy.loans.bankruptcy_threshold_kop - 1));
    CHECK(amount < scene.economy.loans.bankruptcy_threshold_kop);
    CHECK(economy::check_take_loan(scene.world, scene.economy.loans, kHouse, amount) ==
          economy::LoanStatus::Ok);
    CHECK(validate(scene.world, Command{kHouse, choices[0].order}, scene.content(), CommandSource::Internal));
}

TEST_CASE("ai economy: shortage never stacks debt or bypasses loan validation") {
    Scene scene(1);
    REQUIRE(scene.world.set_slot_building(kProvince, 0, 1));
    scene.economy.buildings.defs[0].upkeep_kop_month = 1'000'000;
    SUBCASE("existing debt even with unused credit") {
        REQUIRE(scene.world.take_loan(kHouse, 1, scene.economy.loans).has_value());
        REQUIRE(economy::loan_limit(scene.world, scene.economy.loans, kHouse) > 0);
    }
    SUBCASE("no credit") {
        scene.economy.loans.base_limit_kop = 0;
        scene.economy.loans.per_honor_kop = 0;
    }
    SUBCASE("loan count disabled") {
        scene.economy.loans.max_loans_per_dynasty = 0;
    }
    SUBCASE("bankrupt borrower") {
        scene.world.economy_columns_mut().bankrupt[kHouse.index()] = 1;
    }
    SUBCASE("invalid loan term") {
        scene.economy.loans.term_months = 0;
    }
    SUBCASE("any debt would trigger bankruptcy") {
        scene.economy.loans.bankruptcy_threshold_kop = 1;
        scene.economy.loans.bankruptcy_exit_kop = 0;
    }
    REQUIRE(forecast(scene).balance.front() < 0);
    Pass pass(scene);
    CHECK(financing(pass.view).empty());
}

TEST_CASE("ai economy: repayment chooses own earliest due loan then lowest id and keeps one month") {
    // The setup loans offset the opening deficit without adding a monthly expense.
    Scene scene(-300'000);
    scene.economy.loans.rate_ppm_year = 0;
    scene.economy.loans.term_months = 1;
    REQUIRE(scene.world.take_loan(DynastyId(2), 100'000, scene.economy.loans).has_value());
    scene.economy.loans.term_months = 12;
    REQUIRE(scene.world.take_loan(kHouse, 100'000, scene.economy.loans).has_value());
    scene.economy.loans.term_months = 1;
    const auto earliest = scene.world.take_loan(kHouse, 100'000, scene.economy.loans);
    REQUIRE(earliest.has_value());
    REQUIRE(scene.world.take_loan(kHouse, 100'000, scene.economy.loans).has_value());
    economy::Kopecks surplus = 0;
    SUBCASE("exact reserve forbids repayment") {}
    SUBCASE("one kopeck over reserve permits partial repayment") {
        surplus = 1;
    }
    SUBCASE("partial principal") {
        surplus = 50'000;
    }
    SUBCASE("entire principal") {
        surplus = 150'000;
    }
    REQUIRE(scene.world.post_money(economy::AccountRef::of(kHouse),
                                   economy::LedgerCode::Adjustment,
                                   kMonthlyCost + surplus) == kMonthlyCost + surplus);
    REQUIRE(forecast(scene).balance.front() >= 0);
    Pass pass(scene);
    const auto choices = financing(pass.view);
    if (surplus == 0) {
        CHECK(choices.empty());
    } else {
        REQUIRE(choices.size() == 1);
        const auto amount = std::min<economy::Kopecks>(100'000, surplus);
        CHECK(choices[0].order == CommandPayload(cmd::RepayLoan{*earliest, amount}));
        CHECK(choices[0].payment == amount);
        CHECK(choices[0].reserve == kMonthlyCost);
        CHECK(choices[0].assessment.cost.loss == 0);
        CHECK(kMonthlyCost + surplus - choices[0].payment >= choices[0].reserve);
        CHECK(validate(
            scene.world, Command{kHouse, choices[0].order}, scene.content(), CommandSource::Internal));
    }
}

TEST_CASE("ai economy: forecast upkeep raises the reserve before the first ledger close") {
    Scene scene(100'000);
    REQUIRE(scene.world.set_slot_building(kProvince, 0, 1));
    scene.economy.buildings.defs[0].upkeep_kop_month = 80'000;
    Pass pass(scene);
    auto facts = pass.view.goal_facts();
    CHECK(facts.monthly_cost == kMonthlyCost);
    const auto choices = pass.view.survey_estates(facts);
    CHECK(facts.monthly_cost == ai::monthly_outflow(forecast(scene).monthly_lines));
    CHECK(facts.monthly_cost >= 80'000);
    CHECK(std::ranges::none_of(choices, [](const auto& choice) {
        return std::holds_alternative<cmd::StartConstruction>(choice.order);
    }));
}

TEST_CASE(
    "ai economy: affluent houses retain investment utility for builds repayment and helpful administrators") {
    Scene scene(2'000'000);
    bool investment = true;
    auto expected = CommandType::StartConstruction;
    SUBCASE("profitable construction") {}
    SUBCASE("repayment") {
        expected = CommandType::RepayLoan;
        REQUIRE(scene.world.take_loan(kHouse, 1000, scene.economy.loans).has_value());
        scene.world.economy_columns_mut().slots_total[kProvince.value()] = 0;
    }
    SUBCASE("helpful free administrator") {
        expected = CommandType::AssignProvinceAdministrator;
        scene.world.economy_columns_mut().slots_total[kProvince.value()] = 0;
        const auto head = scene.world.dynasties().head[kHouse.index()];
        scene.world.set_character_skill(head, Skill::Stewardship, Fixed32::from_int(20));
        scene.world.set_character_piety(head, Fixed32::from_int(50));
    }
    SUBCASE("no investment") {
        scene.world.economy_columns_mut().slots_total[kProvince.value()] = 0;
        investment = false;
    }
    Pass pass(scene);
    runtime::EconomyPlanner planner;
    runtime::PlanFrame frame;
    auto facts = pass.view.goal_facts();
    (void)planner.survey(pass.context, facts, frame);
    CHECK(facts.investment == investment);
    const auto factors = ai::factors(ai::GoalKind::GrowWealth, scene.rules.goals, facts);
    CHECK(factors.need == 0);
    CHECK(factors.minimum_base == (investment ? 200 : 0));
    if (investment) {
        const auto cached = run(scene, true);
        CHECK(cached == run(scene, false));
        REQUIRE(cached.commands.size() == 1);
        CHECK(type_of(cached.commands.front()) == expected);
        CHECK(validate(scene.world, cached.commands[0], scene.content(), CommandSource::Internal));
    }
}

TEST_CASE("ai economy: the investment minimum follows payback without replacing offer priority") {
    Scene scene(1'000'000'000);
    scene.economy.buildings.count = 1;
    for (auto& archetype : scene.rules.archetypes)
        archetype.weights[ai::goal_index(ai::GoalKind::GrowWealth)] = 1000;
    const auto income = economy::construction_payback(scene.world, scene.economy, kProvince, 1);
    REQUIRE(income.monthly_gain_kop > 0);
    scene.economy.buildings.defs[0].cost_kop = income.monthly_gain_kop * 59;
    const auto estimate = economy::construction_payback(scene.world, scene.economy, kProvince, 1);
    REQUIRE(estimate.months == 60);
    Pass pass(scene);
    runtime::EconomyPlanner planner;
    runtime::PlanFrame frame;
    auto facts = pass.view.goal_facts();
    REQUIRE(planner.survey(pass.context, facts, frame) == runtime::StepResult::Done);
    REQUIRE(facts.investment);
    CHECK(facts.payback_months == 60);
    const auto factors = ai::factors(ai::GoalKind::GrowWealth, scene.rules.goals, facts);
    CHECK(factors.need == 0);
    CHECK(factors.opportunity == 200);
    CHECK(factors.minimum_base == 200);
    const auto rating = runtime::rate_goal(pass.context, ai::GoalKind::GrowWealth, facts);
    CHECK(rating.net == 170);
    REQUIRE(rating.ordinary_net.has_value());
    CHECK(*rating.ordinary_net == -30);
    pass.context.ratings[ai::goal_index(ai::GoalKind::GrowWealth)] = rating;
    REQUIRE(planner.step(pass.context, ai::GoalKind::GrowWealth, frame) == runtime::StepResult::Done);
    CHECK(frame.best_tag == static_cast<std::uint16_t>(CommandType::StartConstruction));
    CHECK(frame.best_score == 4);
    // A resumed pass gets a new survey and a new quote. Its receipt must not fall
    // back to the score from the suspended goal list when the old rating differs.
    {
        Pass resumed(scene, 0);
        auto pending = frame;
        REQUIRE(planner.step(resumed.context, ai::GoalKind::GrowWealth, pending) ==
                runtime::StepResult::NeedMoreBudget);
        resumed.budget.reset(resumed.view.estate_work());
        REQUIRE(planner.step(resumed.context, ai::GoalKind::GrowWealth, pending) ==
                runtime::StepResult::Done);
        const auto* receipt = resumed.context.quoted(pending.best_key, CommandType::StartConstruction);
        REQUIRE(receipt != nullptr);
        REQUIRE(receipt->assessment.has_value());
        const auto& refreshed = resumed.context.ratings[ai::goal_index(ai::GoalKind::GrowWealth)];
        REQUIRE(refreshed.net > 0);
        CHECK(receipt->assessment->goal_net == refreshed.net);
        CHECK(ai::candidate_score(resumed.context.decision_rules(), 0, *receipt->assessment) ==
              pending.best_score);
    }
    const auto cached = run(scene, true);
    CHECK(cached == run(scene, false));
    REQUIRE(cached.commands.size() == 1);
    CHECK(cached.commands.front() == Command{kHouse, cmd::StartConstruction{kProvince, 1}});

    // Faster real offers keep their existing domain advantage above the common goal minimum.
    auto fast = builds(pass.view).front().assessment;
    auto slow = fast;
    fast.domain_pm = ai::payback_opportunity(scene.rules.goals, 12);
    slow.domain_pm = ai::payback_opportunity(scene.rules.goals, 60);
    CHECK(ai::candidate_score(pass.context.decision_rules(), rating.net, fast) >
          ai::candidate_score(pass.context.decision_rules(), rating.net, slow));
}

TEST_CASE("ai economy: rejected investments release the sole goal slot without forcing an order") {
    Scene scene(1'000'000'000);
    scene.economy.buildings.count = 1;
    for (auto& archetype : scene.rules.archetypes) {
        archetype.weights.fill(0);
        archetype.weights[ai::goal_index(ai::GoalKind::GrowWealth)] = 1000;
        archetype.weights[ai::goal_index(ai::GoalKind::KeepOrder)] = 300;
    }
    bool alternative = false;
    bool useful = false;
    SUBCASE("a useful lower priority tax relief takes the released slot") {
        alternative = true;
        scene.economy.mood.inertia_permille = 1000;
        scene.economy.unrest.inertia_permille = 1000;
        for (std::size_t group = 0; group < economy::kGroupCount; ++group)
            scene.world.economy_columns_mut().mood[kProvince.value() * economy::kGroupCount + group] = {};
        scene.world.economy_columns_mut().unrest[kProvince.index()] = Fixed32::from_int(100);
    }
    SUBCASE("no alternative allows a complete refusal") {}
    SUBCASE("a useful investment retains the slot and is issued") {
        useful = true;
    }
    const auto income = economy::construction_payback(scene.world, scene.economy, kProvince, 1);
    REQUIRE(income.monthly_gain_kop > 0);
    scene.economy.buildings.defs[0].cost_kop = income.monthly_gain_kop * (useful ? 59 : 799);
    REQUIRE(economy::construction_payback(scene.world, scene.economy, kProvince, 1).months ==
            (useful ? 60 : 800));

    Pass pass(scene);
    pass.context.tier = 2;
    runtime::PlannerRegistry planners;
    REQUIRE(planners.add(std::make_unique<runtime::EconomyPlanner>()));
    runtime::DynastyAgent agent(std::move(planners));
    runtime::Knowledge knowledge;
    runtime::PlanFrame frame;
    frame.started = scene.world.today();
    const auto hash = scene.world.compute_hash();
    agent.perceive(pass.context, knowledge);
    REQUIRE(agent.survey(pass.context, knowledge, frame) == runtime::StepResult::Done);
    CHECK(knowledge.facts.investment == useful);
    runtime::GoalSet goals;
    agent.deliberate(pass.context, knowledge, goals);
    REQUIRE(pass.context.estates.has_value());
    const auto project = std::ranges::find_if(*pass.context.estates, [](const auto& offer) {
        return std::holds_alternative<cmd::StartConstruction>(offer.order);
    });
    REQUIRE(project != pass.context.estates->end());
    // Confirm that the losing project would have taken the slot on priority alone.
    auto offered = knowledge.facts;
    offered.investment = true;
    offered.payback_months = project->months;
    offered.costs[ai::goal_index(ai::GoalKind::GrowWealth)] = project->assessment.cost;
    CHECK(ai::factors(ai::GoalKind::GrowWealth, scene.rules.goals, offered).minimum_base == 200);
    const auto wealth = runtime::rate_goal(pass.context, ai::GoalKind::GrowWealth, offered);
    REQUIRE(wealth.net > scene.rules.goals.min_utility);
    auto assessment = project->assessment;
    assessment.goal_net = wealth.net;
    CHECK((ai::candidate_score(pass.context.decision_rules(), wealth.net, assessment) > 0) == useful);
    if (alternative) {
        REQUIRE(knowledge.facts.tax_relief);
        const auto& order = pass.context.ratings[ai::goal_index(ai::GoalKind::KeepOrder)];
        REQUIRE(order.net > scene.rules.goals.min_utility);
        CHECK(order.rank < wealth.rank);
    }
    if (useful || alternative) {
        REQUIRE(goals.size() == 1);
        CHECK(goals.front().goal == (useful ? ai::GoalKind::GrowWealth : ai::GoalKind::KeepOrder));
        REQUIRE(agent.act(pass.context, goals, frame) == runtime::StepResult::Done);
        REQUIRE(pass.commands.size() == 1);
        CHECK(type_of(pass.commands.front()) ==
              (useful ? CommandType::StartConstruction : CommandType::SetTaxPolicy));
        if (alternative)
            CHECK(std::get<cmd::SetTaxPolicy>(pass.commands.front().payload).level == 2);
        CHECK(validate(scene.world, pass.commands.front(), scene.content(), CommandSource::Internal));
    } else {
        CHECK(goals.empty());
        CHECK(agent.act(pass.context, goals, frame) == runtime::StepResult::Nothing);
        CHECK(pass.commands.empty());
    }
    CHECK(scene.world.compute_hash() == hash);
}

TEST_CASE("ai economy: ordinary beneficial tax and loan orders need no investment minimum") {
    Scene scene(1);
    scene.world.economy_columns_mut().slots_total[kProvince.value()] = 0;
    auto expected = CommandType::SetTaxPolicy;
    bool mixed = false;
    SUBCASE("a calm house with less than six months in reserve can raise its tax") {
        REQUIRE(scene.world.set_dynasty_tax_policy(kHouse, 1));
        for (std::size_t group = 0; group < economy::kGroupCount; ++group)
            scene.world.economy_columns_mut().mood[kProvince.value() * economy::kGroupCount + group] =
                Fixed32::from_int(90);
        SUBCASE("no construction slot") {}
        SUBCASE("a rejected mill shares the survey with a useful tax change") {
            mixed = true;
            const auto account = economy::AccountRef::of(kHouse);
            REQUIRE(scene.world.post_money(account, economy::LedgerCode::HoldingIncome, 1'300'000'000) ==
                    1'300'000'000);
            REQUIRE(scene.world.post_money(account, economy::LedgerCode::CourtUpkeep, -300'000'000) ==
                    -300'000'000);
            scene.world.economy_columns_mut().slots_total[kProvince.value()] = 1;
            scene.economy.buildings.count = 1;
            const auto income = economy::construction_payback(scene.world, scene.economy, kProvince, 1);
            REQUIRE(income.monthly_gain_kop > 0);
            scene.economy.buildings.defs[0].cost_kop = income.monthly_gain_kop * 799;
        }
    }
    SUBCASE("an actual forecast shortage can be funded") {
        expected = CommandType::TakeLoan;
        scene.world.economy_columns_mut().slots_total[kProvince.value()] = 1;
        REQUIRE(scene.world.set_slot_building(kProvince, 0, 1));
        scene.economy.buildings.defs[0].upkeep_kop_month = 1'000'000;
        REQUIRE(forecast(scene).balance.front() < 0);
    }
    for (auto& archetype : scene.rules.archetypes) {
        archetype.weights.fill(0);
        archetype.weights[ai::goal_index(ai::GoalKind::GrowWealth)] = 1000;
    }
    Pass pass(scene);
    pass.context.tier = 2;
    runtime::PlannerRegistry planners;
    REQUIRE(planners.add(std::make_unique<runtime::EconomyPlanner>()));
    runtime::DynastyAgent agent(std::move(planners));
    runtime::Knowledge knowledge;
    runtime::PlanFrame frame;
    frame.started = scene.world.today();
    const auto hash = scene.world.compute_hash();
    agent.perceive(pass.context, knowledge);
    REQUIRE(agent.survey(pass.context, knowledge, frame) == runtime::StepResult::Done);
    CHECK_FALSE(knowledge.facts.investment);
    CHECK(ai::factors(ai::GoalKind::GrowWealth, scene.rules.goals, knowledge.facts).minimum_base == 0);
    runtime::GoalSet goals;
    agent.deliberate(pass.context, knowledge, goals);
    REQUIRE(goals.size() == 1);
    CHECK(goals.front().goal == ai::GoalKind::GrowWealth);
    const auto& wealth = pass.context.ratings[ai::goal_index(ai::GoalKind::GrowWealth)];
    CHECK_FALSE(wealth.ordinary_net.has_value());
    if (mixed) {
        REQUIRE(pass.context.estates.has_value());
        const auto mill = std::ranges::find_if(*pass.context.estates, [](const auto& offer) {
            return std::holds_alternative<cmd::StartConstruction>(offer.order);
        });
        REQUIRE(mill != pass.context.estates->end());
        CHECK(ai::candidate_score(pass.context.decision_rules(), wealth.net, mill->assessment) <= 0);
    }
    REQUIRE(agent.act(pass.context, goals, frame) == runtime::StepResult::Done);
    REQUIRE(pass.commands.size() == 1);
    CHECK(type_of(pass.commands.front()) == expected);
    CHECK(validate(scene.world, pass.commands.front(), scene.content(), CommandSource::Internal));
    CHECK(scene.world.compute_hash() == hash);
}

TEST_CASE("ai economy: investment utility never lends its minimum to a mixed tax or loan offer") {
    Scene scene(2'000'000);
    for (auto& archetype : scene.rules.archetypes)
        archetype.weights[ai::goal_index(ai::GoalKind::GrowWealth)] = 1000;
    Pass pass(scene);
    runtime::EconomyPlanner planner;
    runtime::PlanFrame frame;
    auto facts = pass.view.goal_facts();
    REQUIRE(planner.survey(pass.context, facts, frame) == runtime::StepResult::Done);
    REQUIRE(facts.investment);
    auto unrelated = ai::estimate_estate(scene.rules,
                                         ai::GoalKind::GrowWealth,
                                         cmd::SetTaxPolicy{kHouse, 2},
                                         ai::object_key(ai::ObjKind::Dynasty, kHouse.value()),
                                         1);
    SUBCASE("tax") {}
    SUBCASE("loan") {
        unrelated = ai::estimate_estate(scene.rules,
                                        ai::GoalKind::GrowWealth,
                                        cmd::TakeLoan{1000},
                                        ai::object_key(ai::ObjKind::Dynasty, kHouse.value()),
                                        1);
    }
    REQUIRE(
        validate(scene.world, Command{kHouse, unrelated.order}, scene.content(), CommandSource::Internal));
    pass.context.estates->push_back(unrelated);
    pass.context.ratings[ai::goal_index(ai::GoalKind::GrowWealth)] =
        runtime::rate_goal(pass.context, ai::GoalKind::GrowWealth, facts);
    REQUIRE(planner.step(pass.context, ai::GoalKind::GrowWealth, frame) == runtime::StepResult::Done);
    CHECK(frame.best_tag == static_cast<std::uint16_t>(CommandType::StartConstruction));
    // Leave only the unrelated action in the same survey: the investment rating cannot authorize it.
    pass.context.estates = std::vector<ai::EstateChoice>{unrelated};
    frame = {};
    CHECK(planner.step(pass.context, ai::GoalKind::GrowWealth, frame) == runtime::StepResult::Nothing);
    CHECK(frame.best_key == 0);
    // Ordinary positive utility still admits the offer, and its receipt uses exactly that score.
    auto& rating = pass.context.ratings[ai::goal_index(ai::GoalKind::GrowWealth)];
    rating = ai::goal_utility(
        pass.context.decision_rules(), ai::GoalKind::GrowWealth, {150, 1000, 200}, {}, 0, false);
    REQUIRE(rating.ordinary_net.has_value());
    frame = {};
    REQUIRE(planner.step(pass.context, ai::GoalKind::GrowWealth, frame) == runtime::StepResult::Done);
    const auto* quoted = pass.context.quoted(frame.best_key, static_cast<CommandType>(frame.best_tag));
    REQUIRE(quoted != nullptr);
    REQUIRE(quoted->assessment.has_value());
    CHECK(quoted->assessment->goal_net == rating.ordinary_net);
    CHECK(ai::candidate_score(pass.context.decision_rules(), rating.net, *quoted->assessment) ==
          frame.best_score);
    // A real order goal still uses its own ordinary score for the same tax command.
    unrelated.goal = ai::GoalKind::KeepOrder;
    unrelated.order = cmd::SetTaxPolicy{kHouse, 2};
    unrelated.assessment.tag = static_cast<std::uint16_t>(CommandType::SetTaxPolicy);
    pass.context.estates = std::vector<ai::EstateChoice>{unrelated};
    pass.context.ratings[ai::goal_index(ai::GoalKind::KeepOrder)] = {1000, 1000};
    frame = {};
    CHECK(planner.step(pass.context, ai::GoalKind::KeepOrder, frame) == runtime::StepResult::Done);
}

TEST_CASE("ai economy: unavailable investments cannot grant the minimum") {
    Scene scene(2'000'000);
    std::uint16_t allowance = ai::kMaxAp;
    SUBCASE("unaffordable after the monthly reserve") {
        for (auto& building : scene.economy.buildings.defs)
            building.cost_kop = 2'000'000;
    }
    SUBCASE("unprofitable") {
        scene.world.economy_columns_mut()
            .capacity[kProvince.value() * economy::kMaxGoods + economy::kGrainGood] = {};
    }
    SUBCASE("on cooldown") {
        REQUIRE(scene.world.set_ai_cooldown({kHouse,
                                             ai::GoalKind::GrowWealth,
                                             ai::object_key(ai::ObjKind::Province, kProvince.value()),
                                             scene.world.today() + 30}));
    }
    SUBCASE("neutral administrator and no building slot") {
        scene.world.economy_columns_mut().slots_total[kProvince.value()] = 0;
    }
    SUBCASE("AP cost exceeds the remaining budget") {
        // A legal project fits a fresh pass exactly. A tax order spends part of
        // this allowance, leaving fewer points than the project now requires.
        allowance = ai::attention_cost(scene.rules.command_costs, CommandType::StartConstruction);
    }
    Pass pass(scene, 100'000, allowance);
    if (allowance < ai::kMaxAp) {
        REQUIRE(pass.sink.emit(cmd::SetTaxPolicy{kHouse, 3}) == runtime::EmitResult::Issued);
        REQUIRE(pass.sink.available() > 0);
        REQUIRE(pass.sink.available() < allowance);
    }
    runtime::EconomyPlanner planner;
    runtime::PlanFrame frame;
    auto facts = pass.view.goal_facts();
    facts.investment = true;
    REQUIRE(planner.survey(pass.context, facts, frame) != runtime::StepResult::NeedMoreBudget);
    CHECK_FALSE(facts.investment);
    const auto factors = ai::factors(ai::GoalKind::GrowWealth, scene.rules.goals, facts);
    CHECK(factors.minimum_base == 0);
    CHECK(runtime::rate_goal(pass.context, ai::GoalKind::GrowWealth, facts).net <= 0);
}

TEST_CASE("ai economy: shared treasury reservation blocks a second project but permits free orders") {
    Scene scene;
    const auto second = scene.world.create_province({}, kHouse, Fixed32::from_int(100));
    REQUIRE(second.valid());
    scene.prepare(second);
    Pass pass(scene);
    const auto choices = builds(pass.view);
    REQUIRE(choices.size() == 2);
    for (std::size_t i = 0; i < choices.size(); ++i) {
        const auto& choice = choices[i];
        CHECK(pass.sink.emit(choice.order,
                             0,
                             choice.assessment.object,
                             {},
                             false,
                             false,
                             choice.payment,
                             choice.reserve) ==
              (i == 0 ? runtime::EmitResult::Issued : runtime::EmitResult::Reserved));
    }
    CHECK(pass.sink.emit(cmd::SetTaxPolicy{kHouse, 3}) == runtime::EmitResult::Issued);
    CHECK(pass.commands.size() == 2);
}

TEST_CASE("ai economy: a free borrowing order can leave a negative current treasury") {
    Scene scene(-100);
    Pass pass(scene);
    REQUIRE(validate(
        scene.world, Command{kHouse, cmd::TakeLoan{1000}}, scene.content(), CommandSource::Internal));
    CHECK(pass.sink.emit(cmd::TakeLoan{1000}) == runtime::EmitResult::Issued);
    REQUIRE(pass.commands.size() == 1);
    CHECK(pass.commands[0] == Command{kHouse, cmd::TakeLoan{1000}});
}

TEST_CASE("ai economy acceptance: one scheduled eight-estate decision stays below 0.5 ms") {
    const auto* enabled = std::getenv("PAT_AI_ECONOMY_ACCEPTANCE");
    if (!enabled || std::string_view(enabled) != "1")
        return;

    Scene scene;
    for (std::size_t index = 1; index < 8; ++index) {
        const auto province = scene.world.create_province({}, kHouse, Fixed32::from_int(100));
        REQUIRE(province.valid());
        scene.prepare(province);
    }
    REQUIRE(scene.world.provinces_of(kHouse).size() == 8);
    runtime::PlannerRegistry planners;
    REQUIRE(planners.add(std::make_unique<runtime::EconomyPlanner>()));
    runtime::AgentRegistry agents;
    REQUIRE(agents.add(std::make_unique<runtime::DynastyAgent>(std::move(planners))));
    const auto content = scene.content();
    const std::array selected{kHouse};
    pat::core::Arena scratch;
    WorkBudget budget;
    budget.reset(scene.rules.budget.quota_wu);
    SerialExecutor executor;
    std::vector<Command> commands;
    TickContext tick{scene.world.today(), {}, 0, scratch, budget, executor, commands};

    // Measure exactly one scheduler pass, including the paid study and real goal/action selection.
    const auto started = std::chrono::steady_clock::now();
    runtime::run_passes(scene.world, selected, agents, scene.rules, content, tick);
    const auto stopped = std::chrono::steady_clock::now();
    const auto milliseconds = std::chrono::duration<double, std::milli>(stopped - started).count();
    std::printf("ai_economy_timing holdings=8 passes=1 elapsed_ms=%.6f limit_ms=0.500 wu=%llu quota=%d\n",
                milliseconds,
                static_cast<unsigned long long>(budget.used()),
                scene.rules.budget.quota_wu);

    const cmd::AgentDeliberated* completion = nullptr;
    std::size_t projects = 0;
    for (const auto& command : commands) {
        CHECK(validate(scene.world, command, content, CommandSource::Internal));
        projects += std::holds_alternative<cmd::StartConstruction>(command.payload) ? 1U : 0U;
        if (const auto* pass = std::get_if<cmd::AgentDeliberated>(&command.payload)) {
            REQUIRE(completion == nullptr);
            completion = pass;
        }
    }
    REQUIRE(completion != nullptr);
    CHECK(completion->dynasty == kHouse);
    CHECK(completion->outcome == cmd::AgentPassOutcome::Complete);
    CHECK(completion->issued > 0);
    CHECK(projects == 1);
    CHECK(completion->wu == budget.used());
    CHECK_FALSE(budget.over_budget());
    CHECK(milliseconds < 0.5);
}
