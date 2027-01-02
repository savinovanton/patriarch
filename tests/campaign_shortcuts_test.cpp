#include "pat/ui/hud_window.hpp"
#include "pat/ui/menu.hpp"

#include <doctest/doctest.h>

#include "campaign_shortcuts.hpp"
#include "ui_window_fixture.hpp"

namespace {
using namespace pat::engine;
using pat::spike::CampaignShortcuts;

struct ShortcutFixture : pat::test::UiWindowFixture<pat::ui::HudWindow> {
    CampaignShortcuts shortcuts;
    int pauses = 0;
    int court_opens = 0;
    std::string binding = "space";
    bool blocked = false;

    ShortcutFixture() : UiWindowFixture("hud.rml", std::filesystem::path(PATRIARCH_SPIKE_ICONS_DIR)) {
        window->set_nav_available("court", true);
        window->set_nav_handler([this](const std::string& key) {
            if (key == "court")
                ++court_opens;
        });
        settle();
    }

    bool dispatch(const Event& event) {
        const auto result = shortcuts.handle_event(event, ui->context(), binding, blocked);
        if (result.toggle_pause)
            ++pauses;
        if (!result.consumed)
            ui->handle_event(event);
        settle();
        return result.consumed;
    }
};
}  // namespace

TEST_CASE("campaign shortcuts: a press owns both edges and repeats toggle only once") {
    CampaignShortcuts shortcuts;
    const auto down = shortcuts.handle_event(event::Key{scancode::space, true}, nullptr, "space", false);
    CHECK(down.consumed);
    CHECK(down.toggle_pause);
    for (const bool repeat : {false, true}) {
        const auto held =
            shortcuts.handle_event(event::Key{scancode::space, true, repeat}, nullptr, "space", false);
        CHECK(held.consumed);
        CHECK_FALSE(held.toggle_pause);
    }
    const auto up = shortcuts.handle_event(event::Key{scancode::space, false}, nullptr, "space", false);
    CHECK(up.consumed);
    CHECK_FALSE(up.toggle_pause);
    CHECK(shortcuts.handle_event(event::Key{scancode::space, true}, nullptr, "space", false).toggle_pause);
}

TEST_CASE("campaign shortcuts: modal transitions preserve the initial owner until release") {
    CampaignShortcuts shortcuts;
    CHECK_FALSE(shortcuts.handle_event(event::Key{scancode::space, true}, nullptr, "space", true).consumed);
    CHECK_FALSE(
        shortcuts.handle_event(event::Key{scancode::space, true, true}, nullptr, "space", false).consumed);
    CHECK_FALSE(shortcuts.handle_event(event::Key{scancode::space, false}, nullptr, "space", false).consumed);
    CHECK(shortcuts.handle_event(event::Key{scancode::space, true}, nullptr, "space", false).toggle_pause);
    CHECK(shortcuts.handle_event(event::Key{scancode::space, true, true}, nullptr, "space", true).consumed);
    CHECK(shortcuts.handle_event(event::Key{scancode::space, false}, nullptr, "space", true).consumed);
}

TEST_CASE("campaign shortcuts: lost focus cancels a held press without a phantom toggle") {
    CampaignShortcuts shortcuts;
    CHECK(shortcuts.handle_event(event::Key{scancode::space, true}, nullptr, "space", false).toggle_pause);
    CHECK_FALSE(shortcuts.handle_event(event::FocusChanged{false}, nullptr, "space", false).consumed);
    CHECK_FALSE(shortcuts.handle_event(event::FocusChanged{true}, nullptr, "space", false).consumed);
    const auto repeat =
        shortcuts.handle_event(event::Key{scancode::space, true, true}, nullptr, "space", false);
    CHECK(repeat.consumed);
    CHECK_FALSE(repeat.toggle_pause);
    CHECK(shortcuts.handle_event(event::Key{scancode::space, false}, nullptr, "space", false).consumed);
    CHECK(shortcuts.handle_event(event::Key{scancode::space, true}, nullptr, "space", false).toggle_pause);
}

