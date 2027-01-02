// Character window tests (UI-D13c, boards 10-13 "Иван Голицын"): data binding, geometry compared with
// data/ui/layout/board_1x_character_*.pd (1 px at 1920x1080), tabs, the "envoy sent" state, buttons and hot
// reload, on an offscreen WARP target. Text uses the game fonts from assets/fonts.

#include "pat/engine/dpi.hpp"
#include "pat/engine/renderer.hpp"
#include "pat/engine/ui.hpp"
#include "pat/ui/character_window.hpp"

#include <doctest/doctest.h>

#include "ui_loc_fixture.hpp"

#ifdef _WIN32

#include <RmlUi/Core.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include "test_fonts.hpp"
#include "ui_layout_fixture.hpp"
#include "ui_theme_fixture.hpp"

namespace {

using namespace pat::engine;
using pat::test::find_layer;
using pat::test::Layer;
using pat::ui::CharacterSnapshot;
using pat::ui::CharacterWindow;
using pat::ui::RelativeCard;

constexpr const char* kOverview = "board_10_character_overview.pd";
constexpr const char* kFamily = "board_11_character_family.pd";
constexpr const char* kNegotiating = "board_12_character_negotiating.pd";
constexpr const char* kOverviewBoard = "10 / Иван Голицын — обзор";
constexpr const char* kFamilyBoard = "11 / Иван Голицын — семья и связи";
constexpr const char* kNegotiatingBoard = "12 / Иван — переговоры идут";

Layer layer(const char* file, const char* board, const std::string& name, int occurrence = 0) {
    return find_layer(file, name, false, board, occurrence);
}
Layer text_layer(const char* file, const char* board, const std::string& text, int occurrence = 0) {
    return find_layer(file, text, true, board, occurrence);
}

bool have_font() {
    return pat::test::game_fonts_present();
}

void touch_newer(const std::filesystem::path& p) {
    static int generation = 0;
    ++generation;
    std::filesystem::last_write_time(
        p, std::filesystem::file_time_type::clock::now() + std::chrono::seconds(10 * generation));
}

/// The character of boards 10-11: an heir with four relatives.
CharacterSnapshot board_character(const pat::loc::Localizer& loc) {
    CharacterSnapshot s = pat::ui::make_test_character(loc, 3, 0);
    s.given_name = "Иван";
    s.patronymic = "Михайлович";
    s.surname = "Голицын";
    s.dynasty_name = "Род Голицыных";
    s.role = "ui.character.role.stolnik";
    s.age = 22;
    s.skills = {9, 14, 7, 9, 8};
    s.traits = {"Честолюбивый", "Осторожный", "Дипломат"};
    s.summary = "Силен в переговорах.";
    s.family.clear();
    s.family.push_back({"Михаил Голицын", "Отец · Глава рода", 46, "ui.character.opinion.favourable"});
    s.family.push_back({"Анна Голицына", "Мать · 42 года", 38, "ui.character.opinion.favourable"});
    s.family.push_back({"Мария Голицына", "Сестра · 19 лет", 31, "ui.character.opinion.good"});
    s.family.push_back({"Пётр Голицын", "Брат · 14 лет", 24, "ui.character.opinion.good"});
    s.education_done = true;
    s.can_designate_heir = false;
    s.envoy_sent = false;
    s.patrons.clear();
    return s;
}

CharacterSnapshot explained_character(const pat::loc::Localizer& loc) {
    auto s = board_character(loc);
    s.character_id = pat::ui::FamilyId(4);
    s.age_explanation = {
        loc.format("ui.character.age"), loc.format("ui.age.years", {pat::loc::Arg("n", s.age)}), "", {}};
    s.loyalty_explanation = {"Loyalty", "+52", "", {}};
    s.succession_explanation = {"Succession", "1", "Majorat", {}};
    s.education.explanation = {"Education", "14", "Diplomacy", {}};
    s.health_explanation = {"Health", "72", "", {}};
    s.stress_explanation = {"Stress", "34", "", {}};
    s.piety_explanation = {"Piety", "85", "", {}};
    s.fertility = 68;
    s.fertility_explanation = {"Fertility", std::to_string(s.fertility), "", {}};
    s.trait_explanations = {{s.traits.front(), "", "Trait description", {}}, {}};
    s.family.front().opinion_explanation = {"Opinion", "+46", "", {{"Contribution", "+46", "", {}}}};
    return s;
}

struct Fixture {
    std::filesystem::path dir;  // a private copy of the document, for the hot reload test
    std::unique_ptr<IRenderer> renderer;
    std::unique_ptr<UiContext> ui;
    std::unique_ptr<CharacterWindow> window;
    pat::loc::Localizer loc = pat::test::load_ui_localizer_with_english();
    std::vector<std::string> commands;

    explicit Fixture(const char* name, PixelSize size = {1920, 1080}) {
        dir = std::filesystem::temp_directory_path() / name;
        std::filesystem::remove_all(dir);
        std::filesystem::create_directories(dir);
        const std::filesystem::path source(PATRIARCH_SPIKE_UI_DIR);
        for (const char* file : {"character.rml", "character.rcss", "art.rcss", "components.rcss"}) {
            std::filesystem::copy_file(source / file, dir / file);
        }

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

        auto w = CharacterWindow::create(*ui,
                                         dir / "character.rml",
                                         std::filesystem::path(PATRIARCH_ASSETS_DIR) / "ui" / "patriarch" /
                                             "icons",
                                         loc);
        REQUIRE(w.has_value());
        window = std::move(w).value();
        window->set_command_handler([this](const std::string& id) { commands.push_back(id); });
        window->set_snapshot(board_character(loc));
        frame();
    }

    ~Fixture() {
        window.reset();  // window before ui, ui before renderer
        ui.reset();
        renderer.reset();
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }

    /// One UI frame: layout and a render so the geometry exists.
    void frame() {
        ui->update();
        if (renderer->begin_frame({0, 0, 0, 1})) {
            ui->render();
            renderer->end_frame();
        }
        ui->update();
    }

