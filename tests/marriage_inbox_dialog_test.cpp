#include "pat/content/scenario_content.hpp"
#include "pat/game/marriage_inbox_dialog.hpp"
#include "pat/game/tooltip_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/marriage_envoy.hpp"

#include <doctest/doctest.h>

#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "marriage_test_fixture.hpp"
#include "ui_window_fixture.hpp"
#include "world_fixture.hpp"

namespace {

using namespace pat;
using namespace pat::sim;
using pat::game::MarriageInboxDialog;
using Fixture = test::UiWindowFixture<ui::DiplomacyWindow>;

struct Scene : test::marriage::Scene {
    MarriageRules rules = MarriageRules::defaults();
    CharacterId second_groom;
    CharacterId second_bride;

    explicit Scene(bool with_economy = false) {
        second_groom = person(third_house, Sex::Male);
        second_bride = person(bride_house, Sex::Female);
        REQUIRE(world.set_dynasty_head(groom_house, groom));
        REQUIRE(world.set_dynasty_head(bride_house, bride));
        REQUIRE(world.set_dynasty_head(third_house, second_groom));
        test::start_game(world, bride_house);
        rules.matchmaker.ai_may_propose_to_player = true;
        rules.negotiation.max_parallel_negotiations = 3;
        if (with_economy) {
            REQUIRE(world.enable_economy());
            for (const auto house : {groom_house, bride_house, third_house})
                REQUIRE(world.set_initial_treasury(economy::AccountRef::of(house), 1'000'000));
        }
    }

    void execute(const Command& command) {
        CommandContent content;
        content.marriage = &rules;
        REQUIRE(validate(world, command, content).has_value());
        apply(world, command, content);
    }

    std::shared_ptr<const World> publish() const { return std::make_shared<const World>(world); }
};

struct Submission {
    Command command;
    ui::DiplomacyRequest request;
};

}  // namespace

TEST_CASE("MarriageInboxDialog: answers only the selected member's incoming proposal") {
    Scene scene;
    scene.execute({scene.groom_house, cmd::SendMarriageEnvoy{scene.groom, scene.bride, 0}});
    scene.execute({scene.third_house, cmd::SendMarriageEnvoy{scene.second_groom, scene.second_bride, 0}});
    const auto* offer = scene.world.family_negotiation_of(scene.second_bride);
    REQUIRE(offer != nullptr);
    const auto negotiation = offer->id;

    Fixture f("diplomacy_window.rml");
    const auto& loc = test::ui_localizer();
    std::vector<Submission> sent;
    std::vector<std::pair<MarriageInboxDialog::Exit, ui::FamilyId>> closed;
    MarriageInboxDialog dialog(*f.window, loc, scene.rules, [&](const Command& command, const auto& request) {
        sent.push_back({command, request});
        return true;
    });
    dialog.set_closed_handler([&](auto exit, auto member) { closed.emplace_back(exit, member); });

    CHECK_FALSE(dialog.open(scene.publish(), pat::game::family_id(scene.world, scene.groom)));
    const auto member = pat::game::family_id(scene.world, scene.second_bride);
    REQUIRE(dialog.open(scene.publish(), member));
    f.settle();
    CHECK_FALSE(f.has("all-houses"));
    CHECK_FALSE(f.has("alliance"));
    CHECK_FALSE(f.has("counter"));
    CHECK(f.has("offer-0"));
    CHECK_FALSE(f.has("offer-1"));
    const auto name = pat::game::character_display_name(scene.world, scene.second_groom);
    CHECK(f.text("offer-title").find(name) != std::string::npos);
    CHECK(f.text("offer-terms") == loc.format("ui.marriage_inbox.betrothal"));
    CHECK(f.text("deadline").find(pat::game::format_date(loc, offer->answer_due)) != std::string::npos);

    auto answer = family::NegotiationResult::Accepted;
    const char* button = "agree";
    SUBCASE("accept") {}
    SUBCASE("refuse") {
        answer = family::NegotiationResult::Refused;
        button = "refuse";
    }

    f.click(f.el(button));
    REQUIRE(sent.size() == 1);
    CHECK(sent.front().command.actor == scene.bride_house);
    const auto* response = std::get_if<cmd::RespondMarriage>(&sent.front().command.payload);
    REQUIRE(response != nullptr);
    CHECK(response->negotiation == negotiation);
    CHECK(response->result == answer);
    f.click(f.el(button));
    f.key(Rml::Input::KI_ESCAPE);
    CHECK(sent.size() == 1);
    CHECK(dialog.visible());
    CHECK(closed.empty());
    CHECK_FALSE(f.has("result-title"));

    const MarriageInboxDialog::Outcome processed{sent.front().request, true, {}};
    dialog.publish(scene.publish(), &processed);
    f.settle();
    CHECK_FALSE(f.has("result-title"));

    (void)scene.world.advance_day();
    scene.execute(sent.front().command);
    auto wrong = processed;
    ++wrong.request.serial;
    dialog.publish(scene.publish(), &wrong);
    f.settle();
    CHECK_FALSE(f.has("result-title"));
    dialog.publish(scene.publish(), &processed);
    f.settle();
    REQUIRE(f.has("result-title"));
    CHECK(f.text("result-title") == loc.format(answer == family::NegotiationResult::Accepted
                                                   ? "ui.marriage_inbox.betrothed"
                                                   : "ui.marriage_inbox.refused"));
    CHECK(scene.world.family_negotiation_of(scene.bride) != nullptr);
    CHECK((scene.world.family_betrothal_of(scene.second_bride) != nullptr) ==
          (answer == family::NegotiationResult::Accepted));
    f.click(f.el("confirm"));
    CHECK_FALSE(dialog.visible());
    REQUIRE(closed.size() == 1);
    CHECK(closed.front().first == MarriageInboxDialog::Exit::Answered);
    CHECK(closed.front().second == member);
}

