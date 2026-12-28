#include "pat/ui/ai_window.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "ui_window_fixture.hpp"

namespace {
using namespace pat;

// Reuse the production UI fixture while preserving AiWindow's explicit developer access parameter.
struct DeveloperWindow {
    std::unique_ptr<ui::AiWindow> value;
    static core::Result<std::unique_ptr<DeveloperWindow>>
    create(engine::UiContext& context, const std::filesystem::path& path, const loc::Localizer& loc) {
        using Result = core::Result<std::unique_ptr<DeveloperWindow>>;
        auto created = ui::AiWindow::create(context, path, loc, true);
        if (!created)
            return Result::err(created.error());
        auto window = std::make_unique<DeveloperWindow>();
        window->value = std::move(created).value();
        return Result::ok(std::move(window));
    }
    Rml::ElementDocument* document() const { return value->document(); }
};

struct Fixture : test::UiWindowFixture<DeveloperWindow> {
    Fixture() : UiWindowFixture("ai_window.rml") {}
    ui::AiWindow& ai() { return *window->value; }
    void press(const char* id) {
        el(id)->DispatchEvent("click", {});  // Also exercise the controller's disabled-action guard.
        settle();
    }
};

ui::AiAgentListView snapshot() {
    ui::AiAgentListView view;
    view.enabled = true;
    view.date = "20 мая 1703 г.";
    view.budget = {"120 WU", "430 WU", "50 WU", "7"};
    view.rows.push_back({5, "Голицыны", "Агент", "Честолюбец", "20 / 30", "21 мая", "Должность", 2, 3});
    view.rows.push_back({9, "Долгоруковы", "Фоновый", "Лоялист", "10 / 20", "22 мая", {}, 3, 3});
    auto& agent = view.selected.emplace();
    agent.house = 5;
    agent.commitment = "Добиться должности";
    agent.frame = "Оценка кандидатов";
    agent.goals = {"Должность: 70", "Милость: 30"};
    agent.cooldowns = {"Челобитная: 5 дней"};
    agent.log.push_back({12,
                         "20 мая",
                         "Челобитная",
                         "Недостаточно внимания",
                         "AP 2 · WU 17",
                         {"Потребность +10", "Стоимость −2"}});
    agent.tier_mask = 0b010;
    agent.can_use_background = true;
    return view;
}

std::string tr(const char* key) {
    return test::ui_localizer().format(std::string("ui.ai.window.") + key);
}

}  // namespace

TEST_CASE("AI window: developer access is required before any document is loaded") {
    Fixture f;
    const auto count = f.ui->context()->GetNumDocuments();
    const auto denied =
        ui::AiWindow::create(*f.ui, "never-load-this-document.rml", test::ui_localizer(), false);
    REQUIRE_FALSE(denied.has_value());
    CHECK(denied.error().code == 120);
    CHECK(f.ui->context()->GetNumDocuments() == count);
    CHECK_FALSE(f.ai().visible());
}

TEST_CASE("AI window: snapshots update the selected card without replacing unchanged rows") {
    Fixture f;
    auto view = snapshot();
    f.ai().update(view);
    CHECK_FALSE(f.ai().visible());
    f.ai().show(true);
    f.settle();
    CHECK(f.text("ai-name") == view.rows[0].name);
    CHECK(f.text("ai-attention") == view.rows[0].attention);
    CHECK(f.text("ai-budget-today") == view.budget.recorded_today);
    CHECK(f.text("ai-goals").find("Должность: 70") != std::string::npos);
    CHECK(f.text("ai-log-12").find("Недостаточно внимания") != std::string::npos);
    auto* row = f.el("ai-house-5");
    f.ai().update(view);
    f.settle();
    CHECK(f.el("ai-house-5") == row);

    std::vector<std::uint32_t> selected;
    f.ai().set_select_handler([&](std::uint32_t house) { selected.push_back(house); });
    f.press("ai-house-9");
    REQUIRE(selected.size() == 1);
    CHECK(selected.front() == 9);
    CHECK(f.text("ai-name") == view.rows[0].name);  // Selection is owned by the host.
    view.selected->house = 9;
    view.selected->log.clear();
    view.selected->goals = {"Сохранить порядок"};
    f.ai().update(view);
    f.settle();
    CHECK(f.text("ai-name") == view.rows[1].name);
    CHECK(f.ai().document()->GetElementById("ai-log-12") == nullptr);

    int closed = 0;
    f.ai().set_close_handler([&] { ++closed; });
    f.press("ai-close");
    CHECK_FALSE(f.ai().visible());
    CHECK(closed == 1);
    view.enabled = false;
    f.ai().update(view);
    CHECK(f.text("ai-name") == "Долгоруковы");  // Hidden documents are not rebuilt on publication.
    f.ai().show(true);
    f.settle();
    CHECK(f.has("ai-disabled"));
    CHECK_FALSE(f.has("ai-detail"));
    f.key(Rml::Input::KI_ESCAPE);
    CHECK_FALSE(f.ai().visible());
    CHECK(closed == 2);
}

