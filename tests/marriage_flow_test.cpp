#include "pat/content/session_assembly.hpp"
#include "pat/game/action_view.hpp"
#include "pat/game/marriage_flow.hpp"
#include "pat/game/marriage_search.hpp"
#include "pat/game/marriage_view.hpp"
#include "pat/game/negotiation_view.hpp"
#include "pat/game/tooltip_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/marriage_check.hpp"
#include "pat/sim/marriage_envoy.hpp"

#include <array>
#include <string_view>

#include "marriage_test_fixture.hpp"
#include "ui_loc_fixture.hpp"
#include "world_fixture.hpp"

namespace {

using namespace pat;
using namespace pat::game;
using namespace pat::sim;

struct MarriageFlowScene : test::marriage::Scene {
    MarriageRules rules = MarriageRules::defaults();

    MarriageFlowScene() {
        REQUIRE(world.set_dynasty_head(groom_house, groom));
        REQUIRE(world.set_dynasty_head(bride_house, bride));
        REQUIRE(world.enable_economy());
    }
};

ui::ActionRequest request_for(const ui::ActionReview& review) {
    return {.serial = 1, .revision = review.revision, .action_id = review.action_id};
}

}  // namespace

TEST_CASE("dynasty.v1 DYN-A4: the marriage review explains a rejected close-kin envoy") {
    auto scene = test::marriage::half_siblings();
    test::start_game(scene.world, scene.groom_house);
    const auto session = content::SessionContent::dynasty_v1();
    REQUIRE(session.marriage_rules);
    const auto& rules = *session.marriage_rules;
    const auto& loc = test::ui_localizer();
    const auto member = family_id(scene.world, scene.groom);
    const auto match = family_id(scene.world, scene.bride);
    const auto original = scene.world.compute_hash();
    const auto review = marriage_review(loc, scene.world, rules, member, match, false, 1);
    REQUIRE(review.has_value());
    REQUIRE(review->unavailable.has_value());
    const auto reason = marriage_denial_key(MarriageDenial::BloodKinship);
    CHECK_FALSE(review->check_second);
    CHECK(loc.resolves(reason));
    CHECK(review->unavailable->label == loc.format(reason));
    CHECK_FALSE(confirm_marriage_review(scene.world, rules, member, match, false, 1, request_for(*review)));
    CHECK(scene.world.compute_hash() == original);
}

TEST_CASE("marriage flow: a free envoy has a reply period and no invented treasury balance") {
    const auto& loc = test::ui_localizer();
    test::marriage::Scene s;
    REQUIRE(s.world.set_dynasty_head(s.groom_house, s.groom));
    REQUIRE(s.world.set_dynasty_head(s.bride_house, s.bride));
    test::start_game(s.world, s.groom_house);
    auto rules = MarriageRules::defaults();
    rules.negotiation.answer_days = 17;
    const auto member = family_id(s.world, s.groom);
    const auto match = family_id(s.world, s.bride);
    const auto review = marriage_review(loc, s.world, rules, member, match, false, 1);
    REQUIRE(review.has_value());
    CHECK(review->treasury.empty());
    CHECK(review->remaining.empty());
    CHECK(review->cost.value == loc.format("ui.marriage_inbox.no_fee"));
    REQUIRE(review->cost.terms.size() == 1);
    CHECK(review->cost.terms.front().value ==
          loc.format("marriage.inbox.days_left", {pat::loc::Arg("n", 17)}));
    const auto command =
        confirm_marriage_review(s.world, rules, member, match, false, 1, request_for(*review));
    REQUIRE(command.has_value());
    const auto id = s.world.family().next_negotiation_id;
    apply(s.world, *command, CommandContent{.marriage = &rules});
    const auto receipt = marriage_envoy_receipt(loc, s.world, *command, id);
    REQUIRE(receipt.has_value());
    CHECK(receipt->money == loc.format("ui.marriage_inbox.no_payment"));
}

