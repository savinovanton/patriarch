#include "pat/ui/house_council_snapshot.hpp"
#include "pat/ui/house_council_window.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

#include "ui_window_fixture.hpp"

namespace {

using namespace pat;
using CouncilFixture = test::UiWindowFixture<ui::HouseCouncilWindow>;
using Page = ui::HouseCouncilWindow::Page;
using ui::RecordKind;

const auto kIcons = std::filesystem::path(PATRIARCH_ASSETS_DIR) / "ui" / "patriarch" / "icons";
constexpr const char* kDocument = "house_council.rml";
constexpr const char* kSheet = "house-book";
constexpr ui::FamilyId kHead(89);
constexpr ui::FamilyId kHeir(12);
constexpr ui::FamilyId kMember(40);

ui::HouseCouncilSnapshot snapshot() {
    ui::HouseCouncilSnapshot out;
    out.house = "Example House";
    out.head = kHead;
    out.heir = kHeir;
    out.law = "Example law";
    out.law_note = "Example law details";
    out.first_heir = "Second member";
    out.next_heir = "Third member";
    out.honor_value = "24";
    out.unity_value = "63";
    out.unity_percent = 63;
    out.honor_tip = {"Honor test data", "24", "", {{"Test contribution", "+24", "", {}}}};
    out.unity_tip = {"Unity test data", "63", "", {}};
    out.members = {
        {kHead, "First member", "Shared branch name", 63, 24, 19, 42},
        {kHeir, "Second member", "Shared branch name", 21, 33, 54, 7},
        {kMember, "Third member", "Shared branch name", 19, 64, 21, 42},
    };
    out.records = {
        {"D0", "Birth example", RecordKind::Birth, 0},
        {"D6", "Death example", RecordKind::Death, 6},
        {"D7", "Head example", RecordKind::Head, 7},
        {"D29", "Extinction example", RecordKind::Extinction, 29},
        {"D30", "Marriage example", RecordKind::Marriage, 30},
        {"D364", "Note example", RecordKind::Note, 364},
        {"D365", "Anniversary example", RecordKind::Note, 365},
        {"Future", "Future example", RecordKind::Birth, -1},
    };
    return out;
}

void expect_members(CouncilFixture& f, std::initializer_list<std::string_view> names) {
    std::size_t index = 0;
    for (const auto name : names) {
        const auto id = "house-member-" + std::to_string(index++);
        CHECK(f.text(id.c_str()).find(name) != std::string::npos);
    }
    const auto next = "house-member-" + std::to_string(index);
    CHECK_FALSE(f.has(next.c_str()));
}

void expect_records(CouncilFixture& f, std::initializer_list<std::string_view> expected) {
    // data-for keeps a hidden template with the row class. Bound IDs also verify row order.
    std::size_t index = 0;
    for (const auto text : expected) {
        const auto id = "house-entry-" + std::to_string(index++);
        CHECK(f.text(id.c_str()).find(text) != std::string::npos);
    }
    const auto next = "house-entry-" + std::to_string(index);
    CHECK_FALSE(f.has(next.c_str()));
}

void expect_scroll(
    CouncilFixture& f, const char* list_id, const char* last_visible, const char* next, const char* last) {
    auto* list = f.el(list_id);
    const auto bottom = [&f](const char* id) {
        auto* row = f.el(id);
        return row->GetAbsoluteTop() + row->GetOffsetHeight();
    };
    const float viewport_bottom = list->GetAbsoluteTop() + list->GetClientHeight();
    CHECK(std::abs(bottom(last_visible) - viewport_bottom) <= 1.5f);
    CHECK(f.el(next)->GetAbsoluteTop() >= viewport_bottom - 1.5f);
    CHECK(list->GetScrollHeight() > list->GetClientHeight());
    list->SetScrollTop(list->GetScrollHeight());
    f.settle();
    CHECK(bottom(last) <= viewport_bottom + 1.5f);
}

}  // namespace

