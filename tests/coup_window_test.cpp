#include "pat/ui/coup_window.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

#include "ui_window_fixture.hpp"

namespace {

using namespace pat;
using Fixture = test::UiWindowFixture<ui::CoupWindow>;

const auto kIcons = std::filesystem::path(PATRIARCH_ASSETS_DIR) / "ui" / "patriarch" / "icons";
const ui::CrisisPerson kCandidate{ui::FamilyId(1), ui::CrisisHouseId(2), "Иван Голицын", "Голицыны"};

std::string tr(const char* key) {
    return test::ui_localizer().format(std::string("ui.coup_window.") + key);
}

ui::CoupView preview() {
    ui::CoupView view;
    view.available = true;
    view.plot = 7;
    view.candidate = kCandidate;
    view.capital = "Москва";
    view.window = {true, "Окно переворота открыто."};
    view.odds_note = "Оценка по текущим силам.";
    view.warning = "При провале вашему роду грозит опала.";
    auto& odds = view.odds.emplace();
    odds.coup_power_x100 = 7225;
    odds.resist_power_x100 = 8040;
    odds.guard_control_x100 = 2425;
    odds.power = {
        "Разница сил", "−8,15", {}, {{"Участники", "+72,25", {}, {{"Выучка гвардии", "+15", {}, {}}}}}};
    odds.chance = {"Оценка шанса", "0,1 %", {}, {{"Текущая оценка", "0,1 %", {}, {}}}};
    odds.guard_control = {"Столичная гвардия", "24,25", {}, {{"Командование", "+24,25", {}, {}}}};
    odds.outcomes = {{{ui::CoupOutcome::Success, 1, "Победа", "Претендент взойдёт на престол."},
                      {ui::CoupOutcome::Partial, 287, "Уступки", "Государь уступит в назначениях."},
                      {ui::CoupOutcome::Failed, 712, "Поражение", "Участникам грозит опала."}}};
    auto& control = view.execute.emplace();
    control.request = {.action = ui::CrisisAction::ExecuteCoup, .plot = view.plot};
    control.enabled = true;
    return view;
}

}  // namespace

TEST_CASE("Coup preview matches the Penpot sheet and shows precise estimates and keyboard breakdowns") {
    Fixture f("coup.rml", kIcons);
    auto view = preview();
    view.execute->enabled = false;
    view.execute->reason = "Подготовка ещё не завершена.";
    int submitted = 0;
    int closed = 0;
    f.window->set_action_handler([&](const ui::CrisisRequest&) {
        ++submitted;
        return true;
    });
    f.window->set_close_handler([&] {
        ++closed;
        f.window->show(false);
    });
    f.window->update(view);
    f.window->show(true);
    f.settle();

    const auto board = test::find_layer(
        "plots_coup.pd", "Window / Решиться на переворот", false, "41 / Решиться на переворот");
    REQUIRE(board.found);
    auto* sheet = f.el("coup-sheet");
    CHECK(std::abs(sheet->GetAbsoluteLeft() - board.x) <= 1.0);
    CHECK(std::abs(sheet->GetAbsoluteTop() - board.y) <= 1.0);
    CHECK(std::abs(sheet->GetOffsetWidth() - board.w) <= 1.0);
    CHECK(std::abs(sheet->GetOffsetHeight() - board.h) <= 1.0);
    CHECK(f.text("coup-heading") == tr("title"));
    CHECK(f.text("coup-actor").find(view.candidate.name) != std::string::npos);
    CHECK(f.text("coup-place").find(view.capital) != std::string::npos);
    CHECK(f.el("coup-close")->GetAttribute<Rml::String>("aria-label", "") == tr("close_label"));
    CHECK(f.text("coup-warning").find(view.warning) != std::string::npos);
    CHECK(f.text("coup-outcomes").find("0,1 %") != std::string::npos);
    CHECK(f.text("coup-outcomes").find("28,7 %") != std::string::npos);
    CHECK(f.text("coup-outcomes").find("71,2 %") != std::string::npos);
    for (const auto& outcome : view.odds->outcomes) {
        CHECK(f.text("coup-outcomes").find(outcome.title) != std::string::npos);
        CHECK(f.text("coup-outcomes").find(outcome.consequences) != std::string::npos);
    }
    CHECK(f.has("coup-chance"));
    CHECK(f.has("coup-guard"));
    REQUIRE(f.has("coup-execute"));
    CHECK(f.text("coup-reason").find(view.execute->reason) != std::string::npos);
    f.click(f.el("coup-execute"));
    CHECK(submitted == 0);

    REQUIRE(f.el("coup-power")->Focus());
    f.key(Rml::Input::KI_RETURN);
    CHECK(f.text("coup-terms").find("Выучка гвардии") != std::string::npos);
    CHECK(f.has("coup-back"));
    f.key(Rml::Input::KI_ESCAPE);
    CHECK(f.window->visible());
    CHECK(f.has("coup-execute"));
    CHECK(closed == 0);
    f.click(f.el("coup-close"));
    CHECK_FALSE(f.window->visible());
    CHECK(closed == 1);
}

