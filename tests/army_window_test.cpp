#include "pat/ui/army_window.hpp"

#include <doctest/doctest.h>

#include <string>
#include <utility>
#include <vector>

#include "ui_window_fixture.hpp"

namespace {
using namespace pat::ui;
using Kind = ArmyOrderKind;

ArmyOrderPreview preview(Kind kind, int infantry = 0) {
    ArmyOrderPreview item;
    item.kind = kind;
    item.infantry = infantry;
    item.target = "target-1";
    item.primary_title = "Цель";
    item.primary = "Новгород";
    item.secondary_title = "Результат";
    item.secondary = "Было 2 000";
    item.explanation = "Предварительные условия";
    return item;
}

struct ArmyFixture : pat::test::UiWindowFixture<ArmyWindow> {
    ArmySnapshot army;
    std::vector<ArmyOrderRequest> sent;
    std::vector<std::string> reports;

    ArmyFixture() : UiWindowFixture("army_window.rml") {
        army.regiment = "guard";
        army.revision = 7;
        army.title = "Родовой полк";
        army.subtitle = "Голицыны · Новгород · Регулярная армия · Простаивает";
        army.strength = 2000;
        army.supply = 85;
        army.morale = 80;
        army.composition = "Пехота 1 400 · Кавалерия 400\nАртиллерия 200 · Нерегулярные 0";
        army.commander_summary = "Михаил Голицын · Военное дело 12";
        army.commander.emplace();
        army.commander->name = "Михаил Голицын";
        army.commander->military = 12;
        army.commander->initials = "МГ";
        army.reports = {{"siege", "Осада · Крепость повстанцев", "Журнал осады и приказ штурма", false},
                        {"battle", "Корона · Победа над повстанцами", "2 000 → 1 888 · Потери 112", true}};
        army.previews = {preview(Kind::Move),
                         preview(Kind::Siege),
                         preview(Kind::Merge),
                         preview(Kind::Split, 500),
                         preview(Kind::Split, 1000),
                         preview(Kind::Dismiss)};
        window->set_handlers([this](ArmyOrderRequest v) { sent.push_back(std::move(v)); },
                             [this](std::string id) { reports.push_back(std::move(id)); });
        refresh();
    }
    void refresh() {
        window->show(army);
        settle();
    }
    void press(const char* id) {
        REQUIRE(has(id));
        click(el(id));
    }
    void
    geometry(const char* board, const char* id, const char* name, bool by_text = false, int occurrence = 0) {
        INFO(board);
        INFO(id);
        const auto layer = pat::test::find_layer(
            "review_army_history.pd", name, by_text, std::string("Войско · ") + board, occurrence);
        REQUIRE(has(id));
        check_rect(id, layer, "canvas");
    }
};
}  // namespace

TEST_CASE_FIXTURE(ArmyFixture, "army sheet: regiment, commander, journal filters and stable report ids") {
    geometry("Родовой полк", "sheet", "Окно · Родовой полк");
    geometry("Родовой полк", "composition", "Состав");
    geometry("Родовой полк", "commander", "Командир");
    geometry("Родовой полк", "move", "Button / Двигаться");
    geometry("Родовой полк", "history", "Button / История боёв");
    CHECK(text("morale") == "80 / 100");
    press("card");
    geometry("Михаил Голицын", "portrait", "Портрет · Михаил Голицын");
    geometry("Михаил Голицын", "level", "12 / 20", true);
    geometry("Михаил Голицын", "honor", "Слава и честь");
    CHECK(text("level") == "12 / 20");
    CHECK(text("portrait") == "МГ");
    key(Rml::Input::KI_ESCAPE);
    press("history");
    geometry("История боёв", "all", "Button / Все донесения");
    geometry("История боёв", "bottom-report", "Осада · Крепость повстанцев");
    press("victories");
    geometry("История боёв / victory", "top-report", "Корона · Победа над повстанцами");
    geometry("История боёв / victory", "top-open", "Button / Открыть отчёт");
    CHECK_FALSE(has("bottom-report"));
    CHECK(text("top-title") == army.reports[1].title);
    press("top-open");
    REQUIRE(reports.size() == 1);
    CHECK(reports.front() == "battle");
    army.reports.push_back({"last", "Архив", "Итог", false});
    refresh();
    press("all");
    press("next");
    refresh();
    press("top-open");
    REQUIRE(reports.size() == 2);
    CHECK(reports.back() == "last");
    press("prev");
    press("victories");
    army.reports.clear();
    refresh();
    CHECK(has("empty"));
    CHECK_FALSE(has("top-report"));
    CHECK(sent.empty());
    press("back");
    army.commander.reset();
    refresh();
    press("card");
    CHECK(text("heading") == army.title);
}

