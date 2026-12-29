#include "pat/ui/army_map_window.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

#include "ui_window_fixture.hpp"

namespace {
using namespace pat::ui;

MapMarkersView military_view() {
    MapMarkersView view;
    view.available = true;
    ArmyMapStackView own;
    own.map_province = 10;
    own.owner_id = 1;
    own.owner = "Visible house";
    own.own = true;
    own.marching = true;
    own.armies = {7};
    own.composition = {1200, 400, 200, 0};
    own.people = 1800;
    view.stacks.push_back(own);
    auto foreign = own;
    foreign.side = MilitaryMapSide::Crown;
    foreign.owner_id = 2;
    foreign.owner = "Visible crown";
    foreign.own = false;
    foreign.armies = {8};
    view.stacks.push_back(foreign);
    foreign.side = MilitaryMapSide::Rebels;
    foreign.owner_id = 3;
    foreign.owner = "Visible rebels";
    view.stacks.push_back(foreign);
    own.map_province = 20;
    own.armies = {9, 10};
    view.stacks.push_back(own);
    MilitaryMapProvinceView province;
    province.map_province = 10;
    province.name = "Visible province";
    province.supply.emplace();
    province.supply->limit = 2500;
    province.supply->visible_need = 3000;
    province.supply->cover_pm = 750;
    province.supply->breakdown.terms.push_back({"Visible reason", "+50", "", {{"Nested", "50", "", {}}}});
    province.fortress = ArmyMapFortressView{2, 800, 700, true};
    province.siege = ArmyMapSiegeView{44, 350, true, true, "Visible besieger"};
    province.unrest_x100 = 3250;
    view.provinces.push_back(province);
    province.map_province = 20;
    province.siege.reset();
    view.provinces.push_back(province);
    view.routes.push_back({7, {10, 20, 30}, true, "7 May 1703"});
    return view;
}

struct MapFixture : pat::test::UiWindowFixture<ArmyMapWindow> {
    MapMarkersView view = military_view();
    std::vector<std::uint32_t> picked, sieges, regiments;
    int rosters = 0, closed = 0;

    MapFixture() : UiWindowFixture("army_map.rml") {
        CHECK_FALSE(window->document()->IsVisible());
        window->set_handlers({[this] { ++closed; },
                              [this] { ++rosters; },
                              [this](std::uint32_t id) { picked.push_back(id); },
                              [this](std::uint32_t id) { sieges.push_back(id); },
                              [this](std::uint32_t id) { regiments.push_back(id); }});
        window->show(view);
        project();
    }
    void project() {
        window->update([](std::uint32_t id, float& x, float& y) {
            x = id == 10 ? 600.0f : id == 20 ? 1000.0f : 1300.0f;
            y = id == 30 ? 700.0f : 400.0f;
            return id == 10 || id == 20 || id == 30;
        });
        settle();
    }
    void press(const char* id) { click(el(id)); }
    std::string tip_key(const char* id) { return el(id)->GetAttribute<Rml::String>("data-tip", ""); }
    bool hit(float x, float y) {
        ui->handle_event(pat::engine::event::MouseMove{x, y, 0, 0});
        settle();
        return ui->mouse_over_ui();
    }
    void position(const char* id, float x, float y, float width, float height) {
        auto* e = el(id);
        CHECK(e->GetAbsoluteLeft() == doctest::Approx(x).epsilon(0.001));
        CHECK(e->GetAbsoluteTop() == doctest::Approx(y).epsilon(0.001));
        CHECK(e->GetOffsetWidth() == doctest::Approx(width).epsilon(0.001));
        CHECK(e->GetOffsetHeight() == doctest::Approx(height).epsilon(0.001));
    }
};
}  // namespace