    void show(const CharacterSnapshot& s, const char* tab) {
        window->set_snapshot(s);
        window->set_tab(tab);
        frame();
    }

    Rml::Element* by_id(const char* id) {
        Rml::ElementDocument* doc = window->document();
        Rml::Element* e = doc != nullptr ? doc->GetElementById(id) : nullptr;
        REQUIRE_MESSAGE(e != nullptr, "no element #" << id);
        return e;
    }

    /// Is the element there and laid out (data-if hides with display: none)?
    bool has(const char* id) {
        Rml::ElementDocument* doc = window->document();
        Rml::Element* e = doc != nullptr ? doc->GetElementById(id) : nullptr;
        return e != nullptr && e->GetComputedValues().display() != Rml::Style::Display::None &&
               e->IsVisible(true);
    }

    /// Elements of a class that are laid out (RmlUi keeps the hidden template element of a data-for loop).
    std::vector<Rml::Element*> shown(const char* cls) {
        Rml::ElementList list;
        window->document()->GetElementsByClassName(list, cls);
        std::vector<Rml::Element*> out;
        for (Rml::Element* e : list) {
            if (e->IsVisible(true) && e->GetOffsetWidth() > 0) {
                out.push_back(e);
            }
        }
        return out;
    }

    void click(Rml::Element* el) {
        const float x = el->GetAbsoluteLeft() + el->GetOffsetWidth() * 0.5f;
        const float y = el->GetAbsoluteTop() + el->GetOffsetHeight() * 0.5f;
        ui->handle_event(event::MouseMove{x, y, 0, 0});
        frame();
        ui->handle_event(event::MouseButton{1, true, 1, x, y});
        ui->handle_event(event::MouseButton{1, false, 1, x, y});
        frame();
    }
};

void check_rect(Rml::Element* e, const Layer& board, double tolerance = 1.0) {
    REQUIRE(board.found);
    CHECK(std::abs(e->GetAbsoluteLeft() - board.x) <= tolerance);
    CHECK(std::abs(e->GetAbsoluteTop() - board.y) <= tolerance);
    CHECK(std::abs(e->GetOffsetWidth() - board.w) <= tolerance);
    CHECK(std::abs(e->GetOffsetHeight() - board.h) <= tolerance);
}

// A text layer: the box of Penpot is the line box of its font, RmlUi's differs by a few pixels in height.
void check_text(Rml::Element* e, const Layer& board) {
    REQUIRE(board.found);
    CHECK(std::abs(e->GetAbsoluteLeft() - board.x) <= 1.0);
    CHECK(std::abs(e->GetAbsoluteTop() - board.y) <= 1.0);
    CHECK(std::abs(e->GetOffsetHeight() - board.h) <= 2.0);
}

}  // namespace

TEST_CASE("CharacterWindow: boards 10 - the sheet, header, tabs and identity column sit where the board puts "
          "them") {
    if (!have_font()) {
        MESSAGE("Game fonts not found, skipping");
        return;
    }
    Fixture f("patriarch_char_board10");
    const auto L = [](const std::string& n, int o = 0) { return layer(kOverview, kOverviewBoard, n, o); };
    const auto T = [](const std::string& n, int o = 0) {
        return text_layer(kOverview, kOverviewBoard, n, o);
    };

    check_rect(f.by_id("window"), L("Character window / Иван"));
    check_rect(f.by_id("character-grain"), L("Art / Paper grain"));
    check_rect(f.by_id("character-art-top"), L("Art / Engraved corner"));
    check_rect(f.by_id("character-art-bottom"), L("Art / Shared corner"));
    check_rect(f.by_id("character-chapter"), L("Art / Chapter illustration / archive"));
    check_rect(f.by_id("character-wreath"), L("Art / Engraved wreath", 1));
    CHECK(f.by_id("character-letter")->GetInnerRML() == "Г");
    check_text(f.by_id("eyebrow"), T("РОД / НАСЛЕДНИК"));
    check_text(f.by_id("name"), T("Иван Михайлович Голицын"));
    check_text(f.by_id("subtitle"), T("Князь · 22 года · Род Голицыных · Православие"));
    check_rect(f.by_id("btn-tree-top"), L("Button / К древу рода"));
    check_rect(f.by_id("tab-overview"), L("Character tab / Обзор"));
    check_rect(f.by_id("tab-family"), L("Character tab / Семья и связи"));
    check_rect(f.by_id("tab-rule"), L("Selected tab rule"));
    check_rect(f.by_id("identity"), L("Character identity"));
    check_rect(f.by_id("portrait"), L("Portrait / Иван, 22 года"));
    check_text(f.by_id("role-title"), T("Наследник рода"));
    check_rect(f.by_id("badge"), L("Badge / ПЕРВЫЙ В ОЧЕРЕДИ"));
    check_text(f.by_id("marital-label"), T("Семейное положение"));
    check_text(f.by_id("marital"), T("Не женат · Детей нет"));
    check_text(f.by_id("lineage"), T("Законный сын главы рода"));
    CHECK(f.by_id("eyebrow")->GetInnerRML() == "РОД / НАСЛЕДНИК");
    CHECK(f.by_id("tab-family")->GetInnerRML() == "Семья и связи");
    CHECK(f.by_id("btn-tree-top")->GetInnerRML().find("К древу рода") != std::string::npos);
    CHECK(f.by_id("window")->GetComputedValues().background_color().red == 0xEE);  // paper
}

