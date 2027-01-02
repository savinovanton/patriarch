#include "pat/ui/family_tree_window.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "ui_window_fixture.hpp"

namespace {
using namespace pat::ui;
using pat::engine::PixelSize;

FamilyPerson relative(FamilyId id, const char* name, FamilyId father = {}) {
    FamilyPerson result;
    result.id = id;
    result.name = name;
    result.full_name = std::string(name) + " Голицын";
    result.father = father;
    result.birth_year = 1650;
    result.age = 53;
    return result;
}

FamilyTreeSnapshot balanced_family(std::uint32_t count = 255) {
    FamilyTreeSnapshot result;
    result.house = "Голицыны";
    if (count == 0)
        return result;
    result.head = FamilyId(1000);
    result.focus = result.head;
    if (count > 1)
        result.heir = FamilyId(1001);
    for (std::uint32_t i = 0; i < count; ++i) {
        const auto father = i == 0 ? FamilyId{} : FamilyId(1000 + (i - 1) / 2);
        result.people.push_back(relative(FamilyId(1000 + i), "Николай", father));
    }
    return result;
}

struct FamilyFixture : pat::test::UiWindowFixture<FamilyTreeWindow> {
    FamilyTreeSnapshot snapshot;
    std::vector<FamilyId> opened;
    int closed = 0;

    explicit FamilyFixture(PixelSize size = {1920, 1080})
        : UiWindowFixture(size,
                          "family_tree.rml",
                          std::filesystem::path(PATRIARCH_ASSETS_DIR) / "ui" / "patriarch" / "icons") {
        CHECK_FALSE(window->visible());
        snapshot.house = "Голицыны";
        snapshot.head = FamilyId(7);
        snapshot.heir = FamilyId(42);
        snapshot.focus = snapshot.head;
        auto ancestor = relative(FamilyId(0), "Андрей");
        ancestor.archived = true;
        ancestor.birth_year = 1600;
        ancestor.death_year = 1680;
        auto head = relative(snapshot.head, "Пётр", ancestor.id);
        auto spouse = relative(FamilyId(8), "Анна");
        spouse.full_name = "Анна Репнина";
        spouse.female = true;
        spouse.member = false;
        spouse.spouse = head.id;
        head.spouse = spouse.id;
        auto heir = relative(snapshot.heir, "Иван", head.id);
        heir.mother = spouse.id;
        heir.age = 21;
        heir.birth_year = 1682;
        // Deliberately sparse keys and an input order unrelated to the genealogy.
        snapshot.people = {heir, ancestor, relative(FamilyId(99), "Михаил", ancestor.id), spouse, head};
        window->set_open_handler([this](FamilyId id) { opened.push_back(id); });
        window->set_close_handler([this] { ++closed; });
        refresh();
        window->show(true);
        settle();
    }
    void refresh() {
        window->set_snapshot(snapshot);
        settle();
    }
    void press(const char* id) {
        INFO(id);
        REQUIRE(has(id));
        click(el(id));
    }
    void focus(FamilyId id) {
        window->focus(id);
        settle();
    }
    void use_balanced_family(std::uint32_t count = 255) {
        snapshot = balanced_family(count);
        refresh();
        focus(snapshot.head);
    }
    void move_mouse(Rml::Vector2f position) {
        ui->handle_event(pat::engine::event::MouseMove{position.x, position.y, 0, 0});
        settle();
    }
    void mouse_button(Rml::Vector2f position, bool down, int button = 1) {
        ui->handle_event(pat::engine::event::MouseButton{button, down, 1, position.x, position.y});
        settle();
    }
    void wheel(float y, std::uint16_t mods = 0) {
        auto* viewport = el("family-viewport");
        const float x = viewport->GetAbsoluteLeft() + viewport->GetOffsetWidth() / 2;
        const float top = viewport->GetAbsoluteTop() + viewport->GetOffsetHeight() / 2;
        move_mouse({x, top});
        CHECK(ui->handle_event(pat::engine::event::MouseWheel{0, y, mods}));
        settle();
    }
    Rml::ElementList shown_cards() const {
        Rml::ElementList result;
        el("family-nodes")->GetElementsByClassName(result, "family-card");
        std::erase_if(result, [](const auto* card) { return !card->IsVisible(true); });
        return result;
    }
    std::string card_id(FamilyId id) const { return "family-person-" + std::to_string(id.value()); }
    bool card_exists(FamilyId id) const { return window->document()->GetElementById(card_id(id)) != nullptr; }
    void press_card(FamilyId id) { press(card_id(id).c_str()); }
};
}  // namespace

