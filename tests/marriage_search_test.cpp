#include "pat/ui/marriage_search.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "ui_window_fixture.hpp"

namespace {

using namespace pat;
using engine::PixelSize;
using SearchFixture = test::UiWindowFixture<ui::MarriageSearch>;

const auto kIcons = std::filesystem::path(PATRIARCH_ASSETS_DIR) / "ui" / "patriarch" / "icons";
constexpr const char* kDocument = "marriage_search.rml";
constexpr const char* kBoard = "board_04_marriage_search.pd";
constexpr const char* kSheet = "match-sheet";
constexpr ui::FamilyId kMember(40);
constexpr ui::FamilyId kOtherMember(41);
constexpr ui::FamilyId kSofia(101);
constexpr ui::FamilyId kMaria(205);
constexpr ui::FamilyId kAnna(309);
constexpr std::string_view kRefusal = "Already betrothed to someone else";

struct SearchAction {
    ui::MarriageSearchAction action;
    ui::FamilyId member;
    ui::FamilyId match;

    bool operator==(const SearchAction&) const = default;
};

ui::CandidateRowView
candidate(ui::FamilyId id, const char* name, const char* initials, int age, int benefit, int relation) {
    ui::CandidateRowView row;
    row.person = {id, name, name, initials, age, true};
    row.faith_key = "orthodox";
    row.availability = ui::MatchAvailability::Free;
    row.availability_label = "Free";
    row.kinship_clear = true;
    row.relation = relation;
    row.relation_label = "House relations";
    row.match_value = benefit;
    row.match.label = "Assessment";
    row.forecast = "Await the head of the house";
    row.dowry = "At negotiations";
    return row;
}

struct SearchWorld {
    std::vector<ui::CandidateRowView> candidates{
        candidate(kAnna, "Anna Naryshkina", "AN", 25, 50, -10),
        candidate(kSofia, "Sofia Dolgorukova", "SD", 22, 40, 10),
        candidate(kMaria, "Maria Sheremeteva", "MS", 20, 30, 30),
    };

    SearchWorld() {
        auto& blocked = candidates.front();
        blocked.availability = ui::MatchAvailability::Betrothed;
        blocked.availability_label = "Betrothed";
        blocked.denials = {{1, std::string(kRefusal)}};
    }

    ui::CandidateListView query(ui::FamilyId member, const ui::MarriageFilters& filters) const {
        ui::CandidateListView out;
        out.member = {member, "Ivan Golitsyn", "Golitsyn", "IG", 24, false};
        out.search = filters.search;
        out.faith = filters.faith;
        out.availability_filter = "Availability";
        out.sort_by = "Sort order";
        for (const auto& row : candidates) {
            const bool free = row.availability == ui::MatchAvailability::Free;
            if ((member == kOtherMember && free) ||
                (!filters.search.empty() && row.person.name.find(filters.search) == std::string::npos) ||
                (!filters.faith.empty() && filters.faith != row.faith_key)) {
                continue;
            }

            ++out.total;
            if (free) {
                ++out.available_count;
            }
            if ((free && filters.availability != ui::MarriageAvailability::Unavailable) ||
                (!free && filters.availability != ui::MarriageAvailability::Available)) {
                out.rows.push_back(row);
            }
        }
        switch (filters.order) {
            case ui::MarriageOrder::Benefit:
                std::ranges::sort(out.rows, std::greater{}, &ui::CandidateRowView::match_value);
                break;
            case ui::MarriageOrder::Relations:
                std::ranges::sort(out.rows, std::greater{}, &ui::CandidateRowView::relation);
                break;
            case ui::MarriageOrder::Age:
                std::ranges::sort(out.rows, {}, [](const auto& row) { return row.person.age; });
                break;
        }
        out.count_label = std::to_string(out.available_count) + " available";
        return out;
    }

    void bind(SearchFixture& fixture) const {
        fixture.window->set_query([this](ui::FamilyId member, const ui::MarriageFilters& filters) {
            return query(member, filters);
        });
    }
};

test::Layer relative_layer(const char* name, const test::Layer& sheet) {
    auto layer = test::find_layer(kBoard, name);
    layer.x -= sheet.x;
    layer.y -= sheet.y;
    return layer;
}

Rml::Element* row_for(SearchFixture& f, std::string_view name) {
    Rml::ElementList rows;
    f.el("match-list")->GetElementsByClassName(rows, "match-row");
    const auto row = std::ranges::find_if(rows, [&](auto* entry) {
        return entry->IsVisible(true) && entry->GetInnerRML().find(name) != std::string::npos;
    });
    REQUIRE_MESSAGE(row != rows.end(), "No candidate row for " << name);
    return *row;
}

}  // namespace