TEST_CASE("CharacterWindow: board 10 - skills, traits, condition, office and claims") {
    if (!have_font()) {
        return;
    }
    Fixture f("patriarch_char_overview");
    const auto L = [](const std::string& n, int o = 0) { return layer(kOverview, kOverviewBoard, n, o); };
    const auto T = [](const std::string& n, int o = 0) {
        return text_layer(kOverview, kOverviewBoard, n, o);
    };

    check_text(f.by_id("h-skills"), T("СПОСОБНОСТИ"));
    check_text(f.by_id("h-scale"), T("Шкала 0–20 · нажмите для разбора"));
    const auto skills = f.shown("skill");
    REQUIRE(skills.size() == pat::ui::kSkillCount);
    const char* names[] = {"stewardship", "diplomacy", "martial", "intrigue", "learning"};
    for (std::size_t i = 0; i < pat::ui::kSkillCount; ++i) {
        check_rect(skills[i], L(std::string("Skill / ") + names[i]));
    }
    // The bar is proportional to the value and the best skill is green (the board draws diplomacy green).
    CHECK(skills[1]->IsClassSet("strong"));
    CHECK_FALSE(skills[0]->IsClassSet("strong"));
    Rml::ElementList bars;
    skills[1]->GetElementsByClassName(bars, "bar");
    Rml::ElementList fills;
    skills[1]->GetElementsByClassName(fills, "fill");
    REQUIRE((bars.size() == 1 && fills.size() == 1));
    check_rect(bars[0], L("Skill track", 1));
    CHECK(fills[0]->GetOffsetWidth() == doctest::Approx(102.2).epsilon(0.01));
    CHECK(skills[1]->GetComputedValues().background_color().red == 0xE1);  // paper2

    check_text(f.by_id("h-traits"), T("ЧЕРТЫ И ОБРАЗОВАНИЕ"));
    const auto traits = f.shown("trait");
    REQUIRE(traits.size() == 3);
    {
        const Layer chip = L("Trait / ambitious");  // the width follows the text, the rest is the board's
        CHECK(std::abs(traits[0]->GetAbsoluteLeft() - chip.x) <= 1.0);
        CHECK(std::abs(traits[0]->GetOffsetHeight() - chip.h) <= 1.0);
    }
    CHECK(std::abs(traits[0]->GetAbsoluteTop() - 589) <= 1.0);
    CHECK(traits[1]->GetAbsoluteLeft() > traits[0]->GetAbsoluteLeft() + traits[0]->GetOffsetWidth());
    check_text(f.by_id("summary"), T("Силен в переговорах. Обдумывает риски и стремится к высокой службе."));

    check_text(f.by_id("h-condition"), T("СОСТОЯНИЕ"));
    const auto conditions = f.shown("cond");
    REQUIRE(conditions.size() == 3);
    check_rect(conditions[0], L("Condition / health"));
    check_rect(conditions[1], L("Condition / stress"));
    check_rect(conditions[2], L("Condition / piety"));
    check_rect(f.by_id("office"), L("Office summary"));
    check_rect(f.by_id("claims"), L("Claims summary"));
    CHECK(f.by_id("office-text")->GetInnerRML() == "Должность не занимает");
    CHECK(f.by_id("claims-text")->GetInnerRML() == "Не заявлены");
    check_text(f.by_id("office-text"), T("Должность не занимает"));
}

TEST_CASE("CharacterWindow: board 10 - the column of the position in the house and the actions") {
    if (!have_font()) {
        return;
    }
    Fixture f("patriarch_char_side");
    CharacterSnapshot s = board_character(f.loc);
    s.standing = "ui.character.standing.first_heir";
    s.standing_note = "ui.character.standing.majorat_eldest";
    s.loyalty = 52;
    s.succession_note = "ui.character.succession.majorat";
    f.show(s, "overview");
    const auto L = [](const std::string& n, int o = 0) { return layer(kOverview, kOverviewBoard, n, o); };
    const auto T = [](const std::string& n, int o = 0) {
        return text_layer(kOverview, kOverviewBoard, n, o);
    };

    check_rect(f.by_id("side-divider"), L("Character actions divider"));
    check_text(f.by_id("h-position"), T("ПОЛОЖЕНИЕ В РОДУ"));
    check_text(f.by_id("standing"), T("Первый наследник"));
    check_text(f.by_id("standing-note"), T("Майорат · Старший сын"));
    check_text(f.by_id("loyalty"), T("+52"));
    CHECK(f.by_id("loyalty")->GetInnerRML() == "+52");
    check_text(f.by_id("h-actions"), T("ДЕЙСТВИЯ"));
    check_rect(f.by_id("btn-marry"), L("Button / Подобрать брачную пару"));
    check_rect(f.by_id("btn-tree"), L("Button / Открыть древо рода"));
    check_rect(f.by_id("btn-educate-off"), L("Button / Продолжить образование"));
    check_text(f.by_id("educate-note"), T("Образование завершено."));
    check_rect(f.by_id("btn-heir-off"), L("Button / Назначить наследником"));
    check_text(f.by_id("succession-note"), T("При майорате очередь определяется\nстаршинством сыновей."));
    check_rect(f.by_id("info-succession"), L("Info / succession"));
    s.standing = "ui.character.standing.member";
    s.standing_note.clear();
    s.succession_rank = 2;
    f.show(s, "overview");
    CHECK(f.by_id("standing-note")->GetInnerRML() == "Место в очереди · 2");
    CHECK(f.by_id("btn-marry")->GetComputedValues().background_color().red == 0x36);     // green
    CHECK(f.by_id("btn-heir-off")->GetComputedValues().background_color().red == 0xE1);  // dimmed: paper2
}

