#include "pat/game/marriage_dialog.hpp"
#include "pat/game/marriage_flow.hpp"
#include "pat/game/marriage_search.hpp"
#include "pat/game/negotiation_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/marriage_envoy.hpp"
#include "pat/ui/action_feedback.hpp"
#include "pat/ui/agenda_panel.hpp"
#include "pat/ui/marriage_search.hpp"

#include <doctest/doctest.h>

#include <filesystem>
#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "marriage_test_fixture.hpp"
#include "ui_window_fixture.hpp"
#include "world_fixture.hpp"

namespace {

using namespace pat;
using Mode = ui::ActionFeedback::Mode;
using Exit = game::MarriageDialog::Exit;
using Outcome = game::MarriageDialog::Outcome;

const auto kIcons = std::filesystem::path(PATRIARCH_ASSETS_DIR) / "ui" / "patriarch" / "icons";
const auto kUi = std::filesystem::path(PATRIARCH_SPIKE_UI_DIR);
constexpr sim::economy::Kopecks kRemaining = 92453;

struct DialogScene : test::marriage::Scene {
    sim::MarriageRules rules = sim::MarriageRules::defaults();
    sim::CharacterId alternate;
    sim::CharacterId other_groom;

    DialogScene() {
        const auto fourth_house = world.create_dynasty({});
        alternate = person(fourth_house, sim::Sex::Female);
        other_groom = person(third_house, sim::Sex::Male);
        REQUIRE(world.set_dynasty_head(groom_house, groom));
        REQUIRE(world.set_dynasty_head(bride_house, bride));
        REQUIRE(world.set_dynasty_head(fourth_house, alternate));
        REQUIRE(world.set_dynasty_head(third_house, other_groom));
        REQUIRE(world.enable_economy());
        test::start_game(world, groom_house);
        REQUIRE(world.set_initial_treasury(payer(), sim::envoy_cost(rules, false) + kRemaining));
        REQUIRE(world.set_initial_treasury(sim::economy::AccountRef::of(third_house),
                                           sim::envoy_cost(rules, false)));
    }

    sim::economy::AccountRef payer() const { return sim::economy::AccountRef::of(groom_house); }

    ui::FamilyId member() const { return game::family_id(world, groom); }

    std::shared_ptr<const sim::World> snapshot() const { return std::make_shared<const sim::World>(world); }

    void execute(const sim::Command& command) {
        const sim::CommandContent content{.marriage = &rules};
        REQUIRE(sim::validate(world, command, content).has_value());
        sim::apply(world, command, content);
    }
};

struct DialogUi {
    test::UiWindowFixture<ui::MarriageSearch> fixture{"marriage_search.rml", kIcons};
    std::unique_ptr<ui::ActionFeedback> feedback;

    DialogUi() {
        auto opened = ui::ActionFeedback::create(
            *fixture.ui, kUi / "action_feedback.rml", kIcons, test::ui_localizer());
        REQUIRE(opened.has_value());
        feedback = std::move(opened).value();
    }

    Rml::Element* action(const char* id) const {
        auto* button = feedback->document()->GetElementById(id);
        REQUIRE_MESSAGE(button != nullptr, "No action element #" << id);
        return button;
    }

    void activate(Rml::Element* element) {
        REQUIRE(element->IsVisible(true));
        REQUIRE(element->Focus());
        fixture.key(Rml::Input::KI_RETURN);
    }

    void discuss_by_tab() {
        REQUIRE(fixture.el("match-tree")->Focus());
        for (int i = 0; i < 12 && fixture.ui->context()->GetFocusElement() != fixture.el("match-discuss");
             ++i) {
            fixture.key(Rml::Input::KI_TAB);
        }
        REQUIRE(fixture.ui->context()->GetFocusElement() == fixture.el("match-discuss"));
        fixture.key(Rml::Input::KI_RETURN);
    }
};

}  // namespace

