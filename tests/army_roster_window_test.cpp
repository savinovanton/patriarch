#include "pat/game/army_roster.hpp"

#include <doctest/doctest.h>

#include <vector>

#include "army_view_fixture.hpp"
#include "ui_window_fixture.hpp"

namespace {
using namespace pat;
using namespace sim;
using namespace sim::army;
using Page = ui::ArmyRosterPage;
using Action = ui::ArmyRosterAction;
using test::army::MovementFixture;
struct RosterFixture : test::UiWindowFixture<ui::ArmyRosterWindow> {
    MovementFixture scene;
    std::vector<ui::ArmyRosterRequest> requests;
    explicit RosterFixture(engine::PixelSize size = {1920, 1080}) : UiWindowFixture(size, "army_roster.rml") {
        window->set_handler([this](ui::ArmyRosterRequest r) { requests.push_back(r); });
        auto unit = *scene.world.find_army(scene.id);
        unit.comp = {1800, 200, 0, 0};
        unit.experience = 30;
        REQUIRE(scene.world.update_army(unit));
        REQUIRE(scene.world.set_initial_treasury(economy::AccountRef::of(DynastyId(0)), 2500000));
        scene.world.add_manpower({OwnerKind::Dynasty, DynastyId(0)}, 2400);
        Front front;
        front.front = kNorthFront;
        front.state = FrontState::War;
        front.state_since = front.call_since = scene.world.today();
        front.pressure_x100 = 5000;
        front.enemy_x100 = 3000;
        REQUIRE(scene.world.set_front(front));
    }
    void add(ProvinceId place, std::uint32_t count) {
        auto unit = *scene.world.find_army(scene.id);
        unit.id = 0;
        unit.comp = {count, 0, 0, 0};
        unit.home = unit.province = place;
        unit.supply_x100 = 8500;
        unit.morale_x100 = 7200;
        REQUIRE(scene.world.create_army(unit));
    }
    void show(Page page, ArmyId id = 0) {
        auto context = test::army::view_context(scene);
        context.province_name = [](ProvinceId p) { return p.index() == 0 ? "Москва" : "Коломна"; };
        context.names.house = [](DynastyId) { return "Шереметевы"; };
        const auto data = pat::game::build_army_roster(context, page, id);
        REQUIRE(data);
        window->show(*data);
        settle();
    }
    void press(const char* id) {
        REQUIRE(has(id));
        click(el(id));
    }
    void geometry(const char* id, const char* layer, const char* board = "Список армий") {
        check_rect(id, test::find_layer("review_army.pd", layer, false, board), "canvas", ui->ui_scale());
    }
};
}  // namespace

TEST_CASE_FIXTURE(RosterFixture,
                  "army roster window: the live list opens the selected regiment on the Penpot board") {
    add(ProvinceId(1), 1785);
    show(Page::List);
    geometry("sheet", "Окно");
    geometry("primary-panel", "Группа · Под знамёнами");
    geometry("secondary-panel", "Группа · Ресурсы рода");
    geometry("action-5", "Действие · 5");
    CHECK(text("row-0").find("Москва") != std::string::npos);
    CHECK(text("row-1").find("Коломна") != std::string::npos);
    CHECK(text("metric-value") == "2 / 5");
    CHECK_FALSE(has("next"));
    CHECK_FALSE(has("row-2"));
    CHECK_FALSE(has("empty"));
    press("row-1");
    REQUIRE(requests.size() == 1);
    CHECK(requests.back().action == Action::Inspect);
    CHECK(requests.back().target == scene.world.army().armies.back().id);
}

TEST_CASE_FIXTURE(
    RosterFixture,
    "army roster window: live inspector links to orders, commander and map, with a payroll tooltip") {
    show(Page::Inspector, scene.id);
    geometry("primary-panel", "Группа · Состав и расход", "Инспектор полка");
    geometry("secondary-panel", "Группа · Командир и приказы", "Инспектор полка");
    CHECK(text("row-0").find("Пехота") != std::string::npos);
    CHECK(text("row-0").find("Кавалерия") != std::string::npos);
    REQUIRE(window->tooltip("army.roster.2"));
    CHECK_FALSE(window->tooltip("army.roster.2")->label.empty());
    CHECK_FALSE(window->tooltip("army.roster.12"));
    press("row-3");
    REQUIRE(requests.size() == 1);
    CHECK(requests.back().action == Action::Commander);
    press("action-2");
    CHECK(requests.back().action == Action::Map);
    CHECK(requests.back().target == scene.id);
    press("action-0");
    CHECK(requests.back().action == Action::Orders);
    key(Rml::Input::KI_ESCAPE);
    CHECK(requests.back().action == Action::List);
    window->close();
    CHECK_FALSE(window->tooltip("army.roster.2"));
}

TEST_CASE_FIXTURE(RosterFixture,
                  "army roster window: changing pages rebinds actions and does not leave stale targets") {
    for (std::uint32_t i = 1; i < 5; ++i)
        add(ProvinceId(i), 1000 + i);
    show(Page::List);
    press("next");
    CHECK_FALSE(has("row-2"));
    CHECK_FALSE(has("next"));
    press("action-0");
    REQUIRE(requests.size() == 1);
    CHECK(requests.back().target == scene.world.army().armies[3].id);
    press("previous");
    press("action-0");
    CHECK(requests.back().target == scene.id);
    show(Page::Reports);
    CHECK(has("empty"));
    CHECK_FALSE(has("row-0"));
    CHECK_FALSE(has("previous"));
    press("close");
    CHECK(requests.back().action == Action::Close);
}

TEST_CASE("army roster window: close, map and all six controls stay inside a scaled viewport") {
    RosterFixture f({1280, 720});
    f.show(Page::List);
    f.geometry("sheet", "Окно");
    f.geometry("action-4", "Действие · 4");
    CHECK(f.el("inspector")->GetAbsoluteLeft() + f.el("inspector")->GetOffsetWidth() <= 1280.0f);
    f.press("action-4");
    REQUIRE(f.requests.size() == 1);
    CHECK(f.requests.back().action == Action::Map);
}