TEST_CASE("CharacterWindow: board 11 - the family tab: relatives, opinions and the empty court connections") {
    if (!have_font()) {
        return;
    }
    Fixture f("patriarch_char_family");
    f.window->set_tab("family");
    f.frame();
    const auto L = [](const std::string& n, int o = 0) { return layer(kFamily, kFamilyBoard, n, o); };
    const auto T = [](const std::string& n, int o = 0) { return text_layer(kFamily, kFamilyBoard, n, o); };

    CHECK_FALSE(f.has("h-skills"));  // the overview is gone
    CHECK(f.shown("skill").empty());
    check_rect(f.by_id("tab-family"), L("Character tab / Семья и связи"));
    check_rect(f.by_id("tab-rule"), L("Selected tab rule"));
    check_text(f.by_id("h-family"), T("СЕМЬЯ"));
    check_text(f.by_id("h-opinion"), T("ИХ МНЕНИЕ ОБ ИВАНЕ"));  // geometry only: the window says "о нём"
    CHECK(f.by_id("h-opinion")->GetInnerRML() == "ИХ МНЕНИЕ О НЁМ");

    const auto relatives = f.shown("relative");
    REQUIRE(relatives.size() == 4);
    Rml::Element* scroll = f.by_id("relatives-scroll");
    CHECK(scroll->GetScrollHeight() == scroll->GetClientHeight());
    const char* cards[] = {"Relative / Михаил Голицын",
                           "Relative / Анна Голицына",
                           "Relative / Мария Голицына",
                           "Relative / Пётр Голицын"};
    for (std::size_t i = 0; i < 4; ++i) {
        check_rect(relatives[i], L(cards[i]));
    }
    const auto badges = f.shown("rel-badge");
    REQUIRE(badges.size() == 4);
    check_rect(badges[0], L("Badge / +46 · Благосклонен"));
    check_rect(badges[3], L("Badge / +24 · Добрые отношения"));
    // U+2212 is the true minus; a plus is written as is.
    CHECK(badges[0]->GetInnerRML().find("+46 · Благосклонен") != std::string::npos);
    CHECK(badges[2]->GetInnerRML().find("+31 · Добрые отношения") != std::string::npos);
    const auto initials = f.shown("rel-initials");
    REQUIRE(initials.size() == 4);
    CHECK(initials[1]->GetInnerRML() == "АГ");
    check_rect(f.shown("rel-portrait")[2], L("Portrait monogram", 1));

    check_text(f.by_id("h-court"), T("СВЯЗИ ПРИ ДВОРЕ"));
    check_rect(f.by_id("court"), L("Court connections / empty state"));
    CHECK(f.has("court-empty"));
    CHECK(f.by_id("court-empty")->GetInnerRML().find("Личных покровителей пока нет") != std::string::npos);

    // With connections the empty state gives way to the lines.
    CharacterSnapshot s = board_character(f.loc);
    s.patrons = {"Фёдор Апраксин - покровитель"};
    f.show(s, "family");
    CHECK_FALSE(f.has("court-empty"));  // data-if keeps the hidden block in the document
    CHECK(f.by_id("court")->GetInnerRML().find("Фёдор Апраксин") != std::string::npos);

    s.family[0].opinion_key.clear();
    f.show(s, "family");
    CHECK(f.shown("rel-badge").size() == 3);
}

TEST_CASE("CharacterWindow: the family list scrolls through every relative") {
    if (!have_font()) {
        return;
    }
    Fixture f("patriarch_char_family_scroll");
    f.ui->context()->SetDefaultScrollBehavior(Rml::ScrollBehavior::Instant, 1.0f);
    CharacterSnapshot s = board_character(f.loc);
    s.family.push_back({"Relative 5", "Relative", 0, ""});
    s.family.push_back({"Relative 6", "Relative", 0, ""});
    s.family.push_back({"Relative 7", "Relative", 0, ""});
    f.show(s, "family");

    Rml::Element* scroll = f.by_id("relatives-scroll");
    const auto relatives = f.shown("relative");
    const auto names = f.shown("rel-name");
    REQUIRE(relatives.size() == 7);
    REQUIRE(names.size() == relatives.size());
    CHECK(names[4]->GetInnerRML() == "Relative 5");
    CHECK(names[5]->GetInnerRML() == "Relative 6");
    CHECK(names[6]->GetInnerRML() == "Relative 7");

    const float top = scroll->GetAbsoluteTop();
    const float bottom = top + scroll->GetClientHeight();
    const float court_top = f.by_id("court")->GetAbsoluteTop();
    CHECK(scroll->GetScrollTop() == 0.0f);
    CHECK(scroll->GetScrollHeight() > scroll->GetClientHeight());
    CHECK(relatives.front()->GetAbsoluteTop() == top);
    CHECK(relatives[4]->GetAbsoluteTop() > bottom);
    CHECK(f.ui->handle_event(event::MouseMove{scroll->GetAbsoluteLeft() + 40.0f, top + 40.0f, 0, 0}));
    CHECK(f.ui->handle_event(event::MouseWheel{0.0f, -20.0f}));
    f.frame();
    const float scrolled = scroll->GetScrollTop();
    CHECK(scrolled > 0.0f);
    CHECK(relatives.back()->GetAbsoluteTop() >= top);
    CHECK(relatives.back()->GetAbsoluteTop() + relatives.back()->GetOffsetHeight() <= bottom);
    CHECK(f.by_id("court")->GetAbsoluteTop() == court_top);
    f.click(f.by_id("btn-tree"));
    REQUIRE(f.commands.size() == 1);
    CHECK(f.commands[0] == "tree");

    // A live update for the same character preserves the reader's place.
    s.age += 1;
    s.family[5].opinion = 10;
    f.show(s, "family");
    CHECK(scroll->GetScrollTop() == scrolled);

    f.click(f.by_id("tab-overview"));
    CHECK_FALSE(f.has("relatives-scroll"));
    CHECK(f.shown("relative").empty());
    f.click(f.by_id("tab-family"));
    CHECK(scroll->GetScrollTop() == 0.0f);

    scroll->SetScrollTop(scrolled);
    s.given_name = "New character";
    f.show(s, "family");
    CHECK(scroll->GetScrollTop() == 0.0f);

    s.character_id = pat::ui::FamilyId(0);
    f.show(s, "family");
    scroll->SetScrollTop(scrolled);
    s.given_name = "Shared name";
    f.show(s, "family");
    CHECK(scroll->GetScrollTop() == scrolled);
    s.character_id = pat::ui::FamilyId(1);
    f.show(s, "family");
    CHECK(scroll->GetScrollTop() == 0.0f);

    scroll->SetScrollTop(scrolled);
    s.family.resize(4);
    f.show(s, "family");
    CHECK(scroll->GetScrollHeight() == scroll->GetClientHeight());
    CHECK(scroll->GetScrollTop() == 0.0f);

    s.family.clear();
    f.show(s, "family");
    CHECK(f.shown("relative").empty());
    CHECK(scroll->GetScrollHeight() == scroll->GetClientHeight());
}