TEST_CASE("marriage dialog: keyboard review posts one envoy and waits for its published receipt") {
    DialogScene scene;
    DialogUi gui;
    const auto& loc = test::ui_localizer();
    std::vector<sim::Command> queued;
    ui::ActionRequest request;
    std::vector<std::pair<Exit, ui::FamilyId>> exits;
    game::MarriageDialog dialog(*gui.fixture.window,
                                *gui.feedback,
                                loc,
                                scene.rules,
                                [&](const sim::Command& command, const ui::ActionRequest& submitted) {
                                    queued.push_back(command);
                                    request = submitted;
                                    return true;
                                });
    dialog.set_closed_handler([&](Exit exit, ui::FamilyId member) { exits.emplace_back(exit, member); });

    const auto initial = scene.snapshot();
    const auto member = scene.member();
    REQUIRE(dialog.open(initial, member));
    gui.fixture.settle();
    REQUIRE(dialog.visible());
    REQUIRE(gui.fixture.window->visible());
    const auto fallback = gui.fixture.window->selected();
    REQUIRE(fallback.valid());
    const auto bride = fallback == game::family_id(scene.world, scene.bride) ? scene.alternate : scene.bride;
    const auto match = game::family_id(scene.world, bride);
    const auto choices = game::marriage_search(loc, scene.world, scene.rules, member, {});
    REQUIRE(choices.rows.size() == 2);
    const auto row = choices.rows.front().person.id == match ? "match-row-0" : "match-row-1";
    gui.activate(gui.fixture.el(row));
    REQUIRE(gui.fixture.window->selected() == match);
    CHECK(queued.empty());

    gui.discuss_by_tab();
    REQUIRE(gui.feedback->mode() == Mode::Review);
    CHECK_FALSE(gui.fixture.window->visible());
    CHECK(queued.empty());

    gui.activate(gui.action("action-back"));
    REQUIRE(gui.fixture.window->visible());
    CHECK(gui.fixture.window->selected() == match);
    CHECK(gui.feedback->mode() == Mode::Hidden);
    CHECK(exits.empty());
    CHECK(queued.empty());

    gui.discuss_by_tab();
    REQUIRE(gui.feedback->mode() == Mode::Review);
    (void)scene.world.advance_day();
    dialog.publish(scene.snapshot());
    gui.fixture.settle();
    REQUIRE(gui.feedback->mode() == Mode::Review);
    CHECK_FALSE(gui.fixture.window->visible());
    CHECK(queued.empty());
    gui.activate(gui.action("action-confirm"));
    REQUIRE(queued.size() == 1);
    REQUIRE(gui.feedback->mode() == Mode::Submitting);
    CHECK(exits.empty());
    CHECK(queued.front().actor == scene.groom_house);
    const auto* envoy = std::get_if<sim::cmd::SendMarriageEnvoy>(&queued.front().payload);
    REQUIRE(envoy != nullptr);
    CHECK(envoy->groom == scene.groom);
    CHECK(envoy->bride == bride);

    gui.fixture.key(Rml::Input::KI_RETURN);
    gui.fixture.key(Rml::Input::KI_ESCAPE);
    CHECK(queued.size() == 1);
    dialog.publish(scene.snapshot());
    gui.fixture.settle();
    CHECK(gui.feedback->mode() == Mode::Submitting);
    CHECK_FALSE(gui.action("action-receipt")->IsVisible(true));
    CHECK(scene.world.treasury(scene.payer()) == sim::envoy_cost(scene.rules, false) + kRemaining);
    CHECK(game::marriage_agenda(game::negotiation_state_view(loc, *initial, scene.rules, scene.groom_house))
              .items.empty());

    // Another house consumes the next negotiation ID before the player's command is applied.
    const auto next_id = scene.world.family().next_negotiation_id;
    const auto other_bride = bride == scene.bride ? scene.alternate : scene.bride;
    (void)scene.world.advance_day();
    dialog.publish(scene.snapshot());
    gui.fixture.settle();
    CHECK(gui.feedback->mode() == Mode::Submitting);
    CHECK_FALSE(gui.action("action-receipt")->IsVisible(true));
    CHECK(scene.world.family_negotiation_of(scene.groom) == nullptr);
    CHECK(scene.world.treasury(scene.payer()) == sim::envoy_cost(scene.rules, false) + kRemaining);

    (void)scene.world.advance_day();
    scene.execute({scene.third_house, sim::cmd::SendMarriageEnvoy{scene.other_groom, other_bride, 0}});
    scene.execute(queued.front());
    const auto* other_offer = scene.world.find_family_negotiation(next_id);
    REQUIRE(other_offer != nullptr);
    CHECK(other_offer->groom == scene.other_groom);
    const auto* offer = scene.world.family_negotiation_of(scene.groom);
    REQUIRE(offer != nullptr);
    CHECK(offer->bride == bride);
    REQUIRE(offer->id > next_id);
    REQUIRE(scene.world.treasury(scene.payer()) == kRemaining);

    const auto published = scene.snapshot();
    dialog.publish(published);
    gui.fixture.settle();
    REQUIRE(gui.feedback->mode() == Mode::Submitting);
    CHECK_FALSE(gui.action("action-receipt")->IsVisible(true));

    Outcome wrong_token{request, offer->id};
    ++wrong_token.request.serial;
    dialog.publish(published, &wrong_token);
    gui.fixture.settle();
    REQUIRE(gui.feedback->mode() == Mode::Submitting);
    CHECK_FALSE(gui.action("action-receipt")->IsVisible(true));

    const Outcome applied{request, offer->id};
    dialog.publish(published, &applied);
    gui.fixture.settle();
    REQUIRE(gui.feedback->mode() == Mode::Receipt);
    CHECK(gui.action("action-receipt-title")->GetInnerRML() == loc.format("ui.action.envoy.sent"));
    CHECK(exits.empty());
    CHECK(queued.size() == 1);
    CHECK(scene.world.treasury(scene.payer()) == kRemaining);

    gui.activate(gui.action("action-continue"));
    CHECK_FALSE(dialog.visible());
    REQUIRE(exits.size() == 1);
    CHECK(exits.front().first == Exit::Sent);
    CHECK(exits.front().second == member);

    const auto pending = game::negotiation_state_view(loc, *published, scene.rules, scene.groom_house);
    const auto agenda_snapshot = game::marriage_agenda(pending);
    REQUIRE(agenda_snapshot.items.size() == 1);
    CHECK(agenda_snapshot.items.front().member == member);
    CHECK(agenda_snapshot.items.front().chip_key == "marriage.negotiation.pending");
    CHECK_FALSE(agenda_snapshot.items.front().attention);

    auto agenda = ui::AgendaPanel::create(*gui.fixture.ui, kUi / "agenda.rml", kIcons, loc);
    REQUIRE(agenda.has_value());
    agenda.value()->set_snapshot(agenda_snapshot);
    agenda.value()->show(true);
    gui.fixture.settle();
    auto* card = agenda.value()->document()->GetElementById("agenda-card-0");
    REQUIRE(card != nullptr);
    CHECK(card->IsVisible(true));
    CHECK(card->GetInnerRML().find(loc.format("marriage.negotiation.pending")) != std::string::npos);
}

