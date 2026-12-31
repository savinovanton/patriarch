#include "pat/ui/treasury_window.hpp"

#include <doctest/doctest.h>

#include <array>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "ui_window_fixture.hpp"

namespace {
using namespace pat::ui;
const auto kIcons = std::filesystem::path(PATRIARCH_ASSETS_DIR) / "ui" / "patriarch" / "icons";

TreasuryLink navigate(TreasuryPage page, std::uint32_t province = kNoEstate, std::uint8_t option = 0) {
    return {TreasuryAction::Navigate, {page, province, option}};
}

TreasuryView overview() {
    TreasuryView view;
    view.title = "Казна рода";
    view.subtitle = "Голицыны · январь 1703 · месяц ещё открыт";
    view.balance_label = "В казне сейчас";
    view.balance = "1 248 ₽";
    view.sections[0] = {"Проведено с начала месяца",
                        {{"Входящий остаток 1 206 ₽"},
                         {"Поступления +68 ₽ · списания −26 ₽"},
                         {"Изменение +42 ₽ → остаток 1 248 ₽"},
                         {"Месяц ещё не завершён."}}};
    view.sections[1] = {"Прогноз следующего месяца",
                        {{"При текущих условиях\n+42 ₽ → 1 290 ₽"},
                         {"Расчёт от остатка\n1 248 ₽."},
                         {"Оценка не зачислена."}}};
    view.sections[2] = {"История ведомостей",
                        {{"Закрытых месяцев пока нет."},
                         {"Здесь появятся последние 12 месяцев."},
                         {"Ведомость показывает суммы по статьям."}}};
    view.actions = {{"Доходы · +68 ₽", navigate(TreasuryPage::Income)},
                    {"Расходы · −26 ₽", navigate(TreasuryPage::Expenses)},
                    {"Налоговая политика", navigate(TreasuryPage::Policy)},
                    {"Стройки и обязательства", navigate(TreasuryPage::Projects)}};
    return view;
}

struct TreasuryFixture : pat::test::UiWindowFixture<TreasuryWindow> {
    TreasuryView view = overview();
    std::vector<TreasuryLink> sent;

    explicit TreasuryFixture(pat::engine::PixelSize size = {1920, 1080})
        : UiWindowFixture(size, "treasury.rml", kIcons) {
        window->set_handler([this](TreasuryLink link) { sent.push_back(link); });
        refresh();
    }
    void refresh() {
        window->update(view);
        window->show(true);
        settle();
    }
    void press(const char* id) { click(el(id)); }
    std::string row_text(const char* id) {
        // data-if keeps the inactive button/readonly branch in the DOM. Check the displayed
        // branch, then its actual text label, rather than comparing serialized span markup.
        auto* parent = el(id)->GetParentNode();
        REQUIRE(parent);
        Rml::Element* row = nullptr;
        for (int i = 0; i < parent->GetNumChildren(); ++i) {
            auto* candidate = parent->GetChild(i);
            if (candidate->GetId() == id &&
                candidate->GetComputedValues().display() != Rml::Style::Display::None) {
                REQUIRE(row == nullptr);
                row = candidate;
            }
        }
        REQUIRE(row);
        Rml::ElementList labels;
        row->GetElementsByClassName(labels, "treasury-row-text");
        if (labels.empty())
            return row->GetInnerRML();
        REQUIRE(labels.size() == 1);
        CHECK(labels.front()->GetOffsetWidth() > 0);
        CHECK(labels.front()->GetOffsetHeight() > 0);
        return labels.front()->GetInnerRML();
    }
    void labels() {
        for (std::size_t i = 0; i < view.actions.size(); ++i) {
            const auto id = "treasury-action-" + std::to_string(i) + "-text";
            auto* label = el(id.c_str());
            auto* button = label->GetParentNode();
            REQUIRE(button);
            CHECK(text(id.c_str()) == view.actions[i].text);
            CHECK(label->GetOffsetWidth() > 5);
            CHECK(label->GetOffsetHeight() > 5);
            CHECK(label->GetAbsoluteTop() >= button->GetAbsoluteTop() - 1);
            CHECK(label->GetAbsoluteTop() + label->GetOffsetHeight() <=
                  button->GetAbsoluteTop() + button->GetOffsetHeight() + 1);
            CHECK(label->GetAbsoluteLeft() + label->GetOffsetWidth() <=
                  button->GetAbsoluteLeft() + button->GetOffsetWidth() + 1);
        }
    }
    void geometry() {
        const auto scale = pat::engine::design_ui_scale(pixel_size);
        const auto layer = [](const char* name) {
            return pat::test::find_layer("review_treasury.pd", name, false, "Казна · обзор");
        };
        check_rect("treasury-sheet", layer("Окно"), "treasury-canvas", scale);
        check_rect(
            "treasury-section-0", layer("Группа · Проведено с начала месяца"), "treasury-canvas", scale);
        check_rect(
            "treasury-section-1", layer("Группа · Прогноз следующего месяца"), "treasury-canvas", scale);
        check_rect("treasury-section-2", layer("Группа · История ведомостей"), "treasury-canvas", scale);
        check_rect("treasury-balance-panel", layer("Показатель"), "treasury-canvas", scale);
        check_rect("treasury-action-0", layer("Действие · 0"), "treasury-canvas", scale);
        check_rect("treasury-action-3", layer("Действие · 3"), "treasury-canvas", scale);
    }
};
}  // namespace