TEST_CASE(
    "CharacterWindow: boards 12-13 - negotiations are on: the marry button is dimmed and does nothing") {
    if (!have_font()) {
        return;
    }
    Fixture f("patriarch_char_envoy");
    CharacterSnapshot s = board_character(f.loc);
    s.envoy_sent = true;
    f.show(s, "overview");
    const auto L = [](const std::string& n, int o = 0) {
        return layer(kNegotiating, kNegotiatingBoard, n, o);
    };
    const auto T = [](const std::string& n, int o = 0) {
        return text_layer(kNegotiating, kNegotiatingBoard, n, o);
    };

    CHECK_FALSE(f.has("btn-marry"));
    REQUIRE(f.has("btn-envoy"));
    check_rect(f.by_id("btn-envoy"), L("Button / intermediary already sent"));
    CHECK(f.by_id("btn-envoy")->GetInnerRML().find("Посредник уже отправлен") != std::string::npos);
    check_text(f.by_id("h-actions"), T("ПЕРЕГОВОРЫ ИДУТ"));
    CHECK(f.by_id("h-actions")->GetInnerRML() == "ПЕРЕГОВОРЫ ИДУТ");
    CHECK(f.by_id("btn-envoy")->GetComputedValues().background_color().red == 0xE1);  // paper2
    f.click(f.by_id("btn-envoy"));
    CHECK(f.commands.empty());

    // Board 13: the same state on the family tab.
    f.window->set_tab("family");
    f.frame();
    CHECK(f.shown("relative").size() == 4);
    CHECK(f.has("btn-envoy"));

    // The negotiation ends: the live button is back.
    s.envoy_sent = false;
    f.show(s, "overview");
    CHECK(f.has("btn-marry"));
    CHECK(f.by_id("h-actions")->GetInnerRML() == "ДЕЙСТВИЯ");
}

TEST_CASE("CharacterWindow: disabled matchmaking hides the action and an incoming envoy has a status") {
    if (!have_font()) {
        return;
    }
    Fixture f("patriarch_char_matchmaking");
    auto s = board_character(f.loc);
    s.can_search_marriage = false;
    f.show(s, "overview");
    CHECK_FALSE(f.has("btn-marry"));
    CHECK_FALSE(f.has("btn-envoy"));
    CHECK(f.has("btn-tree"));

    s.envoy_sent = true;
    s.envoy_incoming = true;
    f.show(s, "overview");
    CHECK_FALSE(f.has("btn-marry"));
    REQUIRE(f.has("btn-envoy"));
    CHECK(f.by_id("btn-envoy")->GetInnerRML().find(f.loc.format("ui.marriage_inbox.received")) !=
          std::string::npos);
    f.click(f.by_id("btn-envoy"));
    CHECK(f.commands.empty());
}
TEST_CASE("CharacterWindow: tabs and buttons give their command ids") {
    if (!have_font()) {
        return;
    }
    Fixture f("patriarch_char_commands");
    CHECK(f.window->tab() == "overview");
    f.click(f.by_id("tab-family"));
    CHECK(f.window->tab() == "family");
    CHECK(f.by_id("tab-family")->IsClassSet("active"));
    CHECK_FALSE(f.by_id("tab-overview")->IsClassSet("active"));
    f.click(f.by_id("tab-overview"));
    CHECK(f.window->tab() == "overview");
    CHECK(f.shown("skill").size() == pat::ui::kSkillCount);

    f.click(f.by_id("btn-marry"));
    f.click(f.by_id("btn-tree"));
    f.click(f.by_id("btn-tree-top"));
    REQUIRE(f.commands.size() == 3);
    CHECK(f.commands[0] == "marry");
    CHECK(f.commands[1] == "tree");
    CHECK(f.commands[2] == "tree");

    // Dimmed buttons ignore the mouse; live ones call the handler.
    f.click(f.by_id("btn-educate-off"));
    f.click(f.by_id("btn-heir-off"));
    CHECK(f.commands.size() == 3);
    CharacterSnapshot s = board_character(f.loc);
    s.education_done = false;
    s.can_designate_heir = true;
    f.show(s, "overview");
    CHECK(f.by_id("educate-note")->GetInnerRML().empty());
    f.click(f.by_id("btn-educate"));
    f.click(f.by_id("btn-heir"));
    REQUIRE(f.commands.size() == 5);
    CHECK(f.commands[3] == "educate");
    CHECK(f.commands[4] == "heir");
}