TEST_CASE("house council: sheet and scroll viewports follow the Penpot geometry") {
    const auto sheet = test::find_layer("house_council.pd", "Window / Совет рода");
    REQUIRE(sheet.found);
    auto review = test::find_layer("house_council.pd", "Button / Реформа наследования");
    review.x -= sheet.x;
    review.y -= sheet.y;
    auto close = test::find_layer("house_council.pd", "Button / ×");
    close.x -= sheet.x;
    close.y -= sheet.y;

    auto state = snapshot();
    state.members.push_back({ui::FamilyId(64), "Fourth member", "Branch", 20, 10, 10, 42});
    state.members.push_back({ui::FamilyId(65), "Fifth member", "Branch", 21, 10, 10, 42});
    state.members.push_back({ui::FamilyId(66), "Sixth member", "Branch", 22, 10, 10, 42});

    const std::initializer_list<engine::PixelSize> sizes{{1920, 1080}, {1280, 720}, {2560, 1440}};
    for (const auto size : sizes) {
        CAPTURE(size.w);
        CouncilFixture f(size, kDocument, kIcons);
        f.window->set_snapshot(state);
        f.window->open();
        f.settle();

        const double scale = engine::design_ui_scale(size);
        auto* panel = f.el(kSheet);
        const double canvas_left = (size.w - 1920 * scale) / 2;
        const double canvas_top = (size.h - 1080 * scale) / 2;
        CHECK(std::abs(panel->GetAbsoluteLeft() - canvas_left - sheet.x * scale) <= 1.0);
        CHECK(std::abs(panel->GetAbsoluteTop() - canvas_top - sheet.y * scale) <= 1.0);
        CHECK(std::abs(panel->GetOffsetWidth() - sheet.w * scale) <= 1.0);
        CHECK(std::abs(panel->GetOffsetHeight() - sheet.h * scale) <= 1.0);
        f.check_rect("house-close", close, kSheet, scale);
        f.check_rect("house-reform", review, kSheet, scale);
        auto* icon = f.el("house-close-icon");
        REQUIRE(icon != nullptr);
        CHECK(icon->GetAttribute<Rml::String>("src", "").ends_with("/close@muted.svg"));
        CHECK(icon->GetOffsetWidth() > 0);
        CHECK(icon->GetOffsetHeight() > 0);
        expect_scroll(f, "house-members", "house-member-4", "house-member-5", "house-member-5");

        f.click(f.el("house-chronicle"));
        REQUIRE(f.window->page() == Page::Chronicle);
        CHECK(f.el(kSheet) == panel);
        expect_scroll(f, "house-entries", "house-entry-3", "house-entry-4", "house-entry-7");
    }
}

TEST_CASE("house council: the review follows authority and preserves the branch on return") {
    CouncilFixture f(kDocument, kIcons);
    auto state = snapshot();
    state.succession_tip = {"Order", "Test law", "", {}};
    f.window->set_snapshot(state);
    f.window->open();
    f.settle();
    CHECK(f.el("house-reform")->IsClassSet("is-disabled"));
    int opens = 0;
    f.window->set_review_handler([&] {
        ++opens;
        f.window->hide();
    });
    f.settle();
    f.click(f.el("house-branch"));
    const auto filter = f.text("house-branch");
    REQUIRE(f.window->tooltip("house.succession") != nullptr);
    f.click(f.el("house-reform"));
    CHECK(opens == 1);
    CHECK_FALSE(f.window->visible());
    state.orders_blocked = "A regency is in effect";
    state.succession_title = "Ward";
    state.succession_detail = "Regent until 1713";
    f.window->set_snapshot(state);
    f.window->resume_council();
    f.settle();
    CHECK(f.text("house-branch") == filter);
    CHECK(f.text(kSheet).find(state.orders_blocked) != std::string::npos);
    CHECK(f.text("house-lineage").find(state.succession_detail) != std::string::npos);
    CHECK(f.el("house-reform")->IsClassSet("is-disabled"));
    f.click(f.el("house-reform"));
    CHECK(opens == 1);
}

TEST_CASE("house council: equal branch names keep distinct filters and member identities") {
    std::vector<ui::FamilyId> opened;
    int closed = 0;
    CouncilFixture f(kDocument, kIcons);
    const auto state = snapshot();
    f.window->set_open_handler([&](ui::FamilyId id) { opened.push_back(id); });
    f.window->set_close_handler([&] { ++closed; });
    f.window->set_snapshot(state);
    f.window->open();
    f.settle();
    expect_members(f, {"First member", "Second member", "Third member"});

    f.click(f.el("house-branch"));
    expect_members(f, {"First member", "Third member"});
    f.click(f.el("house-branch"));
    expect_members(f, {"Second member"});
    f.click(f.el("house-branch"));
    expect_members(f, {"First member", "Second member", "Third member"});
    f.click(f.el("house-branch"));

    auto updated = state;
    updated.members = {state.members[1]};
    f.window->set_snapshot(updated);
    f.settle();
    CHECK(f.window->visible());
    expect_members(f, {});

    updated.members = {state.members[1], state.members[2], state.members[0]};
    f.window->set_snapshot(updated);
    f.settle();
    expect_members(f, {"Third member", "First member"});
    f.click(f.el("house-member-0"));
    REQUIRE(opened.size() == 1);
    CHECK(opened.front() == kMember);
    CHECK_FALSE(f.window->visible());
    CHECK(closed == 0);
}

TEST_CASE("house council: close actions and opening an heir call only their own handler") {
    int closed = 0;
    std::vector<ui::FamilyId> opened;
    CouncilFixture f(kDocument, kIcons);
    f.window->set_open_handler([&](ui::FamilyId id) { opened.push_back(id); });
    int visits = 0;
    f.window->set_journal_handler([&] { ++visits; });
    f.window->set_close_handler([&] { ++closed; });
    f.window->set_snapshot(snapshot());
    f.window->open();
    f.settle();

    f.click(f.el("house-chronicle"));
    CHECK(f.window->visible());
    CHECK(f.window->page() == Page::Chronicle);
    f.click(f.el("house-journal"));
    CHECK(visits == 1);
    CHECK(f.el("house-tree")->GetAbsoluteLeft() + f.el("house-tree")->GetOffsetWidth() <
          f.el("house-journal")->GetAbsoluteLeft());
    f.click(f.el("house-council"));
    CHECK(f.window->visible());
    CHECK(f.window->page() == Page::Council);
    CHECK(closed == 0);

    f.click(f.el("house-heir"));
    REQUIRE(opened.size() == 1);
    CHECK(opened.front() == kHeir);
    CHECK_FALSE(f.window->visible());
    CHECK(closed == 0);

    f.window->open(Page::Chronicle);
    f.settle();
    f.key(Rml::Input::KI_ESCAPE);
    CHECK_FALSE(f.window->visible());
    CHECK(closed == 1);

    f.window->open();
    f.settle();
    f.click(f.el("house-tree"));
    CHECK_FALSE(f.window->visible());
    CHECK(closed == 2);

    f.window->open();
    f.settle();
    f.click(f.el("house-close"));
    CHECK_FALSE(f.window->visible());
    CHECK(closed == 3);
    CHECK(opened.size() == 1);
}