TEST_CASE("family tree window: book tabs require a handler and keep the tree open") {
    FamilyFixture f;
    CHECK_FALSE(f.has("family-members"));
    CHECK_FALSE(f.has("family-history"));
    std::vector<bool> actions;
    f.window->set_book_handler([&](bool chronicle) { actions.push_back(chronicle); });
    f.settle();
    f.press("family-members");
    f.press("family-history");
    REQUIRE(actions.size() == 2);
    CHECK_FALSE(actions[0]);
    CHECK(actions[1]);
    CHECK(f.window->visible());
    CHECK(f.closed == 0);
    f.window->set_book_handler({});
    f.settle();
    CHECK_FALSE(f.has("family-members"));
}

TEST_CASE("family tree window: board 02 and 08 geometry at all reference sizes") {
    constexpr const char* board = "board_02_dynasty_tree.pd";
    constexpr const char* pending_board = "board_08_dynasty_waiting.pd";
    constexpr const char* sheet = "family_tree_window";
    const auto window = pat::test::find_layer(board, "Dynasty window");
    const auto chapter = pat::test::find_layer(board, "Art / Chapter illustration / archive");
    const auto tree = pat::test::find_layer(board, "Family tree");
    const auto identity = pat::test::find_layer(board, "Character summary / Михаил");
    const auto available_button = pat::test::find_layer(board, "Button / Подобрать брачную пару");
    const auto notice_rule = pat::test::find_layer(pending_board, "Divider", false, {}, 1);
    const auto pending_caption = pat::test::find_layer(pending_board, "ПЕРЕГОВОРЫ ИДУТ", true);
    const auto pending_title = pat::test::find_layer(pending_board, "Ожидается ответ рода", true);
    const auto pending_body =
        pat::test::find_layer(pending_board, "Брак даст роду союзников и укрепит линию наследования.");
    const auto pending_button = pat::test::find_layer(pending_board, "Button / pending family reply");
    const auto pending_help = pat::test::find_layer(pending_board, "Дождитесь ответа семьи.", true);

    for (const PixelSize size : {PixelSize{1920, 1080}, PixelSize{1280, 720}, PixelSize{2560, 1080}}) {
        CAPTURE(size.w);
        CAPTURE(size.h);
        FamilyFixture f(size);
        f.snapshot.standing = "Престиж   68     ·     Влияние   64";
        f.refresh();
        const double scale = pat::engine::design_ui_scale(size);
        f.check_rect("family-sheet", window, sheet, scale);
        f.check_rect("family-chapter-art", chapter, sheet, scale);
        f.check_rect("family-viewport", tree, sheet, scale);
        f.check_rect("family-identity", identity, sheet, scale);
        const auto check_standing = [&](const char* board_name) {
            f.check_rect("family-standing-title",
                         pat::test::find_layer(board_name, "Положение рода", true),
                         sheet,
                         scale);
            f.check_rect("family-standing-values",
                         pat::test::find_layer(board_name, "Престиж   186     ·     Влияние   64"),
                         sheet,
                         scale);
            CHECK(f.text("family-standing-values") == f.snapshot.standing);
        };
        check_standing(board);

        auto* viewport = f.el("family-viewport");
        auto* toolbar = f.el("family-toolbar");
        auto* succession = f.el("family-succession");
        auto* legend = f.el("family-legend");
        auto* hint = f.el("family-hint");
        auto* frame = f.el("family-sheet");

        CHECK(toolbar->GetAbsoluteTop() + toolbar->GetOffsetHeight() <= viewport->GetAbsoluteTop());
        CHECK(viewport->GetAbsoluteLeft() + viewport->GetOffsetWidth() <= succession->GetAbsoluteLeft());
        CHECK(f.window->document()->GetElementById("family-pan") == nullptr);
        CHECK(viewport->GetAbsoluteTop() + viewport->GetOffsetHeight() <= legend->GetAbsoluteTop());
        CHECK(legend->GetAbsoluteTop() == doctest::Approx(hint->GetAbsoluteTop()));
        CHECK(legend->GetAbsoluteLeft() + legend->GetOffsetWidth() <= hint->GetAbsoluteLeft());
        CHECK(hint->GetAbsoluteLeft() + hint->GetOffsetWidth() <=
              frame->GetAbsoluteLeft() + frame->GetOffsetWidth());
        CHECK(hint->GetAbsoluteTop() + hint->GetOffsetHeight() <=
              frame->GetAbsoluteTop() + frame->GetOffsetHeight());

        CHECK_FALSE(f.has("family-marriage-notice"));
        f.snapshot.heir_match.state = FamilyMatchState::Available;
        f.refresh();
        REQUIRE(f.has("family-marriage-notice"));
        f.check_rect("family-marriage", available_button, sheet, scale);

        f.snapshot.heir_match = {FamilyMatchState::Outgoing, "Долгоруковы"};
        f.refresh();
        f.check_rect("family-marriage-rule", notice_rule, sheet, scale);
        f.check_rect("family-marriage-caption", pending_caption, sheet, scale);
        f.check_rect("family-marriage-title", pending_title, sheet, scale);
        f.check_rect("family-marriage-body", pending_body, sheet, scale);
        f.check_rect("family-marriage", pending_button, sheet, scale);
        f.check_rect("family-marriage-help", pending_help, sheet, scale);
        check_standing(pending_board);

        auto* heir_note = f.el("family-heir-note");
        auto* notice = f.el("family-marriage-notice");
        auto* actions = f.el("family-actions");
        auto* open = f.el("family-open");
        auto* branch = f.el("family-branch");
        auto* collapse = f.el("family-collapse");
        auto* expand = f.el("family-expand");
        CHECK(heir_note->GetAbsoluteTop() + heir_note->GetOffsetHeight() <= actions->GetAbsoluteTop());
        CHECK(actions->GetAbsoluteTop() + actions->GetOffsetHeight() <= notice->GetAbsoluteTop());
        auto* standing = f.el("family-standing");
        auto* help = f.el("family-marriage-help");
        CHECK(help->GetAbsoluteTop() + help->GetOffsetHeight() <= standing->GetAbsoluteTop());
        CHECK(standing->GetAbsoluteTop() + standing->GetOffsetHeight() <= legend->GetAbsoluteTop());
        CHECK(open->GetAbsoluteLeft() + open->GetOffsetWidth() <= branch->GetAbsoluteLeft());
        CHECK(collapse->GetAbsoluteLeft() + collapse->GetOffsetWidth() <= expand->GetAbsoluteLeft());
        CHECK(open->GetAbsoluteTop() + open->GetOffsetHeight() <= collapse->GetAbsoluteTop());
        CHECK(expand->GetAbsoluteTop() + expand->GetOffsetHeight() <= legend->GetAbsoluteTop());
        CHECK(f.el("family-head")->GetOffsetHeight() >= 36 * scale - 1);
        CHECK(f.el("family-heir")->GetOffsetHeight() >= 36 * scale - 1);
        f.snapshot.standing.clear();
        f.refresh();
        CHECK_FALSE(f.has("family-standing"));
    }
}