TEST_CASE("marriage dialog: a refused submission shows the failure and leaves the world untouched") {
    DialogScene scene;
    DialogUi gui;
    const auto& loc = test::ui_localizer();
    int attempts = 0;
    game::MarriageDialog dialog(*gui.fixture.window,
                                *gui.feedback,
                                loc,
                                scene.rules,
                                [&](const sim::Command&, const ui::ActionRequest&) {
                                    ++attempts;
                                    return false;
                                });
    const auto initial = scene.snapshot();
    const auto hash = initial->compute_hash();
    REQUIRE(dialog.open(initial, scene.member()));
    gui.fixture.settle();
    const auto match = gui.fixture.window->selected();
    REQUIRE(match.valid());

    gui.discuss_by_tab();
    REQUIRE(gui.feedback->mode() == Mode::Review);
    gui.activate(gui.action("action-confirm"));
    CHECK(attempts == 1);
    REQUIRE(gui.feedback->mode() == Mode::Review);
    REQUIRE(gui.action("action-reason")->IsVisible(true));
    CHECK(gui.feedback->tooltip("action.reason") != nullptr);
    CHECK(gui.action("action-confirm")->IsClassSet("is-disabled"));
    CHECK_FALSE(gui.action("action-receipt")->IsVisible(true));
    CHECK(scene.world.compute_hash() == hash);
    CHECK(scene.world.family_negotiation_of(scene.groom) == nullptr);

    gui.activate(gui.action("action-back"));
    REQUIRE(gui.fixture.window->visible());
    CHECK(gui.fixture.window->selected() == match);
    CHECK(attempts == 1);
}

