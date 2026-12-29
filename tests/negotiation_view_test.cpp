#include "pat/game/negotiation_view.hpp"
#include "pat/game/tooltip_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/marriage_score.hpp"
#include "pat/sim/marriage_text.hpp"

#include <string>

#include "marriage_test_fixture.hpp"
#include "ui_loc_fixture.hpp"

namespace {

using namespace pat;
using namespace pat::sim;
namespace bridge = pat::game;

struct Scene : test::marriage::Scene {
    MarriageRules rules = MarriageRules::defaults();

    Scene() {
        REQUIRE(world.set_dynasty_head(groom_house, groom));
        REQUIRE(world.set_dynasty_head(bride_house, bride));
    }

    void player(DynastyId dynasty) {
        sim::game::Setup setup;
        setup.scenario_key = "m1";
        setup.start_date = world.today();
        setup.player = dynasty;
        REQUIRE(world.create_game(setup, sim::game::Goal::Survive));
        rules.matchmaker.ai_may_propose_to_player = true;
    }

    void execute(const Command& command) {
        const CommandContent content{nullptr, nullptr, &rules, nullptr, nullptr};
        REQUIRE(validate(world, command, content).has_value());
        apply(world, command, content);
    }

    family::Negotiation send(DynastyId initiator) {
        execute({initiator, cmd::SendMarriageEnvoy{groom, bride, 0}});
        REQUIRE(world.family().negotiations.size() == 1);
        return world.family().negotiations.front();
    }

    void advance_to(Date date) {
        while (world.today() < date) {
            (void)world.advance_day();
        }
    }
};

ui::DiplomacyRequest request_for(const ui::DiplomacySnapshot& snapshot,
                                 const ui::IncomingOffer& offer,
                                 ui::DiplomacyAction action) {
    return {1, snapshot.revision, action, offer.house, offer.id};
}

}  // namespace

