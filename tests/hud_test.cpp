// The frame of the map screen (UI-D04, board 01 of the mockup): top bar with the resources, left navigation
// and bottom bar, on an offscreen WARP target; uses the game fonts from assets/fonts.

#include "pat/engine/dpi.hpp"
#include "pat/engine/renderer.hpp"
#include "pat/engine/ui.hpp"
#include "pat/ui/crisis_views.hpp"
#include "pat/ui/hud_window.hpp"
#include "pat/ui/text.hpp"

#include <doctest/doctest.h>

#include <limits>

#include "ui_layout_fixture.hpp"
#include "ui_loc_fixture.hpp"

TEST_CASE("design_ui_scale: min(w/1920, h/1080) times the user setting of 80-150 %") {
    using namespace pat::engine;
    CHECK(design_ui_scale({1920, 1080}) == 1.0f);
    CHECK(design_ui_scale({1280, 720}) == doctest::Approx(0.625f));  // 0.667 snapped to 1/8 steps
    CHECK(design_ui_scale({3840, 2160}) == 2.0f);
    CHECK(design_ui_scale({1920, 1080}, 1.5f) == 1.5f);
    CHECK(design_ui_scale({2560, 1080}) == 1.0f);                     // ultra-wide: the height decides
    CHECK(design_ui_scale({1920, 1200}) == 1.0f);                     // 16:10: the width decides
    CHECK(design_ui_scale({1280, 1080}) == doctest::Approx(0.625f));  // narrow window: the width decides
    CHECK(design_ui_scale({1920, 1080}, 2.0f) == 1.5f);               // the user setting stops at 150 %
    CHECK(design_ui_scale({1920, 1080}, 0.5f) == 0.75f);              // ... and at 80 % (snapped to 1/8)
    CHECK(design_ui_scale({100, 50}) == kMinUiScale);
    CHECK(design_ui_scale({8000, 8000}) == kMaxUiScale);
}

TEST_CASE("text helpers: the minus sign of a delta and upper case for Latin and Cyrillic") {
    const pat::loc::Localizer& loc = pat::test::ui_localizer();
    CHECK(pat::ui::format_delta(loc, 42) == "+42");
    CHECK(pat::ui::format_delta(loc, 0) == "0");
    CHECK(pat::ui::format_delta(loc, std::numeric_limits<std::int64_t>::min()) ==
          "−9\u00a0223\u00a0372\u00a0036\u00a0854\u00a0775\u00a0808");
    CHECK(pat::ui::format_delta(loc, -12) == "\xE2\x88\x92"
                                             "12");  // U+2212, not a hyphen
    CHECK(pat::ui::upper_text("Голицыных") == "ГОЛИЦЫНЫХ");
    CHECK(pat::ui::upper_text("ёж Patriarch 1703") == "ЁЖ PATRIARCH 1703");
}

#ifdef _WIN32

#include <RmlUi/Core.h>

#include <algorithm>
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
using pat::ui::HudNote;
using pat::ui::HudSnapshot;
using pat::ui::HudWindow;

constexpr const char* kNbsp = "\xC2\xA0";  // the group separator of {n:group}
constexpr const char* kBoard = "board_01_map_province.pd";
constexpr const char* kHudFile = "review_influence_hud.pd";
constexpr const char* kHudBoard = "HUD · 1920 × 1080 · Влияние";

struct HudFixture {
    std::unique_ptr<IRenderer> renderer;
    std::unique_ptr<UiContext> ui;
    std::unique_ptr<HudWindow> hud;

    HudFixture(const pat::loc::Localizer& loc, const HudSnapshot& snapshot, PixelSize size = {1920, 1080}) {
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
        auto hud_created =
            HudWindow::create(*ui,
                              std::filesystem::path(PATRIARCH_SPIKE_UI_DIR) / "hud.rml",
                              std::filesystem::path(PATRIARCH_ASSETS_DIR) / "ui" / "patriarch" / "icons",
                              loc);
        REQUIRE(hud_created.has_value());
        hud = std::move(hud_created).value();
        hud->set_snapshot(snapshot);
        ui->update();
    }

    ~HudFixture() {
        hud.reset();  // window before ui, ui before renderer
        ui.reset();
        renderer.reset();
    }

    Rml::Element* by_id(const char* id) const {
        Rml::Element* e = hud->document()->GetElementById(id);
        REQUIRE_MESSAGE(e != nullptr, "no element #" << id);
        return e;
    }
    // The first element of a class below `parent`.
    Rml::Element* first_of(Rml::Element* parent, const char* cls) const {
        Rml::ElementList found;
        parent->GetElementsByClassName(found, cls);
        REQUIRE_MESSAGE(!found.empty(), "no ." << cls);
        return found.front();
    }
    Rml::Element* first_tag(Rml::Element* parent, const char* tag) const {
        Rml::ElementList found;
        parent->GetElementsByTagName(found, tag);
        REQUIRE_MESSAGE(!found.empty(), "no <" << tag << ">");
        return found.front();
    }
    void click(const char* id) {
        Rml::Element* e = by_id(id);
        const float x = e->GetAbsoluteLeft() + e->GetOffsetWidth() * 0.5f;
        const float y = e->GetAbsoluteTop() + e->GetOffsetHeight() * 0.5f;
        ui->handle_event(event::MouseMove{x, y, 0, 0});
        ui->update();
        ui->handle_event(event::MouseButton{1, true, 1, x, y});
        ui->handle_event(event::MouseButton{1, false, 1, x, y});
        ui->update();
    }
    void tab() {
        ui->context()->ProcessKeyDown(Rml::Input::KI_TAB, 0);
        ui->context()->ProcessKeyUp(Rml::Input::KI_TAB, 0);
        ui->update();
    }
    [[nodiscard]] std::string focused() const {
        Rml::Element* f = ui->context()->GetFocusElement();
        return f != nullptr ? f->GetId() : std::string();
    }
};

bool near_px(double a, double b) {
    return std::abs(a - b) <= 1.0;
}

// Compare the layout with the reference board to within one physical pixel.
void check_rect(Rml::Element* e, const Layer& layer, const char* what, double scale = 1.0) {
    INFO(what);
    REQUIRE(layer.found);
    CHECK(near_px(e->GetAbsoluteLeft(), layer.x * scale));
    CHECK(near_px(e->GetAbsoluteTop(), layer.y * scale));
    CHECK(near_px(e->GetOffsetWidth(), layer.w * scale));
    CHECK(near_px(e->GetOffsetHeight(), layer.h * scale));
}
void check_pos(Rml::Element* e, const Layer& layer, const char* what, double scale = 1.0) {
    INFO(what);
    REQUIRE(layer.found);
    CHECK(near_px(e->GetAbsoluteLeft(), layer.x * scale));
    CHECK(near_px(e->GetAbsoluteTop(), layer.y * scale));
}

