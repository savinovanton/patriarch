#include "pat/sim/ai/command_sink.hpp"
#include "pat/sim/ai/faith_planner.hpp"
#include "pat/sim/ai/text.hpp"
#include "pat/sim/economy/money.hpp"

#include <doctest/doctest.h>

#include <algorithm>

#include "religion_ai_fixture.hpp"

namespace {
using namespace pat::test::religion_ai;
namespace runtime = pat::sim::ai::runtime;

std::vector<ai::FaithChoice> choices(const Scene& scene, std::size_t index) {
    const auto content = scene.content();
    const ai::AiView view(scene.world, scene.houses[index], scene.policies, nullptr, nullptr, &content);
    return view.faith_choices();
}
void open_council(Scene& scene, rel::HeadForm form = rel::HeadForm::Patriarch) {
    auto church = scene.world.religion().church;
    church.council_stage = rel::CouncilStage::Convened;
    church.council_form = form;
    church.council_opened = scene.world.today();
    church.council_due = scene.world.today() + scene.religion.council_duration_days;
    REQUIRE(scene.world.set_church_state(church));
}
}  // namespace

TEST_CASE("ai faith planner: shared evaluation validates a stance and charges at most 200 WU") {
    Scene scene;
    scene.manage(1);
    const auto content = scene.content();
    const ai::AiView view(scene.world, scene.houses[1], scene.policies, nullptr, nullptr, &content);
    WorkBudget budget;
    budget.reset(199);
    runtime::DecisionLogWriter log;
    runtime::TickReservations reservations;
    std::vector<Command> emitted;
    runtime::CommandSink sink(scene.world, scene.houses[1], content, reservations, emitted, log);
    runtime::PassContext context{view, scene.policies, budget, sink, log};
    context.goal_ap = ai::kMaxAp;
    for (auto& rating : context.ratings)
        rating = {10000, 10000};
    runtime::FaithPlanner planner;
    CHECK(planner.id() == ai::PlannerId::Faith);
    runtime::PlanFrame frame;
    frame.started = scene.world.today();
    auto facts = view.goal_facts();
    CHECK(planner.survey(context, facts, frame) == runtime::StepResult::NeedMoreBudget);
    CHECK(budget.used() == 0);
    budget.reset(200);
    const auto hash = scene.world.compute_hash();
    REQUIRE(planner.survey(context, facts, frame) == runtime::StepResult::Done);
    CHECK(facts.protection);
    REQUIRE(planner.step(context, ai::GoalKind::ProtectSelf, frame) == runtime::StepResult::Done);
    const auto plan = planner.materialize(
        view, ai::GoalKind::ProtectSelf, frame.best_key, static_cast<CommandType>(frame.best_tag));
    REQUIRE(plan);
    REQUIRE(plan->detail);
    CHECK(plan->detail->reason == 401);
    CHECK(plan->detail->top[0].code == 21701);
    CHECK(plan->detail->top[0].value == 80);
    CHECK(validate(scene.world, {scene.houses[1], plan->payload}, content, CommandSource::Internal));
    CHECK(planner.step(context, ai::GoalKind::GainFavor, frame) != runtime::StepResult::NeedMoreBudget);
    CHECK(budget.used() == 200);
    CHECK(scene.world.compute_hash() == hash);
    CHECK(ai::attention_cost(scene.policies.command_costs, CommandType::SetFaithStance) == 6);
    CHECK(ai::attention_cost(scene.policies.command_costs, CommandType::DonateToChurch) == 2);
}