TEST_CASE("marriage flow: either house can review, send and receive the posted envoy receipt") {
    const auto& loc = test::ui_localizer();
    constexpr std::uint64_t revision = 7;

    for (const bool bride_proposes : {false, true}) {
        CAPTURE(bride_proposes);
        MarriageFlowScene s;
        const auto player = bride_proposes ? s.bride_house : s.groom_house;
        const auto first = bride_proposes ? s.bride : s.groom;
        const auto second = bride_proposes ? s.groom : s.bride;
        const auto member = family_id(s.world, first);
        const auto match = family_id(s.world, second);
        test::start_game(s.world, player);
        const auto payer = economy::AccountRef::of(player);
        const auto cost = envoy_cost(s.rules, bride_proposes);
        constexpr economy::Kopecks remaining = 92453;
        REQUIRE(s.world.set_initial_treasury(payer, cost + remaining));
        const auto starting_hash = s.world.compute_hash();
        ui::MarriageFilters filters;
        filters.order = ui::MarriageOrder::Age;
        filters.availability = ui::MarriageAvailability::Available;
        const auto choices = marriage_search(loc, s.world, s.rules, member, filters);
        CHECK(choices.ascending);
        CHECK(choices.member.id == member);
        REQUIRE(choices.rows.size() == 1);
        CHECK(choices.rows.front().person.id == match);
        CHECK(choices.rows.front().kinship_clear);
        CHECK_FALSE(marriage_search(loc, s.world, s.rules, match, filters).member.id.valid());
        filters.faith = choices.rows.front().faith_key;
        filters.search = choices.rows.front().person.name;
        CHECK(marriage_search(loc, s.world, s.rules, member, filters).rows.size() == 1);
        filters.search = "No such house";
        CHECK(marriage_search(loc, s.world, s.rules, member, filters).rows.empty());
        const auto id = s.world.family().next_negotiation_id;

        const auto domain =
            marriage_proposal_view(loc, s.world, s.rules, player, first, second, bride_proposes);
        const auto review = marriage_review(loc, s.world, s.rules, member, match, bride_proposes, revision);
        REQUIRE(review.has_value());
        CHECK_FALSE(review->unavailable.has_value());
        CHECK(review->revision == revision);
        REQUIRE(loc.resolves("ui.marriage.review.heading"));
        CHECK(review->heading == loc.format("ui.marriage.review.heading"));
        CHECK(review->subject == character_display_name(s.world, second));
        CHECK(review->subject_house == (bride_proposes ? domain.groom.house : domain.bride.house));
        CHECK(review->subtitle.find(character_display_name(s.world, first)) != std::string::npos);
        CHECK(review->cost == domain.cost);
        CHECK(review->treasury == format_money(loc, cost + remaining));
        CHECK(review->remaining == format_money(loc, remaining));
        CHECK(review->criterion_one == domain.availability_check);
        CHECK(review->criterion_two == domain.kinship_check);
        CHECK(review->check_first);
        CHECK(review->check_second);

        const auto request = request_for(*review);
        const auto command =
            confirm_marriage_review(s.world, s.rules, member, match, bride_proposes, revision, request);
        REQUIRE(command.has_value());
        CHECK(command->actor == player);
        CHECK(s.world.compute_hash() == starting_hash);
        CHECK(s.world.treasury(payer) == cost + remaining);
        CHECK_FALSE(marriage_envoy_receipt(loc, s.world, *command, id).has_value());

        const CommandContent content{.marriage = &s.rules};
        apply(s.world, *command, content);
        REQUIRE(s.world.treasury(payer) == remaining);
        CHECK_FALSE(marriage_search(loc, s.world, s.rules, member, {}).member.id.valid());
        const auto* negotiation = s.world.find_family_negotiation(id);
        REQUIRE(negotiation != nullptr);
        CHECK(negotiation->groom == s.groom);
        CHECK(negotiation->bride == s.bride);
        CHECK(negotiation->dispensation == static_cast<std::uint8_t>(bride_proposes));
        CHECK(negotiation->cost_kop == cost);
        CHECK_FALSE(s.world.characters().spouse[s.groom.index()].valid());

        const auto pending = negotiation_state_view(loc, s.world, s.rules, player);
        REQUIRE(pending.pending.size() == 1);
        const auto agenda = marriage_agenda(pending);
        REQUIRE(agenda.items.size() == 1);
        const auto& item = agenda.items.front();
        CHECK_FALSE(item.attention);
        CHECK(item.member == member);
        CHECK(item.house == pending.pending.front().responder.name);
        CHECK(item.chip_key == "marriage.negotiation.pending");

        const auto receipt = marriage_envoy_receipt(loc, s.world, *command, id);
        REQUIRE(receipt.has_value());
        CHECK(receipt->title == loc.format("ui.action.envoy.sent"));
        CHECK(receipt->money.find(format_money(loc, cost)) != std::string::npos);
        CHECK(receipt->money.find(format_money(loc, remaining)) != std::string::npos);
        CHECK_FALSE(
            confirm_marriage_review(s.world, s.rules, member, match, bride_proposes, revision, request));
        CHECK(s.world.treasury(payer) == remaining);
    }
}