TEST_CASE("negotiation view follows the saved proposal and both houses through a player reply") {
    const auto& loc = test::ui_localizer();
    Scene scene;
    scene.player(scene.groom_house);
    scene.rules.negotiation.max_parallel_negotiations = 1;
    REQUIRE(scene.world.enable_economy());
    const auto payer = economy::AccountRef::of(scene.bride_house);
    REQUIRE(scene.world.set_initial_treasury(payer, envoy_cost(scene.rules, false)));

    const auto before = bridge::negotiation_state_view(loc, scene.world, scene.rules, scene.bride_house);
    CHECK(before.can_start_new);
    CHECK(before.pending.empty());
    CHECK(before.last_outcomes.empty());
    ui::DiplomacySnapshot snapshot;
    snapshot.revision = 42;
    ui::IncomingOffer alliance;
    alliance.id = "alliance:1";
    alliance.house = std::to_string(scene.bride_house.value());
    alliance.terms = "alliance terms";
    snapshot.inbox.push_back(alliance);
    CHECK_FALSE(bridge::refresh_marriage_inbox(snapshot, loc, scene.world, scene.rules, scene.groom_house));

    const auto proposal = scene.send(scene.bride_house);
    const auto saved = scene.world.compute_hash();
    const auto waiting = bridge::negotiation_state_view(loc, scene.world, scene.rules, scene.bride_house);
    REQUIRE(waiting.pending.size() == 1);
    const auto& pending = waiting.pending.front();
    CHECK(pending.negotiation == proposal.id);
    CHECK(pending.groom.id == bridge::family_id(scene.world, proposal.groom));
    CHECK(pending.bride.id == bridge::family_id(scene.world, proposal.bride));
    CHECK(pending.initiator.id == pending.bride_house.id);
    CHECK(pending.responder.id == pending.groom_house.id);
    CHECK(pending.state == "Ожидание ответа");
    CHECK(pending.sent == bridge::format_date(loc, proposal.sent));
    CHECK(pending.answer_due == bridge::format_date(loc, proposal.answer_due));
    CHECK(pending.days_left == scene.rules.negotiation.answer_days);
    CHECK(pending.cost_kop == proposal.cost_kop);
    CHECK(pending.cost == bridge::format_money(loc, proposal.cost_kop));
    CHECK_FALSE(pending.reply.has_value());
    CHECK_FALSE(waiting.can_start_new);
    REQUIRE(waiting.denials.size() == 1);
    CHECK(waiting.denials.front().code == static_cast<std::uint16_t>(MarriageDenial::HouseBusy));

    const auto receiving = bridge::negotiation_state_view(loc, scene.world, scene.rules, scene.groom_house);
    REQUIRE(receiving.pending.size() == 1);
    REQUIRE(receiving.pending.front().reply.has_value());
    CHECK(receiving.pending.front().reply->accept_disabled_reason.empty());
    CHECK(receiving.pending.front().reply->refuse_disabled_reason.empty());
    CHECK(bridge::negotiation_state_view(loc, scene.world, scene.rules, scene.third_house).pending.empty());
    CHECK_FALSE(bridge::refresh_marriage_inbox(snapshot, loc, scene.world, scene.rules, scene.bride_house));
    CHECK(bridge::refresh_marriage_inbox(snapshot, loc, scene.world, scene.rules, scene.groom_house));
    CHECK_FALSE(bridge::refresh_marriage_inbox(snapshot, loc, scene.world, scene.rules, scene.groom_house));
    CHECK(snapshot.revision == 42);
    REQUIRE(snapshot.inbox.size() == 2);
    CHECK(snapshot.inbox.front() == alliance);
    CHECK(snapshot.inbox.back().kind == ui::OfferKind::Marriage);
    CHECK(snapshot.inbox.back().title == "Брачное предложение");
    CHECK(snapshot.inbox.back().counter_label.empty());
    CHECK(snapshot.inbox.back().terms.find(bridge::format_money(loc, proposal.dowry_kop)) !=
          std::string::npos);

    auto action = ui::DiplomacyAction::Accept;
    SUBCASE("accept") {}
    SUBCASE("refuse") {
        action = ui::DiplomacyAction::Refuse;
    }
    const auto request = request_for(snapshot, snapshot.inbox.back(), action);
    CHECK_FALSE(
        bridge::marriage_inbox_response(scene.world, scene.rules, scene.bride_house, snapshot, request)
            .has_value());
    const auto reply =
        bridge::marriage_inbox_response(scene.world, scene.rules, scene.groom_house, snapshot, request);
    REQUIRE(reply.has_value());
    CHECK(reply->negotiation == proposal.id);
    CHECK(scene.world.compute_hash() == saved);

    scene.execute({scene.groom_house, *reply});
    const auto answered = bridge::negotiation_state_view(loc, scene.world, scene.rules, scene.bride_house);
    CHECK(answered.pending.empty());
    CHECK(answered.can_start_new);
    REQUIRE(answered.last_outcomes.size() == 1);
    const auto& outcome = answered.last_outcomes.front();
    CHECK(outcome.negotiation == proposal.id);
    const bool accepting = action == ui::DiplomacyAction::Accept;
    CHECK(outcome.result == (accepting ? ui::NegotiationResult::Accepted : ui::NegotiationResult::Refused));
    CHECK(outcome.terms.empty());
    CHECK_FALSE(outcome.score.has_value());
    CHECK_FALSE(outcome.answer_explanation.has_value());
    CHECK(outcome.reason.empty());
    CHECK(scene.world.family().betrothals.size() == (accepting ? 1U : 0U));
    CHECK_FALSE(
        bridge::marriage_inbox_response(scene.world, scene.rules, scene.groom_house, snapshot, request)
            .has_value());
    CHECK(bridge::refresh_marriage_inbox(snapshot, loc, scene.world, scene.rules, scene.groom_house));
    REQUIRE(snapshot.inbox.size() == 1);
    CHECK(snapshot.inbox.front() == alliance);
}