Layer hud_layer(const std::string& name, bool by_text = false, int occurrence = 0) {
    return find_layer(kHudFile, name, by_text, kHudBoard, occurrence);
}

void check_resources(const HudFixture& fx, double scale) {
    const char* keys[] = {"treasury", "prestige", "influence", "piety", "militia", "suspicion"};
    const char* blocks[] = {"Казна", "Престиж", "Влияние", "Благочестие", "Ополчение", "Подозрение"};
    const char* icons[] = {"Иконка · coin",
                           "Иконка · crown",
                           "Иконка · people",
                           "Иконка · church",
                           "Иконка · sword",
                           "Иконка · bell"};
    for (int i = 0; i < 6; ++i) {
        INFO(blocks[i]);
        Rml::Element* res = fx.by_id((std::string("res-") + keys[i]).c_str());
        check_rect(res, hud_layer(blocks[i]), "block", scale);
        check_rect(fx.first_tag(res, "svg"), hud_layer(icons[i]), "icon", scale);
        check_pos(fx.first_of(res, "res-label"), hud_layer("Подпись", false, i), "label", scale);
        check_pos(fx.first_of(res, "res-value"), hud_layer("Значение", false, i), "value", scale);
        check_pos(fx.first_of(res, "res-note"), hud_layer("Пояснение", false, i), "note", scale);
    }
}

void check_agenda_position(const HudFixture& fx) {
    auto* chronicle = fx.by_id("nav-chronicle");
    auto* agenda = fx.by_id("nav-agenda");
    auto* system = fx.by_id("nav-system");
    CHECK(chronicle->GetAbsoluteTop() + chronicle->GetOffsetHeight() <= agenda->GetAbsoluteTop());
    CHECK(agenda->GetAbsoluteTop() + agenda->GetOffsetHeight() <= system->GetAbsoluteTop());
}

bool fonts_ok() {
    if (!pat::test::game_fonts_present()) {
        MESSAGE("Game fonts not found, skipping");
        return false;
    }
    return true;
}

TEST_CASE("HUD: the frame is laid out like board 01 at 1920x1080") {
    if (!fonts_ok()) {
        return;
    }
    HudFixture fx(pat::test::ui_localizer(), pat::ui::make_test_hud());
    fx.hud->set_active_nav("holdings");
    fx.hud->set_nav_available("holdings", true);
    fx.ui->update();

    // Top bar: the board "HUD · 1920 × 1080 · Влияние" (UI-D13): house block, six resource blocks.
    check_rect(fx.by_id("topbar"), hud_layer("Верхняя панель"), "top bar");
    check_rect(fx.by_id("topbar-rule"), hud_layer("Латунная линия"), "brass rule");
    check_rect(fx.by_id("logo-icon"), hud_layer("Иконка · shield"), "shield");
    check_pos(fx.by_id("logo"), hud_layer("Название игры"), "PATRIARCH");
    check_pos(fx.by_id("house"), hud_layer("Название рода"), "house");
    check_pos(fx.by_id("divider-house"), hud_layer("Разделитель"), "divider after the house");
    check_pos(fx.by_id("divider-date"), hud_layer("Разделитель", false, 1), "divider before the date");

    check_resources(fx, design_ui_scale({1920, 1080}));

    // Left navigation: the board entries keep their positions and the agenda fits above the gear.
    check_rect(fx.by_id("nav"), find_layer(kBoard, "System navigation"), "navigation");
    check_rect(fx.by_id("nav-dynasty"), find_layer(kBoard, "Nav / Род"), "Nav / Род");
    check_rect(fx.by_id("nav-holdings"), find_layer(kBoard, "Nav / Владения"), "Nav / Владения");
    check_rect(fx.by_id("nav-chronicle"), find_layer(kBoard, "Nav / Журнал"), "Nav / Журнал");
    check_rect(fx.first_of(fx.by_id("nav-holdings"), "nav-mark"),
               find_layer(kBoard, "Active indicator"),
               "indicator");
    check_pos(
        fx.first_tag(fx.by_id("nav-dynasty"), "svg"), find_layer(kBoard, "Icon / dynasty"), "dynasty icon");
    check_pos(
        fx.first_tag(fx.by_id("nav-chronicle"), "svg"), find_layer(kBoard, "Icon / scroll"), "scroll icon");
    check_pos(fx.first_tag(fx.by_id("nav-system"), "svg"), find_layer(kBoard, "Icon / gear"), "gear");
    check_agenda_position(fx);

    // Bottom bar.
    check_rect(fx.by_id("statusbar"), find_layer(kBoard, "Map status bar"), "status bar");
    check_pos(fx.by_id("map-title"), find_layer(kBoard, "Карта владений", true), "map title");
    CHECK(near_px(fx.by_id("mode-political")->GetAbsoluteLeft(), 344.0));
    CHECK(near_px(fx.by_id("hints")->GetAbsoluteLeft() + fx.by_id("hints")->GetOffsetWidth(), 1880.0));
}

TEST_CASE("HUD: the frame follows a wider and a smaller window") {
    if (!fonts_ok()) {
        return;
    }
    {
        // 21:9 at the same height: the bars stretch, the navigation keeps its width, the hints stay at the
        // right edge.
        const PixelSize size{2560, 1080};
        HudFixture fx(pat::test::ui_localizer(), pat::ui::make_test_hud(), size);
        check_resources(fx, design_ui_scale(size));
        CHECK(near_px(fx.by_id("topbar")->GetOffsetWidth(), 2560.0));
        CHECK(near_px(fx.by_id("statusbar")->GetOffsetWidth(), 2560.0));
        CHECK(near_px(fx.by_id("nav")->GetOffsetWidth(), 96.0));
        CHECK(near_px(fx.by_id("nav")->GetOffsetHeight(), 940.0));
        CHECK(near_px(fx.by_id("hints")->GetAbsoluteLeft() + fx.by_id("hints")->GetOffsetWidth(), 2520.0));
        check_agenda_position(fx);
    }
    {
        // 1280x720: everything is scaled by 0.625 (the scale is snapped to 1/8).
        const PixelSize size{1280, 720};
        HudFixture fx(pat::test::ui_localizer(), pat::ui::make_test_hud(), size);
        const double s = design_ui_scale(size);
        check_resources(fx, s);
        CHECK(near_px(fx.by_id("topbar")->GetOffsetHeight(), 96.0 * s));
        CHECK(near_px(fx.by_id("nav")->GetOffsetWidth(), 96.0 * s));
        CHECK(near_px(fx.by_id("statusbar")->GetOffsetHeight(), 44.0 * s));
        CHECK(near_px(fx.by_id("nav-holdings")->GetAbsoluteTop(), 208.0 * s));
        check_agenda_position(fx);
    }
}