TEST_CASE("MarriageInboxDialog: shows actual economic terms and allows retry after rejection") {
    Scene scene(true);
    scene.execute({scene.groom_house, cmd::SendMarriageEnvoy{scene.groom, scene.bride, 0}});
    const auto* offer = scene.world.family_negotiation_of(scene.bride);
    REQUIRE(offer != nullptr);
    REQUIRE(offer->dowry_kop > 0);
    Fixture f("diplomacy_window.rml");
    const auto& loc = test::ui_localizer();
    std::vector<Submission> sent;
    MarriageInboxDialog dialog(*f.window, loc, scene.rules, [&](const Command& command, const auto& request) {
        sent.push_back({command, request});
        return sent.size() > 1;
    });
    bool closed = false;
    dialog.set_closed_handler([&](auto exit, auto member) {
        CHECK(exit == MarriageInboxDialog::Exit::Back);
        CHECK(member == pat::game::family_id(scene.world, scene.bride));
        closed = true;
    });
    REQUIRE(dialog.open(scene.publish(), pat::game::family_id(scene.world, scene.bride)));
    f.settle();
    CHECK(f.text("offer-terms").find(pat::game::format_money(loc, offer->dowry_kop)) != std::string::npos);
    CHECK(f.text("offer-terms").find(pat::game::house_display_name(loc, scene.world, offer->dowry_source)) !=
          std::string::npos);
    f.click(f.el("agree"));
    CHECK(f.text("message") == loc.format("ui.marriage_inbox.queue_failed"));
    f.click(f.el("agree"));
    REQUIRE(sent.size() == 2);

    (void)scene.world.advance_day();
    const MarriageInboxDialog::Outcome rejected{
        sent.back().request, false, loc.format("ui.marriage_inbox.rejected")};
    dialog.publish(scene.publish(), &rejected);
    f.settle();
    CHECK(f.text("message") == rejected.rejection);
    CHECK_FALSE(f.has("result-title"));
    CHECK_FALSE(f.el("agree")->IsClassSet("is-disabled"));
    f.key(Rml::Input::KI_ESCAPE);
    CHECK_FALSE(dialog.visible());
    CHECK(closed);
    CHECK(scene.world.family_negotiation_of(scene.bride) != nullptr);
}

TEST_CASE("MarriageInboxDialog: campaign offers display both participants and the sending house") {
    const auto loaded = content::load_scenario(std::filesystem::path(PATRIARCH_DATA_DIR), "m1");
    REQUIRE(loaded.has_value());
    const auto& campaign = loaded.value();
    REQUIRE(campaign.registry != nullptr);
    REQUIRE(campaign.people_rules.has_value());
    auto built = content::build_scenario_world(campaign, 7);
    REQUIRE(built.has_value());
    auto& setup = built.value();
    const auto sender = setup.dynasties.at("golitsyn");
    const auto recipient = setup.dynasties.at("menshikov");
    test::start_game(setup.world, recipient);

    const auto make_person = [&](DynastyId house, Sex sex, std::string_view name, Date birthday) {
        const auto* given = campaign.registry->find("given_name", name);
        REQUIRE(given != nullptr);
        CharacterInit init;
        init.dynasty = house;
        init.sex = sex;
        init.name = given->id;
        init.birth_date = birthday;
        return setup.world.create_character(init);
    };
    const auto groom = make_person(sender, Sex::Male, "ivan", Date::from_ymd(1680, 1, 1));
    const auto bride = make_person(recipient, Sex::Female, "anna", Date::from_ymd(1685, 1, 1));
    REQUIRE(groom.valid());
    REQUIRE(bride.valid());

    auto rules = campaign.people_rules->marriage;
    rules.matchmaker.ai_may_propose_to_player = true;
    const Command order{sender, cmd::SendMarriageEnvoy{groom, bride, 0}};
    const CommandContent commands{.marriage = &rules};
    const auto verdict = validate(setup.world, order, commands);
    REQUIRE_MESSAGE(verdict.has_value(), (verdict.has_value() ? "" : verdict.error().detail));
    apply(setup.world, order, commands);

    Fixture f("diplomacy_window.rml");
    const auto& loc = test::ui_localizer();
    MarriageInboxDialog dialog(
        *f.window, loc, rules, [](const auto&, const auto&) { return false; }, nullptr, &campaign);
    REQUIRE(dialog.open(setup.world.snapshot(), ui::FamilyId(bride.value())));
    f.settle();
    CHECK(f.text("offer-title").find("Иван Голицын") != std::string::npos);
    CHECK(f.text("offer-title").find("Анна Меншикова") != std::string::npos);
    CHECK(f.text("subtitle").find("Голицыны") != std::string::npos);
}