TEST_CASE_FIXTURE(FamilyFixture, "family tree window: heir match action follows the current snapshot") {
    constexpr const char* button = "family-marriage";
    CHECK_FALSE(has("family-marriage-notice"));
    snapshot.heir_match.state = FamilyMatchState::Available;
    refresh();
    CHECK(text("family-marriage-title") == "Наследник не обручён");
    CHECK(text(button) == "Подобрать брачную пару");
    CHECK(el(button)->HasAttribute("disabled"));
    CHECK(text("family-marriage-help") == "Подбор пары пока недоступен.");

    std::vector<FamilyId> matches;
    window->set_marriage_handler([&](FamilyId id) { matches.push_back(id); });
    settle();
    CHECK_FALSE(el(button)->HasAttribute("disabled"));
    CHECK_FALSE(has("family-marriage-help"));
    CHECK(window->selected() == snapshot.head);
    press(button);
    REQUIRE(matches == std::vector{snapshot.heir});
    CHECK(window->selected() == snapshot.head);
    matches.clear();

    // Dispatch to the previously active control before its disabled attribute updates.
    snapshot.heir_match = {FamilyMatchState::Outgoing, "Долгоруковы"};
    window->set_snapshot(snapshot);
    el(button)->DispatchEvent("click", {});
    settle();
    CHECK(matches.empty());
    CHECK(el(button)->HasAttribute("disabled"));
    CHECK(text("family-marriage-caption") == "ПЕРЕГОВОРЫ ИДУТ");
    CHECK(text("family-marriage-title") == "Ожидается ответ рода");
    CHECK(text("family-marriage-body").find("Долгоруковы") != std::string::npos);
    CHECK(text(button) == "Посредник уже отправлен");
    CHECK(text("family-marriage-help") == "Дождитесь ответа семьи.");
    press(button);
    CHECK(matches.empty());

    snapshot.heir_match = {FamilyMatchState::Incoming, "Репнины"};
    refresh();
    CHECK(el(button)->HasAttribute("disabled"));
    CHECK(text("family-marriage-title") == "Получено предложение");
    CHECK(text("family-marriage-body").find("Репнины") != std::string::npos);
    CHECK(text("family-marriage-body").find("Долгоруковы") == std::string::npos);
    CHECK(text(button) == "Ожидает решения");
    CHECK(text("family-marriage-help") == "Ответьте до истечения срока.");
    press(button);
    CHECK(matches.empty());

    snapshot.heir_match = {FamilyMatchState::Available, {}};
    refresh();
    CHECK_FALSE(el(button)->HasAttribute("disabled"));
    const auto heir = std::find_if(snapshot.people.begin(),
                                   snapshot.people.end(),
                                   [this](const auto& person) { return person.id == snapshot.heir; });
    REQUIRE(heir != snapshot.people.end());
    heir->archived = true;
    window->set_snapshot(snapshot);
    el(button)->DispatchEvent("click", {});
    settle();
    CHECK(matches.empty());
    CHECK_FALSE(has("family-marriage-notice"));

    snapshot.heir = FamilyId(100);
    refresh();
    CHECK_FALSE(has("family-marriage-notice"));
    CHECK(text("family-heir") == "Наследник не определён");
}

