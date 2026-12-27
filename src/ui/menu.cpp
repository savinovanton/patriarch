#include "pat/ui/menu.hpp"

#include "pat/core/log.hpp"
#include "pat/ui/text.hpp"

#include <RmlUi/Core.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <span>
#include <utility>

#include "art_paths.hpp"

namespace pat::ui {

namespace {

constexpr const char* kModelName = "menu";

using loc::Arg;

// Layout numbers of the main menu, read from boards 01 and 02 of data/ui/layout/menu_boards.pd (design
// pixels).
constexpr int kPrimaryHeight = 68;
constexpr int kItemHeight = 54;
constexpr int kOverviewColumns = 4;
constexpr int kOverviewLeft = 40;
constexpr int kOverviewTop = 260;
constexpr int kOverviewPitchX = 470;
constexpr int kOverviewPitchY = 214;

// Cards of "Новая игра" (board 03): four cards in a grid of two, 510x236.
struct Place {
    int left;
    int top;
    int width;
};
constexpr std::array<Place, 4> kHousePlaces = {
    {{124, 340, 510}, {662, 340, 510}, {124, 600, 510}, {662, 600, 510}}};
constexpr std::array<Place, 5> kExpandedHousePlaces = {
    {{124, 340, 510}, {662, 340, 510}, {124, 516, 510}, {662, 516, 510}, {124, 692, 510}}};
// Cards of "Цель партии" (board 05): by the index of the goal.
constexpr std::array<Place, 5> kGoalPlaces = {
    {{128, 340, 506}, {666, 340, 506}, {128, 510, 506}, {666, 510, 506}, {128, 680, 1044}}};
constexpr int kProgressWidth = 1660;  // the track of the world screen
constexpr int kPreviewPercent = 68;   // what the overview shows for "Загрузка мира"

struct ItemRow {
    int index = 0;
    Rml::String id;
    Rml::String label;
    Rml::String note;
    Rml::String top;               // "521dp"
    Rml::String height;            // "68dp"
    Rml::String note_top = "0dp";  // relative to the item
    bool primary = false;
    bool enabled = true;
    bool note_save = false;  // the line under "Продолжить" is larger than the hint under a disabled entry
};

struct SaveRow {
    int index = 0;
    Rml::String name;
    Rml::String badge;
    Rml::String line1;
    Rml::String line2;
    Rml::String icon;
    bool ok = true;
};

struct SummaryRow {
    Rml::String house;
    Rml::String date;
    Rml::String kind;
    Rml::String head;
    Rml::String treasury;
};

struct HouseRow {
    int index = 0;
    Rml::String name;
    Rml::String line;
    Rml::String note;
    Rml::String badge;
    Rml::String icon;
    Rml::String left;
    Rml::String top;
    bool custom = false;  // the card "Основать свой род"
    bool compact = false;
};

struct HouseSummary {
    Rml::String name;
    Rml::String head;
    Rml::String head_line;
    Rml::String members;
    Rml::String treasury;
    Rml::String prestige;
    Rml::String prestige_label;
    Rml::String heir;
    Rml::String portrait = "none";  // decorator of the portrait
};

struct GoalRow {
    int index = 0;
    Rml::String title;
    Rml::String line;
    Rml::String icon;
    Rml::String left;
    Rml::String top;
    Rml::String width;
};

struct GoalSummary {
    Rml::String house;
    Rml::String head;
    Rml::String date;
    Rml::String goal;
    Rml::String mode;
    Rml::String treasury;
    Rml::String secondary;
    Rml::String difficulty;
    bool can_choose_secondary = false;
};

struct CustomFields {
    Rml::String surname;
    Rml::String house;
    Rml::String name;
    Rml::String patronymic;
    Rml::String motto;
    Rml::String look;
    Rml::String faith;
    Rml::String province;
    Rml::String family;
    bool solo = false;
};

struct CustomSummary {
    Rml::String line1;
    Rml::String line2;
    Rml::String motto;
    Rml::String portrait = "none";
};

struct WorldView {
    Rml::String title;
    Rml::String house_line;
    Rml::String stage0;
    Rml::String stage1;
    Rml::String stage2;
    Rml::String percent;
    Rml::String bar = "0dp";  // width of the progress value, "1129dp"
    Rml::String enter;
    int stage = 0;
    bool ready = false;
};

struct CardRow {
    int index = 0;
    Rml::String number;
    Rml::String title;
    Rml::String caption;
    Rml::String left;
    Rml::String top;
    Rml::String hint;
    bool enabled = true;
};

// ---- settings (part 3): the tabs, their rows and the lists the dropdowns walk through

enum class RowKind { Dropdown, Toggle, Slider, Key };

struct RowSpec {
    const char* id;  // `ui.menu.settings.row.<id>.title` and `.hint`
    RowKind kind;
};

constexpr int kSettingRows = 6;       // every tab has six rows (boards "МЕНЮ / Настройки / …")
constexpr int kSettingRowPitch = 85;  // the rows are 79 high with a divider between them
constexpr int kSliderWidth = 326;     // the track of a volume slider
constexpr int kSliderStep = 5;        // points per arrow press

constexpr std::array<const char*, kSettingsTabCount> kTabIds = {"video", "interface", "audio", "controls"};

constexpr std::array<std::array<RowSpec, kSettingRows>, kSettingsTabCount> kRowSpecs = {{
    {{{"resolution", RowKind::Dropdown},
      {"window", RowKind::Dropdown},
      {"quality", RowKind::Dropdown},
      {"shadows", RowKind::Dropdown},
      {"fps", RowKind::Dropdown},
      {"vsync", RowKind::Toggle}}},
    {{{"scale", RowKind::Dropdown},
      {"language", RowKind::Dropdown},
      {"text", RowKind::Dropdown},
      {"tooltips", RowKind::Dropdown},
      {"pause", RowKind::Toggle},
      {"motion", RowKind::Toggle}}},
    {{{"master", RowKind::Slider},
      {"music", RowKind::Slider},
      {"ambient", RowKind::Slider},
      {"interface", RowKind::Slider},
      {"device", RowKind::Dropdown},
      {"mute", RowKind::Toggle}}},
    {{{"key_pause", RowKind::Key},
      {"key_camera", RowKind::Key},
      {"key_zoom", RowKind::Key},
      {"key_select", RowKind::Key},
      {"key_back", RowKind::Key},
      {"key_map", RowKind::Key}}},
}};

constexpr std::array<std::array<int, 2>, 5> kResolutions = {
    {{1280, 720}, {1600, 900}, {1920, 1080}, {2560, 1440}, {3840, 2160}}};
constexpr std::array<int, 4> kFrameLimits = {30, 60, 120, 0};
constexpr std::array<int, 6> kUiScales = {80, 90, 100, 110, 125, 150};
constexpr std::array<const char*, 3> kWindowModes = {"borderless", "windowed", "fullscreen"};
constexpr std::array<const char*, 3> kQualities = {"low", "medium", "high"};
constexpr std::array<const char*, 4> kShadowLevels = {"off", "low", "medium", "high"};
constexpr std::array<const char*, 3> kTextSizes = {"small", "standard", "large"};
constexpr std::array<const char*, 3> kTooltipLevels = {"off", "contextual", "detailed"};

struct CatRow {
    int index = 0;
    Rml::String label;
    Rml::String top;  // "360dp"
};

struct SettingRow {
    int index = 0;
    Rml::String kind;  // "dropdown", "toggle", "slider", "key"
    Rml::String title;
    Rml::String hint;
    Rml::String value;          // the caption of the value ("1920 × 1080", "Вкл.", "80%", "Пробел")
    Rml::String top;            // relative to the content panel
    Rml::String fill = "0dp";   // slider: width of the filled part of the track
    Rml::String thumb = "0dp";  // slider: left of the thumb inside the control
    bool on = false;            // toggle
    bool dropdown = false;
    bool toggle = false;
    bool slider = false;
    bool key = false;
};

struct SettingsTexts {
    Rml::String save_line1;     // "Вы изменили настройки интерфейса."
    Rml::String rebind_action;  // "Пауза / продолжить"
    Rml::String rebind_line;    // "Текущее назначение: Пробел"
    Rml::String rebind_badge;   // "ПРОБЕЛ"
};

/// What a card of the overview page opens.
enum class CardTarget { MainFirst, MainSave, Load, LoadEmpty, NewGame, Custom, World, Settings, Soon };

struct CardSpec {
    const char* key;
    CardTarget target;
};

// The eight cards of the board "Обзор стартовых экранов": the ones whose screens do not exist yet are "Soon".
constexpr std::array<CardSpec, 8> kCards = {{
    {"first", CardTarget::MainFirst},
    {"continue", CardTarget::MainSave},
    {"new", CardTarget::NewGame},
    {"custom", CardTarget::Custom},
    {"saves", CardTarget::Load},
    {"empty", CardTarget::LoadEmpty},
    {"settings", CardTarget::Settings},
    {"world", CardTarget::World},
}};

std::string dp(int value) {
    return std::to_string(value) + "dp";
}

int step_index(int current, int delta, int count, bool wrap) {
    if (count <= 0) {
        return 0;
    }
    const int next = current + delta;
    return wrap ? ((next % count) + count) % count : std::clamp(next, 0, count - 1);
}

/// The value after `current` in `list` (`current` that is not in it counts as before the first one).
template <std::size_t N>
int step_list(const std::array<int, N>& list, int current, int delta, bool wrap) {
    int at = delta > 0 ? -1 : static_cast<int>(N);
    for (std::size_t i = 0; i < N; ++i) {
        if (list[i] == current) {
            at = static_cast<int>(i);
        }
    }
    return list[static_cast<std::size_t>(step_index(at, delta, static_cast<int>(N), wrap))];
}

/// The id of a key for the key bindings; empty for a key that cannot be bound.
std::string key_id(Rml::Input::KeyIdentifier key) {
    using K = Rml::Input::KeyIdentifier;
    const int k = static_cast<int>(key);
    if (k >= static_cast<int>(K::KI_A) && k <= static_cast<int>(K::KI_Z)) {
        return std::string(1, static_cast<char>('a' + (k - static_cast<int>(K::KI_A))));
    }
    if (k >= static_cast<int>(K::KI_0) && k <= static_cast<int>(K::KI_9)) {
        return std::string(1, static_cast<char>('0' + (k - static_cast<int>(K::KI_0))));
    }
    if (k >= static_cast<int>(K::KI_F1) && k <= static_cast<int>(K::KI_F12)) {
        return "f" + std::to_string(k - static_cast<int>(K::KI_F1) + 1);
    }
    switch (key) {
        case K::KI_SPACE:
            return "space";
        case K::KI_LEFT:
            return "left";
        case K::KI_RIGHT:
            return "right";
        case K::KI_UP:
            return "up";
        case K::KI_DOWN:
            return "down";
        case K::KI_HOME:
            return "home";
        case K::KI_END:
            return "end";
        case K::KI_PRIOR:
            return "pageup";
        case K::KI_NEXT:
            return "pagedown";
        case K::KI_INSERT:
            return "insert";
        case K::KI_DELETE:
            return "delete";
        case K::KI_BACK:
            return "backspace";
        default:
            return {};
    }
}

std::string ascii_upper(std::string text) {
    for (char& c : text) {
        if (c >= 'a' && c <= 'z') {
            c = static_cast<char>(c - 'a' + 'A');
        }
    }
    return text;
}

const char* screen_name(MenuScreen screen) {
    switch (screen) {
        case MenuScreen::Main:
            return "main";
        case MenuScreen::Load:
            return "load";
        case MenuScreen::Overview:
            return "overview";
        case MenuScreen::NewGame:
            return "newgame";
        case MenuScreen::Custom:
            return "custom";
        case MenuScreen::Goal:
            return "goal";
        case MenuScreen::World:
            return "world";
        case MenuScreen::Settings:
            return "settings";
    }
    return "main";
}

const char* dialog_name(MenuDialog dialog) {
    switch (dialog) {
        case MenuDialog::None:
            return "";
        case MenuDialog::Exit:
            return "exit";
        case MenuDialog::SaveUnavailable:
            return "unavailable";
        case MenuDialog::SaveChanges:
            return "save";
        case MenuDialog::ResetDefaults:
            return "reset";
        case MenuDialog::Rebind:
            return "rebind";
        case MenuDialog::StartRegion:
            return "region";
    }
    return "";
}

}  // namespace

// ---- settings model --------------------------------------------------------------------------

bool settings_differ(const SettingsModel& a, const SettingsModel& b, SettingsTab tab) {
    switch (tab) {
        case SettingsTab::Video:
            return a.width != b.width || a.height != b.height || a.window_mode != b.window_mode ||
                   a.map_quality != b.map_quality || a.shadows != b.shadows ||
                   a.frame_limit != b.frame_limit || a.vsync != b.vsync;
        case SettingsTab::Interface:
            return a.ui_scale != b.ui_scale || a.language != b.language || a.text_size != b.text_size ||
                   a.tooltips != b.tooltips || a.pause_on_events != b.pause_on_events ||
                   a.reduce_motion != b.reduce_motion || a.autosave_interval_min != b.autosave_interval_min ||
                   a.autosave_on_exit != b.autosave_on_exit;
        case SettingsTab::Audio:
            return a.master_volume != b.master_volume || a.music_volume != b.music_volume ||
                   a.ambient_volume != b.ambient_volume || a.interface_volume != b.interface_volume ||
                   a.output_device != b.output_device || a.mute_unfocused != b.mute_unfocused;
        case SettingsTab::Controls:
            return a.keys != b.keys;
    }
    return false;
}

void reset_settings_tab(SettingsModel& model, SettingsTab tab) {
    const SettingsModel defaults;
    switch (tab) {
        case SettingsTab::Video:
            model.width = defaults.width;
            model.height = defaults.height;
            model.window_mode = defaults.window_mode;
            model.map_quality = defaults.map_quality;
            model.shadows = defaults.shadows;
            model.frame_limit = defaults.frame_limit;
            model.vsync = defaults.vsync;
            break;
        case SettingsTab::Interface:
            model.ui_scale = defaults.ui_scale;
            model.language = defaults.language;
            model.text_size = defaults.text_size;
            model.tooltips = defaults.tooltips;
            model.pause_on_events = defaults.pause_on_events;
            model.reduce_motion = defaults.reduce_motion;
            model.autosave_interval_min = defaults.autosave_interval_min;
            model.autosave_on_exit = defaults.autosave_on_exit;
            break;
        case SettingsTab::Audio:
            model.master_volume = defaults.master_volume;
            model.music_volume = defaults.music_volume;
            model.ambient_volume = defaults.ambient_volume;
            model.interface_volume = defaults.interface_volume;
            model.output_device = defaults.output_device;
            model.mute_unfocused = defaults.mute_unfocused;
            break;
        case SettingsTab::Controls:
            model.keys = defaults.keys;
            break;
    }
}

void rebind_key(SettingsModel& model, KeyAction action, const std::string& key) {
    const auto index = static_cast<std::size_t>(action);
    if (index >= model.keys.size()) {
        return;
    }
    for (std::size_t i = 0; i < model.keys.size(); ++i) {
        if (i != index && model.keys[i] == key) {
            model.keys[i] = model.keys[index];
        }
    }
    model.keys[index] = key;
}

// ---- navigator -------------------------------------------------------------------------------

void MenuNavigator::reset(MenuScreen root) {
    stack_.assign(1, root);
    dialog_ = MenuDialog::None;
}

void MenuNavigator::push(MenuScreen screen) {
    if (stack_.back() != screen) {
        stack_.push_back(screen);
    }
}

bool MenuNavigator::pop() {
    if (stack_.size() <= 1) {
        return false;
    }
    stack_.pop_back();
    return true;
}

MenuBack MenuNavigator::back() {
    if (dialog_ != MenuDialog::None) {
        dialog_ = MenuDialog::None;
        return MenuBack::ClosedDialog;
    }
    if (pop()) {
        return MenuBack::WentBack;
    }
    if (top() == MenuScreen::Main) {
        dialog_ = MenuDialog::Exit;
        return MenuBack::AskedExit;
    }
    return MenuBack::Nothing;
}

const MenuSave* MenuSnapshot::latest_compatible() const {
    const auto it = std::ranges::find_if(saves, &MenuSave::can_load);
    return it == saves.end() ? nullptr : &*it;
}

// ---- placeholder data ------------------------------------------------------------------------

MenuSnapshot make_placeholder_menu(const loc::Localizer& loc) {
    MenuSave base;
    base.house = loc.format("ui.menu.placeholder.house");
    base.house_gen = loc.format("ui.menu.placeholder.house_gen");
    base.date = loc.format("ui.menu.placeholder.date");
    base.season = loc.format("ui.menu.placeholder.season");
    base.head = loc.format("ui.menu.placeholder.head");
    base.treasury = loc.format("ui.menu.placeholder.treasury");

    MenuSnapshot snapshot;
    snapshot.placeholder = true;
    MenuSave autosave = base;
    autosave.id = "autosave";
    autosave.kind = MenuSaveKind::Auto;
    MenuSave manual = base;
    manual.id = "manual-1";
    manual.kind = MenuSaveKind::Manual;
    manual.name = loc.format("ui.menu.placeholder.manual_name");
    MenuSave newer = base;
    newer.id = "newer";
    newer.kind = MenuSaveKind::Manual;
    newer.name = loc.format("ui.menu.placeholder.newer_name");
    newer.compatible = false;
    snapshot.saves = {autosave, manual, newer};
    return snapshot;
}

MenuNewGame make_placeholder_new_game(const loc::Localizer& loc) {
    struct HouseSpec {
        const char* id;
        const char* icon;
        int age;
        int members;
        const char* portrait;
    };
    constexpr std::array<HouseSpec, 3> specs = {
        {{"golitsyn", "shield", 47, 12, "portrait_head_of_dynasty.jpg"},
         {"sheremetev", "crown", 52, 9, "portrait_head_of_dynasty.jpg"},
         {"dolgorukov", "dynasty", 44, 14, "portrait_head_of_dynasty.jpg"}}};
    const auto key = [&](const char* id, const char* field) {
        return loc.format(std::string("ui.menu.placeholder.house.") + id + "." + field);
    };
    MenuNewGame data;
    data.placeholder = true;
    for (const HouseSpec& s : specs) {
        MenuHouse house;
        house.id = s.id;
        house.name = key(s.id, "name");
        house.name_gen = key(s.id, "name_gen");
        house.line = key(s.id, "line");
        house.badge = key(s.id, "badge");
        house.icon = s.icon;
        house.region = key(s.id, "region");
        house.head = key(s.id, "head");
        house.head_age = s.age;
        house.members = s.members;
        house.treasury = key(s.id, "treasury");
        house.prestige = key(s.id, "prestige");
        house.heir = key(s.id, "heir");
        house.portrait = s.portrait;
        data.houses.push_back(std::move(house));
    }
    constexpr std::array<std::array<const char*, 2>, 5> goals = {{{"survive", "shield"},
                                                                  {"office", "crown"},
                                                                  {"dynasty", "dynasty"},
                                                                  {"throne", "sword"},
                                                                  {"sandbox", "globe"}}};
    for (const auto& g : goals) {
        MenuGoal goal;
        goal.id = g[0];
        goal.icon = g[1];
        goal.title = loc.format(std::string("ui.menu.goal.") + g[0] + ".title");
        goal.line = loc.format(std::string("ui.menu.goal.") + g[0] + ".line");
        data.goals.push_back(std::move(goal));
    }
    data.default_goal = 2;  // "Величие рода"
    data.start_date = loc.format("ui.menu.placeholder.start_date");
    data.custom_defaults.surname = loc.format("ui.menu.placeholder.custom.surname");
    data.custom_defaults.house_name = loc.format("ui.menu.placeholder.custom.house");
    data.custom_defaults.name = loc.format("ui.menu.placeholder.custom.name");
    data.custom_defaults.patronymic = loc.format("ui.menu.placeholder.custom.patronymic");
    data.custom_defaults.motto = loc.format("ui.menu.placeholder.custom.motto");
    data.looks = {loc.format("ui.menu.placeholder.custom.look_a"),
                  loc.format("ui.menu.placeholder.custom.look_b")};
    data.faiths = {loc.format("ui.menu.placeholder.custom.faith_a"),
                   loc.format("ui.menu.placeholder.custom.faith_b")};
    data.custom_treasury = loc.format("ui.menu.placeholder.custom.treasury");
    data.custom_portrait = "portrait_ivan_golitsyn.jpg";
    return data;
}

// ---- window ----------------------------------------------------------------------------------

struct MenuWindow::Impl {
    engine::UiContext* ui = nullptr;
    const loc::Localizer* loc = nullptr;
    Rml::DataModelHandle handle;
    std::string source_url;
    MenuSnapshot snapshot;
    std::optional<MenuSnapshot> preview;  // the overview shows a screen with other data than the real ones
    MenuActions actions;
    MenuNavigator nav;
    bool visible = false;
    std::string pending_focus;