TEST_CASE("HUD: agenda and settings remain reachable at a rounded-up scale and at 150 percent") {
    if (!fonts_ok()) {
        return;
    }
    const PixelSize size{1600, 900};
    HudFixture fx(pat::test::ui_localizer(), pat::ui::make_test_hud(), size);
    std::string pressed;
    fx.hud->set_nav_handler([&](const std::string& key) { pressed = key; });
    fx.hud->set_nav_available("agenda", true);
    fx.hud->set_nav_available("system", true);
    fx.ui->update();
    check_agenda_position(fx);
    fx.click("nav-agenda");
    CHECK(pressed == "agenda");
    fx.click("nav-system");
    CHECK(pressed == "system");

    fx.ui->resize(size, design_ui_scale(size, 1.5f));
    fx.ui->update();
    auto* list = fx.by_id("nav-list");
    REQUIRE(list->GetScrollHeight() > list->GetClientHeight());
    list->SetScrollTop(list->GetScrollHeight());
    fx.ui->update();
    check_agenda_position(fx);
    fx.click("nav-agenda");
    CHECK(pressed == "agenda");
    fx.click("nav-system");
    CHECK(pressed == "system");
}

TEST_CASE("HUD: resources show value, delta or caption with the colour of the sign") {
    if (!fonts_ok()) {
        return;
    }
    const pat::loc::Localizer& loc = pat::test::ui_localizer();
    HudFixture fx(loc, pat::ui::make_test_hud());
    const auto text_of = [&](const char* res, const char* cls) {
        return fx.first_of(fx.by_id(res), cls)->GetInnerRML();
    };
    CHECK(fx.by_id("logo")->GetInnerRML() == "PATRIARCH");
    CHECK(fx.by_id("house")->GetInnerRML() == "РОД ГОЛИЦЫНЫХ");
    CHECK(text_of("res-treasury", "res-label") == "Казна");
    CHECK(text_of("res-treasury", "res-value") == std::string("1") + kNbsp + "248 ₽");
    CHECK(text_of("res-treasury", "res-note") == "+42 / мес.");
    CHECK(text_of("res-prestige", "res-label") == "Престиж");
    CHECK(text_of("res-prestige", "res-value") == "68");
    CHECK(text_of("res-prestige", "res-note") == "+3 / 30 дней");
    CHECK(text_of("res-influence", "res-value") == "64");
    CHECK(text_of("res-influence", "res-note") == "+4 / мес.");
    CHECK(text_of("res-suspicion", "res-label") == "Подозрение");
    CHECK(text_of("res-suspicion", "res-note") == "из 100");  // a limit
    CHECK(text_of("res-militia", "res-value") == std::string("1") + kNbsp + "240");
    CHECK(text_of("res-militia", "res-note") == std::string("из 1") + kNbsp + "600");  // a limit
    CHECK(fx.by_id("res-treasury")->GetAttribute<Rml::String>("title", "") ==
          std::string("Казна: 1") + kNbsp + "248 ₽ (+42 / мес.)");

    // A growth is green, a loss is red and has the true minus sign; a caption stays quiet.
    CHECK(fx.first_of(fx.by_id("res-treasury"), "res-note")->IsClassSet("pos"));
    HudSnapshot snap = pat::ui::make_test_hud();
    snap.resources[0].delta = -120;
    snap.resources[1].delta = 0;
    fx.hud->set_snapshot(snap);
    fx.ui->update();
    CHECK(text_of("res-treasury", "res-note") == "\xE2\x88\x92"
                                                 "120 / мес.");
    CHECK(fx.first_of(fx.by_id("res-treasury"), "res-note")->IsClassSet("neg"));
    CHECK_FALSE(fx.first_of(fx.by_id("res-prestige"), "res-note")->IsClassSet("pos"));
    CHECK(fx.first_of(fx.by_id("res-influence"), "res-note")->IsClassSet("pos"));
    CHECK_FALSE(fx.first_of(fx.by_id("res-piety"), "res-note")->IsClassSet("pos"));

    // The resource list follows the snapshot.
    snap.resources.resize(2);
    fx.hud->set_snapshot(snap);
    fx.ui->update();
    CHECK(fx.hud->document()->GetElementById("res-militia") == nullptr);
    CHECK(fx.hud->snapshot().resources.size() == 2);
}

TEST_CASE("HUD: theme colours of the bars and the pointer: the bars are UI, the map between them is not") {
    if (!fonts_ok()) {
        return;
    }
    HudFixture fx(pat::test::ui_localizer(), pat::ui::make_test_hud());
    const auto bg = [&](const char* id) { return fx.by_id(id)->GetComputedValues().background_color(); };
    for (const char* id : {"topbar", "nav", "statusbar"}) {
        const Rml::Colourb c = bg(id);
        CHECK(c.red == 0x1B);  // ink #1B2523
        CHECK(c.green == 0x25);
        CHECK(c.blue == 0x23);
    }
    CHECK(bg("topbar-rule").red == 0xD2);  // gold #D2B77D

    fx.ui->handle_event(event::MouseMove{900.0f, 600.0f, 0, 0});  // the map
    fx.ui->update();
    CHECK_FALSE(fx.ui->mouse_over_ui());
    for (const std::pair<float, float> p :
         {std::pair{900.0f, 40.0f}, std::pair{40.0f, 500.0f}, std::pair{900.0f, 1060.0f}}) {
        fx.ui->handle_event(event::MouseMove{p.first, p.second, 0, 0});
        fx.ui->update();
        CHECK(fx.ui->mouse_over_ui());  // top bar, navigation, bottom bar: no click falls through to the map
    }

    // The map checks ownership every frame, including when a panel changes under a stationary pointer.
    fx.hud->show(false);
    fx.ui->update();
    CHECK_FALSE(fx.ui->mouse_over_ui());
    fx.hud->show(true);
    fx.ui->update();
    CHECK(fx.ui->mouse_over_ui());

    fx.ui->handle_event(event::MouseMove{900.0f, 600.0f, 0, 0});
    fx.ui->update();
    CHECK_FALSE(fx.ui->mouse_over_ui());
}