TEST_CASE("marriage dialog: an unrelated or expired result cannot produce a receipt") {
    DialogScene scene;
    DialogUi gui;
    const auto& loc = test::ui_localizer();
    std::vector<sim::Command> queued;
    ui::ActionRequest request;
    game::MarriageDialog dialog(*gui.fixture.window,
                                *gui.feedback,
                                loc,
                                scene.rules,
                                [&](const sim::Command& command, const ui::ActionRequest& submitted) {
                                    queued.push_back(command);
                                    request = submitted;
                                    return true;
                                });
    REQUIRE(dialog.open(scene.snapshot(), scene.member()));
    gui.fixture.settle();
    gui.discuss_by_tab();
    REQUIRE(gui.feedback->mode() == Mode::Review);
    gui.activate(gui.action("action-confirm"));
    REQUIRE(queued.size() == 1);
    REQUIRE(gui.feedback->mode() == Mode::Submitting);

    const auto& envoy = std::get<sim::cmd::SendMarriageEnvoy>(queued.front().payload);
    const auto other_bride = envoy.bride == scene.bride ? scene.alternate : scene.bride;
    const auto other_id = scene.world.family().next_negotiation_id;
    (void)scene.world.advance_day();
    scene.execute({scene.third_house, sim::cmd::SendMarriageEnvoy{scene.other_groom, other_bride, 0}});
    scene.execute(queued.front());
    const auto* offer = scene.world.family_negotiation_of(scene.groom);
    REQUIRE(offer != nullptr);
    REQUIRE(offer->id > other_id);
    const auto correct_id = offer->id;
    const auto duplicate =
        sim::validate(scene.world, queued.front(), sim::CommandContent{.marriage = &scene.rules});
    CHECK_FALSE(duplicate.has_value());
    REQUIRE(scene.world.treasury(scene.payer()) == kRemaining);

    Outcome outcome{request, correct_id};
    SUBCASE("a rejection points to no application even when an identical offer exists") {
        outcome.applied.reset();
    }
    SUBCASE("the applied ID names another house's offer") {
        outcome.applied = other_id;
    }
    SUBCASE("the correct row is still pending on the exact answer deadline") {
        const auto due = offer->answer_due;
        while (scene.world.today() < due) {
            (void)scene.world.advance_day();
        }
        REQUIRE(scene.world.today() == due);
        const auto* expired = scene.world.find_family_negotiation(correct_id);
        REQUIRE(expired != nullptr);
        CHECK(expired->state == sim::family::NegotiationState::Pending);
    }

    const auto published = scene.snapshot();
    dialog.publish(published, &outcome);
    gui.fixture.settle();
    REQUIRE(gui.feedback->mode() == Mode::Review);
    CHECK(gui.action("action-confirm")->IsClassSet("is-disabled"));
    CHECK_FALSE(gui.action("action-receipt")->IsVisible(true));
    gui.fixture.key(Rml::Input::KI_RETURN);
    const Outcome repeated{request, correct_id};
    dialog.publish(published, &repeated);
    gui.fixture.settle();
    CHECK(gui.feedback->mode() == Mode::Review);
    CHECK_FALSE(gui.action("action-receipt")->IsVisible(true));
    CHECK(queued.size() == 1);
    CHECK(scene.world.treasury(scene.payer()) == kRemaining);
}