TEST_CASE("marriage flow: low funds leave the amount and explicit shortage in the review") {
    MarriageFlowScene s;
    test::start_game(s.world, s.groom_house);
    const auto& loc = test::ui_localizer();
    const auto member = family_id(s.world, s.groom);
    const auto match = family_id(s.world, s.bride);
    const auto payer = economy::AccountRef::of(s.groom_house);
    const auto cost = envoy_cost(s.rules, false);
    REQUIRE(s.world.set_initial_treasury(payer, cost - 1));
    const auto before = s.world.compute_hash();

    const auto review = marriage_review(loc, s.world, s.rules, member, match, false, 1);
    REQUIRE(review.has_value());
    const auto domain = marriage_proposal_view(loc, s.world, s.rules, s.groom_house, s.groom, s.bride);
    REQUIRE(domain.shortage.has_value());
    REQUIRE(review->unavailable.has_value());
    CHECK(*review->unavailable == *domain.shortage);
    CHECK(review->cost.value == format_money(loc, cost));
    CHECK(review->treasury == format_money(loc, cost - 1));
    CHECK_FALSE(confirm_marriage_review(s.world, s.rules, member, match, false, 1, request_for(*review)));
    CHECK(s.world.compute_hash() == before);
}

TEST_CASE("marriage flow: confirmation binds the player, pair, revision, dispensation and fee") {
    MarriageFlowScene s;
    const auto& loc = test::ui_localizer();
    const auto member = family_id(s.world, s.groom);
    const auto match = family_id(s.world, s.bride);
    constexpr std::uint64_t revision = 8;
    CHECK_FALSE(marriage_review(loc, s.world, s.rules, member, match, false, revision));

    test::start_game(s.world, s.groom_house);
    const auto other = s.person(s.third_house, Sex::Female);
    REQUIRE(s.world.set_dynasty_head(s.third_house, other));
    const auto other_match = family_id(s.world, other);
    const auto payer = economy::AccountRef::of(s.groom_house);
    const auto cost = envoy_cost(s.rules, true);
    REQUIRE(s.world.set_initial_treasury(payer, cost + 100));
    const auto review = marriage_review(loc, s.world, s.rules, member, match, false, revision);
    REQUIRE(review.has_value());
    REQUIRE_FALSE(review->unavailable.has_value());
    const auto request = request_for(*review);
    const auto different = marriage_review(loc, s.world, s.rules, member, other_match, false, revision);
    REQUIRE(different.has_value());
    REQUIRE_FALSE(different->unavailable.has_value());
    CHECK(different->action_id != review->action_id);

    CHECK_FALSE(confirm_marriage_review(s.world, s.rules, member, match, false, revision + 1, request));
    CHECK_FALSE(confirm_marriage_review(s.world, s.rules, member, other_match, false, revision, request));
    CHECK_FALSE(confirm_marriage_review(s.world, s.rules, member, match, true, revision, request));
    CHECK_FALSE(confirm_marriage_review(s.world, s.rules, match, member, false, revision, request));
    CHECK_FALSE(marriage_review(loc, s.world, s.rules, match, member, false, revision));
    CHECK_FALSE(marriage_review(loc, s.world, s.rules, member, ui::FamilyId{}, false, revision));

    auto higher_fee = s.rules;
    ++higher_fee.money.envoy_road_kop;
    const auto repriced = marriage_review(loc, s.world, higher_fee, member, match, false, revision);
    REQUIRE(repriced.has_value());
    REQUIRE_FALSE(repriced->unavailable.has_value());
    CHECK_FALSE(confirm_marriage_review(s.world, higher_fee, member, match, false, revision, request));

    REQUIRE(s.world.die(s.bride, CauseOfDeath::Illness));
    CHECK_FALSE(marriage_review(loc, s.world, s.rules, member, match, false, revision));
    CHECK_FALSE(confirm_marriage_review(s.world, s.rules, member, match, false, revision, request));
}