TEST_CASE("ai faith planner: resuming refreshes its score and receipt without paying twice") {
    Scene scene;
    scene.manage(1);
    const auto offers = choices(scene, 1);
    const auto offer = std::ranges::find(offers, ai::GoalKind::ProtectSelf, &ai::FaithChoice::goal);
    REQUIRE(offer != offers.end());
    bool own_winner = true;
    SUBCASE("replace the saved faith score") {}
    SUBCASE("preserve another domain's winner") {
        own_winner = false;
    }
    const auto content = scene.content();
    const ai::AiView view(scene.world, scene.houses[1], scene.policies, nullptr, nullptr, &content);
    WorkBudget budget;
    budget.reset(199);
    runtime::DecisionLogWriter log;
    runtime::TickReservations reservations;
    std::vector<Command> emitted;
    runtime::CommandSink sink(scene.world, scene.houses[1], content, reservations, emitted, log);
    runtime::PassContext context{view, scene.policies, budget, sink, log};
    context.goal_ap = ai::kMaxAp;
    runtime::FaithPlanner planner;
    runtime::PlanFrame frame;
    frame.started = scene.world.today() - 1;
    frame.planner = ai::PlannerId::Faith;
    frame.goals[0] = static_cast<std::uint8_t>(ai::GoalKind::ProtectSelf);
    frame.best_key =
        own_winner ? offer->assessment.object : ai::object_key(ai::ObjKind::Person, scene.heads[1].value());
    frame.best_tag =
        own_winner ? offer->assessment.tag : static_cast<std::uint16_t>(CommandType::SetEducation);
    frame.best_score = ai::kMaxUtility;
    frame.cursor = own_winner ? frame.best_key : 0;
    const auto saved_key = frame.best_key;
    const auto hash = scene.world.compute_hash();
    CHECK(planner.step(context, ai::GoalKind::ProtectSelf, frame) == runtime::StepResult::NeedMoreBudget);
    CHECK(budget.used() == 0);
    CHECK_FALSE(context.faith_orders.has_value());
    CHECK(frame.best_score == ai::kMaxUtility);
    budget.reset(200);
    const auto result = planner.step(context, ai::GoalKind::ProtectSelf, frame);
    CHECK(budget.used() == 200);
    const auto& rating = context.ratings[ai::goal_index(ai::GoalKind::ProtectSelf)];
    CHECK(rating.net > 0);
    if (own_winner) {
        REQUIRE(result == runtime::StepResult::Done);
        REQUIRE(context.quotes.size() == 1);
        const auto& plan = context.quotes.front();
        REQUIRE(plan.assessment.has_value());
        REQUIRE(plan.detail.has_value());
        CHECK(plan.detail->reason == offer->detail.reason);
        CHECK(plan.assessment->goal_net == rating.net);
        CHECK(frame.cursor == frame.best_key);
        CHECK(frame.best_score < ai::kMaxUtility);
        // The journal may retain yesterday's goal utility; the quote must carry today's score.
        CHECK(ai::candidate_score(context.decision_rules(), ai::kMaxUtility, *plan.assessment) ==
              frame.best_score);
    } else {
        CHECK(result == runtime::StepResult::Nothing);
        CHECK(frame.best_key == saved_key);
        CHECK(frame.best_score == ai::kMaxUtility);
        CHECK(context.quotes.empty());
        CHECK(context.explanations.size() == 1);
    }
    CHECK(planner.step(context, ai::GoalKind::ProtectSelf, frame) == result);
    CHECK(budget.used() == 200);
    if (!own_winner)
        CHECK(context.explanations.size() == 1);
    CHECK(scene.world.compute_hash() == hash);
    CHECK(emitted.empty());
}

TEST_CASE("ai faith planner: AI-A4 hidden foreign state preserves actions reasons and work") {
    Scene scene;
    scene.manage(1);
    Scene changed = scene;
    changed.world.set_character_piety(changed.heads[2], pat::core::Fixed32::from_int(1));
    changed.world.set_character_health(changed.heads[2], pat::core::Fixed32::from_int(10));
    const std::array<std::uint16_t, 1> foreign_traits{1};
    REQUIRE(changed.world.set_character_traits(changed.heads[2], foreign_traits));
    REQUIRE(changed.world.post_money(economy::AccountRef::of(changed.houses[2]),
                                     economy::LedgerCode::TaxNobility,
                                     -999993) == -999993);
    const auto before = choices(scene, 1);
    const auto after = choices(changed, 1);
    REQUIRE(before.size() == after.size());
    REQUIRE_FALSE(before.empty());
    for (std::size_t i = 0; i < before.size(); ++i) {
        CHECK(before[i].order == after[i].order);
        CHECK(before[i].assessment.domain_pm == after[i].assessment.domain_pm);
        CHECK(before[i].assessment.cost == after[i].assessment.cost);
        CHECK(before[i].detail == after[i].detail);
    }
    const auto a = scene.content();
    const auto b = changed.content();
    const ai::AiView original(scene.world, scene.houses[1], scene.policies, nullptr, nullptr, &a);
    const ai::AiView altered(changed.world, changed.houses[1], changed.policies, nullptr, nullptr, &b);
    CHECK(original.faith_work() == altered.faith_work());
}