    // ---- bound variables (names are used by the document)
    int rev = 0;
    Rml::String screen = "main";
    Rml::String dialog;
    Rml::String icons;
    Rml::String decor;
    Rml::String art_deco;
    bool show_preview = false;
    Rml::String unavailable_message;
    Rml::String start_error;
    std::string restore_id;
    Rml::String lead;
    bool show_hint = false;
    std::vector<ItemRow> items;
    int sel = 0;
    Rml::String page_caption;
    Rml::String page_title;
    Rml::String page_subtitle;
    Rml::String chapter_deco;
    Rml::String chapter_initial;
    bool has_saves = false;
    std::vector<SaveRow> saves;
    int sel_save = 0;
    bool has_sel = false;
    SummaryRow sum;
    std::vector<CardRow> cards;

    // ---- new game, own house, goal, world (part 2)
    MenuNewGame ng;
    MenuCustomHouse cust;
    bool campaign = false;
    int sel_secondary = -1;
    int sel_house = 0;
    int sel_goal = 0;
    bool goal_custom = false;  // the goal screen is about the own house
    MenuWorldKind world_kind = MenuWorldKind::NewGame;
    int percent = 0;
    int stage = 0;
    bool world_preview = false;  // the overview shows the world screen: no callbacks
    std::string world_house;     // "Род Голицыных · 1 января 1703"
    bool paged = false;          // the page frame (panel, title, back button) is shown
    Rml::String back_label;
    Rml::String next_label;
    Rml::String next_icon;
    bool next_ok = true;
    bool cust_ok = true;
    Rml::String cust_error;
    Rml::String chosen;
    Rml::String art_dir;
    bool has_house = false;
    std::vector<HouseRow> houses;
    Rml::String region_title;
    Rml::String founder_districts;
    HouseSummary hs;
    std::vector<GoalRow> goals;
    GoalSummary gs;
    CustomFields cf;
    CustomSummary cs;
    WorldView wv;

    // ---- settings (part 3)
    SettingsModel applied;  // what the host applies now
    SettingsModel edit;     // what the screen shows
    SettingsTab tab = SettingsTab::Video;
    bool set_saved = false;  // "Изменения применены"
    std::size_t rebind_action = 0;
    std::string rebind_id;       // the key the open dialog would assign
    std::string settings_focus;  // the control that takes the focus when the screen is rebuilt
    int sel_tab = 0;
    bool set_dirty = false;
    Rml::String set_msg;
    std::vector<CatRow> cats;
    std::vector<SettingRow> rows;
    SettingsTexts sd;
    bool set_show =
        false;  // the line next to "Применить" ("Есть неприменённые изменения" / "Изменения применены")
    int drag_row = -1;  // the slider the mouse is dragging, or -1

    /// The keys of the menu. Heard in the capture phase on the document, so that Esc also works while a text
    /// input (which keeps the keys it uses) holds the focus.
    struct KeyListener : Rml::EventListener {
        Impl* owner = nullptr;
        void ProcessEvent(Rml::Event& ev) override { owner->handle_key(ev); }
    } key_listener;

    /// The mouse on the sliders of "Звук": a press sets the value, a drag follows the pointer.
    struct DragListener : Rml::EventListener {
        Impl* owner = nullptr;
        void ProcessEvent(Rml::Event& ev) override { owner->handle_drag(ev); }
    } drag_listener;

    void handle_key(Rml::Event& ev) {
        const auto key = static_cast<Rml::Input::KeyIdentifier>(
            ev.GetParameter<int>("key_identifier", static_cast<int>(Rml::Input::KI_UNKNOWN)));
        if (nav.dialog() == MenuDialog::Rebind && key != Rml::Input::KI_ESCAPE) {
            // Every key but the three that run the dialog (Esc cancels, Tab and Enter work its buttons) is
            // the new binding.
            if (key != Rml::Input::KI_TAB && key != Rml::Input::KI_RETURN &&
                key != Rml::Input::KI_NUMPADENTER) {
                capture(key_id(key));
                ev.StopPropagation();
            }
            return;
        }
        if (key == Rml::Input::KI_ESCAPE) {
            if (do_back() != MenuBack::Nothing) {
                ev.StopPropagation();
            }
        } else if ((key == Rml::Input::KI_UP || key == Rml::Input::KI_DOWN || key == Rml::Input::KI_LEFT ||
                    key == Rml::Input::KI_RIGHT) &&
                   nav.dialog() == MenuDialog::None && nav.top() == MenuScreen::Settings) {
            if (do_settings_key(key)) {
                ev.StopPropagation();
            }
        } else if ((key == Rml::Input::KI_UP || key == Rml::Input::KI_DOWN || key == Rml::Input::KI_LEFT ||
                    key == Rml::Input::KI_RIGHT) &&
                   nav.dialog() == MenuDialog::None &&
                   (nav.top() == MenuScreen::NewGame || nav.top() == MenuScreen::Goal)) {
            do_grid(key);
            ev.StopPropagation();
        } else if ((key == Rml::Input::KI_UP || key == Rml::Input::KI_DOWN) &&
                   nav.dialog() == MenuDialog::None &&
                   (nav.top() == MenuScreen::Main || nav.top() == MenuScreen::Load)) {
            do_move(key == Rml::Input::KI_UP ? -1 : 1);
            ev.StopPropagation();
        }
    }

    [[nodiscard]] const MenuSnapshot& data() const { return preview ? *preview : snapshot; }

    [[nodiscard]] Rml::ElementDocument* find_document() const {
        Rml::Context* ctx = ui->context();
        for (int i = 0; i < ctx->GetNumDocuments(); ++i) {
            Rml::ElementDocument* doc = ctx->GetDocument(i);
            if (doc != nullptr && doc->GetSourceURL() == source_url) {
                return doc;
            }
        }
        return nullptr;
    }

    [[nodiscard]] std::string text(std::string_view key, std::initializer_list<Arg> args = {}) const {
        return loc->format(key, args);
    }

    [[nodiscard]] std::string kind_label(MenuSaveKind kind) const {
        switch (kind) {
            case MenuSaveKind::Auto:
                return text("ui.menu.kind.auto");
            case MenuSaveKind::Manual:
                return text("ui.menu.kind.manual");
            case MenuSaveKind::Quick:
                return text("ui.menu.kind.quick");
            case MenuSaveKind::AutoExit:
                return text("ui.menu.kind.autoexit");
        }
        return {};
    }

    [[nodiscard]] std::string save_name(const MenuSave& save) const {
        return save.name.empty() ? kind_label(save.kind) : save.name;
    }

    [[nodiscard]] bool has_save_house(const MenuSave& save) const {
        return !save.house_gen.empty() && save.house_gen != text("ui.menu.load.unknown");
    }

    [[nodiscard]] std::string save_house(const MenuSave& save) const {
        return has_save_house(save) ? save.house : save_name(save);
    }

