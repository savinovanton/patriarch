#include "pat/ui/army_dispatch_window.hpp"

#include <doctest/doctest.h>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "ui_window_fixture.hpp"

namespace {
using namespace pat::ui;

BattleReportView battle_report() {
    BattleReportView v;
    v.report = 17;
    v.date = "12 мая 1703";
    v.province = "Перевоз";
    v.kind = "Полевой бой";
    v.winner_side = 1;
    v.probability = "3 %";
    v.probability_explanation = Explanation{"Вероятность", "3 %", "Историческая оценка", {}};
    v.probability_explanation.terms.emplace_back("Состав", "1 429", "", std::vector<Explanation>{});
    for (std::size_t i = 0; i < v.sides.size(); ++i) {
        auto& side = v.sides[i];
        side.owner = i == 0 ? "Повстанцы" : "Корона";
        side.commander = i == 0 ? "Без командира" : "Иван Голицын";
        side.power = i == 0 ? 850 : 2742;
        side.strength = i == 0 ? "1 800" : "2 000";
        side.losses = i == 0 ? "549" : "112";
        side.fate = i == 0 ? "Отступил" : "Командир цел";
        side.morale_before = "80";
        side.morale_after = i == 0 ? "31,85" : "85";
        side.power_explanation = Explanation{"Игровая сила", "850", "", {}};
        side.losses_explanation = Explanation{"Потери", side.losses, "", {}};
        side.branches[0] = {"Пехота", 1400, 100, "1 400", "100"};
    }
    v.deciding_factors.push_back({12, 1429, "Состав", "+1 429"});
    v.retreat_to = "Липовый дол";
    return v;
}

SiegeView siege_view() {
    SiegeView v;
    v.id = 42;
    v.province = 9;
    v.place = "Перевоз";
    v.stage = "Блокада";
    v.besieger = "Родовой полк";
    v.garrison = 600;
    v.level = 2;
    v.wall_pm = 620;
    v.progress_pm = 350;
    v.next_progress_pm = 80;
    v.stores_days = 18;
    v.weeks_to_surrender = 8;
    v.can_assault = true;
    v.victory_pm = 750;
    v.loss_multiplier_pm = 1800;
    v.progress = Explanation{"Ход осады", "35 %", "Недельный шаг", {}};
    v.assault = Explanation{"Штурм", "75 %", "Стены и гарнизон", {}};
    return v;
}

FrontView front_view() {
    FrontView v;
    v.front = 0;
    v.state = "Равновесие";
    v.state_since = "1 мая 1703";
    v.pressure = "50";
    v.enemy = "6 000";
    v.fatigue = "12,5";
    v.strength = "4 000";
    v.own_strength = "2 000";
    v.power_value = "2 742";
    v.defence_value = "1 500";
    v.summoned = true;
    v.call_since = "1 мая 1703";
    v.call_deadline = "1 июня 1703";
    v.summons = "Требуется полк";
    v.contribution.points = "4";
    v.contribution.losses = "22";
    v.contribution.since = "1 мая 1703";
    return v;
}

struct DispatchFixture : pat::test::UiWindowFixture<ArmyDispatchWindow> {
    std::vector<ArmyDispatchRequest> sent;
    DispatchFixture() : UiWindowFixture("army_dispatch.rml") {
        window->set_handler([this](ArmyDispatchRequest r) { sent.push_back(r); });
    }
    void press(const char* id) {
        REQUIRE(has(id));
        click(el(id));
    }
    void geometry(const char* board, const char* id, const char* layer) {
        check_rect(id, pat::test::find_layer("review_army_reports.pd", layer, false, board), "canvas");
    }
};
}  // namespace

