#include "pat/ui/family_tree_layout.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <vector>

namespace {

using namespace pat::ui;

FamilyPerson person(std::uint32_t id, FamilyId father = {}, FamilyId mother = {}, FamilyId spouse = {}) {
    FamilyPerson result;
    result.id = FamilyId(id);
    result.father = father;
    result.mother = mother;
    result.spouse = spouse;
    return result;
}

FamilyTreeSnapshot family() {
    FamilyTreeSnapshot tree;
    tree.people = {person(0, {}, {}, FamilyId(1)),
                   person(1, {}, {}, FamilyId(0)),
                   person(2, FamilyId(0), FamilyId(1), FamilyId(3)),
                   person(3, {}, {}, FamilyId(2)),
                   person(4, FamilyId(0), FamilyId(1)),
                   person(5, FamilyId(2), FamilyId(3)),
                   person(6, FamilyId(2), FamilyId(3)),
                   person(7, FamilyId(5))};
    tree.people[3].member = false;
    return tree;
}

const FamilyNode* node(const FamilyLayout& layout, std::uint32_t id) {
    const auto it = std::find_if(layout.nodes.begin(), layout.nodes.end(), [id](const auto& value) {
        return value.id == FamilyId(id);
    });
    return it == layout.nodes.end() ? nullptr : &*it;
}

void check_geometry(const FamilyLayout& layout) {
    for (const auto& a : layout.nodes) {
        CHECK(a.x >= 0);
        CHECK(a.y >= 0);
        CHECK(a.x + kFamilyCardWidth <= layout.width);
        CHECK(a.y + kFamilyCardHeight <= layout.height);
        for (const auto& b : layout.nodes) {
            if (a.id < b.id) {
                CHECK((a.x + kFamilyCardWidth <= b.x || b.x + kFamilyCardWidth <= a.x ||
                       a.y + kFamilyCardHeight <= b.y || b.y + kFamilyCardHeight <= a.y));
            }
        }
    }
    for (const auto& line : layout.lines) {
        CHECK((line.x1 == line.x2 || line.y1 == line.y2));
        CHECK(std::min(line.x1, line.x2) >= 0);
        CHECK(std::max(line.x1, line.x2) <= layout.width);
        CHECK(std::min(line.y1, line.y2) >= 0);
        CHECK(std::max(line.y1, line.y2) <= layout.height);
        for (const auto& card : layout.nodes) {
            if (line.x1 == line.x2) {
                CHECK_FALSE((line.x1 > card.x && line.x1 < card.x + kFamilyCardWidth &&
                             std::max(line.y1, line.y2) > card.y &&
                             std::min(line.y1, line.y2) < card.y + kFamilyCardHeight));
            } else {
                CHECK_FALSE((line.y1 > card.y && line.y1 < card.y + kFamilyCardHeight &&
                             std::max(line.x1, line.x2) > card.x &&
                             std::min(line.x1, line.x2) < card.x + kFamilyCardWidth));
            }
        }
    }
}

}  // namespace

TEST_CASE("family layout handles empty and singleton snapshots") {
    FamilyTreeSnapshot tree;
    CHECK(layout_family_tree(tree, {}) == FamilyLayout{});
    tree.people.push_back(person(0));
    const auto layout = layout_family_tree(tree, {});
    REQUIRE(layout.nodes.size() == 1);
    CHECK(layout.nodes[0].id == FamilyId(0));
    CHECK_FALSE(layout.nodes[0].has_children);
    CHECK(layout.lines.empty());
    check_geometry(layout);
}

TEST_CASE("family layout keeps spouses adjacent and descendants below their parents") {
    const auto tree = family();
    const auto layout = layout_family_tree(tree, {});
    REQUIRE(layout.nodes.size() == tree.people.size());
    for (const auto& p : tree.people) {
        const auto* current = node(layout, p.id.value());
        REQUIRE(current != nullptr);
        if (p.spouse.valid()) {
            const auto* spouse = node(layout, p.spouse.value());
            REQUIRE(spouse != nullptr);
            CHECK(current->y == spouse->y);
            CHECK(std::max(current->x, spouse->x) - std::min(current->x, spouse->x) == kFamilyCardWidth + 20);
        }
        for (auto parent : {p.father, p.mother}) {
            if (parent.valid()) {
                const auto* ancestor = node(layout, parent.value());
                REQUIRE(ancestor != nullptr);
                CHECK(current->y > ancestor->y + kFamilyCardHeight);
                CHECK(ancestor->has_children);
            }
        }
    }
    CHECK(layout.height <= 578);
    CHECK(std::count_if(layout.lines.begin(), layout.lines.end(), [](const auto& l) { return l.spouses; }) ==
          2);
    check_geometry(layout);
}

TEST_CASE("family layout keeps a childless late spouse in the branch without displacing a new marriage") {
    FamilyTreeSnapshot tree;
    tree.people = {person(0), person(1), person(2)};
    tree.people[0].former_spouses = {FamilyId(1)};
    tree.people[1].former_spouses = {FamilyId(0)};
    tree.people[1].archived = true;
    tree.people[1].member = false;
    FamilyTreeFilter filter;
    filter.branch = FamilyId(0);
    const auto widowed = layout_family_tree(tree, filter);
    REQUIRE(widowed.nodes.size() == 2);
    REQUIRE(widowed.lines.size() == 1);
    CHECK(widowed.lines.front().spouses);
    check_geometry(widowed);
    tree.people[0].spouse = FamilyId(2);
    tree.people[2].spouse = FamilyId(0);
    const auto remarried = layout_family_tree(tree, filter);
    REQUIRE(remarried.nodes.size() == 3);
    REQUIRE(remarried.lines.size() == 1);
    REQUIRE(node(remarried, 2) != nullptr);
    CHECK(remarried.lines.front().x2 == node(remarried, 2)->x);
    check_geometry(remarried);
    filter.living_only = true;
    CHECK(layout_family_tree(tree, filter).nodes.size() == 2);
}