    [[nodiscard]] std::string unavailable_reason(const MenuSave& save) const {
        if (save.corrupt) {
            return text("ui.menu.load.corrupt");
        }
        return text(save.foreign_content ? "ui.menu.load.foreign" : "ui.menu.load.newer");
    }

    void show_unavailable(std::string message) {
        unavailable_message = std::move(message);
        handle.DirtyVariable("unavailable_message");
        nav.open_dialog(MenuDialog::SaveUnavailable);
        changed();
    }

    void call(const std::function<void()>& action, const char* what) const {
        if (action) {
            action();
        } else {
            PAT_LOG_INFO("menu", "{}: no handler yet (stub)", what);
        }
    }

    void open_social(std::string_view id) const {
        if (!visible || nav.top() != MenuScreen::Main || nav.dialog() != MenuDialog::None ||
            !actions.open_url) {
            return;
        }
        constexpr std::pair<std::string_view, const char*> links[] = {
            {"telegram", "https://t.me/patriarch_game"},
            {"vk", "https://vk.com/patriarch_game"},
            {"youtube", "https://www.youtube.com/@savinovgames"},
            {"instagram", "https://instagram.com/savinovgames"},
            {"website", "https://savinov.games/"},
        };
        for (const auto& [key, url] : links) {
            if (id == key) {
                actions.open_url(url);
                return;
            }
        }
    }

    // ---- building the rows

    void build_items() {
        struct Spec {
            const char* id;
            int top;
            int height;
        };
        const MenuSnapshot& d = data();
        const MenuSave* newest = d.latest_compatible();
        std::vector<Spec> specs;
        if (newest) {
            specs = {{"continue", 437, kPrimaryHeight},
                     {"new", 578, kItemHeight},
                     {"load", 650, kItemHeight},
                     {"settings", 722, kItemHeight},
                     {"exit", 794, kItemHeight}};
        } else {
            specs = {{"new", 521, kPrimaryHeight},
                     {"load", 616, kItemHeight},
                     {"settings", 726, kItemHeight},
                     {"exit", 798, kItemHeight}};
        }
        items.clear();
        for (const Spec& s : specs) {
            ItemRow row;
            row.index = static_cast<int>(items.size());
            row.id = s.id;
            row.label = text(std::string("ui.menu.item.") + s.id);
            row.top = dp(s.top);
            row.height = dp(s.height);
            row.primary = s.height == kPrimaryHeight;
            const std::string id = s.id;
            if (id == "continue" && newest) {
                row.note = text("ui.menu.continue.line",
                                {Arg("house", save_house(*newest)),
                                 Arg("date", newest->date),
                                 Arg("kind", kind_label(newest->kind))});
                row.note_top = dp(84);
                row.note_save = true;
            } else if (id == "load" && d.saves.empty()) {
                row.enabled = false;
                row.note = text("ui.menu.item.no_saves");
                row.note_top = dp(61);
            }
            items.push_back(std::move(row));
        }
        if (sel < 0 || sel >= static_cast<int>(items.size()) ||
            !items[static_cast<std::size_t>(sel)].enabled) {
            sel = 0;
        }
        lead = text(newest ? "ui.menu.main.lead.save" : "ui.menu.main.lead.first");
        show_hint = d.saves.empty();
    }

    void build_saves() {
        const MenuSnapshot& d = data();
        show_preview = d.placeholder;
        saves.clear();
        for (const MenuSave& s : d.saves) {
            SaveRow row;
            row.index = static_cast<int>(saves.size());
            row.ok = s.can_load();
            row.name = save_name(s);
            const bool automatic = s.kind == MenuSaveKind::Auto || s.kind == MenuSaveKind::AutoExit;
            row.icon = icons + (automatic ? "/scroll" : "/quill") + (row.ok ? "@green.svg" : "@muted.svg");
            row.badge = text(row.ok ? "ui.menu.load.compatible" : "ui.menu.load.blocked");
            if (row.ok) {
                row.line1 = text("ui.menu.load.row", {Arg("house", save_house(s)), Arg("date", s.date)});
                row.line2 = row.index == 0 && s.kind == MenuSaveKind::Auto ? text("ui.menu.load.last")
                                                                           : kind_label(s.kind);
            } else {
                row.line1 = unavailable_reason(s);
                row.line2 =
                    s.corrupt || s.foreign_content ? kind_label(s.kind) : text("ui.menu.load.unavailable");
            }
            saves.push_back(std::move(row));
        }
        has_saves = !saves.empty();
        if (sel_save < 0 || sel_save >= static_cast<int>(saves.size())) {
            sel_save = 0;
        }
        build_summary();
    }

    void build_summary() {
        const MenuSnapshot& d = data();
        has_sel = sel_save >= 0 && static_cast<std::size_t>(sel_save) < d.saves.size();
        if (!has_sel) {
            sum = {};
            return;
        }
        const MenuSave& s = d.saves[static_cast<std::size_t>(sel_save)];
        sum.house = !has_save_house(s) ? save_name(s)
                                       : text("ui.menu.load.summary.house", {Arg("house", s.house_gen)});
        sum.date = text("ui.menu.load.summary.date", {Arg("date", s.date), Arg("season", s.season)});
        sum.kind = kind_label(s.kind);
        sum.head = s.head;
        sum.treasury = s.treasury;
    }

    void build_page() {
        const bool empty = data().saves.empty();
        paged = nav.top() != MenuScreen::Main && nav.top() != MenuScreen::Overview &&
                nav.top() != MenuScreen::World;
        back_label = text("ui.menu.button.main");
        switch (nav.top()) {
            case MenuScreen::NewGame:
                page_caption = text("ui.menu.newgame.caption");
                page_title = text("ui.menu.newgame.title");
                page_subtitle = ng.scenario_only
                                    ? text("ui.alpha.menu.subtitle", {Arg("date", ng.start_date)})
                                    : text("ui.menu.newgame.subtitle");
                break;
            case MenuScreen::Custom:
                page_caption = text("ui.menu.custom.caption");
                page_title = text("ui.menu.custom.title");
                page_subtitle = text("ui.menu.custom.subtitle");
                back_label = text("ui.menu.button.to_houses");
                break;
            case MenuScreen::Goal:
                page_caption = text("ui.menu.goal.caption");
                page_title = text("ui.menu.goal.title");
                page_subtitle = text("ui.menu.goal.subtitle");
                back_label = text("ui.menu.button.back");
                break;
            case MenuScreen::World:
                page_caption =
                    text(wv.ready ? "ui.menu.world.caption.ready" : "ui.menu.world.caption.prepare");
                break;
            case MenuScreen::Settings:
                page_caption = text("ui.menu.settings.caption");
                page_title = text("ui.menu.settings.title");
                page_subtitle = settings_subtitle();
                break;
            default:
                page_caption = text(empty ? "ui.menu.load.caption.empty" : "ui.menu.load.caption");
                page_title = text(empty ? "ui.menu.load.title.empty" : "ui.menu.load.title");
                page_subtitle = text(empty ? "ui.menu.load.subtitle.empty" : "ui.menu.load.subtitle");
                break;
        }
        const bool start =
            nav.top() == MenuScreen::Goal || (nav.top() == MenuScreen::NewGame && ng.scenario_only);
        next_label = text(start ? "ui.menu.button.start" : "ui.menu.button.next_goal");
        next_icon = icons + (start ? "/play@gold.svg" : "/chevron@gold.svg");
        chosen = text("ui.menu.newgame.chosen");
        update_next();
        update_chapter_art();
    }

    void update_next() {
        switch (nav.top()) {
            case MenuScreen::NewGame:
                next_ok = has_house && (!ng.scenario_only || static_cast<bool>(actions.start_scenario));
                break;
            case MenuScreen::Custom:
                next_ok = cust_ok;
                break;
            case MenuScreen::Goal:
                next_ok = !goals.empty();
                break;
            default:
                next_ok = true;
                break;
        }
    }

    // ---- new game, own house, goal, world

    [[nodiscard]] std::span<const Place> house_places() const {
        if (campaign && ng.houses.size() >= kHousePlaces.size()) {
            return kExpandedHousePlaces;
        }
        return kHousePlaces;
    }

    [[nodiscard]] std::size_t house_count() const {
        return std::min(ng.houses.size(), house_places().size() - (ng.scenario_only ? 0u : 1u));
    }
    [[nodiscard]] std::size_t goal_count() const { return std::min(ng.goals.size(), kGoalPlaces.size()); }
    [[nodiscard]] const MenuHouse* house_at(int index) const {
        if (index < 0 || static_cast<std::size_t>(index) >= house_count()) {
            return nullptr;
        }
        return &ng.houses[static_cast<std::size_t>(index)];
    }

    [[nodiscard]] std::string art_image(const std::string& file) const {
        return "image(" + art_dir + "/" + file + " cover)";
    }

    void update_chapter_art() {
        if (!paged) {
            return;
        }
        const MenuScreen page = nav.top();
        const bool custom = page == MenuScreen::Custom || (page == MenuScreen::Goal && goal_custom);
        // The dynastic-legacy goal uses the archive header. Other goals use the estate header.
        const bool estate_goal = page == MenuScreen::Goal && sel_goal >= 0 &&
                                 static_cast<std::size_t>(sel_goal) < goal_count() &&
                                 goal_type(sel_goal) != (campaign ? "score" : "dynasty");
        chapter_deco =
            art_image(custom || page == MenuScreen::NewGame || estate_goal ? "chapter_estate.jpg"
                                                                           : "chapter_archive.jpg");

        std::string_view house_name;
        if (custom) {
            house_name = cust.house_name.empty() ? cust.surname : cust.house_name;
        } else if (page == MenuScreen::Load && has_sel) {
            const MenuSave& save = data().saves[static_cast<std::size_t>(sel_save)];
            if (has_save_house(save)) {
                house_name = save.house;
            }
        } else if (page == MenuScreen::NewGame || page == MenuScreen::Goal) {
            if (const MenuHouse* house = house_at(sel_house)) {
                house_name = house->name;
            }
        }
        chapter_initial = house_initial(house_name);
        if (chapter_initial.empty()) {
            chapter_initial = text("ui.menu.brand.monogram");
        }
        handle.DirtyVariable("chapter_deco");
        handle.DirtyVariable("chapter_initial");
    }

    void build_region() {
        region_title.clear();
        founder_districts.clear();
        if (!campaign || ng.start_region.empty() || ng.districts.empty())
            return;
        region_title =
            text("ui.menu.campaign.region.title",
                 {Arg("region", ng.start_region), Arg("n", static_cast<int>(ng.districts.size()))});
        for (const auto& province : ng.provinces) {
            if (!founder_districts.empty())
                founder_districts += " · ";
            founder_districts += province.label;
        }
    }

    void build_houses() {
        build_region();
        houses.clear();
        const auto places = house_places();
        const bool compact = places.size() > kHousePlaces.size();
        const std::size_t count = house_count();
        for (std::size_t i = 0; i < count; ++i) {
            const MenuHouse& h = ng.houses[i];
            HouseRow row;
            row.index = static_cast<int>(i);
            row.name = h.name;
            row.line = h.line;
            row.note = h.region;
            row.badge = h.badge;
            row.icon = icons + "/" + h.icon + "@green.svg";
            row.left = dp(places[i].left);
            row.top = dp(places[i].top);
            row.compact = compact;
            houses.push_back(std::move(row));
        }
        if (!ng.scenario_only) {
            HouseRow custom;
            custom.index = static_cast<int>(count);
            custom.name = text("ui.menu.newgame.custom.name");
            custom.line = text("ui.menu.newgame.custom.line");
            custom.note = text("ui.menu.newgame.custom.note");
            custom.badge = text("ui.menu.newgame.custom.badge");
            custom.icon = icons + "/quill@green.svg";
            custom.left = dp(places[count].left);
            custom.top = dp(places[count].top);
            custom.custom = true;
            custom.compact = compact;
            houses.push_back(std::move(custom));
        }
        has_house = count > 0;
        if (!has_house) {
            sel_house = -1;
        } else if (sel_house < 0 || static_cast<std::size_t>(sel_house) >= count) {
            sel_house = 0;
        }
        build_house_summary();
    }

    void build_house_summary() {
        const MenuHouse* h = house_at(sel_house);
        if (h == nullptr) {
            hs = {};
            return;
        }
        hs.name = text("ui.menu.newgame.house", {Arg("house", h->name_gen)});
        hs.head = h->head;
        hs.head_line =
            text("ui.menu.newgame.head_line", {Arg("age", text("ui.age.years", {Arg("n", h->head_age)}))});
        hs.members = text("ui.menu.newgame.members", {Arg("n", h->members)});
        hs.treasury = h->treasury;
        hs.prestige = h->prestige;
        hs.prestige_label = text(ng.scenario_only ? "ui.alpha.menu.honor" : "ui.menu.newgame.sum.prestige");
        hs.heir = h->heir;
        hs.portrait = h->portrait.empty() ? "none" : art_image(h->portrait);
    }

    void build_goals() {
        goals.clear();
        const std::size_t count = goal_count();
        for (std::size_t i = 0; i < count; ++i) {
            GoalRow row;
            row.index = static_cast<int>(i);
            row.title = ng.goals[i].title;
            row.line = ng.goals[i].line;
            row.icon = icons + "/" + ng.goals[i].icon + "@green.svg";
            row.left = dp(kGoalPlaces[i].left);
            row.top = dp(kGoalPlaces[i].top);
            row.width = dp(kGoalPlaces[i].width);
            goals.push_back(std::move(row));
        }
        if (sel_goal < 0 || static_cast<std::size_t>(sel_goal) >= count) {
            sel_goal = count == 0 ? -1 : static_cast<int>(std::min(ng.default_goal, count - 1));
        }
        build_goal_summary();
    }