TEST_CASE("marriage search: board 04 sheet and controls use the scaled Penpot geometry") {
    const auto sheet = test::find_layer(kBoard, "Marriage candidate search");
    const auto filters = relative_layer("Marriage search filters", sheet);
    const auto search = relative_layer("Search field / имя или род", sheet);
    const auto tree = relative_layer("Button / К древу рода", sheet);
    const auto selected = relative_layer("Selected party / Софья", sheet);
    const auto discuss = relative_layer("Button / Обсудить условия", sheet);
    const auto first_row = relative_layer("Candidate / Софья Долгорукова", sheet);
    const auto fourth_row = relative_layer("Candidate / Анна Нарышкина", sheet);
    REQUIRE(sheet.found);
    REQUIRE(first_row.found);
    REQUIRE(fourth_row.found);

    SearchWorld world;
    world.candidates.push_back(candidate(ui::FamilyId(311), "Daria", "D", 21, 20, 0));
    world.candidates.push_back(candidate(ui::FamilyId(313), "Vera", "V", 23, 10, 0));
    for (const PixelSize size : {PixelSize{1920, 1080}, PixelSize{1280, 720}}) {
        CAPTURE(size.w);
        SearchFixture f(size, kDocument, kIcons);
        world.bind(f);
        REQUIRE(f.window->open(kMember));
        f.settle();

        const double scale = engine::design_ui_scale(size);
        auto* panel = f.el(kSheet);
        CHECK(std::abs(panel->GetAbsoluteLeft() - sheet.x * scale) <= 1.0);
        CHECK(std::abs(panel->GetAbsoluteTop() - sheet.y * scale) <= 1.0);
        CHECK(std::abs(panel->GetOffsetWidth() - sheet.w * scale) <= 1.0);
        CHECK(std::abs(panel->GetOffsetHeight() - sheet.h * scale) <= 1.0);
        f.check_rect("match-filters", filters, kSheet, scale);
        f.check_rect("match-search", search, kSheet, scale);
        f.check_rect("match-tree", tree, kSheet, scale);
        f.check_rect("match-selected", selected, kSheet, scale);
        f.check_rect("match-discuss", discuss, kSheet, scale);

        auto list_bounds = first_row;
        list_bounds.h = fourth_row.y + fourth_row.h - first_row.y;
        f.check_rect("match-list", list_bounds, kSheet, scale);
        auto* list = f.el("match-list");
        auto* fourth = row_for(f, "Daria");
        CHECK(std::abs(fourth->GetAbsoluteTop() - panel->GetAbsoluteTop() - fourth_row.y * scale) <= 1.0);
        CHECK(std::abs(fourth->GetOffsetHeight() - fourth_row.h * scale) <= 1.0);
        CHECK(list->GetScrollHeight() > list->GetClientHeight());
        list->SetScrollTop(list->GetScrollHeight());
        f.settle();
        auto* last = row_for(f, "Vera");
        CHECK(last->GetAbsoluteTop() >= list->GetAbsoluteTop());
        CHECK(last->GetAbsoluteTop() + last->GetOffsetHeight() <=
              list->GetAbsoluteTop() + list->GetClientHeight() + 1.0f);
    }
}