TEST_CASE_FIXTURE(FamilyFixture, "family tree window: selection, living character and succession links") {
    snapshot.heir_match = {FamilyMatchState::Outgoing, "Долгоруковы"};
    refresh();
    CHECK(window->visible());
    CHECK(text("family-house") == "Голицыны");
    CHECK(text("family-house-initial") == "Г");
    CHECK(has("family-chapter-art"));
    CHECK(has("family-wreath"));
    CHECK(window->selected() == snapshot.head);
    CHECK(text("family-selected-name") == "Пётр Голицын");
    REQUIRE(card_exists(snapshot.heir));
    press_card(snapshot.heir);
    CHECK(window->selected() == snapshot.heir);
    CHECK(text("family-selected-name") == "Иван Голицын");
    CHECK(opened.empty());
    press_card(snapshot.heir);
    REQUIRE(opened.size() == 1);
    CHECK(opened.back() == snapshot.heir);
    press("family-open");
    REQUIRE(opened.size() == 2);
    CHECK(opened.back() == snapshot.heir);
    press("family-head");
    CHECK(window->selected() == snapshot.head);
    press("family-heir");
    CHECK(window->selected() == snapshot.heir);
    CHECK(opened.size() == 2);
    REQUIRE(card_exists(snapshot.heir));
    el(card_id(snapshot.heir).c_str())->Focus();
    key(Rml::Input::KI_RETURN);
    REQUIRE(opened.size() == 3);
    CHECK(opened.back() == snapshot.heir);
}

TEST_CASE_FIXTURE(FamilyFixture,
                  "family tree window: archived relatives stay in the tree and living filter") {
    const FamilyId ancestor(0);
    focus(ancestor);
    REQUIRE(card_exists(ancestor));
    CHECK(text("family-selected-years") == "1600 — 1680");
    press_card(ancestor);
    press("family-open");
    CHECK(opened.empty());
    CHECK(window->visible());
    CHECK(window->selected() == ancestor);
    press("family-filter-living");
    CHECK(el("family-filter-living")->IsClassSet("active"));
    CHECK_FALSE(card_exists(ancestor));
    CHECK(opened.empty());
    press("family-filter-all");
    CHECK(el("family-filter-all")->IsClassSet("active"));
    focus(ancestor);
    CHECK(card_exists(ancestor));
    CHECK(window->selected() == ancestor);
    CHECK(text("family-selected-name") == "Андрей Голицын");

    window->set_open_handler([this](FamilyId id) { opened.push_back(id); }, true);
    settle();
    press("family-open");
    press_card(ancestor);
    CHECK(opened == std::vector<FamilyId>{ancestor, ancestor});
}