    [[nodiscard]] std::string_view goal_type(int index) const {
        if (index < 0 || static_cast<std::size_t>(index) >= goal_count()) {
            return {};
        }
        const auto& goal = ng.goals[static_cast<std::size_t>(index)];
        return goal.type.empty() ? goal.id : goal.type;
    }

    [[nodiscard]] bool can_set_secondary(int index) const {
        const auto primary = goal_type(sel_goal);
        const auto candidate = goal_type(index);
        return campaign && !primary.empty() && primary != "sandbox" && !candidate.empty() &&
               candidate != primary && candidate != "sandbox";
    }

    [[nodiscard]] static std::string option(const std::vector<std::string>& choices, int index) {
        return index >= 0 && static_cast<std::size_t>(index) < choices.size()
                   ? choices[static_cast<std::size_t>(index)]
                   : std::string();
    }

    [[nodiscard]] static std::string choice_label(const std::vector<MenuChoice>& choices,
                                                  const std::string& id) {
        const auto selected = std::ranges::find(choices, id, &MenuChoice::id);
        return selected != choices.end() ? selected->label : std::string();
    }

    [[nodiscard]] std::string founder_name() const {
        const auto name = campaign ? choice_label(ng.founder_names, cust.name) : cust.name;
        const auto patronymic = campaign ? choice_label(ng.patronymics, cust.patronymic) : cust.patronymic;
        return patronymic.empty() ? name : name + " " + patronymic;
    }

    void build_goal_summary() {
        gs = {};
        gs.date = ng.start_date;
        gs.mode = text("ui.menu.goal.mode");
        if (sel_goal >= 0 && static_cast<std::size_t>(sel_goal) < goal_count()) {
            gs.goal = ng.goals[static_cast<std::size_t>(sel_goal)].title;
        }
        if (campaign) {
            if (!can_set_secondary(sel_secondary)) {
                sel_secondary = -1;
            }
            for (const auto& goal : goals) {
                gs.can_choose_secondary |= can_set_secondary(goal.index);
            }
            gs.secondary = sel_secondary < 0 ? text("ui.menu.campaign.goal.no_secondary")
                                             : ng.goals[static_cast<std::size_t>(sel_secondary)].title;
            gs.difficulty = option(ng.difficulties, static_cast<int>(ng.ai_difficulty) - 1);
        }
        if (goal_custom) {
            gs.house = text("ui.menu.newgame.house", {Arg("house", cust.house_name)});
            const auto founder = campaign ? founder_name() : cust.name;
            gs.head = text("ui.menu.goal.founder", {Arg("name", founder + " " + cust.surname)});
            gs.treasury = ng.custom_treasury;
        } else if (const MenuHouse* h = house_at(sel_house)) {
            gs.house = text("ui.menu.newgame.house", {Arg("house", h->name_gen)});
            gs.head = text("ui.menu.goal.head", {Arg("name", h->head)});
            gs.treasury = h->treasury;
        }
    }

    void build_custom() {
        cf.surname = cust.surname;
        cf.house = cust.house_name;
        cf.name = campaign ? choice_label(ng.founder_names, cust.name) : cust.name;
        cf.patronymic = campaign ? choice_label(ng.patronymics, cust.patronymic) : cust.patronymic;
        cf.motto = cust.motto;
        cf.look = option(ng.looks, cust.look);
        cf.faith = option(ng.faiths, cust.faith);
        cf.province = choice_label(ng.provinces, cust.province);
        cf.family = option(ng.families, cust.family);
        cf.solo = campaign && !ng.families.empty() && cust.family == 0;
        build_custom_summary();
    }

    void build_custom_summary() {
        cs.line1 = founder_name();
        cs.line2 = cust.surname;
        cs.motto = text("ui.menu.custom.motto", {Arg("motto", cust.motto)});
        cs.portrait = art_image(ng.custom_portrait);
        if (campaign && actions.validate_custom) {
            cust_error = actions.validate_custom(cust);
        } else {
            const bool required = !cust.surname.empty() && !cust.house_name.empty() && !cust.name.empty();
            cust_error = required ? Rml::String() : text("ui.menu.custom.reason");
        }
        cust_ok = cust_error.empty();
    }

    [[nodiscard]] std::string default_house_line() const {
        if (const MenuHouse* h = house_at(sel_house)) {
            return text("ui.menu.world.house", {Arg("house", h->name_gen), Arg("date", ng.start_date)});
        }
        return {};
    }

    void build_world() {
        const bool restore = world_kind == MenuWorldKind::Restore;
        const char* kind = restore ? "restore" : "new";
        wv.ready = percent >= 100;
        wv.stage = std::clamp(stage, 0, 2);
        wv.title = text(wv.ready ? (restore ? "ui.menu.world.ready.restore" : "ui.menu.world.ready.new")
                                 : (restore ? "ui.menu.world.title.restore" : "ui.menu.world.title.new"));
        wv.house_line = world_house.empty() ? default_house_line() : world_house;
        wv.stage0 = text(std::string("ui.menu.world.stage.") + kind + ".s0");
        wv.stage1 = text(std::string("ui.menu.world.stage.") + kind + ".s1");
        wv.stage2 = text(std::string("ui.menu.world.stage.") + kind + ".s2");
        wv.percent = text("ui.menu.world.percent", {Arg("n", percent)});
        wv.bar = dp((kProgressWidth * std::clamp(percent, 0, 100) + 50) / 100);
        wv.enter = text(restore ? "ui.menu.world.enter.restore" : "ui.menu.world.enter.new");
        page_caption = text(wv.ready ? "ui.menu.world.caption.ready" : "ui.menu.world.caption.prepare");
    }

    void build_cards() {
        cards.clear();
        for (std::size_t i = 0; i < kCards.size(); ++i) {
            CardRow row;
            row.index = static_cast<int>(i);
            row.number = i + 1 < 10 ? "0" + std::to_string(i + 1) : std::to_string(i + 1);
            const std::string key = std::string("ui.menu.overview.card.") + kCards[i].key;
            row.title = text(key + ".title");
            row.caption = text(key + ".caption");
            row.left = dp(kOverviewLeft + static_cast<int>(i % kOverviewColumns) * kOverviewPitchX);
            row.top = dp(kOverviewTop + static_cast<int>(i / kOverviewColumns) * kOverviewPitchY);
            row.enabled = kCards[i].target != CardTarget::Soon;
            row.hint = row.enabled ? Rml::String() : text("ui.menu.overview.soon");
            cards.push_back(std::move(row));
        }
    }

    void dirty_all() {
        for (const char* name : {"rev",          "screen",     "dialog",
                                 "icons",        "decor",      "art_deco",
                                 "show_preview", "lead",       "start_error",
                                 "show_hint",    "items",      "sel",
                                 "page_caption", "page_title", "page_subtitle",
                                 "has_saves",    "saves",      "sel_save",
                                 "has_sel",      "sum",        "cards",
                                 "paged",        "back_label", "next_label",
                                 "next_icon",    "next_ok",    "cust_ok",
                                 "cust_error",   "campaign",   "chosen",
                                 "has_house",    "houses",     "sel_house",
                                 "region_title", "districts",  "founder_districts",
                                 "hs",           "goals",      "sel_goal",
                                 "gs",           "cf",         "cs",
                                 "wv",           "sel_tab",    "cats",
                                 "rows",         "set_dirty",  "set_show",
                                 "set_msg",      "sd"}) {
            handle.DirtyVariable(name);
        }
    }

    /// Rebuilds what the current screen shows from the data and the stack, and tells the document.
    void rebuild() {
        screen = screen_name(nav.top());
        dialog = dialog_name(nav.dialog());
        switch (nav.top()) {
            case MenuScreen::Main:
                build_items();
                break;
            case MenuScreen::Load:
                build_saves();
                break;
            case MenuScreen::Overview:
                build_cards();
                break;
            case MenuScreen::NewGame:
                build_houses();
                break;
            case MenuScreen::Custom:
                build_custom();
                break;
            case MenuScreen::Goal:
                build_goals();
                break;
            case MenuScreen::World:
                build_world();
                break;
            case MenuScreen::Settings:
                build_settings();
                break;
        }
        build_page();
        dirty_all();
    }

    void focus(std::string id) { pending_focus = std::move(id); }

    /// The control that gets the keyboard focus on the current screen (or in the open dialog).
    void focus_default() {
        if (nav.dialog() == MenuDialog::Exit) {
            focus("dlg-stay");
            return;
        }
        if (nav.dialog() == MenuDialog::StartRegion) {
            focus("dlg-region-back");
            return;
        }
        if (nav.dialog() == MenuDialog::SaveUnavailable) {
            focus("dlg-back");
            return;
        }
        if (nav.dialog() == MenuDialog::SaveChanges) {
            focus("dlg-save-return");  // the safe answer: stay and look again
            return;
        }
        if (nav.dialog() == MenuDialog::ResetDefaults) {
            focus("dlg-reset-cancel");
            return;
        }
        if (nav.dialog() == MenuDialog::Rebind) {
            focus("dlg-rebind-cancel");
            return;
        }
        switch (nav.top()) {
            case MenuScreen::Main:
                if (!items.empty()) {
                    focus("mi-" + std::string(items[static_cast<std::size_t>(sel)].id));
                }
                break;
            case MenuScreen::Load:
                focus(has_saves ? "save-" + std::to_string(sel_save) : std::string("btn-new"));
                break;
            case MenuScreen::Overview:
                for (const CardRow& c : cards) {
                    if (c.enabled) {
                        focus("card-" + std::to_string(c.index));
                        break;
                    }
                }
                break;
            case MenuScreen::NewGame:
                focus("house-" + std::to_string(std::max(sel_house, 0)));
                break;
            case MenuScreen::Custom:
                focus("in-surname");
                break;
            case MenuScreen::Goal:
                focus("goal-" + std::to_string(std::max(sel_goal, 0)));
                break;
            case MenuScreen::World:
                focus(wv.ready ? "btn-enter" : "btn-cancel");
                break;
            case MenuScreen::Settings:
                focus(settings_focus.empty() ? "cat-" + std::to_string(sel_tab) : settings_focus);
                settings_focus.clear();
                break;
        }
    }

    void changed() {
        rebuild();
        focus_default();
    }

    void enter_screen(MenuScreen s) {
        if (s == MenuScreen::Main) {
            sel = 0;
        }
        if (s == MenuScreen::Load) {
            const auto* newest = data().latest_compatible();
            sel_save = newest ? static_cast<int>(newest - data().saves.data()) : 0;
        }
        if (s == MenuScreen::Settings) {
            edit = applied;  // unapplied edits of an earlier visit are gone
            tab = SettingsTab::Video;
            set_saved = false;
            settings_focus.clear();
        }
        nav.push(s);
        changed();
    }

    // ---- actions

    void select_item(int index, bool move_focus) {
        if (index < 0 || static_cast<std::size_t>(index) >= items.size() ||
            !items[static_cast<std::size_t>(index)].enabled || index == sel) {
            return;
        }
        sel = index;
        handle.DirtyVariable("sel");
        if (move_focus) {
            focus("mi-" + std::string(items[static_cast<std::size_t>(index)].id));
        }
    }

    void select_save(int index, bool move_focus) {
        if (index < 0 || static_cast<std::size_t>(index) >= saves.size() || index == sel_save) {
            return;
        }
        sel_save = index;
        build_summary();
        update_chapter_art();
        handle.DirtyVariable("sel_save");
        handle.DirtyVariable("sum");
        handle.DirtyVariable("has_sel");
        if (move_focus) {
            focus("save-" + std::to_string(index));
        }
    }

    void do_new_game() { enter_screen(MenuScreen::NewGame); }

    void do_item(const std::string& id) {
        if (nav.dialog() != MenuDialog::None) {
            return;
        }
        if (nav.top() == MenuScreen::Load) {
            // "Новая игра" of the empty list of saves is not a row of the main menu.
            if (id == "new") {
                do_new_game();
            }
            return;
        }
        if (nav.top() != MenuScreen::Main ||
            std::ranges::none_of(items, [&](const ItemRow& row) { return row.id == id && row.enabled; })) {
            return;
        }
        if (id == "continue") {
            if (const auto* newest = data().latest_compatible()) {
                begin_restore(*newest);
                if (!preview) {
                    call(actions.continue_game, "continue");
                }
            }
        } else if (id == "new") {
            do_new_game();
        } else if (id == "load") {
            enter_screen(MenuScreen::Load);
        } else if (id == "settings") {
            enter_screen(MenuScreen::Settings);
        } else if (id == "exit") {
            nav.open_dialog(MenuDialog::Exit);
            changed();
        }
    }

    void do_load_selected() {
        if (nav.dialog() != MenuDialog::None || nav.top() != MenuScreen::Load || !has_sel) {
            return;
        }
        const MenuSave& s = data().saves[static_cast<std::size_t>(sel_save)];
        if (!s.can_load()) {
            show_unavailable(s.corrupt || s.foreign_content ? unavailable_reason(s)
                                                            : text("ui.menu.unavailable.line1") + " " +
                                                                  text("ui.menu.unavailable.line2") + " " +
                                                                  text("ui.menu.unavailable.line3"));
            return;
        }
        begin_restore(s);
        if (!preview && actions.load_save) {
            actions.load_save(restore_id);
        }
    }

    /// The world screen for the restore of `save` (from "Загрузить историю" and "Продолжить").
    void begin_restore(const MenuSave& save) {
        world_kind = MenuWorldKind::Restore;
        percent = 0;
        stage = 0;
        world_preview = preview.has_value();
        restore_id = save.id;
        world_house = !has_save_house(save) ? save_name(save)
                                            : text("ui.menu.world.house",
                                                   {Arg("house", save.house_gen), Arg("date", save.date)});
        enter_screen(MenuScreen::World);
    }

