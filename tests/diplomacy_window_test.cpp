#include "pat/ui/diplomacy_window.hpp"

#include <doctest/doctest.h>

#include <string>
#include <utility>
#include <vector>

#include "ui_window_fixture.hpp"

namespace {
using namespace pat::ui;
using Action = DiplomacyAction;

DiplomacyHouse house(const char* id, const char* name, int opinion, HouseRelation relation) {
    DiplomacyHouse h;
    h.name = name;
    h.id = id;
    h.opinion = opinion;
    h.trust = 60;
    h.relation = relation;
    h.breakdown.title = "Голицыны о Нарышкиных: +37";
    h.breakdown.factors = {{"Родство и связи", "+14"},
                           {"Отношение главы", "+3"},
                           {"Подарок", "+6"},
                           {"Донос", "−11"},
                           {"Действующий союз", "+25"}};
    h.treaty_subtitle = h.name;
    h.alliance.terms = "60 месяцев";
    h.pledge.terms = "100 ₽";
    h.claim.terms = "Поддержка";
    h.marriage_terms = "Один брачный союз на пару домов";
    h.gift = {"75 ₽", "1 248 → 1 173 ₽", "Подарок +6", "30 дней"};
    if (relation == HouseRelation::Hostile) {
        h.alliance.disabled_reason = h.pledge.disabled_reason = h.claim.disabled_reason =
            "Недоступно: вражда";
    }
    return h;
}

IncomingOffer offer(const char* id, const DiplomacyHouse& h, OfferKind kind) {
    IncomingOffer o;
    o.id = id;
    o.house = h.id;
    o.name = h.name;
    o.kind = kind;
    o.title = h.name;
    o.deadline = "30 дней";
    // A counter label alone must never re-enable a second round.
    o.counter_label = "Встречное · 36 мес.";
    return o;
}

struct DiplomacyFixture : pat::test::UiWindowFixture<DiplomacyWindow> {
    DiplomacySnapshot snapshot;
    std::vector<DiplomacyRequest> sent;
    DiplomacyReceipt receipt;

    DiplomacyFixture() : UiWindowFixture("diplomacy_window.rml") {
        snapshot.houses = {house("s", "Шереметевы", -65, HouseRelation::Hostile),
                           house("n", "Нарышкины", 37, HouseRelation::Friendly),
                           house("d", "Долгоруковы", 40, HouseRelation::Friendly)};
        auto& alliance = snapshot.houses[2].alliance;
        alliance.visible_score = "23 / 20";
        alliance.forecast = "23 / 20 · Неясно";
        alliance.explanation.emplace();
        alliance.explanation->title = "Почему прогноз 23 / 20?";
        alliance.explanation->factors = {{"Их мнение", "+20"},
                                         {"Доверие", "+4"},
                                         {"Выгода", "+8"},
                                         {"Сила", "0"},
                                         {"Давление", "−9"},
                                         {"Риски и обиды", "0"}};
        IncomingOffer counter =
            offer("c", house("r", "Репнины", 0, HouseRelation::Neutral), OfferKind::Counter);
        snapshot.inbox = {offer("a", snapshot.houses[2], OfferKind::Alliance),
                          offer("p", snapshot.houses[1], OfferKind::Pledge),
                          counter};
        window->set_handler([this](DiplomacyRequest r) { sent.push_back(std::move(r)); });
        receipt.title = "Ответ";
        receipt.detail = "Получен результат";
        refresh();
    }
    void refresh() {
        ++snapshot.revision;
        window->show(snapshot);
        settle();
    }
    void press(const char* id) {
        INFO(id);
        REQUIRE(has(id));
        click(el(id));
    }
    void geometry(const std::string& board, const char* id, const std::string& name) {
        INFO(board);
        INFO(id);
        REQUIRE(has(id));
        check_rect(
            id, pat::test::find_layer("review_diplomacy.pd", name, false, "Дипломатия · " + board), "canvas");
    }
    void factor(const char* board, const char* id, const char* label) {
        check_rect(
            id,
            pat::test::find_layer("review_diplomacy.pd", label, true, std::string("Подсказка · ") + board),
            "tip");
        check_rect("dismiss",
                   pat::test::find_layer(
                       "review_diplomacy.pd", "Button / Закрыть", false, std::string("Подсказка · ") + board),
                   "tip");
    }
};
}  // namespace

