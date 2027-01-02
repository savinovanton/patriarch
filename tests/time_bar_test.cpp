// The date and speed controls of the top bar (UI-D04, board 01) on an offscreen WARP target; uses the game
// fonts from assets/fonts.

#include "pat/engine/renderer.hpp"
#include "pat/engine/ui.hpp"
#include "pat/ui/hud_window.hpp"
#include "pat/ui/menu.hpp"
#include "pat/ui/time_bar.hpp"

#include <doctest/doctest.h>

#include "ui_layout_fixture.hpp"
#include "ui_loc_fixture.hpp"

#ifdef _WIN32

#include <RmlUi/Core.h>

#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

#include "test_fonts.hpp"
#include "ui_theme_fixture.hpp"

namespace {

using namespace pat::engine;
using pat::test::find_layer;
using pat::test::Layer;
using pat::ui::TimeBar;

constexpr const char* kHudFile = "review_influence_hud.pd";
constexpr const char* kHudBoard = "HUD · 1920 × 1080 · Влияние";
const std::filesystem::path kUiDir = PATRIARCH_SPIKE_UI_DIR;
const std::filesystem::path kIcons =
    std::filesystem::path(PATRIARCH_ASSETS_DIR) / "ui" / "patriarch" / "icons";

struct BarFixture {
    std::unique_ptr<IRenderer> renderer;
    std::unique_ptr<UiContext> ui;
    std::unique_ptr<pat::ui::HudWindow> hud;
    std::unique_ptr<TimeBar> bar;
    Rml::ElementDocument* doc = nullptr;