TEST_CASE("Coup submits once until the receipt and lets the organizer advance a pending attempt") {
    Fixture f("coup.rml", kIcons);
    auto view = preview();
    std::vector<ui::CrisisRequest> submitted;
    int steps = 0;
    bool queue = false;
    bool can_step = false;
    f.window->set_action_handler([&](const ui::CrisisRequest& request) {
        submitted.push_back(request);
        return queue;
    });
    f.window->set_advance_handler([&] {
        ++steps;
        return can_step;
    });
    f.window->update(view);
    f.window->show(true);
    f.settle();

    f.click(f.el("coup-execute"));
    REQUIRE(submitted.size() == 1);
    CHECK(submitted.back().action == ui::CrisisAction::ExecuteCoup);
    CHECK(submitted.back().plot == view.plot);
    CHECK(f.text("coup-alert").find(tr("stale")) != std::string::npos);
    queue = true;
    f.click(f.el("coup-execute"));
    REQUIRE(submitted.size() == 2);
    CHECK_FALSE(f.has("coup-alert"));
    f.click(f.el("coup-execute"));
    f.key(Rml::Input::KI_ESCAPE);
    CHECK(submitted.size() == 2);
    CHECK(f.window->visible());
    CHECK_FALSE(f.has("coup-message"));

    f.window->action_finished(false);
    f.settle();
    CHECK(f.text("coup-alert").find(tr("stale")) != std::string::npos);
    f.click(f.el("coup-execute"));
    REQUIRE(submitted.size() == 3);
    view.pending = true;
    view.pending_note = "Дождитесь следующего дня.";
    view.execute->enabled = false;
    f.window->update(view);
    f.window->action_finished(true);
    f.settle();
    CHECK(f.text("coup-message").find(view.pending_note) != std::string::npos);
    CHECK_FALSE(f.has("coup-execute"));
    // Hidden ancestors can retain the dimensions of the last preview.
    CHECK_FALSE(f.el("coup-power")->IsVisible(true));
    CHECK_FALSE(f.el("coup-guard")->IsVisible(true));
    REQUIRE(f.has("coup-advance"));

    f.click(f.el("coup-advance"));
    CHECK(steps == 1);
    CHECK(f.text("coup-alert").find(tr("blocked")) != std::string::npos);
    can_step = true;
    f.click(f.el("coup-advance"));
    f.click(f.el("coup-advance"));
    CHECK(steps == 2);
    CHECK(f.window->visible());

    view.execute.reset();
    f.window->update(view);
    f.settle();
    CHECK_FALSE(f.has("coup-advance"));
    CHECK(f.has("coup-message"));
}

TEST_CASE("Coup reveals recorded odds and historical power only when the outcome includes a private record") {
    Fixture f("coup.rml", kIcons);
    auto view = preview();
    view.odds.reset();
    view.execute.reset();
    f.window->update(view);
    f.window->show(true);
    f.settle();
    CHECK_FALSE(f.has("coup-power"));
    CHECK_FALSE(f.has("coup-guard"));
    CHECK_FALSE(f.has("coup-execute"));

    auto& result = view.result.emplace();
    result.plot = view.plot;
    result.title = "Власть переменилась";
    result.date = "21 мая 1703";
    result.candidate = kCandidate;
    result.outcome = ui::CoupOutcome::Success;
    f.window->update(view);
    f.settle();
    CHECK(f.text("coup-heading") == result.title);
    CHECK(f.text("coup-message").find(kCandidate.name) != std::string::npos);
    CHECK_FALSE(f.has("coup-record"));
    CHECK_FALSE(f.has("coup-history"));
    CHECK_FALSE(f.has("coup-journal"));
    CHECK_FALSE(f.has("coup-return"));

    auto& saved = result.recorded_roll.emplace();
    saved.roll = 997;
    saved.success_pm = 1;
    saved.partial_pm = 287;
    saved.coup_power_x100 = 7225;
    saved.resist_power_x100 = 8040;
    saved.power = {"Запись расчёта", "−8,15", {}, {{"Сохранённая численность", "+15", {}, {}}}};
    result.outcome = ui::CoupOutcome::Failed;
    saved.severity = 2;
    f.window->update(view);
    f.settle();
    CHECK(f.text("coup-message").find(tr("severe")) != std::string::npos);
    CHECK(f.text("coup-record").find("997") != std::string::npos);
    CHECK(f.text("coup-record").find("0,1 %") != std::string::npos);
    f.click(f.el("coup-history"));
    CHECK(f.text("coup-terms").find("Сохранённая численность") != std::string::npos);
    f.click(f.el("coup-back"));
    CHECK(f.has("coup-record"));

    int journal = 0;
    int throne = 0;
    int returned = 0;
    f.window->set_journal_handler([&] { ++journal; });
    f.window->set_throne_handler([&] { ++throne; });
    f.window->set_plots_handler([&] {
        ++returned;
        f.window->show(false);
    });
    f.settle();
    f.click(f.el("coup-journal"));
    f.click(f.el("coup-throne"));
    CHECK(journal == 1);
    CHECK(throne == 1);
    f.click(f.el("coup-return"));
    CHECK(returned == 1);
    CHECK_FALSE(f.window->visible());
}