TEST_CASE_FIXTURE(FamilyFixture, "family tree window: branches and selection survive snapshot updates") {
    snapshot.heir_match = {FamilyMatchState::Incoming, "Репнины"};
    refresh();
    press("family-collapse");
    CHECK_FALSE(card_exists(snapshot.heir));
    CHECK(window->selected() == snapshot.head);
    auto head = std::find_if(snapshot.people.begin(), snapshot.people.end(), [this](const auto& person) {
        return person.id == snapshot.head;
    });
    REQUIRE(head != snapshot.people.end());
    ++head->age;
    std::reverse(snapshot.people.begin(), snapshot.people.end());
    snapshot.house = "долгоруковы";
    refresh();
    CHECK(text("family-house-initial") == "Д");
    CHECK(window->selected() == snapshot.head);
    CHECK(text("family-selected-years") == "Возраст: 54");
    CHECK_FALSE(card_exists(snapshot.heir));
    press("family-expand");
    REQUIRE(card_exists(snapshot.heir));
    press_card(snapshot.heir);
    CHECK(window->selected() == snapshot.heir);
    CHECK(opened.empty());
    focus(FamilyId(99));
    press("family-branch");
    CHECK(el("family-branch")->IsClassSet("active"));
    CHECK(window->selected() == FamilyId(99));
    CHECK_FALSE(card_exists(snapshot.head));
    press("family-branch");
    CHECK_FALSE(el("family-branch")->IsClassSet("active"));
    focus(snapshot.head);
    CHECK(card_exists(snapshot.head));
    CHECK(closed == 0);
}

TEST_CASE_FIXTURE(FamilyFixture, "family tree window: virtualized distant relatives, keyboard and closing") {
    for (unsigned int i = 0; i < 40; ++i) {
        auto child = relative(FamilyId(1000 + i), "Николай", snapshot.head);
        child.mother = FamilyId(8);
        snapshot.people.push_back(std::move(child));
    }
    refresh();
    const FamilyId last(1039);
    focus(last);
    REQUIRE(card_exists(last));
    CHECK(window->selected() == last);
    auto* nodes = el("family-nodes");
    CHECK(nodes->GetNumChildren() < static_cast<int>(snapshot.people.size()));
    el(card_id(last).c_str())->Focus();
    key(Rml::Input::KI_LEFT);
    CHECK(window->selected() != last);
    CHECK(opened.empty());
    window->document()->Focus();
    key(Rml::Input::KI_ESCAPE);
    CHECK_FALSE(window->visible());
    CHECK(closed == 1);
    window->show(true);
    settle();
    CHECK(window->visible());
    press("family-close");
    CHECK_FALSE(window->visible());
    CHECK(closed == 2);
}

TEST_CASE_FIXTURE(FamilyFixture, "family tree window: engine wheel events pan vertically and with shift") {
    use_balanced_family();
    const auto root = card_id(snapshot.head);
    REQUIRE(card_exists(snapshot.head));
    const float initial_x = el(root.c_str())->GetAbsoluteLeft();
    const float initial_y = el(root.c_str())->GetAbsoluteTop();
    wheel(-1);
    REQUIRE(card_exists(snapshot.head));
    CHECK(el(root.c_str())->GetAbsoluteTop() == doctest::Approx(initial_y - 120));
    CHECK(el(root.c_str())->GetAbsoluteLeft() == doctest::Approx(initial_x));
    wheel(1);
    CHECK(el(root.c_str())->GetAbsoluteTop() == doctest::Approx(initial_y));
    wheel(-1, pat::engine::event::mod::shift);
    REQUIRE(card_exists(snapshot.head));
    CHECK(el(root.c_str())->GetAbsoluteLeft() == doctest::Approx(initial_x - 120));
    CHECK(el(root.c_str())->GetAbsoluteTop() == doctest::Approx(initial_y));
    wheel(1, pat::engine::event::mod::shift);
    CHECK(el(root.c_str())->GetAbsoluteLeft() == doctest::Approx(initial_x));
    CHECK(window->selected() == snapshot.head);
    CHECK(opened.empty());
}