TEST_CASE("HUD: navigation - active entry, entries without a screen, presses and hotkeys") {
    if (!fonts_ok()) {
        return;
    }
    HudFixture fx(pat::test::ui_localizer(), pat::ui::make_test_hud());
    HudWindow& hud = *fx.hud;
    REQUIRE(HudWindow::kNavCount == 10);
    const char* keys[] = {"dynasty",
                          "holdings",
                          "court",
                          "treasury",
                          "church",
                          "army",
                          "diplomacy",
                          "intrigue",
                          "chronicle",
                          "agenda",
                          "system"};
    CHECK(HudWindow::nav_key(11).empty());
    CHECK(hud.nav_name(0) == "Род");
    CHECK(hud.nav_name(3) == "Казна");
    CHECK(hud.nav_name(9) == "Дела рода");
    CHECK(hud.nav_name(10) == "Настройки");
    const auto agenda_icon =
        fx.first_tag(fx.by_id("nav-agenda"), "svg")->GetAttribute<Rml::String>("src", "");
    CHECK(agenda_icon.find("/bell@") != Rml::String::npos);

    // Nothing has a screen yet: every entry is dimmed with the hint, the document shows no active entry.
    CHECK(hud.active_nav().empty());
    for (int i = 0; i <= HudWindow::kNavCount; ++i) {
        CHECK(HudWindow::nav_key(i) == keys[i]);
        const std::string id = "nav-" + std::string(keys[i]);
        CHECK(fx.by_id(id.c_str())->IsClassSet("is-disabled"));
    }
    CHECK(fx.by_id("nav-court")->GetAttribute<Rml::String>("title", "") == "Скоро: экран ещё не готов");

    std::vector<std::string> pressed;
    hud.set_nav_handler([&](const std::string& key) { pressed.push_back(key); });
    fx.click("nav-court");
    hud.press_nav("court");
    CHECK(pressed.empty());  // a disabled entry ignores the mouse and the hotkey

    hud.set_nav_available("dynasty", true);
    hud.set_nav_available("holdings", true);
    hud.set_nav_available("agenda", true);
    hud.set_nav_available("system", true);
    hud.set_nav_available("no-such", true);  // ignored
    hud.set_active_nav("holdings");
    fx.ui->update();
    CHECK(hud.nav_available("dynasty"));
    CHECK_FALSE(hud.nav_available("court"));
    CHECK_FALSE(fx.by_id("nav-dynasty")->IsClassSet("is-disabled"));
    CHECK(fx.by_id("nav-holdings")->IsClassSet("active"));
    CHECK_FALSE(fx.by_id("nav-dynasty")->IsClassSet("active"));
    CHECK(fx.by_id("nav-dynasty")->GetAttribute<Rml::String>("title", "").empty());
    // The active entry is raised and shows the gold indicator; the others are on ink.
    CHECK(fx.by_id("nav-holdings")->GetComputedValues().background_color().red == 0x34);  // raised #34423B
    CHECK(fx.first_of(fx.by_id("nav-holdings"), "nav-mark")->IsVisible());
    CHECK_FALSE(fx.first_of(fx.by_id("nav-dynasty"), "nav-mark")->IsVisible());

    fx.click("nav-dynasty");
    fx.click("nav-agenda");
    fx.click("nav-system");
    hud.press_nav("holdings");
    const std::vector<std::string> expected = {"dynasty", "agenda", "system", "holdings"};
    CHECK(pressed == expected);
    hud.set_active_nav("");
    fx.ui->update();
    CHECK_FALSE(fx.by_id("nav-holdings")->IsClassSet("active"));
}

TEST_CASE("HUD: Tab goes through the available navigation entries and then the map modes, Enter presses") {
    if (!fonts_ok()) {
        return;
    }
    HudFixture fx(pat::test::ui_localizer(), pat::ui::make_test_hud());
    HudWindow& hud = *fx.hud;
    hud.set_nav_available("dynasty", true);
    hud.set_nav_available("treasury", true);
    hud.set_nav_available("system", true);
    hud.set_mode_available("relief", true);
    fx.ui->update();

    // Disabled entries are no tab stops; the order is the order of the screen: navigation top to bottom, the
    // gear, then the modes of the bottom bar (the date and speed controls are the document of the time bar).
    const std::vector<std::string> expected = {
        "nav-dynasty", "nav-treasury", "nav-system", "mode-political", "mode-relief"};
    std::vector<std::string> seen;
    for (std::size_t i = 0; i < expected.size(); ++i) {
        fx.tab();
        seen.push_back(fx.focused());
    }
    CHECK(seen == expected);
    fx.tab();
    CHECK(fx.focused() == "nav-dynasty");  // wraps around

    // The ring after the keyboard: the border of the focused entry is gold; a mouse press removes it.
    CHECK(fx.by_id("nav-dynasty")->GetComputedValues().border_top_color().red == 0xD2);
    fx.click("nav-treasury");
    CHECK(fx.by_id("nav-treasury")->GetComputedValues().border_top_color().alpha == 0);

    std::vector<std::string> pressed;
    hud.set_nav_handler([&](const std::string& key) { pressed.push_back(key); });
    fx.tab();  // from nav-treasury to nav-system
    fx.tab();
    REQUIRE(fx.focused() == "mode-political");
    hud.set_mode_handler([&](const std::string& key) { pressed.push_back("mode:" + key); });
    fx.ui->context()->ProcessKeyDown(Rml::Input::KI_RETURN, 0);
    fx.ui->context()->ProcessKeyUp(Rml::Input::KI_RETURN, 0);
    fx.ui->update();
    REQUIRE(pressed.size() == 1);
    CHECK(pressed[0] == "mode:political");
}

