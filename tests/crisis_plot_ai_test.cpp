#include "pat/sim/ai/tables.hpp"
#include "pat/sim/calendar.hpp"
#include "pat/sim/crisis/claims.hpp"
#include "pat/sim/crisis/plot_ai.hpp"
#include "pat/sim/crisis/plot_math.hpp"
#include "pat/sim/crisis/stance.hpp"
#include "pat/sim/system.hpp"

#include <doctest/doctest.h>

#include <array>
#include <cstddef>
#include <variant>
#include <vector>

#include "crisis_plot_fixture.hpp"
#include "world_fixture.hpp"

namespace {

using namespace pat::test::crisis_plot;
using namespace pat::sim;
using namespace pat::sim::crisis;

std::vector<Command> choose(Fixture& f, const cmd::SetStance& projected) {
    return stance_actions(f.world, f.content(), projected);
}

}  // namespace

TEST_CASE("crisis plot AI: a loyalist waits two months from the first public rumour and never acts for the "
          "player") {
    Fixture f;
    const auto id = f.start();
    const cmd::SetStance loyal{kAlly, Stance::Loyalist, 3000};
    CHECK(choose(f, loyal).empty());
    // The creation date is not a public rumour.
    while (f.world.today() < date_plus_months(kStart, 3))
        (void)f.world.advance_day();
    const auto seen = f.world.today();
    const auto update = [&](std::int32_t exposure) {
        const auto& plot = *f.world.find_crisis_plot(id);
        const Command order{
            {},
            cmd::AdvancePlot{
                id, cmd::AdvancePlot::kWeekly, plot.readiness_x100, plot.secrecy_x100, exposure, plot.known}};
        const auto result =
            process_commands(f.world, {&order, 1}, CommandSource::Internal, f.log, f.content());
        REQUIRE(result.rejected == 0);
    };
    update(2999);
    CHECK(choose(f, loyal).empty());
    update(3000);
    CHECK(choose(f, loyal).empty());
    while (f.world.today() < date_plus_months(seen, 2) - 1)
        (void)f.world.advance_day();
    update(3100);
    CHECK(choose(f, loyal).empty());
    (void)f.world.advance_day();
    const auto orders = choose(f, loyal);
    REQUIRE(orders.size() == 1);
    CHECK(orders.front().actor == kAlly);
    const auto* report = std::get_if<cmd::Denounce>(&orders.front().payload);
    REQUIRE(report);
    CHECK(report->accused == kOrganizer);
    CHECK(report->plot == id);
    pat::test::start_game(f.world, kAlly);
    CHECK(choose(f, loyal).empty());
}

TEST_CASE("crisis plot AI: only a visible plot can recruit a newly willing house") {
    Fixture f;
    const auto id = f.start();
    REQUIRE(f.world.set_crisis_stance({kAlly, Stance::Loyalist, 7500, kStart}));
    const cmd::SetStance plotter{kAlly, Stance::Plotter, -3500};
    CHECK(choose(f, plotter).empty());

    auto plot = *f.world.find_crisis_plot(id);
    plot.exposure_x100 = 3000;
    REQUIRE(f.world.update_crisis_plot(plot));
    const auto threshold = f.rules->balance.plot_accept_threshold * 100;
    CHECK(invite_score_x100(f.world, plot, kAlly, *f.rules, *f.court_rules) < threshold);
    CHECK(invite_score_x100(f.world, plot, plotter, *f.rules, *f.court_rules) >= threshold);
    const auto orders = choose(f, plotter);
    REQUIRE(orders.size() == 1);
    CHECK(orders.front().actor == kAlly);
    const auto* join = std::get_if<cmd::JoinPlot>(&orders.front().payload);
    REQUIRE(join != nullptr);
    const cmd::JoinPlot accepted{id, kAlly, f.head(kAlly)};
    CHECK(*join == accepted);

    CHECK(choose(f, {kAlly, Stance::Opportunist, 0}).empty());
    pat::test::start_game(f.world, kAlly);
    CHECK(choose(f, plotter).empty());
}

TEST_CASE("crisis plot AI: a new plot requires unrest and a strong eligible claim") {
    Fixture f;
    const cmd::SetStance plotter{kOrganizer, Stance::Plotter, -4500};
    CHECK(choose(f, plotter).empty());

    auto realm = f.world.crisis().realm;
    realm.phase = realm.max_phase = 1;
    realm.phase_since = kStart;
    REQUIRE(f.world.set_crisis_realm(realm));
    const auto score = claim_strength(f.world, f.candidate, realm.emperor, f.content()).strength_x100;
    CHECK(score >= f.rules->balance.stance_ai_candidate_min * 100);
    const auto orders = choose(f, plotter);
    REQUIRE(orders.size() == 1);
    CHECK(orders.front() == f.start_order());

    REQUIRE(score < kMaxPointsX100);
    f.rules->balance.stance_ai_candidate_min = score / 100 + 1;
    CHECK(choose(f, plotter).empty());

    realm.emperor = {};
    realm.interregnum_since = kStart;
    realm.interregnum_until = kStart + 10;
    realm.interregnum_reason = InterregnumReason::NoHeir;
    realm.phase = realm.max_phase = kCoupWindowPhase;
    REQUIRE(f.world.set_crisis_realm(realm));
    f.rules->balance.stance_ai_candidate_min = 0;
    const auto vacant = choose(f, plotter);
    REQUIRE(vacant.size() == 1);
    auto expected = f.start_order();
    std::get<cmd::StartPlot>(expected.payload).target = {};
    CHECK(vacant.front() == expected);
    CHECK(validate(f.world, vacant.front(), f.content()).has_value());
}