    /// "Начать историю": hands the choice to the host and shows the preparation of the world.
    void do_start() {
        const MenuStart start = make_start();
        start_error.clear();
        world_kind = MenuWorldKind::NewGame;
        percent = 0;
        stage = 0;
        world_preview = false;
        if (goal_custom) {
            world_house =
                text("ui.menu.world.house", {Arg("house", cust.house_name), Arg("date", ng.start_date)});
        } else {
            world_house.clear();  // the chosen house, from the data
        }
        enter_screen(MenuScreen::World);
        if (actions.start_game) {
            actions.start_game(start);
        } else {
            PAT_LOG_INFO("menu",
                         "start game '{}' with goal '{}': no handler yet (stub)",
                         start.house_id,
                         start.goal_id);
        }
    }

    [[nodiscard]] MenuStart make_start() const {
        MenuStart start;
        start.custom = goal_custom;
        if (goal_custom) {
            start.custom_house = cust;
        } else if (const MenuHouse* h = house_at(sel_house)) {
            start.house_id = h->id;
        }
        if (sel_goal >= 0 && static_cast<std::size_t>(sel_goal) < goal_count()) {
            start.goal_id = ng.goals[static_cast<std::size_t>(sel_goal)].id;
        }
        if (campaign) {
            start.ai_difficulty = ng.ai_difficulty;
        }
        if (can_set_secondary(sel_secondary)) {
            start.secondary_goal_id = ng.goals[static_cast<std::size_t>(sel_secondary)].id;
        }
        return start;
    }

    void do_next() {
        if (nav.dialog() != MenuDialog::None || !next_ok) {
            return;
        }
        switch (nav.top()) {
            case MenuScreen::NewGame:
                goal_custom = false;
                if (ng.scenario_only) {
                    actions.start_scenario(make_start());
                } else {
                    enter_screen(MenuScreen::Goal);
                }
                break;
            case MenuScreen::Custom:
                goal_custom = true;
                enter_screen(MenuScreen::Goal);
                break;
            case MenuScreen::Goal:
                do_start();
                break;
            default:
                break;
        }
    }

    void do_enter() {
        if (nav.dialog() != MenuDialog::None || nav.top() != MenuScreen::World || !wv.ready ||
            world_preview) {
            return;
        }
        call(actions.enter_game, "enter game");
    }

    void select_house(int index, bool move_focus) {
        if (house_at(index) == nullptr || index == sel_house) {
            return;
        }
        sel_house = index;
        build_house_summary();
        update_chapter_art();
        handle.DirtyVariable("sel_house");
        handle.DirtyVariable("hs");
        if (move_focus) {
            focus("house-" + std::to_string(index));
        }
    }

    void do_house(int index) {
        if (nav.top() != MenuScreen::NewGame || nav.dialog() != MenuDialog::None) {
            return;
        }
        if (!ng.scenario_only && index == static_cast<int>(house_count())) {
            goal_custom = true;  // "Основать свой род" opens the form at once
            enter_screen(MenuScreen::Custom);
        } else {
            select_house(index, false);
        }
    }

    void select_goal(int index, bool move_focus) {
        if (index < 0 || static_cast<std::size_t>(index) >= goal_count() || index == sel_goal) {
            return;
        }
        sel_goal = index;
        build_goal_summary();
        update_chapter_art();
        handle.DirtyVariable("sel_goal");
        handle.DirtyVariable("gs");
        if (move_focus) {
            focus("goal-" + std::to_string(index));
        }
    }

    void cycle_secondary() {
        if (nav.top() != MenuScreen::Goal || nav.dialog() != MenuDialog::None || !gs.can_choose_secondary) {
            return;
        }
        int next = sel_secondary + 1;
        while (next < static_cast<int>(goal_count()) && !can_set_secondary(next)) {
            ++next;
        }
        sel_secondary = next < static_cast<int>(goal_count()) ? next : -1;
        build_goal_summary();
        handle.DirtyVariable("gs");
    }

    void set_world_progress(int new_percent, int new_stage) {
        new_percent = std::clamp(new_percent, 0, 100);
        new_stage = std::clamp(new_stage, 0, 2);
        if (new_percent == percent && new_stage == stage) {
            return;
        }
        percent = new_percent;
        stage = new_stage;
        const bool was_ready = wv.ready;
        build_world();
        handle.DirtyVariable("wv");
        handle.DirtyVariable("page_caption");
        if (wv.ready && !was_ready) {
            focus_default();  // the button of the ready state takes the focus
        }
    }

    void edit_field(const std::string& field, const std::string& value, bool sync_fields = false) {
        if (field == "surname") {
            cust.surname = value;
        } else if (field == "house") {
            cust.house_name = value;
        } else if (field == "name" && !campaign) {
            cust.name = value;
        } else if (field == "patronymic" && !campaign) {
            cust.patronymic = value;
        } else if (field == "motto") {
            cust.motto = value;
        } else {
            return;
        }
        refresh_custom(sync_fields);
    }

    void refresh_custom(bool sync_fields) {
        if (sync_fields) {
            build_custom();
            handle.DirtyVariable("cf");
        } else {
            build_custom_summary();
        }
        update_next();
        update_chapter_art();
        handle.DirtyVariable("cs");
        handle.DirtyVariable("cust_ok");
        handle.DirtyVariable("cust_error");
        handle.DirtyVariable("next_ok");
    }

    void cycle_field(const std::string& field) {
        const auto next = [](int current, std::size_t count) {
            return count == 0 ? 0 : step_index(current, 1, static_cast<int>(count), true);
        };
        const auto next_choice = [&](std::string& id, const std::vector<MenuChoice>& choices) {
            if (!choices.empty()) {
                const auto at = std::ranges::find(choices, id, &MenuChoice::id);
                const int current = at == choices.end() ? -1 : static_cast<int>(at - choices.begin());
                id = choices[static_cast<std::size_t>(next(current, choices.size()))].id;
            }
        };
        if (field == "look") {
            cust.look = next(cust.look, ng.looks.size());
        } else if (field == "faith") {
            cust.faith = next(cust.faith, ng.faiths.size());
        } else if (campaign && field == "name") {
            next_choice(cust.name, ng.founder_names);
        } else if (campaign && field == "patronymic") {
            next_choice(cust.patronymic, ng.patronymics);
        } else if (campaign && field == "province") {
            next_choice(cust.province, ng.provinces);
        } else if (campaign && field == "family") {
            cust.family = static_cast<std::uint8_t>(next(cust.family, ng.families.size()));
        } else {
            return;
        }
        refresh_custom(true);
    }

    void do_card(std::size_t index) {
        if (nav.top() != MenuScreen::Overview || nav.dialog() != MenuDialog::None || index >= kCards.size()) {
            return;
        }
        switch (kCards[index].target) {
            case CardTarget::MainFirst:
            case CardTarget::LoadEmpty:
                preview = MenuSnapshot{};
                break;
            case CardTarget::MainSave:
            case CardTarget::Load:
                preview = make_placeholder_menu(*loc);
                break;
            case CardTarget::NewGame:
                enter_screen(MenuScreen::NewGame);
                return;
            case CardTarget::Custom:
                goal_custom = true;
                enter_screen(MenuScreen::Custom);
                return;
            case CardTarget::World:
                world_kind = MenuWorldKind::NewGame;
                percent = kPreviewPercent;
                stage = 1;
                world_preview = true;
                world_house.clear();
                enter_screen(MenuScreen::World);
                return;
            case CardTarget::Settings:
                enter_screen(MenuScreen::Settings);
                return;
            case CardTarget::Soon:
                return;
        }
        enter_screen(kCards[index].target == CardTarget::Load || kCards[index].target == CardTarget::LoadEmpty
                         ? MenuScreen::Load
                         : MenuScreen::Main);
    }

    MenuBack do_back() {
        if (nav.dialog() == MenuDialog::None && nav.top() == MenuScreen::World && !world_preview) {
            if (wv.ready) {
                return MenuBack::Held;  // the world is ready: only "Вступить в игру" leaves
            }
            call(actions.cancel_prepare, "cancel prepare");
        }
        if (nav.dialog() == MenuDialog::None && nav.top() == MenuScreen::Settings && dirty()) {
            nav.open_dialog(MenuDialog::SaveChanges);  // unapplied changes: ask before leaving
            changed();
            return MenuBack::AskedSave;
        }
        const bool leaving_region = nav.dialog() == MenuDialog::StartRegion;
        const MenuBack result = nav.back();
        if (result == MenuBack::Nothing) {
            return result;
        }
        if (result == MenuBack::WentBack && nav.top() != MenuScreen::Goal) {
            start_error.clear();
        }
        if (nav.top() == MenuScreen::Overview) {
            preview.reset();
        }
        changed();
        if (leaving_region)
            focus("btn-region");
        return result;
    }

    /// The keys of the grids of cards ("Новая игра", "Цель партии"): arrows move the focus, and the card that
    /// gets it is the chosen one. Two columns: Left and Right step by one, Up and Down by two.
    void do_grid(Rml::Input::KeyIdentifier key) {
        const bool houses_screen = nav.top() == MenuScreen::NewGame;
        const int count = houses_screen ? static_cast<int>(houses.size()) : static_cast<int>(goals.size());
        const int current = houses_screen ? std::max(sel_house, 0) : std::max(sel_goal, 0);
        if (count == 0 || nav.dialog() != MenuDialog::None) {
            return;
        }
        int focused = current;
        if (Rml::Element* f = ui->context()->GetFocusElement()) {
            const std::string prefix = houses_screen ? "house-" : "goal-";
            if (f->GetId().rfind(prefix, 0) == 0) {
                focused = std::atoi(f->GetId().c_str() + prefix.size());
            }
        }
        int next = focused;
        switch (key) {
            case Rml::Input::KI_LEFT:
                next = focused - 1;
                break;
            case Rml::Input::KI_RIGHT:
                next = focused + 1;
                break;
            case Rml::Input::KI_UP:
                next = focused - 2;
                break;
            default:
                next = focused + 2;
                break;
        }
        next = std::clamp(next, 0, count - 1);
        if (houses_screen) {
            select_house(next, true);
        } else {
            select_goal(next, true);
        }
        focus((houses_screen ? "house-" : "goal-") + std::to_string(next));
    }

    void do_move(int delta) {
        if (nav.dialog() != MenuDialog::None || delta == 0) {
            return;
        }
        if (nav.top() == MenuScreen::Main) {
            const int count = static_cast<int>(items.size());
            int next = sel;
            for (int step = 0; step < count; ++step) {
                next = ((next + delta) % count + count) % count;
                if (items[static_cast<std::size_t>(next)].enabled) {
                    select_item(next, true);
                    return;
                }
            }
        } else if (nav.top() == MenuScreen::NewGame || nav.top() == MenuScreen::Goal) {
            do_grid(delta < 0 ? Rml::Input::KI_UP : Rml::Input::KI_DOWN);
        } else if (nav.top() == MenuScreen::Load && has_saves) {
            const int count = static_cast<int>(saves.size());
            select_save(((sel_save + delta) % count + count) % count, true);
        }
    }

    void do_dialog(const std::string& id) {
        if (nav.dialog() == MenuDialog::None && nav.top() == MenuScreen::NewGame && id == "region" &&
            campaign && !region_title.empty()) {
            nav.open_dialog(MenuDialog::StartRegion);
            changed();
        } else if (nav.dialog() == MenuDialog::StartRegion && id == "back") {
            do_back();
        } else if (nav.dialog() == MenuDialog::Exit) {
            if (id == "stay") {
                nav.close_dialog();
                changed();
            } else if (id == "exit") {
                nav.close_dialog();
                changed();
                call(actions.quit, "quit");
            }
        } else if (nav.dialog() == MenuDialog::SaveUnavailable && id == "back") {
            nav.close_dialog();
            changed();
        } else if (nav.dialog() == MenuDialog::SaveChanges) {
            if (id == "return") {
                nav.close_dialog();
                changed();
            } else if (id == "apply") {
                do_apply();
                nav.close_dialog();
                leave_settings();
            } else if (id == "discard") {
                edit = applied;
                nav.close_dialog();
                leave_settings();
            }
        } else if (nav.dialog() == MenuDialog::ResetDefaults) {
            if (id == "cancel") {
                nav.close_dialog();
                changed();
            } else if (id == "reset") {
                reset_settings_tab(edit, tab);
                set_saved = false;
                nav.close_dialog();
                changed();
            }
        } else if (nav.dialog() == MenuDialog::Rebind) {
            if (id == "cancel") {
                nav.close_dialog();
                changed();
            } else if (id == "commit") {
                rebind_key(edit, static_cast<KeyAction>(rebind_action), rebind_id);
                set_saved = false;
                nav.close_dialog();
                changed();
            }
        }
    }

    // ---- settings

    [[nodiscard]] bool dirty() const { return edit != applied; }
    [[nodiscard]] std::size_t tab_index() const { return static_cast<std::size_t>(tab); }

    [[nodiscard]] std::string key_label(const std::string& id) const {
        const std::string key = "ui.menu.settings.key." + id;
        return loc->resolves(key) ? text(key) : ascii_upper(id);
    }

    [[nodiscard]] std::string key_cap(const std::string& id) const {
        const std::string key = "ui.menu.settings.keycap." + id;
        return loc->resolves(key) ? text(key) : ascii_upper(id);
    }

    [[nodiscard]] std::string toggle_text(bool on) const {
        return text(on ? "ui.menu.settings.on" : "ui.menu.settings.off");
    }

    template <std::size_t N>
    [[nodiscard]] std::string
    choice(const char* group, const std::array<const char*, N>& names, int index) const {
        const auto at = static_cast<std::size_t>(std::clamp(index, 0, static_cast<int>(N) - 1));
        return text(std::string("ui.menu.settings.") + group + "." + names[at]);
    }

    [[nodiscard]] int* slider_ref(std::string_view id) {
        if (id == "master") {
            return &edit.master_volume;
        }
        if (id == "music") {
            return &edit.music_volume;
        }
        if (id == "ambient") {
            return &edit.ambient_volume;
        }
        if (id == "interface") {
            return &edit.interface_volume;
        }
        return nullptr;
    }