TEST_CASE_FIXTURE(MapFixture, "army map: transparent framebuffer projection, route and DPI geometry") {
    position("army-stack-0", 539, 383, 122, 34);
    position("army-open-0", 665, 383, 30, 34);
    position("army-stack-1", 539, 423, 122, 34);
    position("army-stack-2", 539, 463, 122, 34);
    position("army-fort-0", 539, 503, 122, 34);
    position("army-route-0", 600, 400, 400, 3);
    CHECK(el("army-stack-1")->IsClassSet("is-crown"));
    CHECK(el("army-stack-2")->IsClassSet("is-rebel"));
    CHECK(el("army-stack-0")->IsClassSet("is-marching"));
    CHECK(el("army-route-0")->IsClassSet("is-marching"));
    CHECK_FALSE(hit(20, 20));
    CHECK_FALSE(hit(800, 401));
    CHECK(hit(550, 390));
    CHECK(hit(530, 125));
    const auto pixels = frame();
    const auto lit = [&](int x, int y) {
        const auto i = (static_cast<std::size_t>(y) * pixel_size.w + static_cast<std::size_t>(x)) * 4;
        return pixels[i] != 0 || pixels[i + 1] != 0 || pixels[i + 2] != 0;
    };
    CHECK_FALSE(lit(20, 20));
    CHECK(lit(550, 390));
    CHECK(lit(800, 401));
    ui->resize(pixel_size, 2.0f);
    project();
    position("army-stack-0", 478, 366, 244, 68);
    position("army-open-0", 730, 366, 60, 68);
    position("army-stack-1", 478, 446, 244, 68);
    position("army-route-0", 600, 400, 400, 6);
    window->update([](std::uint32_t, float& x, float& y) {
        x = 800;
        y = 500;
        return true;
    });
    settle();
    position("army-stack-0", 678, 466, 244, 68);
    CHECK(el("army-route-0")->IsClassSet("hidden"));
}

TEST_CASE_FIXTURE(MapFixture,
                  "army map: visible layers route clicks to province, siege, regiment or roster") {
    press("army-stack-0");
    press("army-open-0");
    press("army-open-3");
    press("army-fort-0");
    press("army-fort-1");
    CHECK(picked == std::vector<std::uint32_t>{10, 20});
    CHECK(regiments == std::vector<std::uint32_t>{7});
    CHECK(sieges == std::vector<std::uint32_t>{44});
    CHECK(rosters == 1);
    CHECK_FALSE(has("army-open-1"));
    CHECK_FALSE(has("army-open-2"));
    CHECK_FALSE(window->tooltip("military:stack:10:1:2:open"));
    CHECK_FALSE(window->tooltip("military:supply:10"));
    press("army-map-supply");
    press("army-map-unrest");
    project();
    position("army-supply-0", 539, 503, 122, 34);
    position("army-fort-0", 539, 543, 122, 34);
    position("army-unrest-0", 539, 583, 122, 34);
    CHECK(el("army-supply-0")->IsClassSet("is-deficit"));
    CHECK(el("army-fort-0")->IsClassSet("is-rebel"));
    press("army-supply-0");
    press("army-unrest-0");
    CHECK(picked.size() == 4);
    const auto supply_key = tip_key("army-supply-0");
    const auto tip = window->tooltip(supply_key);
    REQUIRE(tip);
    CHECK(tip->note == "Visible province");
    CHECK(tip->headline == "75 %");
    REQUIRE(window->tooltip(supply_key + "/0/0"));
    CHECK(window->tooltip(supply_key + "/0/0")->label == "Nested");
    CHECK_FALSE(window->tooltip(supply_key + "/999"));
    CHECK_FALSE(window->tooltip("province:supply:10"));
    CHECK_FALSE(window->tooltip("military:supply:999"));
    press("army-map-supply");
    CHECK_FALSE(window->tooltip(supply_key));
    CHECK_FALSE(el("army-supply-0")->IsVisible(true));
    project();
    position("army-fort-0", 539, 503, 122, 34);
    position("army-unrest-0", 539, 543, 122, 34);
    press("army-map-roster");
    CHECK(rosters == 2);
    press("army-map-close");
    CHECK(closed == 1);
    CHECK_FALSE(window->document()->IsVisible());
    CHECK_FALSE(window->tooltip("military:stack:10:0:1"));
}