TEST_CASE("CharacterWindow: education choices are sent only when confirmed") {
    if (!have_font()) {
        return;
    }
    Fixture f("patriarch_char_education_choice");
    auto child = board_character(f.loc);
    child.age = 12;
    child.character_id = pat::ui::FamilyId(20);
    child.education_done = false;
    child.education.available = true;
    child.education.focus = 1;
    child.education.level = 45;
    child.education.tutor = pat::ui::FamilyId(11);
    child.education.tutors = {{pat::ui::FamilyId(10), "Анна Голицына"},
                              {child.education.tutor, "Михаил Голицын"}};
    child.education.summary = "Хозяйство · Прогресс 45 / 100";
    f.show(child, "overview");

    struct Choice {
        pat::ui::FamilyId child;
        std::uint8_t focus;
        pat::ui::FamilyId tutor;
    };
    std::vector<Choice> choices;
    f.window->set_education_handler(
        [&](pat::ui::FamilyId subject, std::uint8_t focus, pat::ui::FamilyId tutor) {
            choices.push_back({subject, focus, tutor});
            return choices.size() > 1;
        });
    f.frame();
    REQUIRE(f.has("btn-educate"));
    f.click(f.by_id("btn-educate"));
    REQUIRE(f.has("education-editor"));
    CHECK(f.by_id("education-apply")->HasAttribute("disabled"));
    CHECK_FALSE(f.has("education-warning"));
    CHECK(choices.empty());
    CHECK(f.commands.empty());

    f.click(f.by_id("course-3"));
    REQUIRE(f.has("education-warning"));
    CHECK(f.by_id("education-warning")
              ->GetInnerRML()
              .find(f.loc.format("ui.character.education.focus_reset")) != std::string::npos);
    f.click(f.by_id("tutor-0"));
    CHECK_FALSE(f.by_id("education-apply")->HasAttribute("disabled"));
    CHECK(choices.empty());

    f.click(f.by_id("education-apply"));
    REQUIRE(choices.size() == 1);
    CHECK(choices[0].child == child.character_id);
    CHECK(choices[0].focus == 3);
    CHECK_FALSE(choices[0].tutor.valid());
    REQUIRE(f.has("education-editor"));
    CHECK(f.by_id("education-warning")->GetInnerRML().find(f.loc.format("ui.character.education.rejected")) !=
          std::string::npos);

    f.click(f.by_id("tutor-1"));
    f.click(f.by_id("education-apply"));
    REQUIRE(choices.size() == 2);
    CHECK(choices[1].child == child.character_id);
    CHECK(choices[1].focus == 3);
    CHECK(choices[1].tutor == child.education.tutors[0].id);
    CHECK_FALSE(f.has("education-editor"));
    const auto submitted = f.loc.format("ui.character.education.submitted");
    CHECK(f.by_id("educate-note")->GetInnerRML().find(submitted) != std::string::npos);
    CHECK(f.commands.empty());

    child.education.focus = 3;
    child.education.level = 0;
    child.education.tutor = child.education.tutors[0].id;
    child.education.summary = "Воинское дело · Прогресс 0 / 100";
    f.show(child, "overview");
    CHECK(f.by_id("educate-note")->GetInnerRML().find(submitted) == std::string::npos);
    CHECK(choices.size() == 2);
}

TEST_CASE("CharacterWindow: closing education discards changes and never sends them") {
    if (!have_font()) {
        return;
    }
    Fixture f("patriarch_char_education_cancel");
    auto child = board_character(f.loc);
    child.age = 10;
    child.character_id = pat::ui::FamilyId(20);
    child.education_done = false;
    child.education.available = true;
    child.education.focus = 2;
    f.show(child, "overview");

    int sent = 0;
    f.window->set_education_handler([&](pat::ui::FamilyId, std::uint8_t, pat::ui::FamilyId) {
        ++sent;
        return true;
    });
    f.frame();
    const auto change_course = [&] {
        f.click(f.by_id("btn-educate"));
        REQUIRE(f.has("education-editor"));
        CHECK(f.by_id("education-apply")->HasAttribute("disabled"));
        f.click(f.by_id("course-5"));
        CHECK_FALSE(f.by_id("education-apply")->HasAttribute("disabled"));
    };

    change_course();
    f.click(f.by_id("education-cancel"));
    CHECK_FALSE(f.has("education-editor"));

    change_course();
    CHECK(f.window->cancel_education());
    f.frame();
    CHECK_FALSE(f.has("education-editor"));
    CHECK_FALSE(f.window->cancel_education());

    change_course();
    child.character_id = pat::ui::FamilyId(21);
    f.show(child, "overview");
    CHECK_FALSE(f.has("education-editor"));

    change_course();
    child.education_done = true;
    child.education.available = false;
    f.show(child, "overview");
    CHECK_FALSE(f.has("education-editor"));
    CHECK(sent == 0);
    CHECK(f.commands.empty());
}

TEST_CASE("CharacterWindow: the snapshot drives the view and fields the world cannot fill are hidden") {
    if (!have_font()) {
        return;
    }
    Fixture f("patriarch_char_binding");
    CharacterSnapshot s = board_character(f.loc);
    CHECK(f.by_id("name")->GetInnerRML() == "Иван Михайлович Голицын");
    CHECK(f.shown("trait").size() == 3);
    CHECK(f.has("badge"));

    CharacterSnapshot next = s;
    next.given_name = "Пётр";
    next.heir = false;
    next.badge.clear();
    next.marital.clear();
    next.lineage.clear();
    next.standing.clear();
    next.health.clear();
    next.stress_label.clear();
    next.office = "Обер-камергер · Камергер · Стольник · Обер-гофмейстер · Гофмейстер · Стряпчий · "
                  "Камер-юнкер · Гофмаршал · Начальник дворцовой стражи";
    next.traits.push_back("Щедрый");
    next.skills[0] = 20;
    f.show(next, "overview");
    CHECK(f.by_id("name")->GetInnerRML() == next.full_name());
    CHECK(f.by_id("eyebrow")->GetInnerRML() == "РОД / РОДИЧ");
    CHECK(f.shown("trait").size() == 4);
    CHECK_FALSE(f.has("badge"));
    CHECK_FALSE(f.has("marital"));
    CHECK_FALSE(f.has("lineage"));
    CHECK_FALSE(f.has("standing"));
    CHECK(f.has("h-actions"));  // the actions are always there
    auto* office = f.by_id("office-text");
    CHECK(office->GetScrollHeight() > office->GetClientHeight());
    CHECK(office->GetAbsoluteTop() + office->GetOffsetHeight() <=
          f.by_id("office")->GetAbsoluteTop() + f.by_id("office")->GetOffsetHeight());
    office->SetScrollTop(office->GetScrollHeight());
    CHECK(office->GetScrollTop() > 0);
    // Unknown health and stress use a dash with an empty bar.
    const auto conditions = f.shown("cond");
    REQUIRE(conditions.size() == 3);
    CHECK(conditions[0]->GetInnerRML().find("—") != std::string::npos);
    CHECK(conditions[1]->GetInnerRML().find("—") != std::string::npos);
    const auto skills = f.shown("skill");
    Rml::ElementList fills;
    skills[0]->GetElementsByClassName(fills, "fill");
    Rml::ElementList bars;
    skills[0]->GetElementsByClassName(bars, "bar");
    CHECK(fills[0]->GetOffsetWidth() == doctest::Approx(bars[0]->GetOffsetWidth()).epsilon(0.02));

    // The window only reads the snapshot: the skill explanation is behind the tooltip key.
    REQUIRE(f.window->explanation("skill:2") != nullptr);
    CHECK(f.window->explanation("skill:5") == nullptr);
    CHECK(f.window->explanation("nope") == nullptr);
}

