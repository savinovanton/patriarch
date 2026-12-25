#include "pat/game/tooltip_view.hpp"
#include "pat/sim/relations_rules.hpp"

#include <doctest/doctest.h>

#include <chrono>
#include <filesystem>
#include <future>
#include <memory>
#include <string>
#include <utility>
#include <variant>

#include "relation_dialog.hpp"
#include "ui_window_fixture.hpp"
#include "world_fixture.hpp"

namespace {

using namespace pat;
using namespace std::chrono_literals;
using Fixture = test::UiWindowFixture<ui::RelationReviewWindow>;
const auto kIcons = std::filesystem::path(PATRIARCH_ASSETS_DIR) / "ui" / "patriarch" / "icons";
constexpr auto kConfirm = "relation-review-confirm";
constexpr auto kResult = "relation-review-result";

struct ReviewUi : Fixture {
    ReviewUi() : Fixture("relation_review.rml", kIcons), document(window->document()) {}

    Rml::Element* element(const char* id) const {
        auto* e = document->GetElementById(id);
        REQUIRE_MESSAGE(e != nullptr, id);
        return e;
    }

    void press(const char* id) {
        auto* e = element(id);
        REQUIRE_MESSAGE(e->IsVisible(true), id);
        click(e);
    }

    std::string review_text(const char* id) const { return element(id)->GetInnerRML(); }

    Rml::ElementDocument* document;
};

struct House {
    sim::World world{sim::Date::from_ymd(1703, 5, 20), 757};
    sim::DynastyId actor;
    sim::CharacterId head;
    sim::CharacterId first;
    sim::CharacterId second;