TEST_CASE("family tree window: left drag pans both axes at reference scales and releases outside") {
    for (const PixelSize size : {PixelSize{1920, 1080}, PixelSize{1280, 720}}) {
        CAPTURE(size.w);
        FamilyFixture f(size);
        f.use_balanced_family();
        const auto root = f.card_id(f.snapshot.head);
        const auto initial = f.el(root.c_str())->GetAbsoluteOffset();
        const float scale = f.ui->context()->GetDensityIndependentPixelRatio();
        auto* viewport = f.el("family-viewport");
        CHECK(viewport->GetComputedValues().cursor() == "arrow");
        // The root is centered horizontally and begins 20 dp below the top of the tree.
        const Rml::Vector2f start{viewport->GetAbsoluteLeft() + viewport->GetOffsetWidth() - 40 * scale,
                                  viewport->GetAbsoluteTop() + 10 * scale};
        const Rml::Vector2f delta{-90 * scale, -72 * scale};
        const auto end = start + delta;
        REQUIRE(end.y < viewport->GetAbsoluteTop());
        f.move_mouse(start);
        f.mouse_button(start, true, 3);
        f.move_mouse(end);
        f.mouse_button(end, false, 3);
        CHECK(f.el(root.c_str())->GetAbsoluteOffset() == initial);

        const auto check_drag = [&](Rml::Vector2f from, Rml::Vector2f motion) {
            f.move_mouse(from);
            f.mouse_button(from, true);
            f.move_mouse(from + motion);
            CHECK(viewport->GetComputedValues().cursor() == "arrow");
            f.mouse_button(from + motion, false);
            const auto panned = f.el(root.c_str())->GetAbsoluteOffset();
            CHECK(std::abs(panned.x - initial.x - motion.x) <= 1.0f);
            CHECK(std::abs(panned.y - initial.y - motion.y) <= 1.0f);
            f.move_mouse(from);
            CHECK(f.el(root.c_str())->GetAbsoluteOffset() == panned);
        };
        check_drag(start, delta);
        f.focus(f.snapshot.head);
        auto* card = f.el(root.c_str());
        const auto inside_card = card->GetAbsoluteOffset() + Rml::Vector2f{60 * scale, 60 * scale};
        check_drag(inside_card, {-30 * scale, -24 * scale});
        CHECK(f.window->selected() == f.snapshot.head);
        CHECK(f.opened.empty());
    }
}

TEST_CASE_FIXTURE(FamilyFixture, "family tree window: dragging a card never clicks and small jitter does") {
    snapshot.heir_match = {FamilyMatchState::Outgoing, "Долгоруковы"};
    refresh();
    const auto heir = card_id(snapshot.heir);
    auto* viewport = el("family-viewport");
    const auto card_center = [&] {
        auto* card = el(heir.c_str());
        return card->GetAbsoluteOffset() + Rml::Vector2f(card->GetOffsetWidth(), card->GetOffsetHeight()) / 2;
    };
    const auto move_on_card = [&](Rml::Vector2f delta, bool return_to_start) {
        const auto start = card_center();
        REQUIRE(start.x > viewport->GetAbsoluteLeft());
        REQUIRE(start.y > viewport->GetAbsoluteTop());
        move_mouse(start);
        mouse_button(start, true);
        auto end = start + delta;
        move_mouse(end);
        if (return_to_start) {
            end = start;
            move_mouse(end);
        }
        mouse_button(end, false);
    };
    move_on_card({-24, -12}, true);
    CHECK(window->selected() == snapshot.head);
    CHECK(opened.empty());
    move_on_card({-1, 1}, false);
    CHECK(window->selected() == snapshot.heir);
    CHECK(opened.empty());
    move_on_card({-24, -12}, true);
    CHECK(window->selected() == snapshot.heir);
    CHECK(opened.empty());
    press_card(snapshot.heir);
    REQUIRE(opened.size() == 1);
    CHECK(opened.back() == snapshot.heir);
}