TEST_CASE("HUD: the optional campaign goal button is accessible and clears the status-bar content") {
    if (!fonts_ok()) {
        return;
    }
    const auto& loc = pat::test::ui_localizer();
    for (const PixelSize size : {PixelSize{1920, 1080}, PixelSize{1280, 720}}) {
        CAPTURE(size.w);
        int opened = 0;
        HudFixture fx(loc, pat::ui::make_test_hud(), size);
        auto* button = fx.by_id("hud-goals");
        CHECK_FALSE(button->IsVisible());
        CHECK_FALSE(fx.by_id("statusbar")->IsClassSet("has-goals"));
        fx.tab();
        CHECK(fx.focused() == "mode-political");
        fx.tab();
        CHECK(fx.focused() == "mode-political");

        fx.hud->set_goals_handler([&] { ++opened; });
        fx.ui->update();
        REQUIRE(button->IsVisible());
        CHECK(fx.first_tag(button, "span")->GetInnerRML() == loc.format("ui.campaign.goal.title"));
        CHECK(button->GetAttribute<Rml::String>("aria-label", "") == loc.format("ui.campaign.goal.title"));

        const auto right = [](Rml::Element* element) {
            return element->GetAbsoluteLeft() + element->GetOffsetWidth();
        };
        auto* bar = fx.by_id("statusbar");
        auto* hints = fx.by_id("hints");
        CHECK(hints->GetInnerRML() == loc.format("ui.hud.hints"));
        CHECK(hints->GetOffsetWidth() > 0);
        CHECK(right(fx.by_id("mode-faith")) <= hints->GetAbsoluteLeft());
        CHECK(right(hints) < button->GetAbsoluteLeft());
        CHECK(right(button) < right(bar));
        CHECK(button->GetAbsoluteTop() >= bar->GetAbsoluteTop());
        CHECK(button->GetAbsoluteTop() + button->GetOffsetHeight() <=
              bar->GetAbsoluteTop() + bar->GetOffsetHeight());

        fx.tab();
        REQUIRE(fx.focused() == "hud-goals");
        fx.ui->context()->ProcessKeyDown(Rml::Input::KI_RETURN, 0);
        fx.ui->context()->ProcessKeyUp(Rml::Input::KI_RETURN, 0);
        fx.ui->update();
        CHECK(opened == 1);
        fx.click("hud-goals");
        CHECK(opened == 2);

        fx.hud->set_goals_handler({});
        fx.ui->update();
        CHECK_FALSE(button->IsVisible());
        CHECK_FALSE(bar->IsClassSet("has-goals"));
    }
}

TEST_CASE("HUD: map modes - the active one is marked, unavailable ones ignore presses, M cycles") {
    if (!fonts_ok()) {
        return;
    }
    HudFixture fx(pat::test::ui_localizer(), pat::ui::make_test_hud());
    HudWindow& hud = *fx.hud;
    CHECK(HudWindow::mode_key(0) == "political");
    CHECK(HudWindow::mode_key(3) == "faith");
    CHECK(hud.map_mode() == "political");
    CHECK(fx.by_id("mode-political")->IsClassSet("active"));
    CHECK(fx.by_id("mode-political")->GetInnerRML() == "Политическая");
    CHECK(fx.by_id("mode-income")->IsClassSet("is-disabled"));
    CHECK(fx.by_id("mode-income")->GetAttribute<Rml::String>("title", "") ==
          "Скоро: наложение ещё не готово");
    CHECK(fx.by_id("mode-political")->GetComputedValues().border_bottom_color().red ==
          0xD2);  // gold underline
    CHECK(fx.by_id("map-title")->GetInnerRML() == "Карта владений");
    CHECK(fx.by_id("hints")->GetInnerRML() == "ЛКМ — выбрать · ПКМ — назад · M — режим карты");

    std::vector<std::string> pressed;
    hud.set_mode_handler([&](const std::string& key) {
        pressed.push_back(key);
        hud.set_map_mode(key);
    });
    fx.click("mode-income");  // not available
    hud.press_mode("faith");
    CHECK(pressed.empty());
    CHECK(hud.next_mode() == "political");  // the only available one

    hud.set_mode_available("relief", true);
    CHECK(hud.mode_available("relief"));
    CHECK_FALSE(hud.mode_available("income"));
    CHECK(hud.next_mode() == "relief");
    fx.click("mode-relief");
    fx.ui->update();
    REQUIRE(pressed.size() == 1);
    CHECK(pressed[0] == "relief");
    CHECK(fx.by_id("mode-relief")->IsClassSet("active"));
    CHECK_FALSE(fx.by_id("mode-political")->IsClassSet("active"));
    CHECK(hud.next_mode() == "political");  // wraps around over the unavailable ones
    hud.set_map_mode("no-such");            // ignored
    CHECK(hud.map_mode() == "relief");
}

TEST_CASE("HUD: live stability appears as a fifth mode and clearing it restores the standard map") {
    if (!fonts_ok()) {
        return;
    }
    const auto& loc = pat::test::ui_localizer();
    for (const PixelSize size : {PixelSize{1920, 1080}, PixelSize{1280, 720}}) {
        CAPTURE(size.w);
        HudFixture fx(loc, pat::ui::make_test_hud(), size);
        auto& hud = *fx.hud;
        hud.set_goals_handler([] {});
        hud.set_mode_available("relief", true);
        hud.set_mode_available("income", true);
        hud.set_mode_available("faith", true);
        auto* document = hud.document();
        REQUIRE(document != nullptr);
        static_assert(HudWindow::kModeCount == 4);
        CHECK_FALSE(hud.mode_available("stability"));
        CHECK(document->GetElementById("mode-stability") == nullptr);
        CHECK(hud.explanation("hud.stability") == nullptr);

        std::vector<std::string> selected;
        hud.set_mode_handler([&](const std::string& key) {
            selected.push_back(key);
            hud.set_map_mode(key);
        });
        pat::ui::StabilityMapView map;
        map.available = true;
        map.title = "Стабильность и волнения";
        map.legend = "Зелёный цвет означает спокойствие.";
        map.band_name = "Напряжение";
        map.stability_x100 = 6025;
        map.colours = {0, 1};
        hud.set_stability_map(map);
        fx.ui->update();

        auto* button = fx.by_id("mode-stability");
        CHECK(button->IsVisible(true));
        CHECK(hud.mode_available("stability"));
        CHECK(fx.by_id("statusbar")->IsClassSet("has-stability"));
        CHECK(button->GetInnerRML() == loc.format("ui.hud.mode.stability"));
        CHECK(button->GetAttribute<Rml::String>("data-tip", "") == "hud.stability");
        CHECK(button->GetAttribute<Rml::String>("title", "").find(map.legend) != std::string::npos);

        const auto right = [](Rml::Element* element) {
            return element->GetAbsoluteLeft() + element->GetOffsetWidth();
        };
        auto* map_title = fx.by_id("map-title");
        CHECK(right(map_title) <= fx.by_id("mode-political")->GetAbsoluteLeft());
        CHECK(right(button) <= fx.by_id("hints")->GetAbsoluteLeft());
        CHECK(right(fx.by_id("hints")) < fx.by_id("hud-goals")->GetAbsoluteLeft());

        hud.set_map_mode("faith");
        CHECK(hud.next_mode() == "stability");
        hud.press_mode(hud.next_mode());
        fx.ui->update();
        REQUIRE(selected.size() == 1);
        CHECK(selected.back() == "stability");
        CHECK(hud.map_mode() == "stability");
        CHECK(hud.next_mode() == "political");
        CHECK(map_title->GetInnerRML() == "Стабильность и волнения · 60,25 / 100");
        CHECK(map_title->GetAttribute<Rml::String>("data-tip", "") == "hud.stability");
        REQUIRE(hud.explanation("hud.stability") != nullptr);
        CHECK(hud.explanation("hud.stability")->note == map.band_name);

        map.stability_x100 = 3900;
        map.band_name = "Кризис";
        map.legend = "Красный цвет означает сильные волнения.";
        hud.set_stability_map(map);
        fx.ui->update();
        CHECK(map_title->GetInnerRML() == "Стабильность и волнения · 39 / 100");
        REQUIRE(hud.explanation("hud.stability") != nullptr);
        CHECK(hud.explanation("hud.stability")->note == "Кризис");
        REQUIRE(hud.explanation("hud.stability")->lines.size() == 1);
        CHECK(hud.explanation("hud.stability")->lines[0] == map.legend);

        fx.click("mode-faith");
        fx.click("mode-stability");
        REQUIRE(selected.size() == 3);
        CHECK(selected[1] == "faith");
        CHECK(selected[2] == "stability");

        hud.set_stability_map({});
        hud.set_mode_available("stability", true);
        hud.set_map_mode("stability");
        fx.ui->update();
        CHECK_FALSE(hud.mode_available("stability"));
        CHECK_FALSE(fx.by_id("statusbar")->IsClassSet("has-stability"));
        CHECK(document->GetElementById("mode-stability") == nullptr);
        CHECK(hud.explanation("hud.stability") == nullptr);
        CHECK(hud.map_mode() == "political");
        CHECK(hud.next_mode() == "relief");
        CHECK(map_title->GetInnerRML() == loc.format("ui.hud.map_title"));
        CHECK(map_title->GetAttribute<Rml::String>("data-tip", "").empty());
        CHECK(selected.size() == 3);
    }
}