TEST_CASE("CharacterWindow: portraits and monograms share one frame without a stale image") {
    if (!have_font())
        return;
    Fixture f("patriarch_char_portrait");
    auto s = board_character(f.loc);
    for (const auto art : {pat::ui::CharacterPortrait::YoungWoman,
                           pat::ui::CharacterPortrait::YoungMan,
                           pat::ui::CharacterPortrait::OlderMan}) {
        s.portrait = art;
        f.show(s, "overview");
        CHECK(f.has("portrait-art"));
        CHECK_FALSE(f.has("portrait-initials"));
    }
    s.portrait_file = "portraits/f_child_0.jpg";
    f.show(s, "overview");
    CHECK(f.has("portrait-art"));
    CHECK_FALSE(f.has("portrait-initials"));
    s.portrait_file.clear();
    s.portrait = pat::ui::CharacterPortrait::Monogram;
    f.show(s, "overview");
    CHECK_FALSE(f.has("portrait-art"));
    CHECK(f.has("portrait-initials"));
}

TEST_CASE("CharacterWindow: a memorial shows recorded life facts and keeps the tree available") {
    if (!have_font()) {
        return;
    }
    Fixture f("patriarch_char_memorial");
    auto s = explained_character(f.loc);
    s.archived = true;
    s.born_on = "15 мая 1680";
    s.died_on = "22 февраля 1703";
    s.death_cause = f.loc.format("tooltip.event.enum.illness");
    // Even a snapshot with populated living fields should display a read-only memorial.
    s.education_done = false;
    s.education.available = true;
    s.can_designate_heir = true;
    f.show(s, "overview");

    REQUIRE(f.has("memorial"));
    CHECK(f.by_id("role-title")->GetInnerRML() == s.dynasty_name);
    CHECK(f.by_id("subtitle")->GetInnerRML() == s.age_explanation.value);
    CHECK_FALSE(f.has("badge"));
    CHECK_FALSE(f.has("marital"));
    CHECK_FALSE(f.has("lineage"));
    REQUIRE(f.has("life-born-on"));
    REQUIRE(f.has("life-died-on"));
    REQUIRE(f.has("life-cause"));
    CHECK(f.by_id("life-born-on")->GetInnerRML() == s.born_on);
    CHECK(f.by_id("life-died-on")->GetInnerRML() == s.died_on);
    CHECK(f.by_id("life-cause")->GetInnerRML() == s.death_cause);
    CHECK_FALSE(f.has("overview"));
    CHECK_FALSE(f.has("side"));
    CHECK_FALSE(f.has("btn-marry"));
    CHECK_FALSE(f.has("btn-educate"));
    CHECK_FALSE(f.has("btn-heir"));
    CHECK_FALSE(f.has("education-editor"));

    const auto* age = f.window->explanation("character.age");
    REQUIRE(age != nullptr);
    CHECK(*age == s.age_explanation);
    for (const char* key : {"character.loyalty",
                            "character.succession",
                            "character.education",
                            "ui.character.condition.health",
                            "ui.character.condition.stress",
                            "ui.character.condition.piety",
                            "ui.character.condition.fertility",
                            "skill:0",
                            "trait:0",
                            "opinion:0"}) {
        CAPTURE(key);
        CHECK(f.window->explanation(key) == nullptr);
    }

    REQUIRE(f.has("btn-tree-top"));
    f.click(f.by_id("btn-tree-top"));
    REQUIRE(f.commands.size() == 1);
    CHECK(f.commands.front() == "tree");

    f.show(s, "family");
    CHECK_FALSE(f.has("h-opinion"));
    CHECK(f.shown("rel-badge").empty());
}

TEST_CASE("CharacterWindow: living detail tooltips read the supplied explanations") {
    if (!have_font()) {
        return;
    }
    Fixture f("patriarch_char_detail_tooltips");
    auto s = explained_character(f.loc);
    s.claims = "Претензия на престол";
    s.claims_explanation = {"Сила претензии", "25", "", {{"Поддержка Церкви", "+10", "", {}}}};
    f.show(s, "overview");

    const std::pair<const char*, const pat::ui::Explanation*> tips[] = {
        {"character.claims", &s.claims_explanation},
        {"character.age", &s.age_explanation},
        {"character.loyalty", &s.loyalty_explanation},
        {"character.succession", &s.succession_explanation},
        {"character.education", &s.education.explanation},
        {"ui.character.condition.health", &s.health_explanation},
        {"ui.character.condition.stress", &s.stress_explanation},
        {"ui.character.condition.piety", &s.piety_explanation},
        {"ui.character.condition.fertility", &s.fertility_explanation},
        {"trait:0", &s.trait_explanations[0]},
        {"opinion:0", &s.family[0].opinion_explanation},
    };
    for (const auto& [key, expected] : tips) {
        CAPTURE(key);
        const auto* actual = f.window->explanation(key);
        REQUIRE(actual != nullptr);
        CHECK(*actual == *expected);
    }
    for (const char* key : {"",
                            "trait:",
                            "trait:1junk",
                            "trait:1",
                            "trait:3",
                            "opinion:-1",
                            "opinion:1",
                            "opinion:9",
                            "other:0"}) {
        CAPTURE(key);
        CHECK(f.window->explanation(key) == nullptr);
    }

    REQUIRE(f.has("fertility"));
    CHECK(f.by_id("fertility")->GetInnerRML().find(s.fertility_explanation.value) != std::string::npos);
    CHECK(f.by_id("fertility")->GetAttribute<Rml::String>("data-tip", "") ==
          "ui.character.condition.fertility");
    CHECK(f.by_id("subtitle")->GetAttribute<Rml::String>("data-tip", "") == "character.age");
    for (int state = 0; state < 3; ++state) {
        CAPTURE(state);
        s.envoy_sent = state != 0;
        s.envoy_incoming = state == 2;
        s.can_search_marriage = true;
        f.show(s, "overview");
        CHECK(f.by_id("claims")->GetAttribute<Rml::String>("data-tip", "") == "character.claims");
        const auto* id = s.envoy_sent ? "btn-envoy" : "btn-marry";
        const auto* key = state == 0   ? "ui.character.cmd.marry"
                          : state == 1 ? "ui.character.cmd.envoy_sent"
                                       : "ui.marriage_inbox.received";
        REQUIRE(f.has(id));
        CHECK(f.by_id(id)->GetInnerRML().find(f.loc.format(key)) != std::string::npos);
    }
    s.claims_explanation = {};
    f.show(s, "overview");
    CHECK(f.by_id("claims")->GetAttribute<Rml::String>("data-tip", "").empty());
    CHECK(f.window->explanation("character.claims") == nullptr);
    const auto traits = f.shown("trait");
    REQUIRE(!traits.empty());
    CHECK(traits.front()->GetAttribute<Rml::String>("data-tip", "") == "trait:0");

    f.show(s, "family");
    const auto opinions = f.shown("rel-badge");
    REQUIRE(!opinions.empty());
    CHECK(opinions.front()->GetAttribute<Rml::String>("data-tip", "") == "opinion:0");
}