TEST_CASE("marriage inbox rejects requests for different terms, offers, or days") {
    const auto& loc = test::ui_localizer();
    Scene scene;
    scene.player(scene.bride_house);
    auto proposal = scene.send(scene.groom_house);
    ui::DiplomacySnapshot snapshot;
    snapshot.revision = 7;
    CHECK(bridge::refresh_marriage_inbox(snapshot, loc, scene.world, scene.rules, scene.bride_house));
    REQUIRE(snapshot.inbox.size() == 1);
    const auto request = request_for(snapshot, snapshot.inbox.front(), ui::DiplomacyAction::Accept);

    SUBCASE("wrong terms in the world") {
        ++proposal.dowry_kop;
        REQUIRE(scene.world.update_family_negotiation(proposal.id, proposal));
    }
    SUBCASE("stale revision") {
        ++snapshot.revision;
    }
    SUBCASE("unrelated offer") {
        snapshot.inbox.front().kind = ui::OfferKind::Pledge;
    }
    SUBCASE("forged offer terms") {
        snapshot.inbox.front().command_terms.clear();
    }
    SUBCASE("already due on the displayed day") {
        scene.advance_to(proposal.answer_due - 1);
        REQUIRE(
            bridge::marriage_inbox_response(scene.world, scene.rules, scene.bride_house, snapshot, request)
                .has_value());
        scene.advance_to(proposal.answer_due);
        const auto due = bridge::negotiation_state_view(loc, scene.world, scene.rules, scene.bride_house);
        REQUIRE(due.pending.size() == 1);
        CHECK(due.pending.front().days_left == 0);
        REQUIRE(due.pending.front().reply.has_value());
        CHECK(due.pending.front().reply->accept_disabled_reason == "Срок для ответа истёк");
    }
    CHECK_FALSE(
        bridge::marriage_inbox_response(scene.world, scene.rules, scene.bride_house, snapshot, request)
            .has_value());
}

TEST_CASE("negotiation view exposes the stored NPC refusal explanation") {
    const auto& loc = test::ui_localizer();
    Scene scene;
    scene.player(scene.groom_house);
    scene.rules.score.accept_threshold = 1000;
    const auto proposal = scene.send(scene.groom_house);
    scene.advance_to(proposal.answer_due);
    const auto response = compute_marriage_response(scene.world, scene.rules, proposal.id);
    REQUIRE(response.has_value());
    scene.execute({{}, *response});

    const auto saved = scene.world.compute_hash();
    const auto view = bridge::negotiation_state_view(loc, scene.world, scene.rules, scene.groom_house);
    REQUIRE(view.last_outcomes.size() == 1);
    const auto& outcome = view.last_outcomes.front();
    CHECK(outcome.result == ui::NegotiationResult::Refused);
    CHECK(outcome.reason_code == response->reason);
    CHECK(outcome.reason == loc.format(marriage_term_key(response->reason)));
    CHECK(outcome.score == response->score);
    CHECK(outcome.threshold == response->threshold);
    REQUIRE(outcome.answer_explanation.has_value());
    CHECK(outcome.answer_explanation->label == outcome.label);
    CHECK(outcome.answer_explanation->value ==
          bridge::format_breakdown_value(loc,
                                         economy::Unit::Points,
                                         static_cast<std::int64_t>(response->score) * core::Fixed32::one_raw,
                                         false));
    REQUIRE(outcome.terms.size() == response->terms.size());
    for (std::size_t i = 0; i < outcome.terms.size(); ++i) {
        CHECK(outcome.terms[i].points == response->terms[i]);
        CHECK(outcome.terms[i].label == loc.format(marriage_term_key(outcome.terms[i].code)));
    }
    CHECK(scene.world.compute_hash() == saved);
}