TEST_CASE_FIXTURE(ArmyFixture, "army sheet: split amounts, double submit, stale acceptance and retry") {
    press("split");
    geometry("Отделить часть полка", "small", "Button / 500 пехоты");
    geometry("Отделить часть полка", "large", "Button / 1 000 пехоты");
    geometry("Отделить часть полка", "primary", "Родовой полк после разделения");
    geometry("Отделить часть полка", "secondary", "Новый отряд");
    CHECK(text("question") == "Пехота: отделить 500");
    press("large");
    refresh();
    CHECK(text("question") == "Пехота: отделить 1000");
    press("confirm");
    press("small");
    press("confirm");
    REQUIRE(sent.size() == 1);
    CHECK(sent.front().infantry == 1000);
    CHECK(sent.front().regiment == army.regiment);
    CHECK(sent.front().revision == army.revision);
    CHECK(sent.front().target == "target-1");
    CHECK(text("heading") == "Отделить часть полка");
    REQUIRE(window->reject(sent.front(), "Приказ недоступен"));
    settle();
    CHECK(text("warning") == "Приказ недоступен");
    press("small");
    press("confirm");
    REQUIRE(sent.size() == 2);
    CHECK(sent.back().infantry == 500);
    ArmyOrderReceipt result{
        "Запись журнала", "Родовой полк после разделения", "1500 человек", "500 пехоты", "Приказ исполнен"};
    CHECK_FALSE(window->accept(sent.front(), result));
    REQUIRE(window->accept(sent.back(), result));
    settle();
    CHECK(text("heading") == "Приказ принят");
    CHECK(text("primary-title") == result.primary_title);
    geometry("Приказ принят", "primary", "Родовой полк после разделения");
    CHECK_FALSE(has("small"));
    press("confirm");
    CHECK_FALSE(window->document()->IsVisible());
    CHECK(sent.size() == 2);
}

TEST_CASE_FIXTURE(ArmyFixture,
                  "army sheet: each confirmation uses the selected preview and a matching receipt") {
    struct Case {
        const char* button;
        Kind kind;
        const char* board;
        const char* panel;
        const char* result;
    };
    for (const auto& item : std::vector<Case>{
             {"move", Kind::Move, "Двигаться к цели", "Выбранная цель", "Маршрут поставлен в очередь"},
             {"siege", Kind::Siege, "Начать осаду", "Доступная цель", "Осада назначена"},
             {"merge", Kind::Merge, "Объединить полки", "Резервная рота", "Объединённый родовой полк"},
             {"dismiss", Kind::Dismiss, "Распустить родовой полк", "Резерв рода", "Резерв рода"}}) {
        INFO(item.button);
        ++army.revision;
        refresh();
        press(item.button);
        geometry(item.board, "primary", item.panel);
        geometry(item.board, "back", "Button / Отмена");
        geometry(item.board,
                 "confirm",
                 item.kind == Kind::Dismiss ? "Button / Распустить полк" : "Button / Подтвердить приказ");
        press("back");
        sent.clear();
        press(item.button);
        press("confirm");
        REQUIRE(sent.size() == 1);
        CHECK(sent.front().kind == item.kind);
        ArmyOrderReceipt receipt{"Итог", item.result, "Запись", "Итоговый состав", "Выполнено"};
        REQUIRE(window->accept(sent.front(), receipt));
        settle();
        geometry("Приказ принят", "primary", item.result);
        geometry("Приказ принят", "confirm", "Button / Приказ применён");
        CHECK(text("primary-title") == item.result);
        press("confirm");
    }
}

TEST_CASE_FIXTURE(ArmyFixture, "army sheet: denials, alternate targets and invalidated requests") {
    army.previews[0].denial = "Переход закрыт";
    auto alternative = preview(Kind::Move);
    alternative.target = "target-2";
    army.previews.push_back(alternative);
    refresh();
    press("move");
    CHECK(text("warning") == "Переход закрыт");
    press("confirm");
    CHECK(sent.empty());
    press("next");
    press("confirm");
    REQUIRE(sent.size() == 1);
    CHECK(sent.front().target == "target-2");
    ++army.revision;
    refresh();
    CHECK_FALSE(window->reject(sent.front(), "Ошибка"));
    army.previews.clear();
    refresh();
    press("move");
    CHECK(text("heading") == army.title);
    CHECK(sent.size() == 1);
}

TEST_CASE_FIXTURE(ArmyFixture, "army sheet: closing cannot cancel or duplicate a queued order") {
    press("move");
    press("confirm");
    REQUIRE(sent.size() == 1);
    key(Rml::Input::KI_ESCAPE);
    CHECK_FALSE(window->document()->IsVisible());
    refresh();
    press("move");
    CHECK(text("heading") == army.title);
    REQUIRE(window->reject(sent.front(), "Отклонено"));
    settle();
    press("move");
    press("confirm");
    REQUIRE(sent.size() == 2);
    window->close();
    REQUIRE(window->accept(sent.back(), ArmyOrderReceipt{}));
    settle();
    CHECK_FALSE(window->document()->IsVisible());
    refresh();
    press("move");
    CHECK(text("heading") == army.title);
    ++army.revision;
    refresh();
    press("move");
    press("confirm");
    REQUIRE(sent.size() == 3);
    army.regiment = "other";
    refresh();
    CHECK_FALSE(window->accept(sent.back(), ArmyOrderReceipt{}));
    CHECK(text("heading") == army.title);
}
