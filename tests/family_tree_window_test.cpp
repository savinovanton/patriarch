#include "pat/ui/family_tree_window.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "ui_window_fixture.hpp"

namespace {
using namespace pat::ui;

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

struct FamilyFixture : pat::test::UiWindowFixture<FamilyTreeWindow> {
    FamilyTreeSnapshot snapshot;
    std::vector<FamilyId> opened;
    int closed = 0;

    FamilyFixture() : UiWindowFixture("family_tree.rml") {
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
    std::string card_id(FamilyId id) const { return "family-person-" + std::to_string(id.value()); }
    bool card_exists(FamilyId id) const { return window->document()->GetElementById(card_id(id)) != nullptr; }
    void press_card(FamilyId id) { press(card_id(id).c_str()); }
};
}  // namespace

TEST_CASE_FIXTURE(FamilyFixture, "family tree window: selection, living character and succession links") {
    CHECK(window->visible());
    CHECK(text("family-house") == "Голицыны");
    CHECK(window->selected() == snapshot.head);
    CHECK(text("family-selected-name") == "Пётр Голицын");
    CHECK(el("family-sheet")->GetOffsetWidth() == doctest::Approx(1764));
    CHECK(el("family-viewport")->GetOffsetWidth() == doctest::Approx(974));
    CHECK(el("family-viewport")->GetOffsetHeight() == doctest::Approx(578));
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
}

TEST_CASE_FIXTURE(FamilyFixture, "family tree window: branches and selection survive snapshot updates") {
    press("family-collapse");
    CHECK_FALSE(card_exists(snapshot.heir));
    CHECK(window->selected() == snapshot.head);
    auto head = std::find_if(snapshot.people.begin(), snapshot.people.end(), [this](const auto& person) {
        return person.id == snapshot.head;
    });
    REQUIRE(head != snapshot.people.end());
    ++head->age;
    std::reverse(snapshot.people.begin(), snapshot.people.end());
    refresh();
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