TEST_CASE("crisis plot AI: a ready commitment does not block a later forming pledge") {
    Fixture f;
    const auto first = f.start();
    const auto second = f.world.crisis().realm.next_plot_id;
    REQUIRE(
        f.execute({{kPlayer,
                    cmd::StartPlot{PlotKind::ChangeSovereign, f.candidate, f.head(kCrown), f.head(kPlayer)}}})
            .applied == 1);

    const auto first_member = f.head(kAlly);
    const auto second_member = f.person(kAlly);
    REQUIRE(f.world.add_crisis_plot_member(
        {.plot = first, .character = first_member, .dynasty = kAlly, .joined = kStart}));
    REQUIRE(f.world.add_crisis_plot_member(
        {.plot = second, .character = second_member, .dynasty = kAlly, .joined = kStart}));
    const auto ready = [&](PlotId id) {
        auto plot = *f.world.find_crisis_plot(id);
        plot.state = PlotState::Ready;
        plot.readiness_x100 = kMaxPointsX100;
        REQUIRE(f.world.update_crisis_plot(plot));
    };
    ready(first);
    REQUIRE(f.world.set_initial_treasury(economy::AccountRef::of(kAlly), 24000));
    auto realm = f.world.crisis().realm;
    realm.phase = realm.max_phase = 1;
    realm.phase_since = kStart;
    REQUIRE(f.world.set_crisis_realm(realm));
    f.rules->balance.stance_ai_candidate_min = 0;

    const cmd::SetStance plotter{kAlly, Stance::Plotter, -4500};
    const auto orders = choose(f, plotter);
    REQUIRE_FALSE(orders.empty());
    for (const auto& order : orders) {
        const auto* contribution = std::get_if<cmd::ContributeToPlot>(&order.payload);
        REQUIRE(contribution != nullptr);
        CHECK(contribution->plot == second);
        CHECK(contribution->character == second_member);
    }

    ready(second);
    CHECK(choose(f, plotter).empty());
}

TEST_CASE("crisis plot AI: the monthly contribution uses a quarter of remaining house capacity") {
    Fixture f;
    const auto purse = economy::AccountRef::of(kOrganizer);
    REQUIRE(f.world.set_initial_treasury(purse, 24000));
    f.world.add_honor(kOrganizer, 400);
    const auto organizer = f.head(kOrganizer);
    f.world.set_character_skill(organizer, Skill::Intrigue, pat::core::Fixed32::from_int(16));
    const auto id = f.start();
    REQUIRE(
        f.execute({{kOrganizer, cmd::ContributeToPlot{id, organizer, Contribution::Influence, 4}}}).applied ==
        1);

    const auto orders = choose(f, {kOrganizer, Stance::Plotter, -4500});
    REQUIRE(orders.size() == kContributionKinds);
    constexpr std::array expected{3, 3, 1, 1, 4};
    for (const Command& command : orders) {
        CHECK(command.actor == kOrganizer);
        const auto* contribution = std::get_if<cmd::ContributeToPlot>(&command.payload);
        REQUIRE(contribution != nullptr);
        CHECK(contribution->plot == id);
        CHECK(contribution->character == organizer);
        const auto kind = static_cast<std::size_t>(contribution->kind);
        REQUIRE(kind < expected.size());
        CHECK(contribution->points == expected[kind]);
    }
    const auto applied = process_commands(f.world, orders, CommandSource::Internal, f.log, f.content());
    CHECK(applied.applied == orders.size());
    CHECK(plot_strength(f.world, id) == 16);
    CHECK(f.world.treasury(purse) == 18000);
    pat::test::require_valid(f.world);
}

TEST_CASE("crisis stance actions: pure proposals and the legacy wrapper agree") {
    Fixture f;
    auto realm = f.world.crisis().realm;
    realm.phase = realm.max_phase = 1;
    realm.phase_since = kStart;
    REQUIRE(f.world.set_crisis_realm(realm));
    const cmd::SetStance projected{kOrganizer, Stance::Plotter, -4500};
    const auto content = f.content();
    const auto hash = f.world.compute_hash();
    const auto proposed = stance_actions(f.world, content, projected);
    REQUIRE(proposed.size() == 1);
    CHECK(proposed.front() == f.start_order());
    CHECK(stance_actions(f.world, content, projected) == proposed);
    CHECK(f.world.compute_hash() == hash);

    pat::core::Arena scratch;
    WorkBudget budget;
    SerialExecutor executor;
    std::vector<Command> orders;
    TickContext context{f.world.today(), {}, 0, scratch, budget, executor, orders};
    context.content = &content;
    consider_plot(f.world, context, projected);
    CHECK(orders == proposed);
    CHECK(f.world.compute_hash() == hash);
}