TEST_CASE("marriage flow: confirmation rechecks eligibility under the supplied faith policy") {
    MarriageFlowScene s;
    test::start_game(s.world, s.groom_house);
    const auto& loc = test::ui_localizer();
    const auto member = family_id(s.world, s.groom);
    const auto match = family_id(s.world, s.bride);
    REQUIRE(s.world.set_initial_treasury(economy::AccountRef::of(s.groom_house), envoy_cost(s.rules, false)));

    const auto allowed = marriage_review(loc, s.world, s.rules, member, match, false, 1);
    REQUIRE(allowed.has_value());
    REQUIRE_FALSE(allowed->unavailable.has_value());

    const std::array<std::string_view, 2> faiths{"orthodox", "catholic"};
    const FaithPolicy policy(faiths);
    const auto blocked = marriage_review(loc, s.world, s.rules, member, match, false, 1, &policy);
    REQUIRE(blocked.has_value());
    REQUIRE(blocked->unavailable.has_value());
    CHECK(blocked->unavailable->label == loc.format(marriage_denial_key(MarriageDenial::FaithMismatch)));
    CHECK_FALSE(
        confirm_marriage_review(s.world, s.rules, member, match, false, 1, request_for(*allowed), &policy));
}

TEST_CASE("marriage agenda: incoming offers that can be answered take priority") {
    MarriageFlowScene s;
    test::start_game(s.world, s.bride_house);
    s.rules.matchmaker.ai_may_propose_to_player = true;
    const auto& loc = test::ui_localizer();
    auto view = negotiation_state_view(loc, s.world, s.rules, s.bride_house);
    CHECK(marriage_agenda(view).items.empty());

    REQUIRE(s.world.set_initial_treasury(economy::AccountRef::of(s.groom_house), envoy_cost(s.rules, false)));
    const Command envoy{s.groom_house, cmd::SendMarriageEnvoy{s.groom, s.bride, 0}};
    const CommandContent content{.marriage = &s.rules};
    REQUIRE(validate(s.world, envoy, content).has_value());
    apply(s.world, envoy, content);
    view = negotiation_state_view(loc, s.world, s.rules, s.bride_house);
    REQUIRE(view.pending.size() == 1);
    const auto incoming = view.pending.front();
    REQUIRE(incoming.reply.has_value());

    auto limited = incoming;
    limited.reply->accept_disabled_reason = "Unavailable";
    limited.reply->refuse_disabled_reason = "Unavailable";
    view.pending = {limited, limited, limited, incoming};
    const auto agenda = marriage_agenda(view);
    CHECK_FALSE(agenda.placeholder);
    REQUIRE(agenda.items.size() == ui::kMaxAgendaCards);
    const auto& reply = agenda.items.front();
    CHECK(reply.attention);
    CHECK(reply.member == family_id(s.world, s.bride));
    CHECK(reply.house == incoming.initiator.name);
    CHECK(reply.section == "dynasty");
    CHECK(reply.chip_key == "ui.marriage.agenda.answer");
    CHECK_FALSE(agenda.items[1].attention);
    CHECK(agenda.items[1].chip_key == "ui.marriage.agenda.closed");
}

TEST_CASE("marriage agenda: only the latest public reply follows current negotiations without an alert") {
    ui::NegotiationStateView view;
    view.pending.resize(1);
    ui::NegotiationOutcomeView unrelated;
    unrelated.sequence = 13;
    ui::NegotiationOutcomeView reply;
    reply.sequence = 12;
    reply.result = ui::NegotiationResult::Refused;
    reply.responder.name = "Responding house";
    reply.answer_explanation = ui::Explanation{};
    reply.answer_explanation->label = "Stored refusal";
    reply.answer_explanation->value = "−10";
    auto older = reply;
    older.sequence = 11;
    view.last_outcomes = {unrelated, reply, older};

    const auto agenda = marriage_agenda(view);
    REQUIRE(agenda.items.size() == 2);
    CHECK(agenda.items.front().chip_key == "marriage.negotiation.pending");
    const auto& card = agenda.items.back();
    CHECK_FALSE(card.attention);
    CHECK(card.chip_key == "marriage.negotiation.refused");
    CHECK(card.detail_key == "ui.marriage.agenda.outcome");
    CHECK(card.house == reply.responder.name);
    CHECK(card.tooltip_key == "agenda.marriage.12");
    CHECK(card.explanation == reply.answer_explanation);

    view.pending.resize(ui::kMaxAgendaCards);
    const auto full = marriage_agenda(view);
    REQUIRE(full.items.size() == ui::kMaxAgendaCards);
    for (const auto& pending : full.items)
        CHECK_FALSE(pending.explanation.has_value());
}
