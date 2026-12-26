#include "pat/content/dynasty_scenario.hpp"
#include "pat/content/session_assembly.hpp"
#include "pat/game/house_council.hpp"
#include "pat/ui/house_council_window.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <future>
#include <memory>
#include <utility>
#include <variant>

#include "council_dialog.hpp"
#include "ui_window_fixture.hpp"

namespace {

using namespace pat;
using namespace std::chrono_literals;
using Book = test::UiWindowFixture<ui::HouseCouncilWindow>;
const auto kIcons = std::filesystem::path(PATRIARCH_ASSETS_DIR) / "ui" / "patriarch" / "icons";

std::unique_ptr<ui::CouncilReviewWindow> review_window(Book& book) {
    auto result =
        ui::CouncilReviewWindow::create(*book.ui,
                                        std::filesystem::path(PATRIARCH_SPIKE_UI_DIR) / "council_review.rml",
                                        kIcons,
                                        test::ui_localizer());
    REQUIRE(result.has_value());
    return std::move(result).value();
}

void press(Book& book, const char* id) {
    auto* doc = book.ui->context()->GetDocument("council_review");
    REQUIRE(doc != nullptr);
    auto* button = doc->GetElementById(id);
    REQUIRE_MESSAGE(button != nullptr, id);
    REQUIRE_MESSAGE(button->IsVisible(true), id);
    book.click(button);
}

}  // namespace

TEST_CASE("CouncilDialog: a confirmed reform updates the book on the exact paused tick") {
    const auto actor = content::kSuccessionHouses.front().dynasty;
    bool treasury = false;
    SUBCASE("manual marriage session") {}
    SUBCASE("house treasuries and rivalry") {
        treasury = true;
    }
    const auto session =
        treasury ? content::SessionContent::succession_v3() : content::SessionContent::succession_v2();
    sim::SimulationRunner runner(
        content::assemble_session(session,
                                  treasury ? content::make_succession_v3_scenario(7, actor)
                                           : content::make_succession_v2_scenario(7, actor)));
    runner.start();
    auto world = runner.latest_snapshot();
    REQUIRE(world != nullptr);
    const auto started = world->today();
    const auto account = sim::economy::AccountRef::of(actor);
    const auto opening = world->treasury(account);
    const auto& loc = test::ui_localizer();
    Book book("house_council.rml", kIcons);
    const auto update = [&] {
        book.window->set_snapshot(game::house_council_snapshot(
            loc, *world, actor, session.succession, session.marriage_rules.get()));
    };
    update();
    std::promise<sim::RunnerCheckpoint> pause;
    std::future<sim::RunnerDecision> pending;
    spike::DecisionComplete complete;
    int submits = 0;
    bool applied = false;
    spike::CouncilDialog dialog(
        review_window(book),
        loc,
        session.succession,
        [&] { return world; },
        [&] { return pause.get_future(); },
        [&](const sim::Command& order,
            spike::DecisionComplete done,
            const spike::DecisionReview::Snapshot& before_orders) {
            REQUIRE(std::holds_alternative<sim::cmd::ChangeSuccessionLaw>(order.payload));
            CHECK(order.actor == actor);
            ++submits;
            REQUIRE(before_orders != nullptr);
            pending = runner.submit_reviewed_decision(order, before_orders);
            complete = std::move(done);
            return pending.valid();
        },
        [&](bool success) {
            applied = success;
            update();
            book.window->resume_council();
        });
    CHECK_FALSE(dialog.open(content::kSuccessionHouses.back().dynasty));
    book.window->set_review_handler([&] {
        REQUIRE(dialog.open(actor));
        book.window->hide();
    });
    book.window->open();
    book.settle();
    book.click(book.el("house-reform"));
    REQUIRE(dialog.visible());
    press(book, "council-review-law-0");
    dialog.frame_presented();
    press(book, "council-review-confirm");
    CHECK(submits == 0);

    auto checkpoint = runner.request_checkpoint(sim::CheckpointKind::OrderReview);
    REQUIRE(checkpoint.valid());
    REQUIRE(checkpoint.wait_for(5s) == std::future_status::ready);
    pause.set_value(checkpoint.get());
    dialog.update();
    press(book, "council-review-confirm");
    CHECK(submits == 0);
    dialog.frame_presented();
    press(book, "council-review-confirm");
    REQUIRE(submits == 1);
    REQUIRE(pending.valid());
    CHECK_FALSE(applied);
    CHECK_FALSE(book.window->visible());
    press(book, "council-review-confirm");
    book.key(Rml::Input::KI_ESCAPE);
    CHECK(dialog.visible());
    CHECK(submits == 1);
    REQUIRE(pending.wait_for(5s) == std::future_status::ready);
    const auto result = pending.get();
    REQUIRE(result.outcome == sim::Rejection::None);
    REQUIRE(result.world != nullptr);
    world = result.world;
    complete(result);
    book.settle();
    CHECK(applied);
    CHECK_FALSE(dialog.visible());
    CHECK(book.window->visible());
    CHECK(runner.speed() == sim::Speed::Paused);
    CHECK(world->today() == started + 1);
    CHECK(world->treasury(account) == opening - (treasury ? session.succession.reform_money_kop : 0));
    CHECK(world->dynasties().succession_law[actor.index()] == sim::SuccessionLaw::Majorat);
    CHECK(book.text("house-book").find(loc.format("succession.law.majorat")) != std::string::npos);
    runner.stop();
}