TEST_CASE("ai faith planner: council gifts honor faith bias loyalists and treasury share") {
    Scene scene;
    scene.manage(2, ai::Archetype::Pious);
    open_council(scene);
    const auto offers = choices(scene, 2);
    REQUIRE(offers.size() == 1);
    const auto* donation = std::get_if<cmd::DonateToChurch>(&offers.front().order);
    REQUIRE(donation);
    CHECK(donation->purpose == static_cast<std::uint8_t>(rel::DonationPurpose::Council));
    CHECK(donation->amount_kop <=
          economy::mul_permille(
              1000000,
              scene.policies.archetypes[static_cast<std::size_t>(ai::Archetype::Pious) - 1].gift_share_pm));
    CHECK(offers.front().detail.reason == 406);
    CHECK(offers.front().assessment.domain_pm == 1500);
    scene.manage(2, ai::Archetype::Loyalist);
    CHECK(choices(scene, 2).empty());
    std::array<ai::LogEntry, 2> notes;
    const auto content = scene.content();
    const ai::AiView loyalist(scene.world, scene.houses[2], scene.policies, nullptr, nullptr, &content);
    CHECK(loyalist.faith_choices(&notes).empty());
    CHECK(notes[1].reason == 405);
    open_council(scene, rel::HeadForm::Synod);
    CHECK_FALSE(choices(scene, 2).empty());
    for (std::uint16_t code = 400; code <= 409; ++code)
        CHECK_FALSE(ai::reason_key(code).empty());
}

TEST_CASE("ai faith planner: a church favor gift respects the treasury share") {
    Scene scene;
    scene.manage(2, ai::Archetype::Pious);
    auto position = scene.world.dynasty_faith(scene.houses[2]);
    position.favor_x100 = 2000;
    REQUIRE(scene.world.set_dynasty_faith(position));
    const auto offers = choices(scene, 2);
    REQUIRE(offers.size() == 1);
    const auto* donation = std::get_if<cmd::DonateToChurch>(&offers.front().order);
    REQUIRE(donation);
    CHECK(donation->purpose == static_cast<std::uint8_t>(rel::DonationPurpose::General));
    CHECK(offers.front().detail.reason == 404);
    CHECK(donation->amount_kop ==
          economy::mul_permille(
              1000000,
              scene.policies.archetypes[static_cast<std::size_t>(ai::Archetype::Pious) - 1].gift_share_pm));
}

TEST_CASE("ai faith planner: autonomous council gift requires piety reserve and one gift") {
    Scene scene;
    open_council(scene);
    const auto content = scene.content();
    const ai::AiView view(scene.world, scene.houses[2], scene.policies, nullptr, nullptr, &content);
    const auto donation = view.faith_council_donation();
    REQUIRE(donation);
    CHECK(donation->amount_kop == scene.religion.council_ai_donation_rub * economy::kKopecksPerRouble);
    scene.world.set_character_piety(scene.heads[2], pat::core::Fixed32::from_int(69));
    CHECK_FALSE(view.faith_council_donation());
    scene.world.set_character_piety(scene.heads[2], pat::core::Fixed32::from_int(70));
    REQUIRE(scene.world.post_money(economy::AccountRef::of(scene.houses[2]),
                                   economy::LedgerCode::TaxNobility,
                                   donation->amount_kop * 6 - 1 - 1000000) ==
            donation->amount_kop * 6 - 1 - 1000000);
    CHECK_FALSE(view.faith_council_donation());
    REQUIRE(scene.world.post_money(
                economy::AccountRef::of(scene.houses[2]), economy::LedgerCode::TaxNobility, 1) == 1);
    REQUIRE(view.faith_council_donation());
    apply(scene.world, {scene.houses[2], *donation}, content);
    CHECK_FALSE(view.faith_council_donation());
}
