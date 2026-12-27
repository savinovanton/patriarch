#include "pat/ui/goal_window.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "ui_window_fixture.hpp"

namespace {

using namespace pat;
using Fixture = test::UiWindowFixture<ui::GoalWindow>;

const auto kIcons = std::filesystem::path(PATRIARCH_ASSETS_DIR) / "ui" / "patriarch" / "icons";

ui::GoalView goals() {
    ui::GoalCardView primary;
    primary.id = "survive";
    primary.title = "Пережить трудные времена";
    primary.status_label = "В процессе";
    primary.progress_ppm = 400'000;
    primary.progress_label = "40 %";
    primary.deadline = "1 января 1723";
    primary.breakdown.terms = {{"Время на выживание", "+40 %", {}, {}}};

    ui::GoalCardView secondary;
    secondary.id = "office";
    secondary.title = "Удержать должность";
    secondary.status_label = "В процессе";
    secondary.progress_label = "0 %";

    ui::GoalView view;
    view.title = "Цель партии";
    view.change_terms = "Платная смена цели применяет к счёту множитель ×0,90.";
    view.primary = primary;
    view.secondary = secondary;
    return view;
}

}  // namespace

TEST_CASE("Goal window shows both slots and blocks change until the live rules allow it") {
    Fixture f("goals.rml", kIcons);
    auto view = goals();
    const std::string reason = "Цель можно сменить с 1 января 1708.";
    view.primary_choices = {{"score", "Возглавить рейтинг родов", false, reason}};
    int submitted = 0;
    int closed = 0;
    f.window->set_change_handler([&](std::uint8_t, const std::string&) {
        ++submitted;
        return true;
    });
    f.window->set_close_handler([&] { ++closed; });
    f.window->update(view);
    f.window->show(true);
    f.settle();

    REQUIRE(f.window->visible());
    CHECK(f.text("goal-primary-title") == view.primary->title);
    CHECK(f.text("goal-close-text") == test::ui_localizer().format("ui.goal_window.close_symbol"));
    CHECK(f.text("goal-back-text") == test::ui_localizer().format("ui.goal_window.close"));
    CHECK(f.text("goal-change-text") == test::ui_localizer().format("ui.goal_window.change"));
    CHECK(f.el("goal-change-text")->GetOffsetWidth() > 0);
    CHECK(f.text("goal-secondary-title") == view.secondary->title);
    CHECK(f.text("goal-primary-progress") == view.primary->progress_label);
    CHECK(f.text("goal-primary-breakdown").find(view.primary->deadline) != std::string::npos);
    CHECK(f.text("goal-primary-breakdown").find("Время на выживание") != std::string::npos);
    CHECK(f.text("goal-lock-reason") == reason);
    const auto board = test::find_layer("goals.pd", "Window / Цель партии");
    REQUIRE(board.found);
    auto* sheet = f.el("goal-sheet");
    CHECK(std::abs(sheet->GetAbsoluteLeft() - board.x) <= 1.0);
    CHECK(std::abs(sheet->GetAbsoluteTop() - board.y) <= 1.0);
    CHECK(std::abs(sheet->GetOffsetWidth() - board.w) <= 1.0);
    CHECK(std::abs(sheet->GetOffsetHeight() - board.h) <= 1.0);

    f.click(f.el("goal-change"));
    CHECK_FALSE(f.has("goal-confirm"));
    CHECK(submitted == 0);
    f.key(Rml::Input::KI_ESCAPE);
    CHECK_FALSE(f.window->visible());
    CHECK(closed == 1);
    f.window->show(false);
    CHECK(closed == 1);
}

TEST_CASE("Goal window revalidates the selected slot and queues it only after confirmation") {
    Fixture f("goals.rml", kIcons);
    auto view = goals();
    view.primary_choices = {{"throne", "Удержать престол", true, {}}};
    view.secondary_choices = {{"survive", "Пережить трудные времена", false, "Эта цель уже выбрана."},
                              {"score", "Возглавить рейтинг родов", true, {}}};
    bool accepted = false;
    int closed = 0;
    std::vector<std::pair<std::uint8_t, std::string>> submissions;
    f.window->set_change_handler([&](std::uint8_t slot, const std::string& id) {
        submissions.emplace_back(slot, id);
        return accepted;
    });
    f.window->set_close_handler([&] { ++closed; });
    f.window->update(view);
    f.window->show(true);
    f.settle();

    f.click(f.el("goal-change"));
    REQUIRE(f.has("goal-confirm"));
    CHECK(f.text("goal-change-terms") == view.change_terms);
    CHECK(f.text("goal-primary-text") == test::ui_localizer().format("ui.goal_window.primary"));
    CHECK(f.text("goal-secondary-text") == test::ui_localizer().format("ui.goal_window.secondary"));
    CHECK(f.text("goal-cancel-text") == test::ui_localizer().format("ui.goal_window.cancel"));
    CHECK(f.text("goal-confirm-text") == test::ui_localizer().format("ui.goal_window.confirm"));
    CHECK(f.el("goal-confirm-text")->GetOffsetWidth() > 0);
    CHECK(submissions.empty());
    f.click(f.el("goal-slot-secondary"));
    f.click(f.el("goal-choice-0"));
    CHECK(f.text("goal-change-reason") == view.secondary_choices[0].denial);
    f.click(f.el("goal-confirm"));
    CHECK(submissions.empty());

    f.key(Rml::Input::KI_DOWN);
    CHECK(f.text("goal-planned-secondary") == view.secondary_choices[1].title);
    const std::string reason = "Цель можно сменить с 1 января 1708.";
    view.secondary_choices[1].enabled = false;
    view.secondary_choices[1].denial = reason;
    f.window->update(view);
    f.settle();
    CHECK(f.text("goal-change-reason") == reason);
    f.click(f.el("goal-confirm"));
    CHECK(submissions.empty());

    view.secondary_choices[1].enabled = true;
    view.secondary_choices[1].denial.clear();
    f.window->update(view);
    f.settle();
    f.click(f.el("goal-confirm"));
    REQUIRE(submissions.size() == 1);
    CHECK(submissions.front().first == 1);
    CHECK(submissions.front().second == "score");
    CHECK(f.text("goal-change-reason") == test::ui_localizer().format("ui.goal_window.queue_failed"));

    accepted = true;
    f.click(f.el("goal-confirm"));
    REQUIRE(submissions.size() == 2);
    CHECK(submissions.back() == submissions.front());
    CHECK(f.window->visible());
    CHECK(f.text("goal-secondary-title") == view.secondary->title);
    CHECK(closed == 0);
    CHECK_FALSE(f.has("goal-confirm"));

    view.secondary_choices[1].enabled = false;
    view.secondary_choices[1].denial = reason;
    f.window->update(view);
    f.window->change_rejected();
    f.settle();
    CHECK(f.text("goal-change-reason") == reason);
    CHECK(submissions.size() == 2);
    f.key(Rml::Input::KI_ESCAPE);
    CHECK(f.window->visible());
    CHECK_FALSE(f.has("goal-confirm"));
    CHECK(closed == 0);
}