TEST_CASE("CharacterWindow: captions come from the string table, a missing key shows as [[key]]") {
    if (!have_font()) {
        return;
    }
    Fixture f("patriarch_char_loc");
    CharacterSnapshot s = board_character(f.loc);
    s.dynasty_name = "Род Голицыных";
    s.faith = "ui.faith.orthodox";
    s.role = "ui.character.role.stolnik";
    s.age = 42;
    f.show(s, "overview");
    CHECK(f.by_id("subtitle")->GetInnerRML() == "стольник · 42 года · Род Голицыных · Православие");
    CHECK(f.by_id("tab-overview")->GetInnerRML() == "Обзор");
    CHECK(f.by_id("h-skills")->GetInnerRML() == "СПОСОБНОСТИ");
    const auto names = f.shown("skill-name");
    REQUIRE(names.size() == pat::ui::kSkillCount);
    CHECK(names[0]->GetInnerRML() == "Хозяйство");
    CHECK(names[4]->GetInnerRML() == "Учёность");

    // Another language: relocalize() rewrites the captions (the plural is the English one); keys that the
    // English table does not have fall back to Russian.
    const std::string_view english[] = {"en", "ru"};
    REQUIRE(f.loc.set_chain(english) == 2);
    f.window->relocalize();
    f.frame();
    CHECK(f.by_id("subtitle")->GetInnerRML() == "stolnik - 42 years - Род Голицыных - Православие");
    CHECK(f.by_id("tab-overview")->GetInnerRML() == "Overview");
    CHECK(f.by_id("tab-family")->GetInnerRML() == "Семья и связи");

    f.loc = pat::test::load_empty_localizer();  // same object, so the window keeps reading it
    f.window->relocalize();
    f.frame();
    CHECK(f.by_id("tab-overview")->GetInnerRML() == "[[ui.character.tab.overview]]");
    CHECK(f.by_id("subtitle")->GetInnerRML().find("[[ui.character.subtitle]]") != std::string::npos);
    CHECK(f.by_id("name")->GetInnerRML() == s.full_name());
    const auto missing = f.loc.requested_missing_keys();
    CHECK(std::find(missing.begin(), missing.end(), "ui.character.tab.overview") != missing.end());
}

TEST_CASE("CharacterWindow: survives a hot reload of its document") {
    if (!have_font()) {
        return;
    }
    Fixture f("patriarch_char_reload");
    f.window->set_tab("family");
    f.frame();
    const auto rcss = f.dir / "character.rcss";
    std::string text;
    {
        std::ifstream in(rcss, std::ios::binary);
        text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    text += "\n#name { color: #00ff00; }\n";
    {
        std::ofstream out(rcss, std::ios::binary | std::ios::trunc);
        out << text;
    }
    touch_newer(rcss);

    CHECK(f.ui->reload_if_changed());
    f.frame();
    f.frame();
    REQUIRE(f.window->document() != nullptr);
    CHECK(f.by_id("name")->GetInnerRML() == "Иван Михайлович Голицын");  // still bound to the model
    CHECK(f.shown("relative").size() == 4);                              // the tab lives in the model
}

TEST_CASE("CharacterWindow: other resolutions scale the 1920 layout (1280x720 and 21:9)") {
    if (!have_font()) {
        return;
    }
    {
        Fixture f("patriarch_char_720", {1280, 720});
        const float scale = design_ui_scale({1280, 720});
        Rml::Element* window = f.by_id("window");
        CHECK(window->GetAbsoluteLeft() == doctest::Approx(124.0f * scale).epsilon(0.01));
        CHECK(window->GetAbsoluteTop() == doctest::Approx(136.0f * scale).epsilon(0.01));
        CHECK(window->GetOffsetWidth() == doctest::Approx(1764.0f * scale).epsilon(0.01));
        CHECK(f.shown("skill").size() == pat::ui::kSkillCount);
    }
    {
        Fixture f("patriarch_char_wide", {2560, 1080});
        const float scale = design_ui_scale({2560, 1080});
        CHECK(scale == doctest::Approx(1.0f));
        CHECK(f.by_id("window")->GetAbsoluteLeft() == doctest::Approx(124.0f).epsilon(0.01));
        CHECK(f.by_id("window")->GetOffsetHeight() == doctest::Approx(866.0f).epsilon(0.01));
    }
}

#endif  // _WIN32
