#include "pat/sim/ai/command_sink.hpp"
#include "pat/sim/ai/court_planner.hpp"
#include "pat/sim/ai/economy_planner.hpp"
#include "pat/sim/court/ai.hpp"
#include "pat/sim/court/payroll.hpp"
#include "pat/sim/court/servant_market.hpp"
#include "pat/sim/court/servants.hpp"
#include "pat/sim/economy/rules.hpp"

#include <algorithm>
#include <array>
#include <memory>
#include <tuple>
#include <variant>

#include "ai_fixture.hpp"

namespace {
using namespace pat::sim;
namespace runtime = pat::sim::ai::runtime;
constexpr DynastyId kStaffHouse(1);
constexpr auto kStaffPayer = economy::AccountRef::of(kStaffHouse);

struct StaffScene : pat::test::dynasty_ai::Fixture {
    CourtRules court = CourtRules::defaults();
    ServantNames names;

    explicit StaffScene(economy::Kopecks treasury = 100000) {
        auto pools = std::make_shared<NamePools>();
        pools->given_names.push_back({"ivan", Sex::Male, 1, "ivan", "ivanovich", "ivanovna"});
        names = {std::move(pools), {pat::core::StringId(900)}};
        enable();
        REQUIRE(world.set_court_market(court_month(world.today()), 77));
        REQUIRE(world.set_initial_treasury(kStaffPayer, treasury));
        court.balance.gift_max_kop = 0;
        for (auto& role : court.servants) {
            role.wage_base_kop = 100;
            role.wage_per_skill_kop = 0;
            role.fee_months = 1;
        }
        for (auto& level : rules.difficulty)
            level.noise_pm = 0;
    }

    CommandContent content() const { return {.court = &court, .servant_names = &names, .ai = &rules}; }

    std::vector<ai::StaffOrder> orders(DynastyId viewer = kStaffHouse) const {
        const auto available = content();
        return ai::AiView(world, viewer, rules, nullptr, nullptr, &available).staff_orders();
    }

    court::ServantId add(court::ServantRole role, std::uint8_t loyalty = 60, DynastyId house = kStaffHouse) {
        court::Servant row;
        row.dynasty = house;
        row.name = pat::core::StringId(900);
        row.birth_year = 1670;
        row.hired_month = static_cast<std::uint16_t>(court_month(world.today()));
        row.role = role;
        row.skill = 10;
        row.loyalty = loyalty;
        row.wage_kop = 100;
        const auto id = world.add_court_servant(row);
        REQUIRE(id);
        return *id;
    }

    void complete_staff(std::uint8_t steward_loyalty = 60) {
        for (const auto& role : court.servants)
            (void)add(static_cast<court::ServantRole>(role.slot),
                      role.slot == 1 ? steward_loyalty : std::uint8_t{60});
    }