TEST_CASE_FIXTURE(FamilyFixture,
                  "family tree window: pan across a layer boundary and select a visible card") {
    use_balanced_family(511);
    focus(FamilyId(1191));
    auto* viewport = el("family-viewport");
    const float left = viewport->GetAbsoluteLeft();
    const float top = viewport->GetAbsoluteTop();
    const float right = left + viewport->GetOffsetWidth();
    const float bottom = top + viewport->GetOffsetHeight();
    const auto check_view = [&] {
        int count = 0;
        int hidden = 0;
        Rml::ElementList cards;
        el("family-nodes")->GetElementsByClassName(cards, "family-card");
        for (auto* card : cards) {
            if (card->GetId().empty())
                continue;  // Ignore the data-for template.
            const auto x = card->GetAbsoluteLeft();
            const auto y = card->GetAbsoluteTop();
            const bool intersects = x < right && y < bottom && x + card->GetOffsetWidth() > left &&
                                    y + card->GetOffsetHeight() > top;
            CHECK(card->IsVisible(true) == intersects);
            if (intersects)
                ++count;
            else
                ++hidden;
        }
        CHECK(count > 0);
        CHECK(hidden > 0);
        CHECK(count + hidden < 48);
        CHECK(text("family-position") == "В поле зрения: " + std::to_string(count) + " из 511");
        auto* label = el("family-position");
        auto* bar = el("family-toolbar");
        CHECK(label->GetAbsoluteLeft() + label->GetOffsetWidth() ==
              doctest::Approx(bar->GetAbsoluteLeft() + bar->GetOffsetWidth()).epsilon(0.001));
        CHECK(label->GetAbsoluteLeft() >=
              el("family-center")->GetAbsoluteLeft() + el("family-center")->GetOffsetWidth());
        REQUIRE(label->GetNumChildren() == 1);
        auto* content = dynamic_cast<Rml::ElementText*>(label->GetChild(0));
        REQUIRE(content != nullptr);
        REQUIRE(content->GetLines().size() == 1);
        CHECK(content->GetLines()[0].text == text("family-position"));
    };
    wheel(-1, pat::engine::event::mod::shift);
    check_view();
    wheel(-2, pat::engine::event::mod::shift);
    check_view();
    wheel(1, pat::engine::event::mod::shift);
    check_view();
    for (auto* card : shown_cards()) {
        const auto x = card->GetAbsoluteLeft();
        const auto y = card->GetAbsoluteTop();
        if (x < left || y < top || x + card->GetOffsetWidth() > right || y + card->GetOffsetHeight() > bottom)
            continue;
        const auto id = FamilyId(card->GetAttribute<unsigned int>("data-family-id", 0));
        if (id == window->selected())
            continue;
        REQUIRE(id.value() >= 1000);
        click(card);
        CHECK(window->selected() == id);
        CHECK(opened.empty());
        return;
    }
    FAIL("no other visible card after panning");
}

TEST_CASE_FIXTURE(FamilyFixture, "family tree window: large branches shrink and restore repeated DOM lists") {
    use_balanced_family(511);
    focus(FamilyId(1191));
    REQUIRE(shown_cards().size() > 1);
    CHECK(shown_cards().size() < snapshot.people.size());
    REQUIRE(card_exists(FamilyId(1383)));
    REQUIRE(card_exists(FamilyId(1384)));
    press("family-collapse");
    CHECK_FALSE(card_exists(FamilyId(1383)));
    CHECK_FALSE(card_exists(FamilyId(1384)));
    CHECK(card_exists(FamilyId(1191)));
    press("family-expand");
    CHECK(card_exists(FamilyId(1383)));
    CHECK(card_exists(FamilyId(1384)));
    focus(snapshot.head);
    press("family-collapse");
    REQUIRE(shown_cards().size() == 1);
    CHECK(card_exists(snapshot.head));
    CHECK_FALSE(card_exists(snapshot.heir));
    press("family-expand");
    focus(snapshot.heir);
    CHECK(card_exists(snapshot.heir));
    press("family-branch");
    CHECK_FALSE(card_exists(snapshot.head));
    press("family-branch");
    focus(snapshot.head);
    CHECK(card_exists(snapshot.head));
    for (auto& person : snapshot.people) {
        person.archived = true;
        person.death_year = 1700;
    }
    refresh();
    press("family-filter-living");
    CHECK(shown_cards().empty());
    CHECK_FALSE(text("family-empty").empty());
    press("family-filter-all");
    focus(snapshot.head);
    CHECK(card_exists(snapshot.head));
    CHECK(text("family-empty").empty());
    CHECK(opened.empty());
}