TEST_CASE_FIXTURE(DiplomacyFixture, "diplomacy: directed opinions, filters, stable ordering and paging") {
    CHECK(text("name-0") == "Долгоруковы");
    press("opinion-1");
    factor("Разложение мнения", "factor-4", "Действующий союз");
    CHECK(text("value-3") == "−11");
    key(Rml::Input::KI_ESCAPE);
    CHECK_FALSE(has("shade"));
    struct Filter {
        const char* button;
        const char* label;
        const char* first;
    };
    for (auto f : {Filter{"all-houses", "все", "Долгоруковы"},
                   Filter{"friendly", "дружественные", "Долгоруковы"},
                   Filter{"hostile", "вражда", "Шереметевы"}}) {
        press(f.button);
        const auto prefix = std::string("Роды и договоры / ") + f.label;
        geometry(prefix + " · по имени", "house-0", std::string("Row / ") + f.first);
        CHECK(text("name-0") == f.first);
        press("sort");
        geometry(prefix + " · по мнению", "sort", "Button / Мнение ↓");
        press("sort");
    }
    press("all-houses");
    snapshot.houses.push_back(house("b", "Бестужевы", 1, HouseRelation::Neutral));
    refresh();
    CHECK(text("name-0") == "Бестужевы");
    press("sort");
    CHECK(text("name-0") == "Долгоруковы");
    CHECK_FALSE(has("message"));
    press("next");
    CHECK(text("name-0") == "Шереметевы");
    press("prev");
    CHECK(text("name-0") == "Долгоруковы");
    press("friendly");
    CHECK_FALSE(has("name-2"));
    snapshot.houses.clear();
    snapshot.inbox.clear();
    refresh();
    press("inbox");
    CHECK(text("hint") == "Подходящих родов нет");
    CHECK(sent.empty());
}

TEST_CASE_FIXTURE(DiplomacyFixture,
                  "diplomacy: treaty terms, public forecast, marriage and pending proposals") {
    struct Row {
        const char* button;
        const char* name;
    };
    for (const auto r :
         {Row{"treaty-2", "Шереметевы"}, Row{"treaty-1", "Нарышкины"}, Row{"treaty-0", "Долгоруковы"}}) {
        press(r.button);
        const auto prefix = std::string("Условия договора / ") + r.name + " · ";
        geometry(prefix + "союз", "terms", "Союз");
        if (has("why")) {
            geometry(prefix + "союз", "why", "Button / Почему 23 / 20?");
            press("why");
            factor("Прогноз согласия", "factor-5", "Риски и обиды");
            press("dismiss");
        }
        press("pledge");
        geometry(prefix + "залог", "forecast", "Видимый прогноз");
        press("claim");
        geometry(prefix + "претензия", "terms", "Поддержка претензии");
        if (text("subtitle") == "Шереметевы") {
            press("confirm");
            CHECK(sent.empty());
        }
        press("marriage");
        geometry(prefix + "брачный союз", "marriage-terms", "Условия");
        CHECK_FALSE(has("confirm"));
        press("back");
    }
    press("treaty-0");
    press("pledge");
    press("confirm");
    window->show(snapshot);
    settle();
    press("confirm");
    REQUIRE(sent.size() == 1);
    CHECK(sent.front().action == Action::Pledge);
    CHECK(sent.front().house == "d");
    CHECK(text("heading") == "Условия договора");
    auto wrong = sent.front();
    wrong.action = Action::Alliance;
    CHECK_FALSE(window->accept(wrong, receipt));
    REQUIRE(window->accept(sent.front(), receipt));
    settle();
    geometry("Предложение отправлено", "waiting", "Ожидание решения");
    CHECK(text("heading") == "Предложение отправлено");
    CHECK_FALSE(window->accept(sent.front(), receipt));
}