    House() {
        REQUIRE(world.enable_dynasty_mode());
        actor = world.create_dynasty({});
        sim::CharacterInit member;
        member.dynasty = actor;
        member.birth_date = sim::Date::from_ymd(1670, 1, 1);
        head = world.create_character(member);
        first = world.create_character(member);
        second = world.create_character(member);
        REQUIRE(world.set_dynasty_head(actor, head));
        REQUIRE(world.enable_economy());
        REQUIRE(world.set_initial_treasury(account(), 100'000));
        test::start_game(world, actor);
    }

    sim::economy::AccountRef account() const { return sim::economy::AccountRef::of(actor); }

    void establish_conflict() {
        REQUIRE(world.add_opinion(first, second, core::Fixed32::from_int(-48), 42));
        REQUIRE(world.add_opinion(second, first, core::Fixed32::from_int(-43), 45));
        REQUIRE(world.set_feud_level(first, second, sim::FeudLevel::Rivalry, world.today()));
        REQUIRE(world.set_feud_level(second, first, sim::FeudLevel::Rivalry, world.today()));
    }
};

ui::FamilyId family(sim::CharacterId id) {
    return ui::FamilyId{id.value()};
}

}  // namespace

TEST_CASE("RelationDialog applies the chosen gift after the paused world is presented") {
    House house;
    sim::SimulationRunner runner(sim::Simulation(std::move(house.world)));
    runner.start();
    auto latest = runner.latest_snapshot();
    const auto opened_on = latest->today();
    const auto& loc = test::ui_localizer();
    const auto chosen_amount = sim::RelationsRules::defaults().gift.min_kop * 2;
    ReviewUi form;
    std::promise<sim::RunnerCheckpoint> pause;
    std::future<sim::RunnerDecision> pending;
    spike::DecisionComplete complete;
    int submissions = 0;
    int closes = 0;
    spike::RelationDialog dialog(
        std::move(form.window),
        loc,
        [&] { return runner.installed_rules(); },
        [&] { return latest; },
        [&] { return pause.get_future(); },
        [&](const sim::Command& order, spike::DecisionComplete done) {
            ++submissions;
            CHECK(order.actor == house.actor);
            const auto* gift = std::get_if<sim::cmd::GiftToMember>(&order.payload);
            REQUIRE(gift != nullptr);
            CHECK(*gift == sim::cmd::GiftToMember{house.first, sim::FeudPayment::Money, chosen_amount});
            pending = runner.submit_decision(order);
            complete = std::move(done);
            return pending.valid();
        },
        [&] { ++closes; });

    REQUIRE(dialog.open(family(house.first)));
    form.settle();
    form.press("relation-review-increase");
    const auto displayed_amount = game::format_money(loc, chosen_amount);
    CHECK(form.review_text("relation-review-amount") == displayed_amount);
    dialog.frame_presented();
    form.press(kConfirm);
    CHECK(submissions == 0);

    runner.step(1);
    REQUIRE(runner.wait_for_ticks(1, 5s));
    auto checkpoint = runner.request_checkpoint();
    REQUIRE(checkpoint.valid());
    REQUIRE(checkpoint.wait_for(5s) == std::future_status::ready);
    auto frozen = checkpoint.get();
    REQUIRE(frozen.world != nullptr);
    latest = frozen.world;
    CHECK(latest->today() == opened_on + 1);
    const auto frozen_treasury = latest->treasury(house.account());
    const auto name = form.review_text("relation-review-subject");
    const auto expected =
        game::relation_decision(loc,
                                *latest,
                                house.actor,
                                family(house.first),
                                {},
                                {ui::RelationAction::Gift, ui::RelationPayment::Money, chosen_amount},
                                runner.installed_rules());
    REQUIRE(expected.command.has_value());
    pause.set_value(std::move(frozen));
    dialog.update();
    form.settle();
    CHECK(form.review_text("relation-review-amount") == displayed_amount);
    form.press(kConfirm);
    CHECK(submissions == 0);

    dialog.frame_presented();
    form.settle();
    form.press(kConfirm);
    REQUIRE(submissions == 1);
    REQUIRE(pending.valid());
    form.press(kConfirm);
    form.press("relation-review-cancel");
    form.key(Rml::Input::KI_ESCAPE);
    CHECK(submissions == 1);
    CHECK(closes == 0);
    CHECK(dialog.visible());

    REQUIRE(pending.wait_for(5s) == std::future_status::ready);
    const auto applied = pending.get();
    REQUIRE(applied.outcome == sim::Rejection::None);
    REQUIRE(applied.world != nullptr);
    CHECK(applied.world->today() == opened_on + 2);
    CHECK(applied.world->treasury(house.account()) == frozen_treasury - chosen_amount);
    CHECK(applied.world->get_opinion(house.first, house.head) -
              latest->get_opinion(house.first, house.head) ==
          expected.review.gift.delta_head);
    CHECK(runner.speed() == sim::Speed::Paused);
    latest = applied.world;
    complete(applied);
    form.settle();
    REQUIRE(dialog.visible());
    CHECK(form.review_text(kResult) == game::relation_receipt(loc, expected.review));
    CHECK(form.review_text(kResult).find(name) != std::string::npos);
    form.press("relation-review-cancel");
    CHECK_FALSE(dialog.visible());
    CHECK(closes == 1);
}

TEST_CASE("RelationDialog requires another presented frame after changed terms and rejects stale replies") {
    House house;
    house.establish_conflict();
    std::shared_ptr<const sim::World> latest = std::make_shared<sim::World>(std::move(house.world));
    const auto& loc = test::ui_localizer();
    ReviewUi form;
    std::promise<sim::RunnerCheckpoint> pause;
    spike::DecisionComplete complete;
    bool accept_submission = false;
    int submissions = 0;
    int closes = 0;
    spike::RelationDialog dialog(
        std::move(form.window),
        loc,
        [] { return sim::CommandContent{}; },
        [&] { return latest; },
        [&] {
            pause = std::promise<sim::RunnerCheckpoint>{};
            return pause.get_future();
        },
        [&](const sim::Command& order, spike::DecisionComplete done) {
            ++submissions;
            const auto* mediation = std::get_if<sim::cmd::MediateFeud>(&order.payload);
            REQUIRE(mediation != nullptr);
            CHECK(*mediation ==
                  sim::cmd::MediateFeud{house.second, house.first, sim::FeudMediationMode::Reconcile});
            if (accept_submission) {
                complete = std::move(done);
            }
            return accept_submission;
        },
        [&] { ++closes; });
    const auto present = [&] {
        dialog.frame_presented();
        form.settle();
    };
    const auto open = [&] {
        REQUIRE(dialog.open(family(house.second), family(house.first)));
        pause.set_value({latest, {}});
        dialog.update();
        form.settle();
        form.press("relation-review-reconcile");
    };

    open();
    form.press(kConfirm);
    CHECK(submissions == 0);
    present();
    auto next = std::make_shared<sim::World>(*latest);
    next->advance_day();
    latest = std::move(next);
    form.press(kConfirm);
    CHECK(submissions == 0);
    CHECK(form.review_text(kResult) == loc.format("house.council.changed"));
    form.press(kConfirm);
    CHECK(submissions == 0);

    present();
    form.press(kConfirm);
    CHECK(submissions == 1);
    CHECK(form.review_text(kResult) == loc.format("house.council.not_sent"));
    accept_submission = true;
    present();
    form.press(kConfirm);
    REQUIRE(submissions == 2);
    REQUIRE(static_cast<bool>(complete));
    complete({latest, sim::Rejection::InvalidState});
    form.settle();
    CHECK(form.review_text(kResult) == loc.format("house.council.rejected"));
    form.press(kConfirm);
    CHECK(submissions == 2);

    present();
    form.press(kConfirm);
    REQUIRE(submissions == 3);
    auto previous = std::move(complete);
    dialog.reset();
    CHECK_FALSE(dialog.visible());
    CHECK(closes == 0);
    open();
    present();
    previous({latest, sim::Rejection::None});
    form.settle();
    CHECK(dialog.visible());
    CHECK(closes == 0);
    form.press(kConfirm);
    REQUIRE(submissions == 4);
    complete({latest, sim::Rejection::InvalidState});
    form.settle();
    form.key(Rml::Input::KI_ESCAPE);
    CHECK_FALSE(dialog.visible());
    CHECK(closes == 1);
}
