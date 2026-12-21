#include "pat/ui/department_window.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <string>
#include <utility>
#include <vector>

#include "ui_window_fixture.hpp"

namespace {
using namespace pat::ui;

constexpr const char* kEducator = "Ведомства / Воспитатель царевича";
constexpr const char* kGovernor = "Ведомства / Губернатор";
constexpr const char* kHostile = "Ведомства / Враждебный преемник";
constexpr const char* kPressure = "Ведомства / Давление · подсказка";
constexpr const char* kLoss = "Ведомства / Потеря должности и откат";

struct DepartmentFixture : pat::test::UiWindowFixture<DepartmentWindow> {
    std::vector<DepartmentRequest> requests;

    DepartmentFixture() : UiWindowFixture("department_window.rml") {
        window->set_handler([this](DepartmentRequest request) { requests.push_back(std::move(request)); });
    }

    void check(const char* board,
               const char* id,
               const char* name,
               bool by_text = false,
               const char* origin = "sheet") {
        INFO(board);
        INFO(id);
        const auto layer = pat::test::find_layer("review_departments.pd", name, by_text, board);
        REQUIRE(has(id));
        check_rect(id, layer, origin);
        if (by_text) {
            CHECK(text(id) == name);
        }
    }

    void show(const DepartmentSnapshot& snapshot) {
        window->show(snapshot);
        settle();
        REQUIRE(window->document()->IsVisible());
        REQUIRE(window->document()->IsModal());
    }
};

DepartmentSnapshot educator_snapshot() {
    return {"educator",
            1,
            "1 марта 1703",
            "Иван Голицын",
            "Учёное",
            "Темп образования +25%; мнение царевича к знати −0,2 / мес.",
            EducatorView{"Алексей Романов", 56, 12, {300, 180, true, {}}, {400, 360, true, {}}}};
}

DepartmentSnapshot governor_snapshot() {
    return {"governor:77",
            2,
            "20 декабря 1708",
            "Иван Голицын",
            "Сбор податей",
            "Налоговый уровень +1 · Контроль −2 · Милость +0,5 / мес.",
            GovernorView{"Московская провинция",
                         62,
                         24,
                         8,
                         {400, 270, true, {}},
                         {0, 0, false, "Доступно при смуте от 40"}}};
}
}  // namespace

TEST_CASE_FIXTURE(DepartmentFixture, "departments: educator and governor follow the same live portfolio") {
    auto tutor = educator_snapshot();
    show(tutor);
    check(kEducator, "sheet", kEducator);
    check(kEducator, "paper", "Пергамент");
    check(kEducator, "title", "Воспитатель царевича", true);
    check(kEducator, "card", "НАСЛЕДНИК");
    check(kEducator, "subject", "Алексей Романов", true);
    check(kEducator, "holder", "Воспитатель · Иван Голицын", true);
    check(kEducator, "track", "Шкала образования");
    check(kEducator, "progress", "Образование · 56 / 100");
    check(kEducator, "score", "56 / 100", true);
    check(kEducator, "course", "Курс «Учёное»", true);
    check(kEducator, "first", "Усиленные занятия · 300 ₽ · 180 дней");
    check(kEducator, "second", "Сблизить с родом · 400 ₽ · 360 дней");
    CHECK(text("first").find("300 ₽ · 180 дней") != std::string::npos);
    CHECK(text("opinion").find("+12") != std::string::npos);
    std::get<EducatorView>(tutor.detail).education = 120;
    show(tutor);
    CHECK(text("score") == "100 / 100");
    CHECK(el("progress")->GetOffsetWidth() == el("track")->GetOffsetWidth());
    click(el("first"));
    show(tutor);
    click(el("second"));
    REQUIRE(requests.size() == 1);
    CHECK(requests.front().action == DepartmentAction::Lessons);
    CHECK(requests.front().seat == tutor.seat);
    CHECK(window->finish(requests.front()));
    settle();
    click(el("second"));
    REQUIRE(requests.size() == 2);
    CHECK(requests.back().action == DepartmentAction::Ties);
    CHECK_FALSE(window->finish(requests.front()));

    auto governor = governor_snapshot();
    show(governor);
    CHECK_FALSE(has("track"));
    check(kGovernor, "title", "Губернатор", true);
    check(kGovernor, "card", "ПРОВИНЦИЯ");
    check(kGovernor, "subject", "Московская провинция", true);
    check(kGovernor, "control-value", "62 / 100", true);
    check(kGovernor, "unrest-value", "24 / 100", true);
    check(kGovernor, "corruption-value", "8%", true);
    check(kGovernor, "orders", "Приказы по провинции", true);
    check(kGovernor, "date", "20 декабря 1708", true);
    check(kGovernor, "first", "Проверить сборщиков · 400 ₽ · 270 дней");
    check(kGovernor, "second", "Усмирить смуту · Доступно при смуте от 40");
    CHECK(text("second").find("Доступно при смуте от 40") != std::string::npos);
    click(el("second"));
    CHECK(requests.size() == 2);
    click(el("first"));
    REQUIRE(requests.size() == 3);
    CHECK(requests.back().action == DepartmentAction::Audit);
    CHECK_FALSE(window->finish(requests[1]));
    auto& view = std::get<GovernorView>(governor.detail);
    view.unrest = 45;
    view.pacify = {500, 60, true, {}};
    ++governor.revision;
    show(governor);
    click(el("second"));
    REQUIRE(requests.size() == 4);
    CHECK(requests.back().revision == governor.revision);
    CHECK(requests.back().action == DepartmentAction::Pacify);
    CHECK_FALSE(window->finish(requests[2]));
    key(Rml::Input::KI_ESCAPE);
    CHECK_FALSE(window->document()->IsVisible());
}

