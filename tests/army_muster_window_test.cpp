#include "pat/ui/army_muster_window.hpp"

#include <doctest/doctest.h>

#include <utility>
#include <vector>

#include "ui_window_fixture.hpp"

namespace {
using namespace pat;
using Mode = ui::ArmyMusterMode;

struct Fixture : test::UiWindowFixture<ui::ArmyMusterWindow> {
    ui::ArmyMusterView view;
    std::vector<ui::ArmyMusterRequest> changed;
    std::vector<ui::ArmyMusterView> submitted;
    int closed = 0;

    explicit Fixture(engine::PixelSize size = {1920, 1080}) : UiWindowFixture(size, "army_muster.rml") {
        view.request.province = 0;
        view.request.composition = {1500, 300, 0, 0};
        view.revision = 8;
        view.title = "Собрать армию";
        view.subtitle = "Предварительный расчёт до приказа";
        view.price = "7 200 ₽";
        view.strength = "1 800";
        view.location = "Родовое владение · p0001";
        view.composition = "Пехота 1 500 · Кавалерия 300 · Артиллерия 0 · Нерегулярные 0";
        view.resources = "Резерв 2 400 · будет списано 1 800\nКазна 25 000 ₽ · снаряжение 7 200 ₽";
        view.training = "Обучение 120 дн.\nГотовность 1 мая 1703 г.";
        view.limits = "Всего 1 800 · минимум 500 · максимум 40 000\nАрмии рода 2 / 5";
        view.consequences = "Люди и снаряжение списываются после принятия приказа.";
        view.current_commander = "Михаил Голицын";
        view.selected_commander = "Выберите кандидата или отсутствие командира";
        view.provinces = {{0, "Родовое владение · p0001", {}, {}}, {1, "Тверь", {}, {}}};
        view.commanders = {{ui::kArmyMusterNoSelection, "Без командира", {}, {}},
                           {10, "Михаил Голицын", "Военное дело 12", {}},
                           {11, "Иван Голицын", "Военное дело 3", "Недостаточное военное дело"}};
        window->set_handlers([this] { ++closed; },
                             [this](ui::ArmyMusterRequest request) {
                                 changed.push_back(request);
                                 view.request = request;
                                 ++view.revision;
                                 if (request.province == 1)
                                     view.location = "Тверь";
                                 view.denial = request.commander_selected && request.commander == 11
                                                   ? "Недостаточное военное дело"
                                                   : "";
                                 window->show(view);
                             },
                             [this](ui::ArmyMusterView terms) { submitted.push_back(std::move(terms)); });
        window->show(view);
        settle();
    }
    void press(const char* id) {
        REQUIRE(has(id));
        click(el(id));
    }
    void edit(const char* id, const char* value) {
        Rml::Dictionary event;
        event["value"] = Rml::String(value);
        el(id)->DispatchEvent("change", event);
        settle();
    }
    void
    geometry(const char* board, const char* id, const char* layer, int occurrence = 0, double scale = 1.0) {
        INFO(board);
        INFO(id);
        check_rect(id, test::find_layer("review_army.pd", layer, false, board, occurrence), "canvas", scale);
    }
};
}  // namespace

TEST_CASE_FIXTURE(Fixture, "army muster: regular preview preserves input and confirms exact terms") {
    geometry("Регулярный сбор", "sheet", "Окно");
    geometry("Регулярный сбор", "parameters", "Группа · Люди и срок");
    geometry("Регулярный сбор", "confirmation", "Основа", 3);
    geometry("Регулярный сбор", "type", "Поле · Тип набора");
    geometry("Регулярный сбор", "province", "Поле · Место сбора");
    geometry("Регулярный сбор", "infantry", "Поле · Пехота");
    geometry("Регулярный сбор", "cavalry", "Поле · Кавалерия");
    CHECK(text("price") == view.price);
    edit("infantry", "001600");
    REQUIRE(changed.size() == 1);
    CHECK(changed.back().composition[0] == 1600);
    CHECK(el("infantry")->GetAttribute<Rml::String>("value", "") == "001600");
    press("province-next");
    CHECK(changed.back().province == 1);
    CHECK(changed.back().composition[0] == 1600);
    press("review");
    REQUIRE(has("submit"));
    CHECK(submitted.empty());
    window->show(view);  // A frame refresh must preserve the confirmation page.
    settle();
    CHECK(has("submit"));
    press("submit");
    REQUIRE(submitted.size() == 1);
    CHECK(submitted.front() == view);
    press("submit");
    CHECK(submitted.size() == 1);
}