TEST_CASE("CouncilDialog: new snapshot, busy queue, rejection and late replies preserve explicit consent") {
    const auto actor = content::kSuccessionHouses.front().dynasty;
    const auto session = content::SessionContent::succession_v2();
    auto world = std::make_shared<const sim::World>(content::make_succession_v2_scenario(7, actor));
    Book book("house_council.rml", kIcons);
    std::promise<sim::RunnerCheckpoint> pause;
    spike::DecisionComplete complete;
    bool busy = true;
    int submissions = 0;
    int closes = 0;
    spike::CouncilDialog dialog(
        review_window(book),
        test::ui_localizer(),
        session.succession,
        [&] { return world; },
        [&] {
            pause = std::promise<sim::RunnerCheckpoint>{};
            return pause.get_future();
        },
        [&](const sim::Command&, spike::DecisionComplete done, const spike::DecisionReview::Snapshot&) {
            ++submissions;
            complete = std::move(done);
            return !busy;
        },
        [&](bool) { ++closes; });
    REQUIRE(dialog.open(actor));
    pause.set_value({world, {}});
    dialog.update();
    book.settle();
    press(book, "council-review-law-0");
    dialog.frame_presented();
    world = std::make_shared<const sim::World>(content::make_succession_v2_scenario(8, actor));
    press(book, "council-review-confirm");
    CHECK(submissions == 0);
    press(book, "council-review-confirm");
    CHECK(submissions == 0);
    dialog.frame_presented();
    press(book, "council-review-confirm");
    CHECK(submissions == 1);
    CHECK(dialog.visible());
    busy = false;
    dialog.frame_presented();
    press(book, "council-review-confirm");
    REQUIRE(submissions == 2);
    complete({world, sim::Rejection::InvalidState});
    book.settle();
    CHECK(dialog.visible());
    CHECK(closes == 0);
    press(book, "council-review-confirm");
    CHECK(submissions == 2);
    dialog.frame_presented();
    press(book, "council-review-confirm");
    REQUIRE(submissions == 3);
    auto previous = std::move(complete);
    dialog.reset();
    REQUIRE(dialog.open(actor));
    pause.set_value({world, {}});
    dialog.update();
    book.settle();
    press(book, "council-review-law-0");
    dialog.frame_presented();
    press(book, "council-review-confirm");
    REQUIRE(submissions == 4);
    previous({world, sim::Rejection::None});
    CHECK(dialog.visible());
    CHECK(closes == 0);
    complete({world, sim::Rejection::InvalidState});
    book.settle();
    book.key(Rml::Input::KI_ESCAPE);
    CHECK_FALSE(dialog.visible());
    CHECK(closes == 1);
}

TEST_CASE("CouncilDialog: a card appointment preserves the selected heir while the pause request is busy") {
    const auto actor = content::kSuccessionHouses.front().dynasty;
    const auto session = content::SessionContent::succession_v2();
    auto world = std::make_shared<const sim::World>(content::make_succession_v2_scenario(7, actor));
    // A fresh game has no designated heir yet. Use a valid choice from the actual council.
    const auto choices = game::council_decision(
        test::ui_localizer(), *world, session.succession, actor, {ui::CouncilAction::Appoint, {}, {}});
    REQUIRE_FALSE(choices.review.members.empty());
    const auto eligible = std::ranges::find_if(choices.review.members, [&](const auto& member) {
        return game::council_decision(test::ui_localizer(),
                                      *world,
                                      session.succession,
                                      actor,
                                      {ui::CouncilAction::Appoint, {}, member.id})
            .command.has_value();
    });
    REQUIRE(eligible != choices.review.members.end());
    const sim::CharacterId heir(eligible->id.value());
    const ui::FamilyId appointee{heir.value()};
    Book book("house_council.rml", kIcons);
    std::promise<sim::RunnerCheckpoint> pause;
    bool checkpoint_busy = true;
    int checkpoint_requests = 0;
    int submissions = 0;
    int closes = 0;
    spike::CouncilDialog dialog(
        review_window(book),
        test::ui_localizer(),
        session.succession,
        [&] { return world; },
        [&] {
            ++checkpoint_requests;
            return checkpoint_busy ? std::future<sim::RunnerCheckpoint>{} : pause.get_future();
        },
        [&](const sim::Command& order, spike::DecisionComplete, const spike::DecisionReview::Snapshot&) {
            CHECK(order == sim::Command{actor, sim::cmd::SetHeir{heir, {}}});
            ++submissions;
            return true;
        },
        [&](bool) { ++closes; });

    REQUIRE(dialog.open(actor, appointee));
    book.settle();
    press(book, "council-review-confirm");
    CHECK(submissions == 0);
    CHECK(checkpoint_requests == 1);
    book.key(Rml::Input::KI_ESCAPE);
    CHECK_FALSE(dialog.visible());
    CHECK(closes == 1);
    dialog.update();
    CHECK(checkpoint_requests == 1);

    REQUIRE(dialog.open(actor, appointee));
    checkpoint_busy = false;
    dialog.update();
    CHECK(checkpoint_requests == 3);
    pause.set_value({world, {}});
    dialog.update();
    book.settle();
    press(book, "council-review-confirm");
    CHECK(submissions == 0);
    dialog.frame_presented();
    press(book, "council-review-confirm");
    CHECK(submissions == 1);
}