TEST_CASE_FIXTURE(DepartmentFixture,
                  "departments: live prices and each missing currency are visible for blocked orders") {
    auto snapshot = governor_snapshot();
    auto& order = std::get<GovernorView>(snapshot.detail).audit;
    order.cost = DepartmentOrderAmounts{40025, 250, 105};
    order.shortfall = DepartmentOrderAmounts{1050, 25, 50};
    show(snapshot);
    CHECK(text("first").find("400,25 ₽ · 2,5 влияния · 1,05 милости · 270 дней") != std::string::npos);
    CHECK(text("first-detail") == "Не хватает 10,50 ₽ · 0,25 влияния · 0,5 милости");
    auto* label = el("first")->QuerySelector("span");
    auto* shortage = el("first-detail");
    REQUIRE(label != nullptr);
    REQUIRE(shortage != nullptr);
    CHECK(label->GetOffsetWidth() > 0);
    CHECK(label->GetAbsoluteTop() >= el("first")->GetAbsoluteTop() - 1);
    CHECK(label->GetAbsoluteTop() + label->GetOffsetHeight() <= shortage->GetAbsoluteTop() + 1);
    CHECK(shortage->GetScrollWidth() <= shortage->GetClientWidth() + 1);
    CHECK(el("first")->IsClassSet("is-disabled"));
    click(el("first"));
    CHECK(requests.empty());

    ++snapshot.revision;
    order.available = false;
    order.denial = "Срок повторного приказа не истёк";
    order.shortfall.reset();
    show(snapshot);
    CHECK(text("first").find("400,25 ₽ · 2,5 влияния · 1,05 милости") != std::string::npos);
    CHECK(text("first-detail") == order.denial);
    click(el("first"));
    CHECK(requests.empty());

    ++snapshot.revision;
    order.available = true;
    order.denial.clear();
    order.cost = DepartmentOrderAmounts{};
    order.days = 0;
    show(snapshot);
    CHECK(text("first").find("Бесплатно") != std::string::npos);
    CHECK_FALSE(has("first-detail"));
    click(el("first"));
    REQUIRE(requests.size() == 1);
    CHECK(requests.front().revision == snapshot.revision);
    CHECK(requests.front().action == DepartmentAction::Audit);
}