TEST_CASE_FIXTURE(MapFixture,
                  "army map: clipped, invalid, stale and unavailable controls expose no targets") {
    const auto stack_key = tip_key("army-stack-0");
    const auto open_key = tip_key("army-open-0");
    REQUIRE(window->tooltip(stack_key));
    REQUIRE(window->tooltip(open_key));
    const auto old_count = picked.size();
    // The marker remains on screen while the adjacent open button is entirely outside it.
    window->update([](std::uint32_t, float& x, float& y) {
        x = 1900;
        y = 400;
        return true;
    });
    settle();
    REQUIRE(window->tooltip(stack_key));
    CHECK_FALSE(window->tooltip(open_key));
    el("army-open-0")->DispatchEvent("click", {});
    CHECK(regiments.empty());
    // The reverse edge has only the adjacent button on screen.
    window->update([](std::uint32_t, float& x, float& y) {
        x = -80;
        y = 400;
        return true;
    });
    settle();
    CHECK_FALSE(window->tooltip(stack_key));
    REQUIRE(window->tooltip(open_key));
    el("army-stack-0")->DispatchEvent("click", {});
    CHECK(picked.size() == old_count);
    window->update([](std::uint32_t, float& x, float& y) {
        x = std::numeric_limits<float>::quiet_NaN();
        y = 400;
        return true;
    });
    settle();
    CHECK(el("army-stack-anchor-0")->IsClassSet("hidden"));
    CHECK(el("army-route-0")->IsClassSet("hidden"));
    CHECK_FALSE(window->tooltip(stack_key));
    el("army-stack-0")->DispatchEvent("click", {});
    CHECK(picked.size() == old_count);
    window->update([](std::uint32_t, float& x, float& y) {
        x = 600;
        y = 400;
        return false;
    });
    settle();
    CHECK_FALSE(window->tooltip(open_key));
    CHECK_FALSE(hit(550, 390));
    project();
    view.title = "<b id='injected'>Visible title</b>";
    window->show(view);
    project();
    CHECK(window->document()->GetElementById("injected") == nullptr);
    view.stacks.clear();
    view.routes.clear();
    window->show(view);
    CHECK_FALSE(window->tooltip(stack_key));
    settle();
    CHECK_FALSE(has("army-stack-0"));
    view.available = false;
    window->show(view);
    CHECK_FALSE(window->document()->IsVisible());
    CHECK_FALSE(window->tooltip("military:fort:10"));
    view.available = true;
    window->show(view);
    project();
    CHECK(window->document()->IsVisible());
    press("army-fort-0");
    key(Rml::Input::KI_ESCAPE);
    CHECK(closed == 1);
    CHECK_FALSE(window->document()->IsVisible());
}

TEST_CASE("army map: production Russian and English text and tooltips share visible DTOs") {
    auto loc = pat::test::load_alpha_localizer();
    MapFixture f;
    f.window.reset();
    for (const auto* language : {"ru", "en"}) {
        INFO(language);
        const std::string_view languages[] = {language};
        REQUIRE(loc.set_chain(languages) == 1);
        auto created =
            ArmyMapWindow::create(*f.ui, std::filesystem::path(PATRIARCH_SPIKE_UI_DIR) / "army_map.rml", loc);
        REQUIRE(created.has_value());
        f.window = std::move(created).value();
        const bool english = std::string_view(language) == "en";
        f.view.routes.front().arrival = english ? "7 May 1703" : "7 мая 1703";
        f.window->show(f.view);
        f.project();
        CHECK(f.text("army-map-title") == (english ? "Troops · map" : "Войска · карта"));
        const auto tip = f.window->tooltip(f.tip_key("army-stack-0"));
        REQUIRE(tip);
        CHECK(tip->label == "Visible house");
        CHECK(tip->note == "Visible province");
        CHECK(tip->terms.front().label == (english ? "Regiments in stack" : "Полков в стеке"));
        CHECK(tip->lines.back() == (english ? "Arrival: 7 May 1703" : "Прибытие: 7 мая 1703"));
        CHECK(f.text("army-stack-0").find("[[") == std::string::npos);
        f.window.reset();
    }
}