TEST_CASE_FIXTURE(DiplomacyFixture, "diplomacy: gift denial, retry, stale responses and actual treasury") {
    for (std::size_t i = 0; i < snapshot.houses.size(); ++i) {
        const auto& h = snapshot.houses[2 - i];
        refresh();
        press(("gift-" + std::to_string(i)).c_str());
        geometry("Подарок роду " + h.name + " / " + h.name, "treasury", "Казна после подтверждения");
        CHECK(text("heading") == "Подарок роду " + h.name);
        press("confirm");
        REQUIRE(!sent.empty());
        CHECK(sent.back().house == h.id);
        CHECK(sent.back().action == Action::Gift);
        const auto first = sent.back();
        REQUIRE(window->reject(first, "Казна изменилась"));
        settle();
        CHECK(text("message") == "Казна изменилась");
        press("confirm");
        CHECK_FALSE(window->accept(first, receipt));
        receipt.gift = {"75 ₽", "1 000 → 925 ₽", "Подарок +6", "30 дней"};
        REQUIRE(window->accept(sent.back(), receipt));
        settle();
        geometry("Подарок доставлен / " + h.name + " · done", "treasury", "Казна после дара");
        CHECK(text("treasury-text") == receipt.gift.treasury);
        press("confirm");
    }
    REQUIRE(sent.size() == 6);
    window->show(snapshot);
    settle();
    press("gift-0");
    press("confirm");
    CHECK(sent.size() == 6);
    snapshot.houses[2].gift_disabled_reason = "Перерыв";
    refresh();
    press("gift-0");
    press("confirm");
    CHECK(sent.size() == 6);
    press("back");
    press("gift-1");
    press("confirm");
    REQUIRE(sent.size() == 7);
    refresh();
    CHECK_FALSE(window->accept(sent.back(), receipt));
}

TEST_CASE_FIXTURE(DiplomacyFixture,
                  "diplomacy: inbox decisions target the selected offer and disallow a second counter") {
    struct Reply {
        const char* slot;
        const char* id;
        const char* button;
        Action action;
        const char* board;
    };
    for (const auto r :
         {Reply{"offer-0", "a", "agree", Action::Accept, "Ответ отправлен / принято"},
          Reply{"offer-0", "a", "refuse", Action::Refuse, "Ответ отправлен / отказ"},
          Reply{"offer-0", "a", "counter", Action::Counter, "Ответ отправлен / встречное · отправлено"},
          Reply{"offer-1", "p", "agree", Action::Accept, "Условия приняты / inbox · залог · принято"},
          Reply{"offer-1", "p", "refuse", Action::Refuse, "Предложение отклонено / inbox · залог · отказ"},
          Reply{"offer-2", "c", "agree", Action::Accept, "Условия приняты / inbox · встречное · принято"},
          Reply{"offer-2",
                "c",
                "refuse",
                Action::Refuse,
                "Предложение отклонено / inbox · встречное · отказ"}}) {
        refresh();
        sent.clear();
        press("inbox");
        press(r.slot);
        const bool ordinary = std::string(r.id) == "a";
        const std::string board = ordinary                   ? "Входящие предложения"
                                  : std::string(r.id) == "p" ? "Входящие предложения / залог"
                                                             : "Входящие предложения / встречное";
        geometry(board, "agree", ordinary ? "Button / Принять" : "Button / Принять условия");
        geometry(board, "refuse", "Button / Отказать");
        CHECK(has("counter") == ordinary);
        press(r.button);
        REQUIRE(sent.size() == 1);
        CHECK(sent.front().offer == r.id);
        CHECK(sent.front().action == r.action);
        REQUIRE(window->accept(sent.front(), receipt));
        settle();
        geometry(r.board, "confirm", ordinary ? "Button / Ответ сохранён" : "Button / Решение сохранено");
        press("confirm");
    }
    snapshot.inbox.push_back(offer("extra", snapshot.houses.front(), OfferKind::Pledge));
    refresh();
    press("inbox");
    press("next");
    press("agree");
    REQUIRE(sent.size() == 2);
    CHECK(sent.back().offer == "extra");
}

TEST_CASE_FIXTURE(DiplomacyFixture, "diplomacy: a hidden request cannot be repeated or reopen the sheet") {
    press("gift-0");
    press("confirm");
    REQUIRE(sent.size() == 1);
    key(Rml::Input::KI_ESCAPE);
    CHECK_FALSE(window->document()->IsVisible());
    window->show(snapshot);
    settle();
    press("gift-0");
    CHECK(text("message") == "Ожидание подтверждения…");
    CHECK(sent.size() == 1);
    window->close();
    REQUIRE(window->accept(sent.front(), receipt));
    settle();
    CHECK_FALSE(window->document()->IsVisible());
}