TEST_CASE_FIXTURE(DepartmentFixture,
                  "departments: hostile successor revokes orders and only permits the gift dialog") {
    auto seat = educator_snapshot();
    show(seat);
    click(el("first"));
    REQUIRE(requests.size() == 1);
    ++seat.revision;
    seat.holder = "Фёдор Долгоруков";
    seat.course = "Настроить против";
    seat.effects = "Цель · Голицыны. После исполнения мнение царевича к главе рода −10.";
    seat.detail = HostileSuccessorView{"Воспитатель царевича", "Долгоруковых", true, {}};
    show(seat);
    CHECK_FALSE(window->finish(requests.front()));
    check(kHostile, "card", "ЧУЖОЕ ВЕДОМСТВО");
    check(kHostile, "holder", "Держатель · Фёдор Долгоруков", true);
    check(kHostile,
          "read-only",
          "Род Долгоруковых управляет портфелем. Курсы и приказы доступны для чтения.",
          true);
    check(kHostile, "course", "Действие «Настроить против»", true);
    check(kHostile, "first", "Челобитная · Нет вакансии");
    check(kHostile, "vacancy", "Выдвижение откроется после освобождения места.", true);
    check(kHostile, "second", "Подарок государю");
    click(el("first"));
    CHECK(requests.size() == 1);
    click(el("second"));
    REQUIRE(requests.size() == 2);
    CHECK(requests.back().action == DepartmentAction::Gift);
    REQUIRE(window->finish(requests.back()));
    settle();
    click(el("second"));
    REQUIRE(requests.size() == 3);
    CHECK_FALSE(window->finish(requests[1]));
    REQUIRE(window->finish(requests.back()));
    std::get<HostileSuccessorView>(seat.detail).gift_denial = "Нет средств";
    show(seat);
    click(el("second"));
    CHECK(requests.size() == 3);
    CHECK(text("second").find("Нет средств") != std::string::npos);
    window->close();
    settle();
    show(educator_snapshot());
    CHECK_FALSE(has("vacancy"));
    window->set_handler({});
    settle();
    click(el("first"));
    CHECK(requests.size() == 3);
}

TEST_CASE_FIXTURE(DepartmentFixture,
                  "departments: pressure stays on screen and a loss only revokes the named seat") {
    const DepartmentPressure pressure{30, "Присматриваются", 26, 4, 6, -6, "+0,6", "−1,5"};
    window->show_pressure(pressure, 1910.0f, 1070.0f);
    settle();
    CHECK_FALSE(window->document()->IsModal());
    auto* tip = el("pressure");
    CHECK(tip->GetAbsoluteLeft() >= 0);
    CHECK(tip->GetAbsoluteTop() >= 0);
    CHECK(tip->GetAbsoluteLeft() + tip->GetOffsetWidth() <= 1920);
    CHECK(tip->GetAbsoluteTop() + tip->GetOffsetHeight() <= 1080);
    check(kPressure, "pressure", kPressure, false, "pressure");
    check(kPressure, "pressure-title", "Давление рода", true, "pressure");
    check(kPressure, "band", "30 · Присматриваются", true, "pressure");
    check(kPressure, "offices-value", "+26", true, "pressure");
    check(kPressure, "noise-value", "+4", true, "pressure");
    check(kPressure, "recent-value", "+6", true, "pressure");
    check(kPressure, "favor-value", "−6", true, "pressure");
    check(kPressure, "suspicion-value", "+0,6 / мес.", true, "pressure");
    check(kPressure, "envy-value", "до −1,5 / мес.", true, "pressure");
    window->hide_pressure();
    settle();
    CHECK_FALSE(window->document()->IsVisible());
    show(educator_snapshot());
    window->show_loss("treasury", "Казначейство", 6);
    settle();
    REQUIRE(window->document()->IsModal());
    check(kLoss, "loss", kLoss, false, "loss");
    check(kLoss, "loss-title", "Ведомство потеряно", true, "loss");
    check(kLoss, "inertia", "Казначейство · Прежний курс действует ещё 6 мес.", true, "loss");
    check(kLoss, "rollback", "Затем курс поэтапно возвращается к умолчанию.", true, "loss");
    click(el("first"));
    REQUIRE(requests.size() == 1);
    window->show_loss("educator", "Воспитатель царевича", 0);
    settle();
    CHECK_FALSE(window->document()->IsModal());
    CHECK_FALSE(has("sheet"));
    CHECK_FALSE(window->finish(requests.front()));
    CHECK(text("inertia") == "Воспитатель царевича");
    CHECK(text("rollback") == "Курс поэтапно возвращается к умолчанию.");
    window->hide_loss();
    settle();
    CHECK_FALSE(window->document()->IsVisible());
}