TEST_CASE_FIXTURE(DispatchFixture, "army dispatch: historical result, reasons and exact report boards") {
    auto v = battle_report();
    window->show(v);
    settle();
    geometry("Отчёт о бое", "sheet", "Окно");
    geometry("Отчёт о бое", "left-panel", "Группа · Стороны и итог");
    geometry("Отчёт о бое", "middle-panel", "Группа · Что повлияло · запись модели");
    geometry("Отчёт о бое", "right-panel", "Группа · Люди и последствия");
    geometry("Отчёт о бое", "inspector", "Инспектор · Контекст");
    CHECK(text("inspector-value") == "Корона");
    CHECK(text("metric-value") == "3 %");
    CHECK(text("middle-row-0").find("1 429") != std::string::npos);
    CHECK(text("right-rows").find("31,85") != std::string::npos);
    CHECK(text("right-rows").find(v.retreat_to) != std::string::npos);
    CHECK_FALSE(has("confirm"));
    const auto tip = window->tooltip("dispatch:probability/0");
    REQUIRE(tip);
    CHECK(tip->label == "Состав");
    CHECK_FALSE(window->tooltip("dispatch:probability/99"));
    CHECK_FALSE(window->tooltip("other:probability"));
    const auto pixels = frame();
    // Both paper and dark inspector render; no screenshot files are emitted.
    const auto paper = (static_cast<std::size_t>(300) * pixel_size.w + 150) * 4;
    const auto panel = (static_cast<std::size_t>(300) * pixel_size.w + 1440) * 4;
    CHECK(pixels[paper] != pixels[panel]);
    press("back");
    REQUIRE(sent.size() == 1);
    CHECK(sent.back().action == ArmyDispatchAction::Back);
    CHECK_FALSE(window->document()->IsVisible());
    CHECK_FALSE(window->tooltip("dispatch:probability"));
}

TEST_CASE_FIXTURE(DispatchFixture, "army dispatch: assault confirmation, cancellation and refreshed terms") {
    auto v = siege_view();
    window->show(v);
    settle();
    geometry("Осада", "sheet", "Окно");
    CHECK(text("metric-value") == "35 %");
    REQUIRE(window->tooltip("dispatch:progress"));
    press("confirm");
    CHECK(sent.empty());
    CHECK(text("heading").find("Подтвердить штурм") != std::string::npos);
    CHECK(text("left-rows").find("75 %") != std::string::npos);
    CHECK(text("left-rows").find("1,8") != std::string::npos);
    geometry("Контингент · просмотр", "left-panel", "Группа · Приказ");
    geometry("Контингент · просмотр", "middle-panel", "Группа · Служба в примере");
    key(Rml::Input::KI_ESCAPE);
    CHECK(window->document()->IsVisible());
    CHECK(sent.empty());
    CHECK(text("heading").find("Подтвердить") == std::string::npos);
    press("confirm");
    window->show(v);
    settle();
    CHECK(text("heading").find("Подтвердить") != std::string::npos);
    v.wall_pm = 500;
    v.victory_pm = 800;
    window->show(v);
    settle();
    CHECK(text("heading").find("Подтвердить") == std::string::npos);
    press("confirm");
    CHECK(sent.empty());
    press("confirm");
    REQUIRE(sent.size() == 1);
    CHECK(sent.front() == ArmyDispatchRequest{ArmyDispatchAction::Assault, 42, 0, 0});
    CHECK_FALSE(window->document()->IsVisible());
    // A queued click on the hidden button cannot duplicate a command.
    click(el("confirm"));
    CHECK(sent.size() == 1);
    v.can_assault = false;
    v.denial = "Недостаточно людей";
    window->show(v);
    settle();
    CHECK(text("warning") == v.denial);
    press("confirm");
    CHECK(sent.size() == 1);
    CHECK(text("heading").find("Подтвердить") == std::string::npos);
}