TEST_CASE_FIXTURE(TreasuryFixture,
                  "treasury sheet: overview follows Penpot and keeps every footer label visible") {
    geometry();
    labels();
    CHECK(window->visible());
    CHECK(text("treasury-heading") == view.title);
    CHECK(text("treasury-balance") == view.balance);
    CHECK(row_text("treasury-row-1-0") == view.sections[1].rows[0].text);
    press("treasury-action-0");
    REQUIRE(sent.size() == 1);
    CHECK(sent.back() == navigate(TreasuryPage::Income));
    press("treasury-action-0");
    CHECK(sent.size() == 1);
}

TEST_CASE_FIXTURE(TreasuryFixture,
                  "treasury sheet: scrollable projects and ledger preserve and reset selection") {
    view.selection = {TreasuryPage::Projects, 41, 0};
    view.sections[0].title = "Все проекты";
    view.sections[0].rows.clear();
    view.sections[2].rows.clear();
    for (std::uint8_t i = 0; i < 8; ++i)
        view.sections[0].rows.push_back({"Проект № " + std::to_string(i) + "\nСтоимость 120 ₽",
                                         navigate(TreasuryPage::BuildPrice, 41, i)});
    for (int i = 0; i < 12; ++i)
        view.sections[2].rows.push_back(
            {"Закрытая ведомость " + std::to_string(i) + "\nДоходы +68 ₽ · расходы −26 ₽"});
    refresh();
    auto* projects = el("treasury-rows-0");
    auto* ledger = el("treasury-rows-2");
    CHECK(projects->GetScrollHeight() > projects->GetClientHeight());
    CHECK(ledger->GetScrollHeight() > ledger->GetClientHeight());
    projects->SetScrollTop(projects->GetScrollHeight());
    ledger->SetScrollTop(ledger->GetScrollHeight());
    settle();
    const auto offset = projects->GetScrollTop();
    REQUIRE(offset > 0);
    view.balance = "1 249 ₽";
    refresh();
    CHECK(projects->GetScrollTop() == doctest::Approx(offset));
    press("treasury-row-0-7");
    REQUIRE(sent.size() == 1);
    CHECK(sent.back() == navigate(TreasuryPage::BuildPrice, 41, 7));
    view.selection = sent.back().destination;
    refresh();
    CHECK(projects->GetScrollTop() == 0);
    CHECK(ledger->GetScrollTop() == 0);
}

TEST_CASE_FIXTURE(TreasuryFixture,
                  "treasury sheet: explicit confirmation submits once and denials stay readable") {
    view.selection = {TreasuryPage::BuildPrice, 41, 2};
    view.title = "Начать строительство";
    const TreasuryLink confirm{TreasuryAction::Confirm, view.selection};
    view.sections[0].rows = {{"Мельница\n120 ₽ · 3 месяца", confirm, "Недостаточно денег\nНужно ещё 80 ₽"}};
    view.actions = {{"Подтвердить строительство", confirm, "Недостаточно денег: 80 ₽"},
                    {"Отмена", navigate(TreasuryPage::Projects, 41)}};
    refresh();
    CHECK(el("treasury-action-0")->IsClassSet("is-disabled"));
    CHECK(el("treasury-row-0-0")->IsClassSet("is-disabled"));
    CHECK(text("treasury-notice").find("Недостаточно денег: 80 ₽") != std::string::npos);
    press("treasury-action-0");
    press("treasury-row-0-0");
    CHECK(sent.empty());
    view.sections[0].rows[0].denial.clear();
    view.actions[0].denial.clear();
    refresh();
    labels();
    REQUIRE(el("treasury-action-0")->Focus());
    key(Rml::Input::KI_RETURN);
    REQUIRE(sent.size() == 1);
    CHECK(sent.back() == confirm);
    press("treasury-action-0");
    window->update(view);
    settle();
    press("treasury-action-0");
    CHECK(sent.size() == 1);
    view.notice = "Проект начат. Деньги списаны.";
    view.actions = {{"Вернуться к проектам", navigate(TreasuryPage::Projects, 41)}};
    refresh();
    press("treasury-action-0");
    REQUIRE(sent.size() == 2);
    CHECK(sent.back() == navigate(TreasuryPage::Projects, 41));
}