TEST_CASE("HUD: every text comes from the string table and follows the language") {
    if (!fonts_ok()) {
        return;
    }
    pat::loc::Localizer loc = pat::test::load_ui_localizer_with_english();
    HudFixture fx(loc, pat::ui::make_test_hud());
    CHECK(fx.hud->document()->GetInnerRML().find("[[") == std::string::npos);
    CHECK(fx.hud->nav_name(0) == "Род");
    CHECK(fx.first_of(fx.by_id("nav-agenda"), "nav-label")->GetInnerRML() == "Дела рода");

    const std::string_view english[] = {"en", "ru"};
    REQUIRE(loc.set_chain(english) == 2);
    fx.hud->relocalize();
    fx.ui->update();
    CHECK(fx.hud->nav_name(0) == "Dynasty");
    CHECK(fx.hud->nav_name(1) == "Владения");  // not in the English table: falls back to Russian
    CHECK(fx.first_of(fx.by_id("nav-agenda"), "nav-label")->GetInnerRML() == "House affairs");
    CHECK(fx.by_id("map-title")->GetInnerRML() == "Realm map");
    CHECK(fx.first_of(fx.by_id("res-treasury"), "res-label")->GetInnerRML() == "Treasury");

    const std::string_view russian[] = {"ru", "en"};
    loc.set_chain(russian);
    fx.hud->relocalize();
    fx.ui->update();
    CHECK(fx.hud->nav_name(0) == "Род");
    CHECK(fx.by_id("map-title")->GetInnerRML() == "Карта владений");
}

TEST_CASE("HUD: a missing key shows as [[key]] and does not break the window") {
    if (!fonts_ok()) {
        return;
    }
    const pat::loc::Localizer empty = pat::test::load_empty_localizer();
    HudSnapshot snap;
    snap.house = "Голицыных";
    snap.resources = {{"treasury", 100, 5, 0, HudNote::Delta}};
    HudFixture fx(empty, snap);
    CHECK(fx.hud->nav_name(0) == "[[ui.nav.dynasty]]");
    CHECK(fx.by_id("map-title")->GetInnerRML() == "[[ui.hud.map_title]]");
    CHECK(fx.first_of(fx.by_id("res-treasury"), "res-label")->GetInnerRML() == "[[ui.res.treasury]]");
    CHECK(near_px(fx.by_id("topbar")->GetOffsetHeight(), 96.0));
    const auto missing = empty.requested_missing_keys();
    CHECK(std::find(missing.begin(), missing.end(), "ui.nav.dynasty") != missing.end());
}

// RmlUi keeps a hidden template node alongside each data-for list.
Rml::ElementList visible_rows(Rml::Element* parent, const char* cls) {
    Rml::ElementList rows;
    parent->GetElementsByClassName(rows, cls);
    std::erase_if(rows, [](Rml::Element* row) { return !row->IsVisible(); });
    return rows;
}

// Boards for small sheets give local coordinates, while RmlUi reports screen coordinates.
void check_sheet(Rml::Element* sheet, const std::string& board) {
    Layer rect = find_layer(kHudFile, board, false, board);
    rect.x = sheet->GetAbsoluteLeft();
    rect.y = sheet->GetAbsoluteTop();
    check_rect(sheet, rect, board.c_str());
}

void check_caption(Rml::Element* sheet, Rml::Element* caption, const std::string& board, int occurrence = 0) {
    const std::string text = caption->GetInnerRML();
    Layer rect = find_layer(kHudFile, text, true, board, occurrence);
    rect.x += sheet->GetAbsoluteLeft();
    rect.y += sheet->GetAbsoluteTop();
    check_rect(caption, rect, text.c_str());
}

TEST_CASE("HUD: a ready resource explanation replaces the one-line tooltip") {
    if (!fonts_ok()) {
        return;
    }
    auto snap = pat::ui::make_test_hud();
    snap.resources[2].tip.label = "Влияние";
    snap.resources[2].tip.lines.push_back("Доход за месяц");
    HudFixture fx(pat::test::ui_localizer(), snap);
    auto* influence = fx.by_id("res-influence");
    CHECK(influence->GetAttribute<Rml::String>("data-tip", "") == "hud.influence");
    CHECK(influence->GetAttribute<Rml::String>("title", "").empty());
    const auto* tip = fx.hud->explanation("hud.influence");
    REQUIRE(tip != nullptr);
    CHECK(*tip == snap.resources[2].tip);
    CHECK(fx.hud->explanation("influence") == nullptr);
    CHECK(fx.hud->explanation("hud.unknown") == nullptr);
    CHECK(fx.hud->explanation("hud.treasury") == nullptr);

    snap.resources[2].ready = false;
    fx.hud->set_snapshot(snap);
    fx.ui->update();
    influence = fx.by_id("res-influence");
    CHECK(influence->GetAttribute<Rml::String>("data-tip", "").empty());
    CHECK(influence->GetAttribute<Rml::String>("title", "").empty());
    CHECK(fx.hud->explanation("hud.influence") == nullptr);

    snap.resources[2].ready = true;
    snap.resources[2].tip = {};
    fx.hud->set_snapshot(snap);
    fx.ui->update();
    influence = fx.by_id("res-influence");
    CHECK(influence->GetAttribute<Rml::String>("data-tip", "").empty());
    CHECK_FALSE(influence->GetAttribute<Rml::String>("title", "").empty());
    CHECK(fx.hud->explanation("hud.influence") == nullptr);
}