TEST_CASE_FIXTURE(DispatchFixture,
                  "army dispatch: front contribution, selection and exact command identity") {
    auto v = front_view();
    ArmyFrontSelection selected{0, "Первый родовой полк", false, "", 7};
    window->show(v);
    settle();
    geometry("Северный фронт", "left-panel", "Группа · Состояние и цель короны");
    geometry("Северный фронт", "middle-panel", "Группа · Силы и вклад моего дома");
    CHECK(text("inspector-value") == v.call_deadline);
    CHECK(text("warning").find("Выберите полк") != std::string::npos);
    press("confirm");
    CHECK(sent.empty());
    window->show(v, selected);
    settle();
    press("confirm");
    CHECK(sent.empty());
    CHECK(text("heading") == "Контингент на фронт");
    CHECK(text("left-rows").find(selected.label) != std::string::npos);
    press("back");
    CHECK(sent.empty());
    press("confirm");
    press("confirm");
    REQUIRE(sent.size() == 1);
    CHECK(sent.back() == ArmyDispatchRequest{ArmyDispatchAction::SendToFront, 0, 0, 7});
    selected.recall = true;
    selected.revision = 8;
    window->show(v, selected);
    settle();
    press("confirm");
    selected.regiment = 11;
    selected.label = "Второй родовой полк";
    selected.revision = 9;
    window->show(v, selected);
    settle();
    CHECK(text("heading") == "Северный фронт");
    press("confirm");
    press("confirm");
    REQUIRE(sent.size() == 2);
    CHECK(sent.back() == ArmyDispatchRequest{ArmyDispatchAction::RecallFromFront, 0, 11, 9});
    selected.denial = "Полк недоступен";
    window->show(v, selected);
    settle();
    press("confirm");
    CHECK(sent.size() == 2);
    CHECK(text("warning") == selected.denial);
}

TEST_CASE_FIXTURE(DispatchFixture, "army dispatch: urgent bulletin follows host target and explicit close") {
    ArmyBulletinView v{
        "Срочное известие", "12 мая 1703", "Штурм завершён", "Крепость взята", "Открыть отчёт", 17};
    window->show(v);
    settle();
    geometry("Известие · Итог боя", "sheet", "Окно");
    geometry("Известие · Итог боя", "left-panel", "Группа · Итог боя · сведения");
    geometry("Известие · Итог боя", "middle-panel", "Группа · Что остановило время");
    CHECK(text("heading") == v.title);
    CHECK(text("middle-rows").find(v.consequence) != std::string::npos);
    press("confirm");
    REQUIRE(sent.size() == 1);
    CHECK(sent.back() == ArmyDispatchRequest{ArmyDispatchAction::FollowBulletin, 17, 0, 0});
    window->show(v);
    settle();
    key(Rml::Input::KI_ESCAPE);
    REQUIRE(sent.size() == 2);
    CHECK(sent.back().action == ArmyDispatchAction::Close);
    window->show(v);
    settle();
    press("close");
    REQUIRE(sent.size() == 3);
    CHECK(sent.back().action == ArmyDispatchAction::Close);
    v.follow_label.clear();
    window->show(v);
    settle();
    CHECK_FALSE(has("confirm"));
    window->close();
    CHECK(sent.size() == 3);
}

TEST_CASE("army dispatch: scales exported geometry at a 1280 by 720 viewport") {
    pat::test::UiWindowFixture<ArmyDispatchWindow> f({1280, 720}, "army_dispatch.rml");
    f.window->show(battle_report());
    f.settle();
    const auto scale = f.ui->ui_scale();
    f.check_rect("sheet",
                 pat::test::find_layer("review_army_reports.pd", "Окно", false, "Отчёт о бое"),
                 "canvas",
                 scale);
    f.check_rect(
        "inspector",
        pat::test::find_layer("review_army_reports.pd", "Инспектор · Контекст", false, "Отчёт о бое"),
        "canvas",
        scale);
    CHECK(f.el("inspector")->GetAbsoluteLeft() + f.el("inspector")->GetOffsetWidth() <= 1280.0f);
}

TEST_CASE_FIXTURE(DispatchFixture, "army dispatch: English copy uses localized live values") {
    window.reset();
    auto strings = pat::test::load_alpha_localizer();
    constexpr std::string_view languages[] = {"en", "ru"};
    REQUIRE(strings.set_chain(languages) == 2);
    auto created = ArmyDispatchWindow::create(
        *ui, std::filesystem::path(PATRIARCH_SPIKE_UI_DIR) / "army_dispatch.rml", strings);
    REQUIRE(created.has_value());
    auto english = std::move(created).value();
    english->show(front_view());
    settle();
    CHECK(english->document()->GetElementById("heading")->GetInnerRML() == "Northern Front");
    CHECK(english->document()->GetElementById("warning")->GetInnerRML().find("Select a regiment") !=
          std::string::npos);
}