TEST_CASE_FIXTURE(TreasuryFixture,
                  "treasury sheet: stale clicks hidden controls and absent handlers cannot dispatch") {
    auto* stale = el("treasury-action-0");
    view.actions[0] = {"Другой приказ", navigate(TreasuryPage::BuildPrice, 19, 3)};
    window->update(view);
    stale->DispatchEvent("click", {});
    CHECK(sent.empty());
    settle();
    press("treasury-action-0");
    REQUIRE(sent.size() == 1);
    CHECK(sent.back() == navigate(TreasuryPage::BuildPrice, 19, 3));
    window->show(false);
    el("treasury-action-0")->DispatchEvent("click", {});
    CHECK(sent.size() == 1);
    window->show(true);
    settle();
    window->set_handler({});
    settle();
    press("treasury-action-0");
    CHECK(sent.size() == 1);
    view.actions.clear();
    view.sections[0].rows.clear();
    refresh();
    CHECK_FALSE(has("treasury-action-0"));
    CHECK_FALSE(has("treasury-row-0-0"));
}

TEST_CASE_FIXTURE(TreasuryFixture,
                  "treasury sheet: close and escape hide the modal and notify exactly once") {
    press("treasury-close");
    CHECK_FALSE(window->visible());
    REQUIRE(sent.size() == 1);
    CHECK(sent.back().action == TreasuryAction::Close);
    key(Rml::Input::KI_ESCAPE);
    CHECK(sent.size() == 1);
    window->show(true);
    settle();
    key(Rml::Input::KI_ESCAPE);
    CHECK_FALSE(window->visible());
    REQUIRE(sent.size() == 2);
    CHECK(sent.back().action == TreasuryAction::Close);
}

TEST_CASE("treasury sheet: Russian and English multiline content scales without losing values or actions") {
    for (const auto size :
         std::array{pat::engine::PixelSize{1920, 1080}, pat::engine::PixelSize{1280, 720}}) {
        TreasuryFixture f(size);
        f.geometry();
        for (const bool english : {false, true}) {
            f.view.balance = "9 223 372 036 854 775,80 ₽";
            f.view.notice = english ? "Forecasts are estimates.\nOrders can change the next month's result."
                                    : "Прогноз не зачислен.\nПриказы изменят результат следующего месяца.";
            f.view.actions =
                english
                    ? std::vector<TreasuryRow>{{"Income and monthly statements",
                                                navigate(TreasuryPage::Income)},
                                               {"Tax policy", navigate(TreasuryPage::Policy)},
                                               {"Construction commitments", navigate(TreasuryPage::Projects)},
                                               {"Return to treasury", navigate(TreasuryPage::Overview)}}
                    : overview().actions;
            f.view.sections[0].rows[0].text = english ? "Opening balance\n9 223 372 036 854 775,80 ₽"
                                                      : "Входящий остаток\n9 223 372 036 854 775,80 ₽";
            f.refresh();
            f.labels();
            CHECK(f.text("treasury-balance") == f.view.balance);
            CHECK(f.row_text("treasury-row-0-0") == f.view.sections[0].rows[0].text);
            for (const char* id :
                 {"treasury-rows-0", "treasury-rows-1", "treasury-rows-2", "treasury-balance-panel"}) {
                auto* element = f.el(id);
                CHECK(element->GetScrollWidth() <= element->GetClientWidth() + 1);
                CHECK(element->GetAbsoluteLeft() >= 0);
                CHECK(element->GetAbsoluteTop() >= 0);
                CHECK(element->GetAbsoluteLeft() + element->GetOffsetWidth() <= size.w + 1);
                CHECK(element->GetAbsoluteTop() + element->GetOffsetHeight() <= size.h + 1);
            }
        }
    }
}