TEST_CASE("AI window: tier masks and mode permissions gate queued and rejected requests") {
    Fixture f;
    auto view = snapshot();
    std::vector<ui::AiRequest> requests;
    std::vector<std::uint32_t> selections;
    bool accept = true;
    f.ai().set_select_handler([&](std::uint32_t house) { selections.push_back(house); });
    f.ai().set_submit_handler([&](const ui::AiRequest& request) {
        requests.push_back(request);
        return accept;
    });
    f.ai().update(view);
    f.ai().show(true);
    f.settle();
    f.press("ai-tier-1");
    f.press("ai-tier-3");
    f.press("ai-agent");
    CHECK(requests.empty());
    f.press("ai-tier-2");
    REQUIRE(requests.size() == 1);
    CHECK(requests.back().house == 5);
    CHECK(requests.back().edit == ui::AiEdit::SetTier);
    CHECK(requests.back().tier == 2);
    CHECK(f.text("ai-status") == tr("queued"));
    f.press("ai-tier-2");
    f.press("ai-background");
    f.press("ai-house-5");
    CHECK(requests.size() == 1);
    CHECK(selections.empty());

    f.ai().update(view);
    f.settle();
    CHECK(f.text("ai-status").empty());
    f.press("ai-background");
    REQUIRE(requests.size() == 2);
    CHECK(requests.back().edit == ui::AiEdit::UseBackground);
    accept = false;
    f.ai().update(view);
    f.press("ai-tier-2");
    REQUIRE(requests.size() == 3);
    CHECK(f.text("ai-status") == tr("rejected"));
    f.ai().show(false);
    f.ai().show(true);
    f.settle();
    CHECK(f.text("ai-status").empty());

    view.selected->can_use_agent = true;
    view.selected->can_use_background = false;
    accept = true;
    f.ai().update(view);
    f.press("ai-agent");
    REQUIRE(requests.size() == 4);
    CHECK(requests.back().edit == ui::AiEdit::UseAgent);
    f.press("ai-background");
    CHECK(requests.size() == 4);

    view.selected->house = 1234;  // A stale selected card is not authority for another world.
    f.ai().update(view);
    f.press("ai-tier-2");
    CHECK(requests.size() == 4);
    CHECK_FALSE(f.has("ai-detail"));
}

TEST_CASE("AI window: snapshot text cannot inject markup or action elements") {
    Fixture f;
    auto view = snapshot();
    const std::string markup = "<img id='ai-injected' src='x'/><button id='ai-forged'>forged</button>";
    view.rows[0].name = markup;
    view.selected->goals = {markup};
    view.selected->log[0].reason = markup;
    view.selected->log[0].terms = {markup};
    f.ai().update(view);
    f.ai().show(true);
    f.settle();
    CHECK(f.ai().document()->GetElementById("ai-injected") == nullptr);
    CHECK(f.ai().document()->GetElementById("ai-forged") == nullptr);
    CHECK(f.text("ai-name").find("ai-injected") != std::string::npos);
    CHECK(f.text("ai-log-12").find("ai-forged") != std::string::npos);
}

TEST_CASE("AI window: paged rosters and receipts retain all rows with a bounded document") {
    Fixture f;
    auto view = snapshot();
    view.rows.clear();
    for (std::uint32_t i = 0; i < 30; ++i)
        view.rows.push_back({i, "Род " + std::to_string(i), {}, {}, {}, {}, {}, 1, 1});
    view.selected->house = 0;
    view.selected->log.clear();
    for (std::uint32_t i = 0; i < 20; ++i)
        view.selected->log.push_back({100 - i, "20 мая", "Решение", "Причина", "WU 1", {"Фактор +1"}});
    f.ai().update(view);
    f.ai().show(true);
    f.settle();
    Rml::ElementList houses, journal;
    f.ai().document()->QuerySelectorAll(houses, ".ai-house");
    f.ai().document()->QuerySelectorAll(journal, ".ai-log-row");
    // RmlUi keeps a hidden data-for template beside the materialized rows.
    const auto visible = [](const Rml::Element* row) { return row->IsVisible(true); };
    CHECK(std::ranges::count_if(houses, visible) == 12);
    CHECK(std::ranges::count_if(journal, visible) == 8);
    for (std::uint32_t i = 0; i < 12; ++i)
        CHECK(f.ai().document()->GetElementById("ai-house-" + std::to_string(i)) != nullptr);
    for (std::uint32_t i = 0; i < 8; ++i)
        CHECK(f.ai().document()->GetElementById("ai-log-" + std::to_string(100 - i)) != nullptr);
    CHECK(f.ai().document()->GetElementById("ai-house-12") == nullptr);
    CHECK(f.ai().document()->GetElementById("ai-log-92") == nullptr);
    CHECK(f.el("ai-house-list")->GetScrollHeight() > f.el("ai-house-list")->GetClientHeight());
    auto* detail = f.el("ai-right");
    REQUIRE(detail->GetScrollHeight() > detail->GetClientHeight());
    detail->SetScrollTop(40);
    f.settle();
    const auto scroll = detail->GetScrollTop();
    f.ai().update(view);
    f.settle();
    CHECK(detail->GetScrollTop() == doctest::Approx(scroll));
    f.press("ai-house-next");
    CHECK(f.ai().document()->GetElementById("ai-house-0") == nullptr);
    CHECK(f.ai().document()->GetElementById("ai-house-12") != nullptr);
    f.press("ai-log-next");
    CHECK(f.ai().document()->GetElementById("ai-log-100") == nullptr);
    CHECK(f.ai().document()->GetElementById("ai-log-92") != nullptr);
    f.ai().show(false);
    f.ai().show(true);
    f.settle();
    CHECK(f.ai().document()->GetElementById("ai-house-0") != nullptr);
    CHECK(f.ai().document()->GetElementById("ai-log-100") != nullptr);
}