TEST_CASE_FIXTURE(FamilyFixture,
                  "family tree window: rendered spouses and card contents stay in their boxes") {
    auto pixels = frame();
    auto* head = el(card_id(snapshot.head).c_str());
    auto* spouse = el(card_id(FamilyId(8)).c_str());
    CHECK(head->GetAbsoluteTop() == doctest::Approx(spouse->GetAbsoluteTop()));
    CHECK(spouse->GetAbsoluteLeft() - head->GetAbsoluteLeft() - head->GetOffsetWidth() ==
          doctest::Approx(20));
    const auto count_colour = [&](int left, int top, int width, int height, int r, int g, int b) {
        REQUIRE(left >= 0);
        REQUIRE(top >= 0);
        REQUIRE(left + width <= 1920);
        REQUIRE(top + height <= 1080);
        std::size_t count = 0;
        for (int y = top; y < top + height; ++y) {
            for (int x = left; x < left + width; ++x) {
                const auto offset = static_cast<std::size_t>((y * 1920 + x) * 4);
                if (std::abs(static_cast<int>(pixels[offset]) - r) <= 8 &&
                    std::abs(static_cast<int>(pixels[offset + 1]) - g) <= 8 &&
                    std::abs(static_cast<int>(pixels[offset + 2]) - b) <= 8)
                    ++count;
            }
        }
        return count;
    };
    // Sample the gold marriage line away from the descendant junction at the middle of the gap.
    CHECK(count_colour(static_cast<int>(head->GetAbsoluteLeft() + head->GetOffsetWidth()) + 4,
                       static_cast<int>(head->GetAbsoluteTop() + head->GetOffsetHeight() / 2),
                       4,
                       2,
                       0xD2,
                       0xB7,
                       0x7D) >= 4);
    const auto cards = shown_cards();
    REQUIRE(cards.size() == snapshot.people.size());
    for (auto* card : cards) {
        Rml::ElementList names;
        card->GetElementsByClassName(names, "family-card-name");
        REQUIRE(names.size() == 1);
        auto* name = names.front();
        CHECK(name->GetAbsoluteLeft() >= card->GetAbsoluteLeft());
        CHECK(name->GetAbsoluteTop() >= card->GetAbsoluteTop());
        CHECK(name->GetAbsoluteLeft() + name->GetOffsetWidth() <=
              card->GetAbsoluteLeft() + card->GetOffsetWidth());
        CHECK(name->GetAbsoluteTop() + name->GetOffsetHeight() <=
              card->GetAbsoluteTop() + card->GetOffsetHeight());
        if (!card->IsClassSet("archived")) {
            // Text must actually paint, not merely exist in the data-bound DOM.
            CHECK(count_colour(static_cast<int>(name->GetAbsoluteLeft()),
                               static_cast<int>(name->GetAbsoluteTop()),
                               static_cast<int>(name->GetOffsetWidth()),
                               static_cast<int>(name->GetOffsetHeight()),
                               0x24,
                               0x2E,
                               0x29) > 20);
        }
    }
    // Sample the descendant stem above the heir, clear of cards and the marriage line.
    auto* heir = el(card_id(snapshot.heir).c_str());
    const int stem_left = static_cast<int>(heir->GetAbsoluteLeft() + heir->GetOffsetWidth() / 2);
    const int stem_top = static_cast<int>(heir->GetAbsoluteTop()) - 12;
    const auto descendant_pixels = [&] { return count_colour(stem_left, stem_top, 2, 4, 0x62, 0x66, 0x58); };
    CHECK(descendant_pixels() >= 4);
    press("family-collapse");
    CHECK_FALSE(card_exists(snapshot.heir));
    pixels = frame();
    CHECK(descendant_pixels() == 0);
    press("family-expand");
    REQUIRE(card_exists(snapshot.heir));
    pixels = frame();
    CHECK(descendant_pixels() >= 4);
}