TEST_CASE_FIXTURE(Fixture, "army muster: malformed counts and stale terms require a new review") {
    edit("infantry", "-1");
    CHECK(changed.empty());
    CHECK_FALSE(text("denial").empty());
    press("review");
    CHECK_FALSE(has("submit"));
    edit("infantry", "4294967296");
    CHECK(changed.empty());
    edit("infantry", "1500");
    press("review");
    REQUIRE(has("submit"));
    view.price = "9 999 ₽";
    ++view.revision;
    window->show(view);
    settle();
    CHECK_FALSE(has("submit"));
    CHECK(text("price") == "9 999 ₽");
    CHECK(submitted.empty());
    press("close");
    CHECK(closed == 1);
}

TEST_CASE_FIXTURE(Fixture, "army muster: commander selection shows actual occupant and explicit detach") {
    view.request.mode = Mode::Commander;
    view.request.army = 7;
    view.request.commander_selected = false;
    view.title = "Назначить командира";
    view.denial = "Выберите кандидата или отсутствие командира";
    window->show(view);
    settle();
    geometry("Отказ и командир", "sheet", "Окно");
    geometry("Отказ и командир", "parameters", "Основа", 2);
    geometry("Отказ и командир", "confirmation", "Основа", 3);
    CHECK(text("current") == "Михаил Голицын");
    press("person-next");  // Explicit no-commander option.
    REQUIRE(changed.back().commander_selected);
    CHECK(changed.back().commander == ui::kArmyMusterNoSelection);
    press("person-next");
    CHECK(changed.back().commander == 10);
    press("person-next");
    CHECK(changed.back().commander == 11);
    CHECK_FALSE(text("denial").empty());
    CHECK(text("current") == "Михаил Голицын");
    press("review");
    CHECK_FALSE(has("submit"));
    press("detach");
    auto* selected = el("person")->QuerySelector(".choice-name");
    REQUIRE(selected != nullptr);
    CHECK(selected->IsVisible(true));
    CHECK(selected->GetInnerRML() == "Без командира");
    press("review");
    press("submit");
    REQUIRE(submitted.size() == 1);
    CHECK(submitted.front().request.commander_selected);
    CHECK(submitted.front().request.commander == ui::kArmyMusterNoSelection);
}

TEST_CASE_FIXTURE(Fixture, "army muster: levy switching retains regular composition and escape cancels") {
    press("type");
    CHECK(changed.back().mode == Mode::Levy);
    geometry("Ополчение", "type", "Поле · Тип набора");
    CHECK_FALSE(el("infantry")->IsVisible(true));
    press("type");
    CHECK(changed.back().mode == Mode::Regular);
    CHECK(changed.back().composition == std::array<std::uint32_t, 4>{1500, 300, 0, 0});
    press("review");
    key(Rml::Input::KI_ESCAPE);
    CHECK_FALSE(has("submit"));
    CHECK(closed == 0);
    key(Rml::Input::KI_ESCAPE);
    CHECK(closed == 1);
    CHECK(submitted.empty());
}

TEST_CASE("army muster: reference geometry scales to a smaller viewport") {
    Fixture f({1280, 720});
    const auto scale = engine::design_ui_scale({1280, 720});
    f.geometry("Регулярный сбор", "sheet", "Окно", 0, scale);
    f.geometry("Регулярный сбор", "parameters", "Группа · Люди и срок", 0, scale);
    f.geometry("Регулярный сбор", "type", "Поле · Тип набора", 0, scale);
    f.press("review");
    f.press("submit");
    REQUIRE(f.submitted.size() == 1);
}