TEST_CASE("campaign shortcuts: applied pause bindings use menu key ids and leave modified keys to UI") {
    CampaignShortcuts shortcuts;
    pat::ui::SettingsModel settings;
    pat::ui::rebind_key(settings, pat::ui::KeyAction::Pause, "m");
    const auto& binding = settings.keys[static_cast<std::size_t>(pat::ui::KeyAction::Pause)];
    CHECK_FALSE(shortcuts.handle_event(event::Key{scancode::space, true}, nullptr, binding, false).consumed);
    CHECK_FALSE(shortcuts.handle_event(event::Key{scancode::space, false}, nullptr, binding, false).consumed);
    constexpr int kM = 16;
    CHECK_FALSE(shortcuts.handle_event(event::Key{kM, true, false, event::mod::ctrl}, nullptr, binding, false)
                    .consumed);
    CHECK_FALSE(shortcuts.handle_event(event::Key{kM, false}, nullptr, binding, false).consumed);
    CHECK(shortcuts.handle_event(event::Key{kM, true}, nullptr, binding, false).toggle_pause);
    // Applying another binding while the old key is held must still swallow the old release.
    CHECK(shortcuts.handle_event(event::Key{kM, false}, nullptr, "f9", false).consumed);
    CHECK(shortcuts.handle_event(event::Key{66, true}, nullptr, "f9", false).toggle_pause);
}

TEST_CASE_FIXTURE(ShortcutFixture,
                  "campaign shortcuts: Space after a mouse click on Court never reopens Court") {
    click(el("nav-court"));
    REQUIRE(court_opens == 1);
    REQUIRE(ui->context()->GetFocusElement() == el("nav-court"));
    CHECK(dispatch(event::Key{scancode::space, true}));
    CHECK(dispatch(event::Key{scancode::space, true, true}));
    CHECK(dispatch(event::Key{scancode::space, false}));
    CHECK(pauses == 1);
    CHECK(court_opens == 1);
    CHECK(dispatch(event::Key{scancode::space, true}));
    CHECK(dispatch(event::Key{scancode::space, false}));
    CHECK(pauses == 2);
    CHECK(court_opens == 1);
    CHECK(dispatch(event::Key{scancode::space, true}));
    CHECK_FALSE(dispatch(event::FocusChanged{false}));
    CHECK_FALSE(dispatch(event::FocusChanged{true}));
    CHECK(dispatch(event::Key{scancode::space, false}));
    CHECK(pauses == 3);
    CHECK(court_opens == 1);
    // SDL can omit the old release while unfocused; the next physical down still starts a fresh press.
    CHECK(dispatch(event::Key{scancode::space, true}));
    CHECK_FALSE(dispatch(event::FocusChanged{false}));
    CHECK_FALSE(dispatch(event::FocusChanged{true}));
    CHECK(dispatch(event::Key{scancode::space, true}));
    CHECK(dispatch(event::Key{scancode::space, false}));
    CHECK(pauses == 5);
    CHECK(court_opens == 1);
}

TEST_CASE_FIXTURE(ShortcutFixture,
                  "campaign shortcuts: editable controls and Rml modal dialogs retain keyboard input") {
    auto* document = ui->context()->LoadDocumentFromMemory(R"(<rml><head><style>
body { font-family: "PT Sans Caption"; font-size: 15px; }
</style></head><body><input id="input"/><textarea id="textarea"></textarea>
<select id="select"><option>One</option></select>
<div id="editable" tabindex="0" contenteditable="true">Text</div>
<button id="button">Button</button></body></rml>)");
    REQUIRE(document != nullptr);
    document->Show();
    settle();
    for (const char* id : {"input", "textarea", "select", "editable"}) {
        INFO(id);
        REQUIRE(document->GetElementById(id)->Focus());
        CHECK_FALSE(dispatch(event::Key{scancode::space, true}));
        CHECK_FALSE(dispatch(event::Key{scancode::space, false}));
        CHECK(pauses == 0);
    }
    document->Show(Rml::ModalFlag::Modal);
    REQUIRE(document->GetElementById("button")->Focus());
    CHECK_FALSE(dispatch(event::Key{scancode::space, true}));
    CHECK_FALSE(dispatch(event::Key{scancode::space, false}));
    CHECK(pauses == 0);
    document->Hide();
    REQUIRE(el("nav-court")->Focus());
    blocked = true;  // Main/pause menus and blocking campaign sheets own the keys too.
    CHECK_FALSE(dispatch(event::Key{scancode::space, true}));
    CHECK_FALSE(dispatch(event::Key{scancode::space, false}));
    CHECK(pauses == 0);
}