TEST_CASE("HUD: warnings, influence notices and piety hint follow the active snapshot (UI-D17)") {
    if (!fonts_ok()) {
        return;
    }
    auto snap = pat::ui::make_test_hud();
    snap.alerts = {{pat::ui::HudAlert::kSuspicion},
                   {pat::ui::HudAlert::kDiscord},
                   {pat::ui::HudAlert::kDebt},
                   {pat::ui::HudAlert::kDebt}};
    snap.influence_notice = pat::ui::InfluenceNotice::Empty;
    snap.resources[2].value = 0;
    HudFixture fx(pat::test::ui_localizer(), snap);
    fx.ui->update();
    const char* warnings = "HUD / Предупреждения · до трёх";
    const auto chips = visible_rows(fx.by_id("hud-alerts"), "hud-alert");
    REQUIRE(chips.size() == 3);
    for (auto* chip : chips) {
        auto* caption = chip->GetFirstChild();
        REQUIRE(caption != nullptr);
        auto label = caption->GetInnerRML();
        check_rect(chip, find_layer(kHudFile, label, false, warnings), "warning");
        check_rect(caption, find_layer(kHudFile, label, true, warnings), "warning label");
    }
    const auto check_notice = [&](const char* board) {
        auto* notice = fx.by_id("influence-notice");
        REQUIRE(notice->IsVisible());
        check_sheet(notice, board);
        check_caption(notice, fx.by_id("notice-title"), board);
        check_caption(notice, fx.by_id("notice-note"), board);
    };
    check_notice("Влияние / Влияние на нуле");
    auto* piety = fx.by_id("res-piety");
    CHECK(fx.first_of(piety, "res-value")->GetInnerRML() == "—");
    CHECK(fx.first_of(piety, "res-note")->GetInnerRML() == "Появится с Церковью");
    auto* tip = fx.first_of(piety, "piety-tip");
    CHECK_FALSE(tip->IsVisible());
    fx.ui->handle_event(event::MouseMove{piety->GetAbsoluteLeft() + 10, 30, 0, 0});
    fx.ui->update();
    REQUIRE(tip->IsVisible());
    check_sheet(tip, "HUD / Подсказка благочестия");
    check_caption(tip, tip->GetFirstChild(), "HUD / Подсказка благочестия");

    snap.resources[2].value = 100;
    snap.resources[3].ready = true;
    snap.resources[3].value = 72;
    snap.alerts.clear();
    snap.influence_notice = pat::ui::InfluenceNotice::NearLimit;
    fx.hud->set_snapshot(snap);
    fx.ui->update();
    check_notice("Влияние / Влияние у предела");
    piety = fx.by_id("res-piety");
    CHECK(fx.first_of(piety, "res-value")->GetInnerRML() == "72");
    CHECK(fx.first_of(piety, "res-note")->GetInnerRML() == "благосклонность");
    CHECK_FALSE(fx.first_of(piety, "piety-tip")->IsVisible());
    CHECK(visible_rows(fx.by_id("hud-alerts"), "hud-alert").empty());
    snap.influence_notice = pat::ui::InfluenceNotice::None;
    fx.hud->set_snapshot(snap);
    fx.ui->update();
    CHECK_FALSE(fx.by_id("influence-notice")->IsVisible());
}

TEST_CASE("HUD: treasury shortcut requires a ready resource and handler and consumes the click") {
    if (!fonts_ok()) {
        return;
    }
    auto snapshot = pat::ui::make_test_hud();
    HudFixture fx(pat::test::ui_localizer(), snapshot);
    auto& hud = *fx.hud;
    int opened = 0;
    int navigated = 0;
    hud.set_active_nav("court");
    hud.set_nav_available("treasury", true);
    hud.set_nav_handler([&](const std::string&) { ++navigated; });
    const auto click_treasury = [&] {
        auto* resource = fx.by_id("res-treasury");
        const auto x = resource->GetAbsoluteLeft() + resource->GetOffsetWidth() * 0.5f;
        const auto y = resource->GetAbsoluteTop() + resource->GetOffsetHeight() * 0.5f;
        fx.ui->handle_event(event::MouseMove{x, y, 0, 0});
        fx.ui->update();
        CHECK(fx.ui->mouse_over_ui());
        CHECK(fx.ui->handle_event(event::MouseButton{1, true, 1, x, y}));
        CHECK(fx.ui->handle_event(event::MouseButton{1, false, 1, x, y}));
        fx.ui->update();
    };

    click_treasury();
    CHECK(opened == 0);
    CHECK_FALSE(fx.by_id("influence-history")->IsVisible());
    hud.set_treasury_handler([&] { ++opened; });
    for (const char* key : {"res-prestige", "res-piety", "res-militia", "res-suspicion"}) {
        fx.click(key);
    }
    CHECK(opened == 0);
    click_treasury();
    CHECK(opened == 1);
    CHECK(navigated == 0);
    CHECK(hud.active_nav() == "court");
    CHECK_FALSE(fx.by_id("influence-history")->IsVisible());

    fx.click("res-influence");
    REQUIRE(fx.by_id("influence-history")->IsVisible());
    click_treasury();
    CHECK(opened == 2);
    CHECK(fx.by_id("influence-history")->IsVisible());
    fx.click("res-influence");
    CHECK_FALSE(fx.by_id("influence-history")->IsVisible());

    snapshot.resources[0].ready = false;
    hud.set_snapshot(snapshot);
    fx.ui->update();
    CHECK(fx.by_id("res-treasury")->IsClassSet("unavailable"));
    click_treasury();
    CHECK(opened == 2);
    fx.click("nav-treasury");
    CHECK(navigated == 1);
    CHECK(opened == 2);

    snapshot.resources[0].ready = true;
    std::swap(snapshot.resources[0], snapshot.resources[1]);
    hud.set_snapshot(snapshot);
    fx.ui->update();
    fx.click("res-prestige");
    CHECK(opened == 2);
    click_treasury();
    CHECK(opened == 3);
    hud.set_treasury_handler({});
    click_treasury();
    CHECK(opened == 3);
    CHECK(navigated == 1);
}