TEST_CASE("negotiation reply summary uses saved public factors and keeps the actual total") {
    const auto& loc = test::ui_localizer();
    for (const auto result : {family::NegotiationResult::Accepted, family::NegotiationResult::Refused}) {
        Scene scene;
        scene.player(scene.groom_house);
        const auto proposal = scene.send(scene.groom_house);
        CHECK(bridge::negotiation_state_view(loc, scene.world, scene.rules, scene.groom_house)
                  .last_outcomes.empty());
        REQUIRE(scene.world.close_family_negotiation(proposal.id));
        family::NegotiationOutcome row;
        row.negotiation = proposal.id;
        row.initiator = scene.groom_house;
        row.responder = scene.bride_house;
        row.groom = scene.groom;
        row.bride = scene.bride;
        row.sent = proposal.sent;
        row.answered = scene.world.today();
        row.result = result;
        row.reason = result == family::NegotiationResult::Refused ? marriage_term::kRankGap : 0;
        row.terms = {40, -30, 20, 10, 80, -60, -5, 7};
        row.score = 62;
        row.threshold = result == family::NegotiationResult::Refused ? 100 : 0;
        REQUIRE(scene.world.append_family_outcome(row).has_value());
        const auto original = scene.world.compute_hash();
        const auto view = bridge::negotiation_state_view(loc, scene.world, scene.rules, scene.groom_house);
        REQUIRE(view.last_outcomes.size() == 1);
        const auto& shown = view.last_outcomes.front();
        REQUIRE(shown.answer_explanation.has_value());
        const auto& summary = *shown.answer_explanation;
        CHECK(summary.label == loc.format(marriage_negotiation_result_key(result)));
        CHECK(summary.value == "62,0");
        REQUIRE(summary.terms.size() == 3);
        CHECK(summary.terms[0].label == loc.format(marriage_term_key(marriage_term::kHonorGap)));
        CHECK(summary.terms[0].value == "+40,0");
        CHECK(summary.terms[1].label == loc.format(marriage_term_key(marriage_term::kRankGap)));
        CHECK(summary.terms[1].value == "−30,0");
        CHECK(summary.terms[2].label == loc.format(marriage_term_key(marriage_term::kDowry)));
        CHECK(summary.terms[2].value == "+20,0");
        for (const auto& factor : summary.terms)
            CHECK(factor.terms.empty());
        REQUIRE(shown.terms.size() == kScoreTermCount);  // Existing full details are kept separately.
        CHECK(shown.terms[4].points == 80);
        CHECK(shown.terms[5].points == -60);
        CHECK(scene.world.compute_hash() == original);
        const auto other_view =
            bridge::negotiation_state_view(loc, scene.world, scene.rules, scene.bride_house);
        REQUIRE(other_view.last_outcomes.size() == 1);
        CHECK_FALSE(other_view.last_outcomes.front().answer_explanation.has_value());
    }
}

TEST_CASE("negotiation reply summary never invents factors for an unscored refusal") {
    const auto& loc = test::ui_localizer();
    Scene scene;
    scene.player(scene.groom_house);
    const auto proposal = scene.send(scene.groom_house);
    REQUIRE(scene.world.close_family_negotiation(proposal.id));
    family::NegotiationOutcome row;
    row.negotiation = proposal.id;
    row.initiator = scene.groom_house;
    row.responder = scene.bride_house;
    row.groom = scene.groom;
    row.bride = scene.bride;
    row.sent = proposal.sent;
    row.answered = scene.world.today();
    row.result = family::NegotiationResult::Refused;
    REQUIRE(scene.world.append_family_outcome(row).has_value());
    const auto view = bridge::negotiation_state_view(loc, scene.world, scene.rules, scene.groom_house);
    REQUIRE(view.last_outcomes.size() == 1);
    REQUIRE(view.last_outcomes.front().answer_explanation.has_value());
    const auto& summary = *view.last_outcomes.front().answer_explanation;
    CHECK(summary.label == loc.format("marriage.negotiation.refused"));
    CHECK(summary.value.empty());
    CHECK(summary.terms.empty());
    CHECK(summary.lines.empty());
}

TEST_CASE("marriage replies use the English teaser strings when selected") {
    const data::DirectorySource base(PATRIARCH_DATA_DIR);
    const data::DirectorySource teaser(PATRIARCH_SOURCE_DIR "/apps/spike/teaser-data");
    const data::ContentSource* roots[] = {&base, &teaser};
    loc::LoadOptions options;
    options.chain = {"en", "ru"};
    auto loaded = loc::load_localization(roots, options);
    REQUIRE(loaded.ok());

    Scene scene;
    scene.player(scene.bride_house);
    scene.rules.negotiation.answer_days = 1;
    (void)scene.send(scene.groom_house);
    ui::DiplomacySnapshot snapshot;
    REQUIRE(bridge::refresh_marriage_inbox(
        snapshot, loaded.localizer, scene.world, scene.rules, scene.bride_house));
    REQUIRE(snapshot.inbox.size() == 1);
    CHECK(snapshot.inbox.front().title == "Marriage proposal");
    CHECK(snapshot.inbox.front().deadline == "1 day");
}