TEST_CASE("crisis stance actions: interregnum support needs no court content and respects the handoff") {
    Fixture f;
    auto realm = f.world.crisis().realm;
    realm.emperor = {};
    realm.interregnum_since = kStart;
    realm.interregnum_until = kStart + 10;
    realm.interregnum_reason = InterregnumReason::NoHeir;
    realm.phase = realm.max_phase = kCoupWindowPhase;
    REQUIRE(f.world.set_crisis_realm(realm));
    auto content = f.content();
    content.court = nullptr;
    const cmd::SetStance opportunist{kAlly, Stance::Opportunist, 0};
    const auto hash = f.world.compute_hash();
    const auto orders = stance_actions(f.world, content, opportunist);
    REQUIRE(orders.size() == 1);
    CHECK(orders.front() == Command{kAlly, cmd::SupportClaim{f.candidate, 1}});
    CHECK(validate(f.world, orders.front(), content, CommandSource::Internal).has_value());
    CHECK(f.world.compute_hash() == hash);

    REQUIRE(f.world.set_crisis_claim_support({kAlly, f.candidate, kStart}));
    CHECK(stance_actions(f.world, content, opportunist).empty());
    REQUIRE(f.world.remove_crisis_claim_support(kAlly));
    realm.interregnum_until = kStart + 1;
    REQUIRE(f.world.set_crisis_realm(realm));
    CHECK(stance_actions(f.world, content, opportunist).empty());
    realm.interregnum_until = kStart + 10;
    REQUIRE(f.world.set_crisis_realm(realm));
    pat::test::start_game(f.world, kAlly);
    CHECK(stance_actions(f.world, content, opportunist).empty());
}

TEST_CASE("crisis stance: managed and player houses receive reviews but only background houses act") {
    for (const auto stance : {Stance::Plotter, Stance::Opportunist}) {
        for (const auto mode :
             {HouseAiMode::None, HouseAiMode::Agent, HouseAiMode::Background, HouseAiMode::Player}) {
            CAPTURE(stance);
            CAPTURE(mode);
            Fixture f;
            while (!is_monthly_slot(kOrganizer.value(), f.world.today())) {
                (void)f.world.advance_day();
            }
            auto realm = f.world.crisis().realm;
            realm.authority_x100 = 5000;
            realm.phase = realm.max_phase = 1;
            realm.phase_since = f.world.today();
            if (stance == Stance::Opportunist) {
                realm.emperor = {};
                realm.interregnum_since = f.world.today();
                realm.interregnum_until = f.world.today() + 10;
                realm.interregnum_reason = InterregnumReason::NoHeir;
                realm.phase = realm.max_phase = kCoupWindowPhase;
            }
            REQUIRE(f.world.set_crisis_realm(realm));
            if (mode == HouseAiMode::Player) {
                pat::test::start_game(f.world, kOrganizer);
            }
            REQUIRE(f.world.enable_ai(ai::Difficulty::Realistic, 0));
            if (mode != HouseAiMode::None) {
                ai::Agent agent;
                agent.dynasty = kOrganizer;
                agent.mode = mode;
                agent.due = f.world.today();
                REQUIRE(f.world.set_ai_agent(agent));
            }
            REQUIRE(f.world.set_crisis_stance(
                {kOrganizer, stance, stance == Stance::Plotter ? -4500 : 0, f.world.today() - 100}));
            const auto content = f.content();
            const auto snapshot = calculate_stance(f.world, *f.rules, kOrganizer, content.court);
            REQUIRE(snapshot.has_value());
            REQUIRE(snapshot->stance == stance);
            const auto proposals = stance_actions(f.world, content, *snapshot);
            if (mode == HouseAiMode::Player) {
                REQUIRE(proposals.empty());
            } else {
                REQUIRE(proposals.size() == 1);
            }

            pat::core::Arena scratch;
            WorkBudget budget;
            SerialExecutor executor;
            std::vector<Command> orders;
            TickContext context{f.world.today(), {}, 0, scratch, budget, executor, orders};
            context.content = &content;
            make_stance_system(f.rules)->run(f.world, context);
            const bool acts = mode == HouseAiMode::None || mode == HouseAiMode::Background;
            REQUIRE(orders.size() == (acts ? 2 : 1));
            CHECK(orders.front() == Command{{}, *snapshot});
            if (acts) {
                CHECK(orders.back() == proposals.front());
            }
        }
    }
}