TEST_CASE("HUD: influence history shows the latest eight rows and drops stale data (UI-D17)") {
    if (!fonts_ok()) {
        return;
    }
    auto snap = pat::ui::make_test_hud();
    snap.influence_history = {{1, "ui.month.march", pat::ui::InfluenceEntry::kMonthly, 7},
                              {26, "ui.month.february", pat::ui::InfluenceEntry::kPetition, -4},
                              {20, "ui.month.february", pat::ui::InfluenceEntry::kGift, -6},
                              {12, "ui.month.february", pat::ui::InfluenceEntry::kEvent, 5},
                              {9, "ui.month.february", pat::ui::InfluenceEntry::kMediation, -3},
                              {1, "ui.month.february", pat::ui::InfluenceEntry::kMonthly, 7},
                              {23, "ui.month.january", pat::ui::InfluenceEntry::kOrder, -2},
                              {1, "ui.month.january", pat::ui::InfluenceEntry::kMonthly, 7},
                              {31, "ui.month.december", pat::ui::InfluenceEntry::kEvent, 10}};
    HudFixture fx(pat::test::ui_localizer(), snap);
    fx.click("res-treasury");
    CHECK_FALSE(fx.by_id("influence-history")->IsVisible());
    fx.click("res-influence");
    auto* sheet = fx.by_id("influence-history");
    REQUIRE(sheet->IsVisible());
    const char* board = "Влияние / История · 8 записей";
    check_sheet(sheet, board);
    check_caption(sheet, fx.by_id("history-title"), board);
    check_caption(sheet, fx.by_id("history-balance"), board);
    const auto rows = visible_rows(sheet, "history-row");
    REQUIRE(rows.size() == 8);
    int monthly = 0;
    for (auto* row : rows) {
        check_caption(sheet, fx.first_of(row, "history-date"), board);
        auto* delta = fx.first_of(row, "history-delta");
        const bool income = delta->GetInnerRML() == "+7";
        check_caption(sheet, delta, board, income ? monthly : 0);
        check_caption(sheet, fx.first_of(row, "history-reason"), board, income ? monthly : 0);
        if (income) {
            ++monthly;
        }
    }
    CHECK(monthly == 3);
    CHECK(fx.first_of(rows[1], "history-delta")->IsClassSet("negative"));

    snap.influence_history = {{1, "ui.month.march", pat::ui::InfluenceEntry::kGift, 0, "−0,25", true},
                              {1, "ui.month.march", pat::ui::InfluenceEntry::kEvent, 0, "+0,05", false}};
    snap.influence_balance = "27,79";
    fx.hud->set_snapshot(snap);
    fx.ui->update();
    CHECK(fx.by_id("history-balance")->GetInnerRML() == "Остаток: 27,79");
    const auto exact_rows = visible_rows(sheet, "history-row");
    REQUIRE(exact_rows.size() == 2);
    auto* expense = fx.first_of(exact_rows[0], "history-delta");
    auto* income = fx.first_of(exact_rows[1], "history-delta");
    CHECK(expense->GetInnerRML() == "−0,25");
    CHECK(expense->IsClassSet("negative"));
    CHECK(income->GetInnerRML() == "+0,05");
    CHECK_FALSE(income->IsClassSet("negative"));

    snap.influence_history.clear();
    snap.influence_balance.clear();
    snap.resources[2].value = 27;
    fx.hud->set_snapshot(snap);
    fx.ui->update();
    CHECK(fx.by_id("history-balance")->GetInnerRML() == "Остаток: 27");
    CHECK(fx.by_id("history-empty")->GetInnerRML() == "Пока нет записей.");
    CHECK(visible_rows(sheet, "history-row").empty());
    fx.click("res-influence");
    CHECK_FALSE(sheet->IsVisible());
    fx.click("res-influence");
    REQUIRE(sheet->IsVisible());
    fx.ui->handle_event(event::MouseMove{400, 400, 0, 0});
    fx.ui->handle_event(event::MouseButton{1, true, 1, 400, 400});
    fx.ui->handle_event(event::MouseButton{1, false, 1, 400, 400});
    fx.ui->update();
    CHECK_FALSE(sheet->IsVisible());
    fx.click("res-influence");
    REQUIRE(sheet->IsVisible());
    snap.resources.clear();
    fx.hud->set_snapshot(snap);
    fx.ui->update();
    CHECK_FALSE(sheet->IsVisible());
}

TEST_CASE("HUD: the solitary founder search is manual, guarded and keeps all critical alerts") {
    if (!fonts_ok())
        return;
    const auto& loc = pat::test::ui_localizer();
    auto snapshot = pat::ui::make_test_hud();
    snapshot.alerts = {{pat::ui::HudAlert::kSuspicion, pat::ui::AlertTone::Attention},
                       {pat::ui::HudAlert::kDiscord, pat::ui::AlertTone::Danger},
                       {pat::ui::HudAlert::kDebt, pat::ui::AlertTone::Danger}};
    snapshot.founder_risk = {true, 17, true};
    for (const PixelSize size : {PixelSize{1920, 1080}, PixelSize{1280, 720}}) {
        HudFixture fx(loc, snapshot, size);
        auto* button = fx.by_id("hud-founder-search");
        REQUIRE(button->IsVisible());
        CHECK(button->HasAttribute("disabled"));
        int opened = 0;
        fx.hud->set_founder_search_handler([&](std::uint32_t member) {
            CHECK(member == 17);
            ++opened;
        });
        fx.ui->update();
        CHECK_FALSE(button->HasAttribute("disabled"));
        CHECK(fx.first_tag(button, "span")->GetInnerRML() == loc.format("ui.hud.founder_risk.search"));
        Rml::ElementList alerts;
        fx.by_id("hud-alerts")->GetElementsByClassName(alerts, "hud-alert");
        REQUIRE(alerts.size() == 3);
        CHECK(fx.by_id("hud-founder-risk")->GetAbsoluteTop() >
              alerts.front()->GetAbsoluteTop() + alerts.front()->GetOffsetHeight());
        button->Focus();
        fx.ui->context()->ProcessKeyDown(Rml::Input::KI_RETURN, 0);
        fx.ui->context()->ProcessKeyUp(Rml::Input::KI_RETURN, 0);
        fx.ui->update();
        CHECK(opened == 1);
        snapshot.founder_risk.can_search = false;
        fx.hud->set_snapshot(snapshot);
        fx.ui->update();
        CHECK(button->HasAttribute("disabled"));
        fx.click("hud-founder-search");
        CHECK(opened == 1);
        snapshot.founder_risk.visible = false;
        fx.hud->set_snapshot(snapshot);
        fx.ui->update();
        CHECK_FALSE(fx.by_id("hud-founder-risk")->IsVisible());
        snapshot.founder_risk = {true, 17, true};
    }
}

}  // namespace

#endif  // _WIN32