    std::vector<Command> run(bool include_estates = false) const {
        runtime::PlannerRegistry planners;
        REQUIRE(planners.add(std::make_unique<runtime::CourtPlanner>()));
        if (include_estates)
            REQUIRE(planners.add(std::make_unique<runtime::EconomyPlanner>()));
        runtime::AgentRegistry agents;
        REQUIRE(agents.add(std::make_unique<runtime::DynastyAgent>(std::move(planners))));
        pat::core::Arena scratch;
        WorkBudget budget;
        budget.reset(100000);
        SerialExecutor executor;
        std::vector<Command> emitted;
        TickContext tick{world.today(), {}, 0, scratch, budget, executor, emitted};
        const std::array selected{kStaffHouse};
        runtime::run_passes(world, selected, agents, rules, content(), tick);
        return emitted;
    }
};

TEST_CASE("ai court: hiring uses role order and deterministic skill loyalty market ranking") {
    StaffScene scene;
    const auto orders = scene.orders();
    REQUIRE(orders.size() == scene.court.servants.size());
    CHECK(orders.front().role == court::ServantRole::Steward);
    const auto& definition = *scene.court.find_servant_role(1);
    std::uint8_t expected = 0;
    auto best = *market_candidate(scene.world.court().meta, kStaffHouse, definition, 0, scene.names);
    for (std::uint8_t i = 1; i < kServantMarketCandidates; ++i) {
        const auto candidate =
            *market_candidate(scene.world.court().meta, kStaffHouse, definition, i, scene.names);
        if (std::tuple(candidate.skill, candidate.loyalty) > std::tuple(best.skill, best.loyalty)) {
            best = candidate;
            expected = i;
        }
    }
    CHECK(orders.front().index == expected);
    const auto commands = scene.run();
    const auto hired = std::ranges::find_if(commands, [](const auto& command) {
        return std::holds_alternative<cmd::HireServant>(command.payload);
    });
    REQUIRE(hired != commands.end());
    CHECK(hired->actor == kStaffHouse);
    CHECK(std::get<cmd::HireServant>(hired->payload).role == court::ServantRole::Steward);
    CHECK(std::get<cmd::HireServant>(hired->payload).index == expected);
    const auto pass = std::ranges::find_if(commands, [](const auto& command) {
        return std::holds_alternative<cmd::AgentDeliberated>(command.payload);
    });
    REQUIRE(pass != commands.end());
    const auto& journal = std::get<cmd::AgentDeliberated>(pass->payload);
    const auto receipt = std::ranges::find(journal.log, ai::Outcome::Issued, &ai::LogEntry::outcome);
    REQUIRE(receipt != journal.log.end());
    CHECK(receipt->tag == static_cast<std::uint16_t>(CommandType::HireServant));
    CHECK(receipt->ap == scene.rules.command_costs.hire_servant);
    CHECK(receipt->utility > 0);
    CHECK(receipt->top[0].code != 0);
    CHECK(ai::object_kind(receipt->object) == ai::ObjKind::Offer);
    const auto content = scene.content();
    const ai::AiView view(scene.world, kStaffHouse, scene.rules, nullptr, nullptr, &content);
    const auto plan = runtime::CourtPlanner().materialize(
        view, ai::GoalKind::GainFavor, receipt->object, CommandType::HireServant);
    REQUIRE(plan);
    REQUIRE(plan->assessment);
    CHECK(plan->assessment->cost.loss == 100);
    CHECK(plan->payment == 100);
    CHECK(plan->reserve == 100);
}

TEST_CASE("ai court: hire retains exactly one month of the whole staff including a same month hire") {
    StaffScene scene(500);
    for (const auto role :
         {court::ServantRole::Spy, court::ServantRole::Secretary, court::ServantRole::Guard})
        (void)scene.add(role);
    REQUIRE(court::court_monthly_forecast(scene.world, scene.court, kStaffHouse).servant_wages_kop == 300);
    SUBCASE("one kopeck below the fee and complete payroll is insufficient") {
        REQUIRE(scene.world.post_money(kStaffPayer, economy::LedgerCode::Adjustment, -1) == -1);
        CHECK(scene.orders().empty());
    }
    SUBCASE("exactly the fee and complete payroll is sufficient") {
        CHECK(scene.world.treasury(kStaffPayer) == 500);
        const auto orders = scene.orders();
        REQUIRE(orders.size() == 1);
        CHECK(orders.front().fee == 100);
        CHECK(orders.front().reserve == 400);
    }
}

TEST_CASE("ai court: hire respects debt market privacy risk age capacity and attention") {
    StaffScene scene;
    SUBCASE("outstanding loan blocks staffing") {
        REQUIRE(scene.world.set_initial_treasury(economy::AccountRef::crown(), 1000000));
        REQUIRE(scene.world.take_loan(kStaffHouse, 1, economy::EconomyRules::defaults().loans));
        CHECK(scene.orders().empty());
    }
    SUBCASE("unpaid wages block staffing") {
        const auto id = scene.add(court::ServantRole::Guard);
        auto servant = *scene.world.find_court_servant(id);
        servant.arrears = 1;
        REQUIRE(scene.world.update_court_servant(servant));
        CHECK(scene.orders().empty());
    }
    SUBCASE("names are unavailable") {
        scene.names.ids.clear();
        CHECK(scene.orders().empty());
    }
    SUBCASE("the market has not opened") {
        REQUIRE(scene.world.set_court_market(-1, 0));
        CHECK(scene.orders().empty());
    }
    SUBCASE("all market candidates are unreliable") {
        scene.court.balance.unreliable_below = 81;
        CHECK(scene.orders().empty());
    }
    SUBCASE("old market candidates already qualify for retirement") {
        REQUIRE(scene.world.set_court_market(0, 77));
        CHECK(scene.orders().empty());
    }
    SUBCASE("a foreign unmanaged viewer cannot read these choices") {
        CHECK(scene.orders(DynastyId(2)).empty());
    }
    SUBCASE("a full reliable staff has no hire or dismissal") {
        scene.complete_staff();
        CHECK(scene.orders().empty());
    }
    SUBCASE("the action cannot exceed the pass attention") {
        scene.rules.command_costs.hire_servant = 40;
        const auto commands = scene.run();
        CHECK(std::ranges::none_of(commands, [](const auto& command) {
            return std::holds_alternative<cmd::HireServant>(command.payload);
        }));
    }
}

TEST_CASE("ai court: unreliable dismissal requires an accessible affordable reliable replacement") {
    StaffScene scene(500);
    scene.complete_staff(static_cast<std::uint8_t>(scene.court.balance.unreliable_below - 1));
    const auto id = *scene.world.court_servants_of(kStaffHouse, court::ServantRole::Steward).begin();
    SUBCASE("exact replacement fee and post replacement payroll qualify") {
        CHECK(scene.world.treasury(kStaffPayer) == 500);
        const auto orders = scene.orders();
        REQUIRE(orders.size() == 1);
        CHECK(orders.front().servant == id);
        CHECK(orders.front().fee == 0);
        CHECK(orders.front().reserve == 500);
        const auto commands = scene.run();
        const auto dismissed = std::ranges::find_if(commands, [](const auto& command) {
            return std::holds_alternative<cmd::FireServant>(command.payload);
        });
        REQUIRE(dismissed != commands.end());
        CHECK(std::get<cmd::FireServant>(dismissed->payload).servant == id);
        const auto content = scene.content();
        const ai::AiView view(scene.world, kStaffHouse, scene.rules, nullptr, nullptr, &content);
        const auto key = ai::object_key(ai::ObjKind::Offer, 0x8000'0001U);
        const auto plan =
            runtime::CourtPlanner().materialize(view, ai::GoalKind::GainFavor, key, CommandType::FireServant);
        REQUIRE(plan);
        REQUIRE(plan->assessment);
        CHECK(plan->assessment->cost.loss == 0);
        CHECK(plan->payment == 0);
        CHECK(plan->reserve == 500);
    }
    SUBCASE("one kopeck short keeps the current servant") {
        REQUIRE(scene.world.post_money(kStaffPayer, economy::LedgerCode::Adjustment, -1) == -1);
        CHECK(scene.orders().empty());
    }
    SUBCASE("replacement reserves the new wage in place of the old wage") {
        auto servant = *scene.world.find_court_servant(id);
        servant.wage_kop = 400;
        REQUIRE(scene.world.update_court_servant(servant));
        CHECK(scene.world.treasury(kStaffPayer) == 500);
        const auto orders = scene.orders();
        REQUIRE(orders.size() == 1);
        CHECK(orders.front().reserve == 500);
    }
    SUBCASE("missing market names keep the current servant") {
        scene.names.ids.clear();
        CHECK(scene.orders().empty());
    }
    SUBCASE("an unreliable replacement is insufficient") {
        scene.court.balance.unreliable_below = 81;
        CHECK(scene.orders().empty());
    }
    SUBCASE("the reliability threshold itself does not permit dismissal") {
        auto servant = *scene.world.find_court_servant(id);
        servant.loyalty = static_cast<std::uint8_t>(scene.court.balance.unreliable_below);
        REQUIRE(scene.world.update_court_servant(servant));
        CHECK(scene.orders().empty());
    }
    SUBCASE("debt keeps the servant even when the replacement is affordable") {
        REQUIRE(scene.world.set_initial_treasury(economy::AccountRef::crown(), 1000000));
        REQUIRE(scene.world.take_loan(kStaffHouse, 1, economy::EconomyRules::defaults().loans));
        CHECK(scene.orders().empty());
    }
}

TEST_CASE("ai court: replacement preview cannot bypass ordinary hire role capacity or ownership") {
    StaffScene scene;
    const auto own = scene.add(court::ServantRole::Steward);
    const auto foreign = scene.add(court::ServantRole::Steward, 60, DynastyId(2));
    CHECK(check_servant_replacement(scene.world, scene.court, &scene.names, kStaffHouse, own, 0)
              .denials.empty());
    CHECK_FALSE(check_servant_replacement(scene.world, scene.court, &scene.names, kStaffHouse, foreign, 0)
                    .denials.empty());
    CHECK_FALSE(check_servant_replacement(scene.world, scene.court, &scene.names, kStaffHouse, 999, 0)
                    .denials.empty());
    const auto command = Command{kStaffHouse, cmd::HireServant{court::ServantRole::Steward, 0}};
    const auto checked = validate(scene.world, command, scene.content(), CommandSource::Internal);
    REQUIRE_FALSE(checked);
    CHECK(checked.error().code == static_cast<std::uint16_t>(CourtDenial::RoleOccupied));
}

TEST_CASE("ai court: a suspended estate survey restores service even without a saved vacancy") {
    StaffScene scene;
    runtime::PlanFrame frame;
    frame.dynasty = kStaffHouse;
    frame.started = scene.world.today();
    frame.goals[0] = static_cast<std::uint8_t>(ai::GoalKind::GrowWealth);
    frame.planner = ai::PlannerId::Economy;
    frame.step = runtime::kSurveyStep;
    REQUIRE(scene.world.set_ai_frame(frame));
    (void)scene.world.advance_day();
    REQUIRE_FALSE(scene.orders().empty());
    SUBCASE("no gift available") {}
    SUBCASE("emperor gift on cooldown") {
        scene.court.balance.gift_max_kop = CourtRules::defaults().balance.gift_max_kop;
        const auto key = ai::object_key(ai::ObjKind::Dynasty, kStaffHouse.value());
        REQUIRE(scene.world.set_ai_cooldown(
            {kStaffHouse, ai::GoalKind::GainFavor, key, scene.world.today() + 30}));
    }
    const auto commands = scene.run(true);
    CHECK(std::ranges::any_of(commands, [](const auto& command) {
        return std::holds_alternative<cmd::HireServant>(command.payload);
    }));
    CHECK(std::ranges::none_of(commands, [](const auto& command) {
        return std::holds_alternative<cmd::GiftToEmperor>(command.payload);
    }));
}

TEST_CASE("ai court: emperor gift cooldown does not hide an affordable staff order") {
    StaffScene scene;
    scene.court.balance.gift_max_kop = CourtRules::defaults().balance.gift_max_kop;
    const auto key = ai::object_key(ai::ObjKind::Dynasty, kStaffHouse.value());
    REQUIRE(
        scene.world.set_ai_cooldown({kStaffHouse, ai::GoalKind::GainFavor, key, scene.world.today() + 30}));
    const auto commands = scene.run();
    CHECK(std::ranges::any_of(commands, [](const auto& command) {
        return std::holds_alternative<cmd::HireServant>(command.payload);
    }));
    CHECK(std::ranges::none_of(commands, [](const auto& command) {
        return std::holds_alternative<cmd::GiftToEmperor>(command.payload);
    }));
}

struct OfficeScene : StaffScene {
    court::VacancyId first = 0, second = 0;

    OfficeScene() {
        court.balance.ai_min_utility = -1000;
        court.balance.favor_weight_permille = 0;
        court.balance.opinion_weight_permille = 0;
        court.balance.rank_cap = 0;
        court.balance.party_balance_points = 0;
        court.balance.favourite_points = 0;
        court.balance.suspicion_weight_permille = 0;
        world.add_honor(kStaffHouse, 300);
        for (std::size_t i = 0; i < 2; ++i) {
            auto& office = court.offices[i];
            office.appointer = OfficeAppointer::Emperor;
            office.requirements = {};
            office.skill_weights.fill(i == 0 ? 0 : 1);
            const auto seat = world.add_court_vacancy({.type = office.slot,
                                                       .opened = world.today(),
                                                       .decide_by = world.today() + 30,
                                                       .previous_holder = {}});
            REQUIRE(seat);
            (i == 0 ? first : second) = *seat;
        }
        CharacterInit candidate;
        candidate.dynasty = kStaffHouse;
        candidate.sex = Sex::Male;
        candidate.birth_date = Date::from_ymd(1670, 1, 1);
        candidate.skills.fill(pat::core::Fixed32::from_int(10));
        REQUIRE(world.create_character(candidate).valid());
        rules.goals.office_base = 1000;
        rules.goals.office_per_holding = 0;
        rules.goals.min_utility = 0;
        for (auto& level : rules.difficulty)
            level.noise_pm = 0;
    }
};

TEST_CASE("ai court: an unprofitable legal vacancy does not hide a later petition") {
    OfficeScene scene;
    const auto cfg = scene.content();
    const ai::AiView view(scene.world, kStaffHouse, scene.rules, nullptr, nullptr, &cfg);
    const auto first = view.office_bid(scene.first);
    const auto second = view.office_bid(scene.second);
    REQUIRE(first);
    REQUIRE(second);
    CHECK(first->score == 0);
    CHECK(second->score > first->score);

    for (const bool limited : {false, true}) {
        CAPTURE(limited);
        WorkBudget budget;
        const auto cost = view.office_work();
        REQUIRE(cost > 0);
        budget.reset(limited ? cost : 2 * cost);
        runtime::TickReservations reservations;
        std::vector<Command> orders;
        runtime::DecisionLogWriter log(budget, scene.rules.budget);
        runtime::CommandSink sink(scene.world, kStaffHouse, cfg, reservations, orders, log);
        runtime::PassContext context{view, scene.rules, budget, sink, log, 17, 1};
        runtime::CourtPlanner planner;
        ai::Frame frame;
        frame.dynasty = kStaffHouse;
        frame.started = scene.world.today();
        ai::GoalFacts facts;

        auto result = planner.survey(context, facts, frame);
        if (limited) {
            REQUIRE(result == runtime::StepResult::NeedMoreBudget);
            CHECK(frame.cursor == ai::object_key(ai::ObjKind::Vacancy, scene.first));
            CHECK(context.quotes.empty());
            CHECK(budget.used() == cost);
            budget.reset(cost);
            result = planner.survey(context, facts, frame);
        }
        REQUIRE(result == runtime::StepResult::Done);
        CHECK(budget.used() == (limited ? cost : 2 * cost));
        CHECK(facts.best_office == second->score);
        REQUIRE(context.shortlist[static_cast<std::size_t>(ai::PlannerId::Court) - 1]);
        CHECK(context.shortlist[static_cast<std::size_t>(ai::PlannerId::Court) - 1]->object ==
              ai::object_key(ai::ObjKind::Vacancy, scene.second));
        CHECK(context.quotes.size() == 1);
        CHECK(orders.empty());
    }
}
}  // namespace