TEST_CASE("house council: an extinct house remains readable and cannot open an heir") {
    std::vector<ui::FamilyId> opened;
    CouncilFixture f(kDocument, kIcons);
    f.window->set_open_handler([&](ui::FamilyId id) { opened.push_back(id); });
    auto state = snapshot();
    state.extinct = true;
    state.members.clear();
    f.window->set_snapshot(state);
    f.window->open();
    f.settle();

    expect_members(f, {});
    Rml::ElementList empty;
    f.el(kSheet)->GetElementsByClassName(empty, "house-members-empty");
    REQUIRE(empty.size() == 1);
    CHECK(empty.front()->IsVisible(true));
    CHECK_FALSE(empty.front()->GetInnerRML().empty());
    CHECK(f.text(kSheet).find(state.law_note) != std::string::npos);
    CHECK(f.el("house-heir")->IsClassSet("is-disabled"));
    f.click(f.el("house-heir"));
    CHECK(opened.empty());
    CHECK(f.window->visible());

    const auto* honor = f.window->tooltip("house.honor");
    REQUIRE(honor != nullptr);
    CHECK(*honor == state.honor_tip);
    const auto* unity = f.window->tooltip("house.unity");
    REQUIRE(unity != nullptr);
    CHECK(*unity == state.unity_tip);
    CHECK(f.window->tooltip("house.unknown") == nullptr);
    CHECK(f.el("house-honor")->GetAttribute<Rml::String>("data-tip", "") == "house.honor");
    CHECK(f.el("house-unity")->GetAttribute<Rml::String>("data-tip", "") == "house.unity");

    f.click(f.el("house-chronicle"));
    REQUIRE(f.window->page() == Page::Chronicle);
    CHECK(f.has("house-entry-0"));
}

TEST_CASE("house chronicle: kind and period cycles use half-open ranges and reset together") {
    CouncilFixture f(kDocument, kIcons);
    const auto state = snapshot();
    f.window->set_snapshot(state);
    f.window->open(Page::Chronicle);
    f.settle();

    const std::initializer_list<std::string_view> all = {"Birth example",
                                                         "Death example",
                                                         "Head example",
                                                         "Extinction example",
                                                         "Marriage example",
                                                         "Note example",
                                                         "Anniversary example",
                                                         "Future example"};
    expect_records(f, all);
    const std::initializer_list<std::initializer_list<std::string_view>> kinds = {
        {"Birth example", "Future example"},
        {"Death example"},
        {"Head example"},
        {"Extinction example"},
        {"Marriage example"},
        {"Note example", "Anniversary example"},
    };
    for (const auto kind : kinds) {
        f.click(f.el("house-kind"));
        expect_records(f, kind);
    }
    f.click(f.el("house-kind"));
    expect_records(f, all);

    f.click(f.el("house-period"));
    expect_records(f, {"Birth example", "Death example"});
    f.click(f.el("house-period"));
    expect_records(f, {"Birth example", "Death example", "Head example", "Extinction example"});
    f.click(f.el("house-period"));
    expect_records(f,
                   {"Birth example",
                    "Death example",
                    "Head example",
                    "Extinction example",
                    "Marriage example",
                    "Note example"});
    f.click(f.el("house-period"));
    expect_records(f, all);

    f.click(f.el("house-period"));
    f.click(f.el("house-kind"));
    expect_records(f, {"Birth example"});
    f.click(f.el("house-kind"));
    expect_records(f, {"Death example"});
    f.click(f.el("house-kind"));
    expect_records(f, {});
    Rml::ElementList empty;
    f.el(kSheet)->GetElementsByClassName(empty, "house-entries-empty");
    REQUIRE(empty.size() == 1);
    CHECK(empty.front()->IsVisible(true));

    auto updated = state;
    updated.records.push_back({"Today", "New head example", RecordKind::Head, 0});
    f.window->set_snapshot(updated);
    f.settle();
    CHECK(f.window->visible());
    CHECK(f.window->page() == Page::Chronicle);
    expect_records(f, {"New head example"});

    f.click(f.el("house-reset"));
    CHECK(f.has("house-entry-8"));
    CHECK_FALSE(f.has("house-entry-9"));
    CHECK_FALSE(empty.front()->IsVisible(true));
}