    explicit BarFixture(const pat::loc::Localizer& loc,
                        PixelSize size = {1920, 1080},
                        bool with_hud = false) {
        RendererDesc rd;
        rd.size = size;
        rd.software = true;
        auto created = create_renderer(rd);
        REQUIRE(created.has_value());
        renderer = std::move(created).value();
        UiDesc ud;
        ud.size = size;
        ud.ui_scale = design_ui_scale(size);
        ud.font_files = pat::test::game_font_files();
        auto ui_created = UiContext::create(*renderer, nullptr, ud);
        REQUIRE(ui_created.has_value());
        ui = std::move(ui_created).value();
        pat::test::install_game_theme(*ui);
        if (with_hud) {
            auto hud_created = pat::ui::HudWindow::create(*ui, kUiDir / "hud.rml", kIcons, loc);
            REQUIRE(hud_created.has_value());
            hud = std::move(hud_created).value();
            hud->set_snapshot(pat::ui::make_test_hud());
        }
        auto bar_created = TimeBar::create(*ui, kUiDir / "timebar.rml", kIcons, loc);
        REQUIRE(bar_created.has_value());
        bar = std::move(bar_created).value();
        ui->update();
        doc = bar->document();
        REQUIRE(doc != nullptr);
    }
    Rml::Element* by_id(const char* id) const {
        Rml::Element* e = doc->GetElementById(id);
        REQUIRE_MESSAGE(e != nullptr, "no element #" << id);
        return e;
    }
    void click(const char* id) { click(by_id(id)); }
    void click(Rml::Element* e) {
        const float x = e->GetAbsoluteLeft() + e->GetOffsetWidth() * 0.5f;
        const float y = e->GetAbsoluteTop() + e->GetOffsetHeight() * 0.5f;
        ui->handle_event(event::MouseMove{x, y, 0, 0});
        ui->update();
        ui->handle_event(event::MouseButton{1, true, 1, x, y});
        ui->handle_event(event::MouseButton{1, false, 1, x, y});
        ui->update();
    }
    void key(Rml::Input::KeyIdentifier k) {
        ui->context()->ProcessKeyDown(k, 0);
        ui->context()->ProcessKeyUp(k, 0);
        ui->update();
    }
};

bool near_px(double a, double b) {
    return std::abs(a - b) <= 1.0;
}

void check_rect(
    Rml::Element* e, const Layer& layer, const char* what, double scale = 1.0, double x_offset = 0.0) {
    INFO(what);
    REQUIRE(layer.found);
    CHECK(near_px(e->GetAbsoluteLeft(), layer.x * scale + x_offset));
    CHECK(near_px(e->GetAbsoluteTop(), layer.y * scale));
    CHECK(near_px(e->GetOffsetWidth(), layer.w * scale));
    CHECK(near_px(e->GetOffsetHeight(), layer.h * scale));
}

bool fonts_ok() {
    if (!pat::test::game_fonts_present()) {
        MESSAGE("Game fonts not found, skipping");
        return false;
    }
    return true;
}

bool lit(Rml::Element* e) {  // a speed segment lit gold (#D2B77D) rather than raised (#34423B)
    return e->GetComputedValues().background_color().red == 0xD2;
}

TEST_CASE("TimeBar: stays above the focused HUD after leaving the restore menu") {
    if (!fonts_ok()) {
        return;
    }
    const auto& loc = pat::test::ui_localizer();
    BarFixture fx(loc, {1280, 720}, true);
    auto menu_created = pat::ui::MenuWindow::create(*fx.ui, kUiDir / "menu.rml", kIcons, loc);
    REQUIRE(menu_created.has_value());
    auto menu = std::move(menu_created).value();
    std::vector<int> requested;
    fx.bar->set_speed(2);
    fx.bar->set_speed_handler([&](int speed) {
        requested.push_back(speed);
        fx.bar->set_speed(speed);
    });
    pat::ui::MenuActions actions;
    actions.enter_game = [&] {
        fx.bar->set_date("12 января 1703");
        fx.bar->set_speed(0);
        menu->close();
    };
    menu->set_actions(std::move(actions));

    fx.hud->set_nav_available("dynasty", true);
    fx.ui->update();
    auto* dynasty = fx.hud->document()->GetElementById("nav-dynasty");
    REQUIRE(dynasty != nullptr);
    fx.click(dynasty);
    auto* hud_focus = fx.ui->context()->GetFocusElement();
    REQUIRE(hud_focus != nullptr);
    REQUIRE(hud_focus->GetOwnerDocument() == fx.hud->document());

    menu->open_world(pat::ui::MenuWorldKind::Restore, 100, "");
    fx.ui->update();
    fx.click("pause");
    CHECK(requested.empty());

    menu->press_enter();
    REQUIRE_FALSE(menu->visible());
    fx.ui->update();
    CHECK(fx.ui->context()->GetFocusElement() == hud_focus);
    CHECK(fx.by_id("date")->GetInnerRML() == "12 января 1703");
    CHECK(fx.by_id("badge-paused")->IsVisible());
    fx.click("pause");
    fx.click("spd-5");
    fx.click("pause");
    const std::vector<int> expected = {2, 5, 0};
    CHECK(requested == expected);
}

TEST_CASE("TimeBar: the date and controls follow the scaled HUD board at each resolution") {
    if (!fonts_ok()) {
        return;
    }
    const auto hud = [](const std::string& name) { return find_layer(kHudFile, name, false, kHudBoard); };
    const auto topbar = hud("Верхняя панель");
    const auto pause = hud("Пауза");
    const auto last_speed = hud("Скорость 5");
    const auto date = hud("Дата");
    const auto calendar = hud("Календарь");
    REQUIRE(topbar.found);
    REQUIRE(last_speed.found);
    REQUIRE(date.found);
    REQUIRE(calendar.found);
    for (const PixelSize size : {PixelSize{1920, 1080}, PixelSize{1280, 720}, PixelSize{2560, 1080}}) {
        INFO(size.w << "x" << size.h);
        BarFixture fx(pat::test::ui_localizer(), size);
        fx.bar->set_date("1 марта 1703");
        fx.bar->set_speed(0);
        fx.ui->update();

        // The date follows the left-anchored resources. The controls retain the board's right inset.
        const double scale = design_ui_scale(size);
        const double x_offset = static_cast<double>(size.w) - topbar.w * scale;
        check_rect(fx.by_id("pause"), pause, "pause button", scale, x_offset);
        for (int n = 1; n <= 5; ++n) {
            const std::string id = "spd-" + std::to_string(n);
            check_rect(
                fx.by_id(id.c_str()), hud("Скорость " + std::to_string(n)), id.c_str(), scale, x_offset);
        }
        CHECK(near_px(fx.by_id("date")->GetAbsoluteLeft(), date.x * scale));
        CHECK(near_px(fx.by_id("date")->GetAbsoluteTop(), date.y * scale));
        CHECK(near_px(fx.by_id("calendar")->GetAbsoluteLeft(), calendar.x * scale));
        CHECK(near_px(fx.by_id("calendar")->GetAbsoluteTop(), calendar.y * scale));

        // The running layout places the extra captions above and below the controls.
        auto* hint = fx.by_id("hint");
        auto* badge = fx.by_id("badge-paused");
        CHECK(badge->GetAbsoluteTop() >= 0.0f);
        CHECK(badge->GetAbsoluteTop() + badge->GetOffsetHeight() <= fx.by_id("pause")->GetAbsoluteTop());
        CHECK(near_px(badge->GetAbsoluteLeft(), fx.by_id("pause")->GetAbsoluteLeft()));
        CHECK(badge->GetScrollWidth() <= badge->GetClientWidth() + 1.0f);
        CHECK(hint->GetScrollWidth() <= hint->GetClientWidth() + 1.0f);
        CHECK(hint->GetAbsoluteTop() + hint->GetOffsetHeight() <= topbar.h * scale + 1.0);
        CHECK(hint->GetAbsoluteTop() > (pause.y + pause.h) * scale);
        CHECK(near_px(hint->GetAbsoluteLeft() + hint->GetOffsetWidth(),
                      (last_speed.x + last_speed.w) * scale + x_offset));
    }
}

TEST_CASE("TimeBar: hover hint follows the pause state (UI-D17)") {
    if (!fonts_ok()) {
        return;
    }
    BarFixture fx(pat::test::ui_localizer());
    auto* tip = fx.by_id("pause-tip");
    CHECK_FALSE(tip->IsVisible());
    fx.bar->set_speed(0);
    fx.ui->handle_event(event::MouseMove{1810, 40, 0, 0});
    fx.ui->update();
    REQUIRE(tip->IsVisible());
    const char* board = "HUD / Подсказка паузы";
    Layer rect = find_layer(kHudFile, board, false, board);
    rect.x = tip->GetAbsoluteLeft();
    rect.y = tip->GetAbsoluteTop();
    check_rect(tip, rect, board);
    auto* label = tip->GetFirstChild();
    REQUIRE(label != nullptr);
    Layer caption = find_layer(kHudFile, label->GetInnerRML(), true, board);
    caption.x += rect.x;
    caption.y += rect.y;
    check_rect(label, caption, "resume");
    fx.bar->set_speed(3);
    fx.ui->update();
    CHECK(label->GetInnerRML() == "Пробел — пауза");
    fx.ui->handle_event(event::MouseMove{20, 200, 0, 0});
    fx.ui->update();
    CHECK_FALSE(tip->IsVisible());
}

TEST_CASE("TimeBar: shows the date, the pause state and the speed, and reports presses") {
    if (!fonts_ok()) {
        return;
    }
    pat::loc::Localizer loc = pat::test::load_ui_localizer_with_english();
    BarFixture fx(loc);
    TimeBar& bar = *fx.bar;
    std::vector<int> requested;
    bar.set_speed_handler([&](int speed) { requested.push_back(speed); });

    bar.set_date("12 января 1703");
    bar.set_speed(3);
    fx.ui->update();
    CHECK(fx.by_id("date")->GetInnerRML() == "12 января 1703");
    CHECK(fx.by_id("calendar")->GetInnerRML() == "ЮЛИАНСКИЙ КАЛЕНДАРЬ");
    CHECK(bar.speed() == 3);
    // Running: segments 1..3 are lit, there is no pause badge, the hint says what Space does.
    CHECK(lit(fx.by_id("spd-1")));
    CHECK(lit(fx.by_id("spd-3")));
    CHECK_FALSE(lit(fx.by_id("spd-4")));
    CHECK_FALSE(fx.by_id("badge-paused")->IsVisible());
    CHECK(fx.by_id("hint")->GetInnerRML() == "Пробел — пауза");

    // Paused: the badge appears, the segments keep showing the speed the game resumes at.
    bar.set_speed(0);
    fx.ui->update();
    CHECK(fx.by_id("badge-paused")->IsVisible());
    CHECK(fx.by_id("badge-paused")->GetInnerRML() == "НА ПАУЗЕ");
    CHECK(fx.by_id("hint")->GetInnerRML() == "Пробел — продолжить");
    CHECK(bar.resume_speed() == 3);
    CHECK(lit(fx.by_id("spd-3")));
    CHECK_FALSE(lit(fx.by_id("spd-5")));
    bar.set_speed(9);  // out of range: ignored
    CHECK(bar.speed() == 0);

    // Buttons call the handler; the bar itself does not change the speed.
    fx.click("spd-5");
    fx.click("pause");  // paused: resumes at the remembered speed
    bar.set_speed(2);
    fx.ui->update();
    fx.click("pause");  // running: pauses
    bar.toggle_pause();
    bar.press_speed(4);
    bar.press_speed(7);  // ignored
    REQUIRE(requested.size() == 5);
    CHECK(requested[0] == 5);
    CHECK(requested[1] == 3);  // resume speed at the time of the press
    CHECK(requested[2] == 0);
    CHECK(requested[3] == 0);  // the bar was still running at 2 (the handler did not change it): pause
    CHECK(requested[4] == 4);
    CHECK(bar.speed() == 2);

    // The language: the badge and the hint follow after relocalize().
    bar.set_speed(0);
    fx.ui->update();
    const std::string_view english[] = {"en", "ru"};
    REQUIRE(loc.set_chain(english) == 2);
    bar.relocalize();
    fx.ui->update();
    CHECK(fx.by_id("badge-paused")->GetInnerRML() == "PAUSED");
    CHECK(fx.by_id("hint")->GetInnerRML() == "Space - resume");
    CHECK(fx.by_id("calendar")->GetInnerRML() == "ЮЛИАНСКИЙ КАЛЕНДАРЬ");  // not translated: falls back
    const std::string_view russian[] = {"ru", "en"};
    loc.set_chain(russian);
    bar.relocalize();
    fx.ui->update();
    CHECK(fx.by_id("badge-paused")->GetInnerRML() == "НА ПАУЗЕ");

    // Setting the same date again is a no-op; a new date shows.
    bar.set_date("1 февраля 1703");
    fx.ui->update();
    CHECK(fx.by_id("date")->GetInnerRML() == "1 февраля 1703");
}

TEST_CASE(
    "TimeBar: Tab goes pause then the speeds, Enter presses, the ring appears only after the keyboard") {
    if (!fonts_ok()) {
        return;
    }
    BarFixture fx(pat::test::ui_localizer());
    std::vector<int> requested;
    fx.bar->set_speed_handler([&](int speed) { requested.push_back(speed); });
    const std::vector<std::string> expected = {"pause", "spd-1", "spd-2", "spd-3", "spd-4", "spd-5"};
    std::vector<std::string> seen;
    for (std::size_t i = 0; i < expected.size(); ++i) {
        fx.key(Rml::Input::KI_TAB);
        seen.push_back(fx.ui->context()->GetFocusElement()->GetId());
    }
    CHECK(seen == expected);
    // The focused segment wears a light ring (border of 2 px), the others none.
    CHECK(fx.by_id("spd-5")->GetComputedValues().border_top_width() == 2.0f);
    CHECK(fx.by_id("spd-4")->GetComputedValues().border_top_width() == 0.0f);
    CHECK(near_px(fx.by_id("spd-5")->GetOffsetWidth(), 6.0));  // the ring does not change the size
    fx.key(Rml::Input::KI_RETURN);
    REQUIRE(requested.size() == 1);
    CHECK(requested[0] == 5);
    fx.click("spd-2");  // a press with the mouse takes the ring away
    CHECK(fx.by_id("spd-2")->GetComputedValues().border_top_width() == 0.0f);
    CHECK(requested.back() == 2);
}

}  // namespace

#endif  // _WIN32