    [[nodiscard]] bool* toggle_ref(std::string_view id) {
        if (id == "vsync") {
            return &edit.vsync;
        }
        if (id == "pause") {
            return &edit.pause_on_events;
        }
        if (id == "motion") {
            return &edit.reduce_motion;
        }
        if (id == "mute") {
            return &edit.mute_unfocused;
        }
        return nullptr;
    }

    [[nodiscard]] std::string row_value(std::size_t row) {
        const RowSpec& spec = kRowSpecs[tab_index()][row];
        const std::string_view id = spec.id;
        const SettingsModel& m = edit;
        if (spec.kind == RowKind::Key) {
            return key_label(m.keys[row]);
        }
        if (spec.kind == RowKind::Toggle) {
            return toggle_text(*toggle_ref(id));
        }
        if (spec.kind == RowKind::Slider) {
            return text("ui.menu.settings.value.percent", {Arg("n", *slider_ref(id))});
        }
        if (id == "resolution") {
            return text("ui.menu.settings.value.resolution", {Arg("w", m.width), Arg("h", m.height)});
        }
        if (id == "window") {
            return choice("window", kWindowModes, m.window_mode);
        }
        if (id == "quality") {
            return choice("quality", kQualities, m.map_quality);
        }
        if (id == "shadows") {
            return choice("shadows", kShadowLevels, m.shadows);
        }
        if (id == "fps") {
            return m.frame_limit == 0 ? text("ui.menu.settings.value.fps.unlimited")
                                      : text("ui.menu.settings.value.fps", {Arg("n", m.frame_limit)});
        }
        if (id == "scale") {
            return text("ui.menu.settings.value.percent", {Arg("n", m.ui_scale)});
        }
        if (id == "language") {
            const std::string key = "ui.menu.settings.language." + m.language;
            return loc->resolves(key) ? text(key) : m.language;
        }
        if (id == "text") {
            return choice("text", kTextSizes, m.text_size);
        }
        if (id == "tooltips") {
            return choice("tooltips", kTooltipLevels, m.tooltips);
        }
        return text("ui.menu.settings.device.default");  // "device": the only device the stub knows
    }

    [[nodiscard]] std::string settings_subtitle() const {
        return text("ui.menu.settings.subtitle",
                    {Arg("tab", text(std::string("ui.menu.settings.tab.") + kTabIds[tab_index()]))});
    }

    void build_settings() {
        sel_tab = static_cast<int>(tab);
        cats.clear();
        for (std::size_t i = 0; i < kTabIds.size(); ++i) {
            CatRow cat;
            cat.index = static_cast<int>(i);
            cat.label = text(std::string("ui.menu.settings.tab.") + kTabIds[i]);
            cat.top = dp(360 + 74 * static_cast<int>(i));
            cats.push_back(std::move(cat));
        }
        rows.clear();
        for (std::size_t i = 0; i < kRowSpecs[tab_index()].size(); ++i) {
            const RowSpec& spec = kRowSpecs[tab_index()][i];
            const std::string id = spec.id;
            SettingRow row;
            row.index = static_cast<int>(i);
            row.title = text("ui.menu.settings.row." + id + ".title");
            row.hint = text("ui.menu.settings.row." + id + ".hint");
            row.value = row_value(i);
            row.top = dp(kSettingRowPitch * static_cast<int>(i));
            row.dropdown = spec.kind == RowKind::Dropdown;
            row.toggle = spec.kind == RowKind::Toggle;
            row.slider = spec.kind == RowKind::Slider;
            row.key = spec.kind == RowKind::Key;
            row.kind = row.dropdown ? "dropdown" : (row.toggle ? "toggle" : (row.slider ? "slider" : "key"));
            if (row.toggle) {
                row.on = *toggle_ref(id);
            }
            if (row.slider) {
                const int fill = (*slider_ref(id) * kSliderWidth + 50) / 100;
                row.fill = dp(fill);
                row.thumb = dp(fill - 6);
            }
            rows.push_back(std::move(row));
        }
        set_dirty = dirty();
        set_show = set_dirty || set_saved;
        set_msg = text(set_dirty ? "ui.menu.settings.msg.dirty" : "ui.menu.settings.msg.saved");

        int changed_tabs = 0;
        std::size_t only = 0;
        for (std::size_t i = 0; i < kSettingsTabCount; ++i) {
            if (settings_differ(applied, edit, static_cast<SettingsTab>(i))) {
                ++changed_tabs;
                only = i;
            }
        }
        sd.save_line1 =
            changed_tabs == 1
                ? text("ui.menu.settings.save.line1.tab",
                       {Arg("section", text(std::string("ui.menu.settings.tab.") + kTabIds[only] + ".gen"))})
                : text("ui.menu.settings.save.line1");
        const std::size_t action = std::min<std::size_t>(rebind_action, kKeyActionCount - 1);
        sd.rebind_action = text(std::string("ui.menu.settings.row.") + kRowSpecs[3][action].id + ".title");
        sd.rebind_line = text("ui.menu.settings.rebind.current", {Arg("key", key_label(edit.keys[action]))});
        sd.rebind_badge = key_cap(rebind_id.empty() ? edit.keys[action] : rebind_id);
    }

    /// Rebuilds what the settings show after a value, the tab or a flag changed, without touching the focus.
    void refresh_settings() {
        build_settings();
        page_subtitle = settings_subtitle();
        for (const char* name :
             {"sel_tab", "cats", "rows", "set_dirty", "set_show", "set_msg", "sd", "page_subtitle"}) {
            handle.DirtyVariable(name);
        }
    }

    void edited() {
        set_saved = false;
        refresh_settings();
    }

    void select_tab(int index, bool move_focus) {
        if (nav.top() != MenuScreen::Settings || nav.dialog() != MenuDialog::None || index < 0 ||
            index >= static_cast<int>(kSettingsTabCount) || index == static_cast<int>(tab)) {
            return;
        }
        tab = static_cast<SettingsTab>(index);
        refresh_settings();
        if (move_focus) {
            focus("cat-" + std::to_string(index));
        }
    }

    /// Steps the dropdown `id` by `delta` options; false when the value did not change.
    bool step_dropdown(std::string_view id, int delta, bool wrap) {
        SettingsModel& m = edit;
        const SettingsModel before = m;
        if (id == "resolution") {
            int at = delta > 0 ? -1 : static_cast<int>(kResolutions.size());
            for (std::size_t i = 0; i < kResolutions.size(); ++i) {
                if (kResolutions[i][0] == m.width && kResolutions[i][1] == m.height) {
                    at = static_cast<int>(i);
                }
            }
            at = step_index(at, delta, static_cast<int>(kResolutions.size()), wrap);
            m.width = kResolutions[static_cast<std::size_t>(at)][0];
            m.height = kResolutions[static_cast<std::size_t>(at)][1];
        } else if (id == "window") {
            m.window_mode = step_index(m.window_mode, delta, static_cast<int>(kWindowModes.size()), wrap);
        } else if (id == "quality") {
            m.map_quality = step_index(m.map_quality, delta, static_cast<int>(kQualities.size()), wrap);
        } else if (id == "shadows") {
            m.shadows = step_index(m.shadows, delta, static_cast<int>(kShadowLevels.size()), wrap);
        } else if (id == "fps") {
            m.frame_limit = step_list(kFrameLimits, m.frame_limit, delta, wrap);
        } else if (id == "scale") {
            m.ui_scale = step_list(kUiScales, m.ui_scale, delta, wrap);
        } else if (id == "text") {
            m.text_size = step_index(m.text_size, delta, static_cast<int>(kTextSizes.size()), wrap);
        } else if (id == "tooltips") {
            m.tooltips = step_index(m.tooltips, delta, static_cast<int>(kTooltipLevels.size()), wrap);
        }
        // "language" and "device" have one option each: nothing to step to.
        return m != before;
    }

    /// A press (`press`) or an arrow (`delta` of -1 or 1) on row `row`; true when something changed.
    bool change_row(std::size_t row, int delta, bool press) {
        if (nav.top() != MenuScreen::Settings || nav.dialog() != MenuDialog::None ||
            row >= kRowSpecs[tab_index()].size()) {
            return false;
        }
        const RowSpec& spec = kRowSpecs[tab_index()][row];
        switch (spec.kind) {
            case RowKind::Key:
                if (press) {
                    open_rebind(row);
                }
                return false;
            case RowKind::Toggle: {
                bool* value = toggle_ref(spec.id);
                const bool next = press ? !*value : delta > 0;
                if (next == *value) {
                    return false;
                }
                *value = next;
                break;
            }
            case RowKind::Slider: {
                int* value = slider_ref(spec.id);
                const int next = std::clamp(*value + (press ? 0 : delta * kSliderStep), 0, 100);
                if (press || next == *value) {
                    return false;
                }
                *value = next;
                break;
            }
            case RowKind::Dropdown:
                if (!step_dropdown(spec.id, press ? 1 : delta, press)) {
                    return false;
                }
                break;
        }
        edited();
        return true;
    }

    bool set_slider(std::size_t row, int percent) {
        if (nav.top() != MenuScreen::Settings || nav.dialog() != MenuDialog::None ||
            row >= kRowSpecs[tab_index()].size() || kRowSpecs[tab_index()][row].kind != RowKind::Slider) {
            return false;
        }
        int* value = slider_ref(kRowSpecs[tab_index()][row].id);
        percent = std::clamp(percent, 0, 100);
        if (percent == *value) {
            return false;
        }
        *value = percent;
        edited();
        return true;
    }

    void open_rebind(std::size_t row) {
        rebind_action = row;
        rebind_id = edit.keys[row];
        settings_focus = "ctl-" + std::to_string(row);
        nav.open_dialog(MenuDialog::Rebind);
        changed();
    }

    void capture(const std::string& id) {
        if (nav.dialog() != MenuDialog::Rebind || id.empty()) {
            return;
        }
        rebind_id = id;
        build_settings();
        handle.DirtyVariable("sd");
    }

    bool do_apply() {
        if (nav.top() != MenuScreen::Settings || !dirty()) {
            return false;
        }
        applied = edit;
        set_saved = true;
        if (actions.apply_settings) {
            actions.apply_settings(applied);
        } else {
            PAT_LOG_INFO("menu", "apply settings: no handler yet (stub)");
        }
        return true;
    }

    void do_apply_button() {
        if (nav.dialog() != MenuDialog::None || !do_apply()) {
            return;
        }
        refresh_settings();
        focus("cat-" + std::to_string(sel_tab));  // the button is disabled now
    }

    void do_defaults() {
        if (nav.top() != MenuScreen::Settings || nav.dialog() != MenuDialog::None) {
            return;
        }
        settings_focus = "btn-defaults";
        nav.open_dialog(MenuDialog::ResetDefaults);
        changed();
    }

    /// Leaves the settings after a dialog answered ("Применить" or "Без сохранения").
    void leave_settings() {
        nav.pop();
        if (nav.top() == MenuScreen::Overview) {
            preview.reset();
        }
        changed();
    }

    /// The arrows on the settings screen: Up and Down walk the tabs and the rows, Left and Right change the
    /// focused row. False when the key is not for the screen (the page keeps it).
    bool do_settings_key(Rml::Input::KeyIdentifier key) {
        Rml::Element* focused = ui->context()->GetFocusElement();
        if (focused == nullptr) {
            return false;
        }
        const std::string id = focused->GetId();
        const bool up = key == Rml::Input::KI_UP;
        const bool down = key == Rml::Input::KI_DOWN;
        if (id.rfind("cat-", 0) == 0) {
            if (up || down) {
                select_tab(std::clamp(std::atoi(id.c_str() + 4) + (down ? 1 : -1), 0, 3), true);
                return true;
            }
            return false;
        }
        if (id.rfind("ctl-", 0) != 0) {
            return false;
        }
        const int row = std::atoi(id.c_str() + 4);
        if (up || down) {
            const int last = static_cast<int>(kSettingRows) - 1;
            if (up && row == 0) {
                focus("cat-" + std::to_string(sel_tab));
            } else if (down && row == last) {
                focus("btn-defaults");
            } else {
                focus("ctl-" + std::to_string(row + (down ? 1 : -1)));
            }
            return true;
        }
        change_row(static_cast<std::size_t>(row), key == Rml::Input::KI_RIGHT ? 1 : -1, false);
        return true;
    }

    /// The slider `ctl` follows the mouse at `mouse_x`.
    void drag_slider(Rml::Element* ctl, float mouse_x) {
        Rml::ElementList found;
        ctl->GetElementsByClassName(found, "sl-track");
        if (found.empty() || found.front()->GetOffsetWidth() <= 0.0f) {
            return;
        }
        Rml::Element* track = found.front();
        const float ratio = (mouse_x - track->GetAbsoluteLeft()) / track->GetOffsetWidth();
        set_slider(static_cast<std::size_t>(drag_row), static_cast<int>(std::lround(ratio * 100.0f)));
    }