TEST_CASE("marriage search: filters update the results and keep selection by character id") {
    SearchWorld world;
    SearchFixture f(kDocument, kIcons);
    world.bind(f);
    REQUIRE(f.window->open(kMember));
    f.settle();
    CHECK(f.window->filters() == ui::MarriageFilters{});
    CHECK(f.window->selected() == kSofia);

    f.click(row_for(f, "Maria Sheremeteva"));
    CHECK(f.window->selected() == kMaria);
    f.click(f.el("match-sort"));
    CHECK(f.window->filters().order == ui::MarriageOrder::Relations);
    CHECK(f.window->selected() == kMaria);
    CHECK(row_for(f, "Maria Sheremeteva")->GetId() == "match-row-0");
    f.click(f.el("match-sort"));
    CHECK(f.window->filters().order == ui::MarriageOrder::Age);
    CHECK(f.window->selected() == kMaria);
    f.click(f.el("match-sort"));
    CHECK(f.window->filters().order == ui::MarriageOrder::Benefit);
    CHECK(f.window->selected() == kMaria);
    CHECK(row_for(f, "Maria Sheremeteva")->GetId() == "match-row-2");

    f.click(f.el("match-faith"));
    CHECK(f.window->filters().faith == "orthodox");
    f.click(f.el("match-faith"));
    CHECK(f.window->filters().faith.empty());

    f.click(f.el("match-availability"));
    CHECK(f.window->filters().availability == ui::MarriageAvailability::Available);
    CHECK_FALSE(f.has("match-row-2"));
    CHECK(f.window->selected() == kMaria);
    f.click(f.el("match-availability"));
    CHECK(f.window->filters().availability == ui::MarriageAvailability::Unavailable);
    CHECK(f.window->selected() == kAnna);
    CHECK_FALSE(f.has("match-row-1"));
    f.click(f.el("match-availability"));
    CHECK(f.window->filters().availability == ui::MarriageAvailability::All);
    CHECK(f.window->selected() == kAnna);
    CHECK(f.has("match-row-2"));

    f.click(f.el("match-search"));
    f.ui->context()->ProcessTextInput(Rml::String("no matching name"));
    f.settle();
    CHECK(f.window->filters().search == "no matching name");
    CHECK_FALSE(f.window->selected().valid());
    CHECK(f.has("match-empty"));
    CHECK_FALSE(f.has("match-row-0"));

    f.click(f.el("match-reset"));
    CHECK(f.window->filters() == ui::MarriageFilters{});
    CHECK(f.el("match-search")->GetAttribute<Rml::String>("value", "").empty());
    CHECK_FALSE(f.has("match-empty"));
    CHECK(f.window->selected() == kSofia);
}

TEST_CASE("marriage search: unavailable candidates remain inspectable and actions use current identities") {
    SearchWorld world;
    std::vector<SearchAction> actions;
    SearchFixture f(kDocument, kIcons);
    world.bind(f);
    f.window->set_handler([&](ui::MarriageSearchAction action, ui::FamilyId member, ui::FamilyId match) {
        actions.push_back({action, member, match});
    });
    REQUIRE(f.window->open(kMember));
    f.settle();
    CHECK(f.window->selected() == kSofia);

    f.click(row_for(f, "Anna Naryshkina"));
    CHECK(f.window->selected() == kAnna);
    REQUIRE(f.has("match-problem"));
    CHECK(f.text("match-problem").find(kRefusal) != std::string::npos);
    CHECK(f.el("match-discuss")->IsClassSet("is-disabled"));
    f.click(f.el("match-discuss"));
    CHECK(actions.empty());

    f.click(row_for(f, "Sofia Dolgorukova"));
    CHECK(f.window->selected() == kSofia);
    CHECK(actions.empty());

    REQUIRE(f.window->open(kOtherMember));
    f.settle();
    CHECK(f.window->member() == kOtherMember);
    CHECK(f.window->selected() == kAnna);
    CHECK(f.el("match-discuss")->IsClassSet("is-disabled"));

    REQUIRE(f.window->open(kMember));
    f.settle();
    CHECK(f.window->selected() == kSofia);
    std::erase_if(world.candidates, [](const auto& candidate) { return candidate.person.id == kSofia; });
    REQUIRE(f.window->refresh());
    f.settle();
    CHECK(f.window->selected() == kMaria);
    CHECK_FALSE(f.el("match-discuss")->IsClassSet("is-disabled"));
    CHECK(actions.empty());

    f.click(f.el("match-tree"));
    const SearchAction tree{ui::MarriageSearchAction::Tree, kMember, kMaria};
    REQUIRE(actions.size() == 1);
    CHECK(actions.back() == tree);

    REQUIRE(f.window->open(kMember));
    f.settle();
    REQUIRE(f.el("match-tree")->Focus());
    for (int i = 0; i < 12 && f.ui->context()->GetFocusElement() != f.el("match-discuss"); ++i) {
        f.key(Rml::Input::KI_TAB);
    }
    REQUIRE(f.ui->context()->GetFocusElement() == f.el("match-discuss"));
    f.key(Rml::Input::KI_RETURN);
    const SearchAction discuss{ui::MarriageSearchAction::Discuss, kMember, kMaria};
    REQUIRE(actions.size() == 2);
    CHECK(actions.back() == discuss);

    REQUIRE(f.window->open(kMember));
    f.settle();
    f.key(Rml::Input::KI_ESCAPE);
    const SearchAction back{ui::MarriageSearchAction::Back, kMember, kMaria};
    REQUIRE(actions.size() == 3);
    CHECK(actions.back() == back);
}