TEST_CASE("family layout is independent of person and filter ordering") {
    auto tree = family();
    FamilyTreeFilter filter;
    filter.collapsed = {FamilyId(2), FamilyId(5)};
    const auto expected = layout_family_tree(tree, filter);
    std::reverse(tree.people.begin(), tree.people.end());
    std::reverse(filter.collapsed.begin(), filter.collapsed.end());
    CHECK(layout_family_tree(tree, filter) == expected);
}

TEST_CASE("family layout living filter removes dead and archived relatives independently") {
    auto tree = family();
    tree.people[0].archived = true;
    tree.people[1].death_year = 1700;
    FamilyTreeFilter filter;
    filter.living_only = true;
    const auto layout = layout_family_tree(tree, filter);
    CHECK(node(layout, 0) == nullptr);
    CHECK(node(layout, 1) == nullptr);
    CHECK(layout.nodes.size() == tree.people.size() - 2);
    CHECK(layout_family_tree(tree, {}).nodes.size() == tree.people.size());
    check_geometry(layout);
}

TEST_CASE(
    "family layout branch includes descendants and external spouses but excludes ancestors and siblings") {
    const auto tree = family();
    FamilyTreeFilter filter;
    filter.branch = FamilyId(2);
    const auto layout = layout_family_tree(tree, filter);
    CHECK(layout.nodes.size() == 5);
    CHECK(node(layout, 0) == nullptr);
    CHECK(node(layout, 1) == nullptr);
    CHECK(node(layout, 4) == nullptr);
    CHECK(node(layout, 3) != nullptr);
    CHECK(node(layout, 7) != nullptr);
    check_geometry(layout);
    filter.branch = FamilyId(999);
    CHECK(layout_family_tree(tree, filter) == FamilyLayout{});
}

TEST_CASE("family layout collapse preserves parent and removes descendants and their external spouse") {
    auto tree = family();
    tree.people.push_back(person(8, {}, {}, FamilyId(5)));
    tree.people.back().member = false;
    tree.people[5].spouse = FamilyId(8);
    FamilyTreeFilter filter;
    filter.collapsed = {FamilyId(2)};
    const auto layout = layout_family_tree(tree, filter);
    REQUIRE(node(layout, 2) != nullptr);
    CHECK(node(layout, 2)->has_children);
    CHECK(node(layout, 3) != nullptr);
    for (auto id : {5u, 6u, 7u, 8u}) {
        CHECK(node(layout, id) == nullptr);
    }
    CHECK(layout_family_tree(tree, {}).nodes.size() == tree.people.size());
    check_geometry(layout);
}

TEST_CASE("family layout handles missing parents and one-sided spouse links") {
    FamilyTreeSnapshot tree;
    tree.people = {person(0), person(1, {}, {}, FamilyId(0)), person(2, FamilyId(900), FamilyId(0))};
    const auto layout = layout_family_tree(tree, {});
    REQUIRE(node(layout, 0) != nullptr);
    REQUIRE(node(layout, 1) != nullptr);
    REQUIRE(node(layout, 2) != nullptr);
    CHECK(node(layout, 0)->y == node(layout, 1)->y);
    CHECK(node(layout, 2)->y > node(layout, 0)->y);
    check_geometry(layout);
}

TEST_CASE("family layout routes skip-generation parents outside all cards") {
    FamilyTreeSnapshot tree;
    tree.people = {person(0), person(1, FamilyId(0)), person(2, FamilyId(1), FamilyId(0))};
    const auto layout = layout_family_tree(tree, {});
    CHECK(layout.nodes.size() == 3);
    check_geometry(layout);
}

TEST_CASE("family layout terminates on cycles self-links and duplicate ids") {
    FamilyTreeSnapshot tree;
    tree.people = {person(0, FamilyId(2)),
                   person(1, FamilyId(0)),
                   person(2, FamilyId(1)),
                   person(3, FamilyId(3), {}, FamilyId(3)),
                   person(3),
                   FamilyPerson{}};
    const auto layout = layout_family_tree(tree, {});
    CHECK(layout.nodes.size() == 4);
    check_geometry(layout);
    std::reverse(tree.people.begin(), tree.people.end());
    CHECK(layout_family_tree(tree, {}) == layout);
    FamilyTreeFilter filter;
    filter.branch = FamilyId(0);
    filter.collapsed = {FamilyId(1)};
    check_geometry(layout_family_tree(tree, filter));
}

TEST_CASE("family layout handles deep and broad families without recursive traversal") {
    FamilyTreeSnapshot tree;
    constexpr std::uint32_t kCount = 600;
    for (std::uint32_t i = 0; i < kCount; ++i) {
        tree.people.push_back(person(i, i == 0 ? FamilyId{} : FamilyId(i - 1)));
    }
    const auto deep = layout_family_tree(tree, {});
    REQUIRE(deep.nodes.size() == kCount);
    CHECK(deep.nodes.back().y > deep.nodes.front().y);
    CHECK(deep.width < 974);
    for (auto& p : tree.people) {
        if (p.id.value() != 0) {
            p.father = FamilyId(0);
        }
    }
    const auto broad = layout_family_tree(tree, {});
    REQUIRE(broad.nodes.size() == kCount);
    CHECK(broad.height < 578);
    for (std::size_t i = 2; i < broad.nodes.size(); ++i) {
        CHECK(broad.nodes[i].x >= broad.nodes[i - 1].x + kFamilyCardWidth);
    }
    std::reverse(tree.people.begin(), tree.people.end());
    CHECK(layout_family_tree(tree, {}) == broad);
}