    void handle_drag(Rml::Event& ev) {
        if (nav.top() != MenuScreen::Settings || nav.dialog() != MenuDialog::None) {
            drag_row = -1;
            return;
        }
        const float x = ev.GetParameter<float>("mouse_x", 0.0f);
        if (ev.GetId() == Rml::EventId::Mouseup) {
            drag_row = -1;
        } else if (ev.GetId() == Rml::EventId::Mousedown) {
            if (ev.GetParameter<int>("button", 0) != 0) {
                return;
            }
            Rml::Element* e = ev.GetTargetElement();
            while (e != nullptr && e->GetId().rfind("ctl-", 0) != 0) {
                e = e->GetParentNode();
            }
            if (e == nullptr || !e->IsClassSet("k-slider")) {
                return;
            }
            drag_row = std::atoi(e->GetId().c_str() + 4);
            drag_slider(e, x);
        } else if (ev.GetId() == Rml::EventId::Mousemove && drag_row >= 0) {
            if (Rml::ElementDocument* doc = find_document()) {
                if (Rml::Element* ctl = doc->GetElementById("ctl-" + std::to_string(drag_row))) {
                    drag_slider(ctl, x);
                }
            }
        }
    }
};

MenuWindow::MenuWindow(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}

MenuWindow::~MenuWindow() {
    if (impl_ != nullptr && impl_->ui != nullptr) {
        Rml::Context* ctx = impl_->ui->context();
        if (Rml::ElementDocument* doc = impl_->find_document()) {
            doc->Close();
        }
        ctx->Update();
        ctx->RemoveDataModel(kModelName);
    }
}

core::Result<std::unique_ptr<MenuWindow>> MenuWindow::create(engine::UiContext& ui,
                                                             const std::filesystem::path& document,
                                                             const std::filesystem::path& icons,
                                                             const loc::Localizer& loc) {
    using R = core::Result<std::unique_ptr<MenuWindow>>;
    auto impl = std::make_unique<Impl>();
    impl->ui = &ui;
    impl->loc = &loc;

    const auto root = icons.parent_path();
    impl->icons = detail::relative_dir(icons, document);
    impl->decor = detail::relative_dir(root / "decor", document);
    impl->art_dir = detail::relative_dir(root / "art", document);
    impl->art_deco = impl->art_image("winter_terrain_concept.jpg");

    Rml::DataModelConstructor ctor = ui.context()->CreateDataModel(kModelName);
    if (!ctor) {
        return R::err(core::Error{94, "cannot create the menu data model"});
    }
    if (auto item = ctor.RegisterStruct<ItemRow>()) {
        item.RegisterMember("index", &ItemRow::index);
        item.RegisterMember("id", &ItemRow::id);
        item.RegisterMember("label", &ItemRow::label);
        item.RegisterMember("note", &ItemRow::note);
        item.RegisterMember("top", &ItemRow::top);
        item.RegisterMember("height", &ItemRow::height);
        item.RegisterMember("note_top", &ItemRow::note_top);
        item.RegisterMember("primary", &ItemRow::primary);
        item.RegisterMember("enabled", &ItemRow::enabled);
        item.RegisterMember("note_save", &ItemRow::note_save);
    }
    ctor.RegisterArray<std::vector<ItemRow>>();
    if (auto save = ctor.RegisterStruct<SaveRow>()) {
        save.RegisterMember("index", &SaveRow::index);
        save.RegisterMember("name", &SaveRow::name);
        save.RegisterMember("badge", &SaveRow::badge);
        save.RegisterMember("line1", &SaveRow::line1);
        save.RegisterMember("line2", &SaveRow::line2);
        save.RegisterMember("icon", &SaveRow::icon);
        save.RegisterMember("ok", &SaveRow::ok);
    }
    ctor.RegisterArray<std::vector<SaveRow>>();
    if (auto summary = ctor.RegisterStruct<SummaryRow>()) {
        summary.RegisterMember("house", &SummaryRow::house);
        summary.RegisterMember("date", &SummaryRow::date);
        summary.RegisterMember("kind", &SummaryRow::kind);
        summary.RegisterMember("head", &SummaryRow::head);
        summary.RegisterMember("treasury", &SummaryRow::treasury);
    }
    if (auto card = ctor.RegisterStruct<CardRow>()) {
        card.RegisterMember("index", &CardRow::index);
        card.RegisterMember("number", &CardRow::number);
        card.RegisterMember("title", &CardRow::title);
        card.RegisterMember("caption", &CardRow::caption);
        card.RegisterMember("left", &CardRow::left);
        card.RegisterMember("top", &CardRow::top);
        card.RegisterMember("hint", &CardRow::hint);
        card.RegisterMember("enabled", &CardRow::enabled);
    }
    ctor.RegisterArray<std::vector<CardRow>>();
    if (auto house = ctor.RegisterStruct<HouseRow>()) {
        house.RegisterMember("index", &HouseRow::index);
        house.RegisterMember("name", &HouseRow::name);
        house.RegisterMember("line", &HouseRow::line);
        house.RegisterMember("note", &HouseRow::note);
        house.RegisterMember("badge", &HouseRow::badge);
        house.RegisterMember("icon", &HouseRow::icon);
        house.RegisterMember("left", &HouseRow::left);
        house.RegisterMember("top", &HouseRow::top);
        house.RegisterMember("custom", &HouseRow::custom);
        house.RegisterMember("compact", &HouseRow::compact);
    }
    ctor.RegisterArray<std::vector<HouseRow>>();
    if (auto district = ctor.RegisterStruct<MenuChoice>()) {
        district.RegisterMember("id", &MenuChoice::id);
        district.RegisterMember("label", &MenuChoice::label);
    }
    ctor.RegisterArray<std::vector<MenuChoice>>();
    if (auto house_sum = ctor.RegisterStruct<HouseSummary>()) {
        house_sum.RegisterMember("name", &HouseSummary::name);
        house_sum.RegisterMember("head", &HouseSummary::head);
        house_sum.RegisterMember("head_line", &HouseSummary::head_line);
        house_sum.RegisterMember("members", &HouseSummary::members);
        house_sum.RegisterMember("treasury", &HouseSummary::treasury);
        house_sum.RegisterMember("prestige", &HouseSummary::prestige);
        house_sum.RegisterMember("prestige_label", &HouseSummary::prestige_label);
        house_sum.RegisterMember("heir", &HouseSummary::heir);
        house_sum.RegisterMember("portrait", &HouseSummary::portrait);
    }
    if (auto goal = ctor.RegisterStruct<GoalRow>()) {
        goal.RegisterMember("index", &GoalRow::index);
        goal.RegisterMember("title", &GoalRow::title);
        goal.RegisterMember("line", &GoalRow::line);
        goal.RegisterMember("icon", &GoalRow::icon);
        goal.RegisterMember("left", &GoalRow::left);
        goal.RegisterMember("top", &GoalRow::top);
        goal.RegisterMember("width", &GoalRow::width);
    }
    ctor.RegisterArray<std::vector<GoalRow>>();
    if (auto goal_sum = ctor.RegisterStruct<GoalSummary>()) {
        goal_sum.RegisterMember("house", &GoalSummary::house);
        goal_sum.RegisterMember("head", &GoalSummary::head);
        goal_sum.RegisterMember("date", &GoalSummary::date);
        goal_sum.RegisterMember("goal", &GoalSummary::goal);
        goal_sum.RegisterMember("mode", &GoalSummary::mode);
        goal_sum.RegisterMember("treasury", &GoalSummary::treasury);
        goal_sum.RegisterMember("secondary", &GoalSummary::secondary);
        goal_sum.RegisterMember("difficulty", &GoalSummary::difficulty);
        goal_sum.RegisterMember("can_choose_secondary", &GoalSummary::can_choose_secondary);
    }
    if (auto fields = ctor.RegisterStruct<CustomFields>()) {
        fields.RegisterMember("surname", &CustomFields::surname);
        fields.RegisterMember("house", &CustomFields::house);
        fields.RegisterMember("name", &CustomFields::name);
        fields.RegisterMember("patronymic", &CustomFields::patronymic);
        fields.RegisterMember("motto", &CustomFields::motto);
        fields.RegisterMember("look", &CustomFields::look);
        fields.RegisterMember("faith", &CustomFields::faith);
        fields.RegisterMember("province", &CustomFields::province);
        fields.RegisterMember("family", &CustomFields::family);
        fields.RegisterMember("solo", &CustomFields::solo);
    }
    if (auto custom_sum = ctor.RegisterStruct<CustomSummary>()) {
        custom_sum.RegisterMember("line1", &CustomSummary::line1);
        custom_sum.RegisterMember("line2", &CustomSummary::line2);
        custom_sum.RegisterMember("motto", &CustomSummary::motto);
        custom_sum.RegisterMember("portrait", &CustomSummary::portrait);
    }
    if (auto world = ctor.RegisterStruct<WorldView>()) {
        world.RegisterMember("title", &WorldView::title);
        world.RegisterMember("house_line", &WorldView::house_line);
        world.RegisterMember("stage0", &WorldView::stage0);
        world.RegisterMember("stage1", &WorldView::stage1);
        world.RegisterMember("stage2", &WorldView::stage2);
        world.RegisterMember("percent", &WorldView::percent);
        world.RegisterMember("bar", &WorldView::bar);
        world.RegisterMember("enter", &WorldView::enter);
        world.RegisterMember("stage", &WorldView::stage);
        world.RegisterMember("ready", &WorldView::ready);
    }
    if (auto cat = ctor.RegisterStruct<CatRow>()) {
        cat.RegisterMember("index", &CatRow::index);
        cat.RegisterMember("label", &CatRow::label);
        cat.RegisterMember("top", &CatRow::top);
    }
    ctor.RegisterArray<std::vector<CatRow>>();
    if (auto row = ctor.RegisterStruct<SettingRow>()) {
        row.RegisterMember("index", &SettingRow::index);
        row.RegisterMember("kind", &SettingRow::kind);
        row.RegisterMember("title", &SettingRow::title);
        row.RegisterMember("hint", &SettingRow::hint);
        row.RegisterMember("value", &SettingRow::value);
        row.RegisterMember("top", &SettingRow::top);
        row.RegisterMember("fill", &SettingRow::fill);
        row.RegisterMember("thumb", &SettingRow::thumb);
        row.RegisterMember("on", &SettingRow::on);
        row.RegisterMember("dropdown", &SettingRow::dropdown);
        row.RegisterMember("toggle", &SettingRow::toggle);
        row.RegisterMember("slider", &SettingRow::slider);
        row.RegisterMember("key", &SettingRow::key);
    }
    ctor.RegisterArray<std::vector<SettingRow>>();
    if (auto texts = ctor.RegisterStruct<SettingsTexts>()) {
        texts.RegisterMember("save_line1", &SettingsTexts::save_line1);
        texts.RegisterMember("rebind_action", &SettingsTexts::rebind_action);
        texts.RegisterMember("rebind_line", &SettingsTexts::rebind_line);
        texts.RegisterMember("rebind_badge", &SettingsTexts::rebind_badge);
    }

    Impl* m = impl.get();
    ctor.Bind("rev", &m->rev);
    ctor.Bind("screen", &m->screen);
    ctor.Bind("dialog", &m->dialog);
    ctor.Bind("icons", &m->icons);
    ctor.Bind("decor", &m->decor);
    ctor.Bind("art", &m->art_dir);
    ctor.Bind("art_deco", &m->art_deco);
    ctor.Bind("show_preview", &m->show_preview);
    ctor.Bind("unavailable_message", &m->unavailable_message);
    ctor.Bind("start_error", &m->start_error);
    ctor.Bind("lead", &m->lead);
    ctor.Bind("show_hint", &m->show_hint);
    ctor.Bind("items", &m->items);
    ctor.Bind("sel", &m->sel);
    ctor.Bind("page_caption", &m->page_caption);
    ctor.Bind("page_title", &m->page_title);
    ctor.Bind("page_subtitle", &m->page_subtitle);
    ctor.Bind("chapter_deco", &m->chapter_deco);
    ctor.Bind("chapter_initial", &m->chapter_initial);
    ctor.Bind("has_saves", &m->has_saves);
    ctor.Bind("saves", &m->saves);
    ctor.Bind("sel_save", &m->sel_save);
    ctor.Bind("has_sel", &m->has_sel);
    ctor.Bind("sum", &m->sum);
    ctor.Bind("cards", &m->cards);
    ctor.Bind("paged", &m->paged);
    ctor.Bind("back_label", &m->back_label);
    ctor.Bind("next_label", &m->next_label);
    ctor.Bind("next_icon", &m->next_icon);
    ctor.Bind("next_ok", &m->next_ok);
    ctor.Bind("cust_ok", &m->cust_ok);
    ctor.Bind("cust_error", &m->cust_error);
    ctor.Bind("campaign", &m->campaign);
    ctor.Bind("chosen", &m->chosen);
    ctor.Bind("has_house", &m->has_house);
    ctor.Bind("scenario_only", &m->ng.scenario_only);
    ctor.Bind("houses", &m->houses);
    ctor.Bind("region_title", &m->region_title);
    ctor.Bind("districts", &m->ng.districts);
    ctor.Bind("founder_districts", &m->founder_districts);
    ctor.Bind("sel_house", &m->sel_house);
    ctor.Bind("hs", &m->hs);
    ctor.Bind("goals", &m->goals);
    ctor.Bind("sel_goal", &m->sel_goal);
    ctor.Bind("gs", &m->gs);
    ctor.Bind("cf", &m->cf);
    ctor.Bind("cs", &m->cs);
    ctor.Bind("wv", &m->wv);
    ctor.Bind("sel_tab", &m->sel_tab);
    ctor.Bind("cats", &m->cats);
    ctor.Bind("rows", &m->rows);
    ctor.Bind("set_dirty", &m->set_dirty);
    ctor.Bind("set_show", &m->set_show);
    ctor.Bind("set_msg", &m->set_msg);
    ctor.Bind("sd", &m->sd);
    m->handle = ctor.GetModelHandle();

    // `{{ rev | tr('key') }}`: the arguments are the piped value (`rev`, only there as a dependency) and the
    // key.
    ctor.RegisterTransformFunc("tr", [m](const Rml::VariantList& args) -> Rml::Variant {
        if (args.size() < 2) {
            return Rml::Variant(Rml::String());
        }
        return Rml::Variant(Rml::String(m->loc->format(args[1].Get<Rml::String>())));
    });

    ctor.BindEventCallback("item", [m](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args) {
        if (!args.empty()) {
            m->do_item(args[0].Get<Rml::String>());
        }
    });
    ctor.BindEventCallback("open_social",
                           [m](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args) {
                               if (!args.empty()) {
                                   m->open_social(args[0].Get<Rml::String>());
                               }
                           });
    ctor.BindEventCallback("hover", [m](Rml::DataModelHandle, Rml::Event& ev, const Rml::VariantList& args) {
        if (!args.empty() && m->nav.dialog() == MenuDialog::None) {
            // A focus event comes from the keyboard (the focus is already there); a mouseover must move it.
            m->select_item(args[0].Get<int>(), ev.GetId() == Rml::EventId::Mouseover);
        }
    });
    ctor.BindEventCallback("pick", [m](Rml::DataModelHandle, Rml::Event& ev, const Rml::VariantList& args) {
        if (!args.empty() && m->nav.dialog() == MenuDialog::None) {
            m->select_save(args[0].Get<int>(), ev.GetId() != Rml::EventId::Focus);
        }
    });
    ctor.BindEventCallback("open_save", [m](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args) {
        if (!args.empty()) {
            m->select_save(args[0].Get<int>(), false);
            m->do_load_selected();
        }
    });
    ctor.BindEventCallback(
        "load", [m](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&) { m->do_load_selected(); });
    ctor.BindEventCallback("card", [m](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args) {
        if (!args.empty()) {
            m->do_card(static_cast<std::size_t>(std::max(0, args[0].Get<int>())));
        }
    });
    ctor.BindEventCallback("back", [m](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&) {
        if (m->nav.dialog() == MenuDialog::None) {
            m->do_back();
        }
    });
    ctor.BindEventCallback("dialog", [m](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args) {
        if (!args.empty()) {
            m->do_dialog(args[0].Get<Rml::String>());
        }
    });
    ctor.BindEventCallback("house", [m](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args) {
        if (!args.empty()) {
            m->do_house(args[0].Get<int>());
        }
    });
    ctor.BindEventCallback(
        "house_focus", [m](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args) {
            // The card that gets the keyboard focus is the chosen house; the card "Основать свой род" only
            // opens on a press.
            if (!args.empty() && m->nav.top() == MenuScreen::NewGame && m->nav.dialog() == MenuDialog::None) {
                m->select_house(args[0].Get<int>(), false);
            }
        });
    ctor.BindEventCallback("goal", [m](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args) {
        if (!args.empty() && m->nav.dialog() == MenuDialog::None) {
            m->select_goal(args[0].Get<int>(), false);
        }
    });
    ctor.BindEventCallback("secondary", [m](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&) {
        m->cycle_secondary();
    });
    ctor.BindEventCallback("next",
                           [m](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&) { m->do_next(); });
    ctor.BindEventCallback(
        "enter", [m](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&) { m->do_enter(); });
    ctor.BindEventCallback("edit", [m](Rml::DataModelHandle, Rml::Event& ev, const Rml::VariantList& args) {
        if (!args.empty() && m->nav.top() == MenuScreen::Custom) {
            m->edit_field(args[0].Get<Rml::String>(), ev.GetParameter<Rml::String>("value", Rml::String()));
        }
    });
    ctor.BindEventCallback("cycle", [m](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args) {
        if (!args.empty() && m->nav.top() == MenuScreen::Custom && m->nav.dialog() == MenuDialog::None) {
            m->cycle_field(args[0].Get<Rml::String>());
        }
    });
    ctor.BindEventCallback("tab", [m](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args) {
        if (!args.empty()) {
            m->select_tab(args[0].Get<int>(), false);
        }
    });
    ctor.BindEventCallback("setting", [m](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args) {
        if (!args.empty()) {
            m->change_row(static_cast<std::size_t>(std::max(0, args[0].Get<int>())), 0, true);
        }
    });
    ctor.BindEventCallback(
        "apply", [m](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&) { m->do_apply_button(); });
    ctor.BindEventCallback(
        "defaults", [m](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&) { m->do_defaults(); });
    m->rebuild();

    Rml::ElementDocument* loaded = ui.load_document(document);
    if (loaded == nullptr) {
        ui.context()->RemoveDataModel(kModelName);
        m->ui = nullptr;
        return R::err(core::Error{95, "cannot load the menu document " + document.generic_string()});
    }
    m->source_url = loaded->GetSourceURL();
    m->key_listener.owner = m;
    loaded->AddEventListener(Rml::EventId::Keydown, &m->key_listener, /*in_capture_phase=*/true);
    m->drag_listener.owner = m;
    for (const Rml::EventId id : {Rml::EventId::Mousedown, Rml::EventId::Mousemove, Rml::EventId::Mouseup}) {
        loaded->AddEventListener(id, &m->drag_listener, /*in_capture_phase=*/true);
    }
    loaded->Hide();  // shown by open()
    return R::ok(std::unique_ptr<MenuWindow>(new MenuWindow(std::move(impl))));
}

void MenuWindow::set_snapshot(const MenuSnapshot& snapshot) {
    impl_->snapshot = snapshot;
    impl_->rebuild();
}

const MenuSnapshot& MenuWindow::snapshot() const {
    return impl_->snapshot;
}

void MenuWindow::set_new_game(const MenuNewGame& data) {
    Impl& m = *impl_;
    if (m.nav.dialog() == MenuDialog::StartRegion) {
        m.nav.close_dialog();
        m.focus("house-0");
    }
    m.ng = data;
    m.campaign = !data.placeholder && !data.scenario_only;
    m.sel_secondary = -1;
    m.start_error.clear();
    m.handle.DirtyVariable("scenario_only");
    m.cust = data.custom_defaults;
    m.sel_house = 0;
    m.sel_goal =
        data.goals.empty() ? -1 : static_cast<int>(std::min(data.default_goal, data.goals.size() - 1));
    m.rebuild();
}

const MenuNewGame& MenuWindow::new_game() const {
    return impl_->ng;
}

void MenuWindow::set_actions(MenuActions actions) {
    impl_->actions = std::move(actions);
    if (impl_->nav.top() == MenuScreen::Custom) {
        impl_->refresh_custom(false);
        return;
    }
    impl_->update_next();
    impl_->handle.DirtyVariable("next_ok");
}

void MenuWindow::set_settings(const SettingsModel& applied) {
    Impl& m = *impl_;
    m.applied = applied;
    m.edit = applied;
    m.set_saved = false;
    if (m.nav.top() == MenuScreen::Settings) {
        m.refresh_settings();
    }
}

const SettingsModel& MenuWindow::settings() const {
    return impl_->applied;
}

const SettingsModel& MenuWindow::pending_settings() const {
    return impl_->edit;
}

void MenuWindow::relocalize() {
    ++impl_->rev;
    impl_->rebuild();
}

void MenuWindow::open(MenuScreen root) {
    impl_->nav.reset(root);
    impl_->start_error.clear();
    impl_->preview.reset();
    impl_->world_preview = false;
    impl_->sel = 0;
    impl_->sel_save = 0;
    impl_->visible = true;
    if (Rml::ElementDocument* doc = impl_->find_document()) {
        doc->Show(Rml::ModalFlag::Modal, Rml::FocusFlag::Auto);
    }
    impl_->enter_screen(root);  // pushing the root again is a no-op for the stack; it computes the state
}

void MenuWindow::open_world(MenuWorldKind kind, int percent, const std::string& house_line) {
    Impl& m = *impl_;
    m.world_kind = kind;
    m.restore_id.clear();
    m.percent = std::clamp(percent, 0, 100);
    m.stage = m.percent >= 100 ? 2 : (m.percent >= 34 ? 1 : 0);
    m.world_house = house_line;
    open(MenuScreen::World);
}

void MenuWindow::set_progress(int percent, int stage) {
    if (impl_->nav.top() == MenuScreen::World) {
        impl_->set_world_progress(percent, stage);
    }
}

void MenuWindow::fail_start(std::string message) {
    Impl& m = *impl_;
    if (!m.visible || !m.campaign || m.nav.top() != MenuScreen::World ||
        m.world_kind != MenuWorldKind::NewGame || m.world_preview) {
        return;
    }
    m.percent = 0;
    m.stage = 0;
    m.wv = {};
    m.world_house.clear();
    m.start_error = std::move(message);
    if (!m.nav.pop()) {
        m.nav.reset(MenuScreen::NewGame);
    }
    m.changed();
}

void MenuWindow::fail_restore(std::string message) {
    Impl& m = *impl_;
    if (!m.visible || m.nav.top() != MenuScreen::World || m.world_kind != MenuWorldKind::Restore ||
        m.world_preview) {
        return;
    }
    m.percent = 0;
    m.stage = 0;
    m.wv = {};
    m.world_house.clear();
    if (!m.nav.pop()) {
        m.nav.reset(MenuScreen::Main);
    }
    if (m.nav.top() != MenuScreen::Load) {
        // A failed Continue offers the next compatible file, without loading it automatically.
        m.nav.push(MenuScreen::Load);
        const auto& saves = m.data().saves;
        const auto next = std::ranges::find_if(
            saves, [&](const MenuSave& save) { return save.can_load() && save.id != m.restore_id; });
        const MenuSave* candidate = next == saves.end() ? m.data().latest_compatible() : &*next;
        m.sel_save = candidate ? static_cast<int>(candidate - saves.data()) : 0;
    }
    m.show_unavailable(std::move(message));
}

void MenuWindow::set_custom_flow(bool custom) {
    impl_->goal_custom = custom;
    if (impl_->nav.top() == MenuScreen::Goal) {
        impl_->build_goal_summary();
        impl_->update_chapter_art();
        impl_->handle.DirtyVariable("gs");
    }
}

void MenuWindow::close() {
    impl_->visible = false;
    impl_->pending_focus.clear();
    if (Rml::ElementDocument* doc = impl_->find_document()) {
        doc->Hide();
    }
}

bool MenuWindow::visible() const {
    return impl_->visible;
}

void MenuWindow::update() {
    if (!impl_->visible || impl_->pending_focus.empty()) {
        return;
    }
    Rml::ElementDocument* doc = impl_->find_document();
    if (doc == nullptr) {
        return;
    }
    Rml::Element* target = doc->GetElementById(impl_->pending_focus);
    if (target == nullptr) {
        return;  // not created yet: the next update tries again
    }
    if (impl_->ui->context()->GetFocusElement() != target) {
        target->Focus();
    }
    impl_->pending_focus.clear();
}

MenuBack MenuWindow::press_back() {
    return impl_->do_back();
}

void MenuWindow::press_move(int delta) {
    impl_->do_move(delta);
}

void MenuWindow::press_item(const std::string& id) {
    impl_->do_item(id);
}

void MenuWindow::press_save(std::size_t index) {
    if (impl_->nav.top() == MenuScreen::Load && impl_->nav.dialog() == MenuDialog::None) {
        impl_->select_save(static_cast<int>(index), true);
    }
}

void MenuWindow::press_load() {
    impl_->do_load_selected();
}

void MenuWindow::press_card(std::size_t index) {
    impl_->do_card(index);
}

void MenuWindow::press_dialog(const std::string& id) {
    impl_->do_dialog(id);
}

void MenuWindow::press_house(std::size_t index) {
    impl_->do_house(static_cast<int>(index));
}

void MenuWindow::press_goal(std::size_t index) {
    if (impl_->nav.top() == MenuScreen::Goal && impl_->nav.dialog() == MenuDialog::None) {
        impl_->select_goal(static_cast<int>(index), true);
    }
}

void MenuWindow::press_next() {
    impl_->do_next();
}

void MenuWindow::press_enter() {
    impl_->do_enter();
}

void MenuWindow::set_field(const std::string& field, const std::string& value) {
    impl_->edit_field(field, value, true);
}

void MenuWindow::press_cycle(const std::string& field) {
    impl_->cycle_field(field);
}

void MenuWindow::press_tab(SettingsTab tab) {
    impl_->select_tab(static_cast<int>(tab), true);
}

void MenuWindow::press_setting(std::size_t row) {
    impl_->change_row(row, 0, true);
}

void MenuWindow::press_adjust(std::size_t row, int delta) {
    impl_->change_row(row, delta < 0 ? -1 : 1, false);
}

void MenuWindow::press_slider(std::size_t row, int percent) {
    impl_->set_slider(row, percent);
}

void MenuWindow::press_apply() {
    impl_->do_apply_button();
}

void MenuWindow::press_defaults() {
    impl_->do_defaults();
}

void MenuWindow::capture_key(const std::string& key) {
    impl_->capture(key);
}

SettingsTab MenuWindow::settings_tab() const {
    return impl_->tab;
}

bool MenuWindow::settings_dirty() const {
    return impl_->dirty();
}

bool MenuWindow::settings_applied() const {
    return impl_->set_saved && !impl_->dirty();
}

const std::string& MenuWindow::rebind_pending() const {
    return impl_->rebind_id;
}

MenuStart MenuWindow::current_start() const {
    return impl_->make_start();
}

bool MenuWindow::next_enabled() const {
    return impl_->next_ok;
}

int MenuWindow::progress() const {
    return impl_->percent;
}

bool MenuWindow::world_ready() const {
    return impl_->wv.ready;
}

int MenuWindow::house_selected() const {
    return impl_->sel_house;
}

int MenuWindow::goal_selected() const {
    return impl_->sel_goal;
}

MenuScreen MenuWindow::screen() const {
    return impl_->nav.top();
}

MenuDialog MenuWindow::dialog() const {
    return impl_->nav.dialog();
}

std::size_t MenuWindow::depth() const {
    return impl_->nav.depth();
}

int MenuWindow::highlighted() const {
    switch (impl_->nav.top()) {
        case MenuScreen::Main:
            return impl_->sel;
        case MenuScreen::Load:
            return impl_->has_saves ? impl_->sel_save : -1;
        case MenuScreen::NewGame:
            return impl_->sel_house;
        case MenuScreen::Goal:
            return impl_->sel_goal;
        default:
            return -1;
    }
}

bool MenuWindow::has_save_variant() const {
    return impl_->data().latest_compatible() != nullptr;
}

Rml::ElementDocument* MenuWindow::document() const {
    return impl_->find_document();
}

}  // namespace pat::ui
