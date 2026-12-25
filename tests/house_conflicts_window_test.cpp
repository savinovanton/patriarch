#include "pat/ui/house_council_window.hpp"

#include <doctest/doctest.h>

#include <filesystem>

#include "ui_window_fixture.hpp"

namespace {
using namespace pat;
using Fixture = test::UiWindowFixture<ui::HouseCouncilWindow>;
using Page = ui::HouseCouncilWindow::Page;
const auto icons = std::filesystem::path(PATRIARCH_ASSETS_DIR) / "ui" / "patriarch" / "icons";
constexpr ui::FamilyId a(12), b(31);

ui::HouseConflictsView conflicts() {
    ui::HouseConflictsView result;
    result.unity = core::Fixed32::from_int(63);
    ui::PairConflictView pair;
    pair.a = a;
    pair.b = b;
    pair.name_a = "First person";
    pair.name_b = "Second person";
    pair.effective_level = ui::RelationLevel::Feud;
    pair.sources_ab.push_back({42, {}, core::Fixed32::from_int(-5), "Спор за наследство"});
    pair.sources_ba = pair.sources_ab;
    pair.sources_ba.push_back({43, {}, core::Fixed32::from_int(-3), "Обошли при назначении"});
    result.pairs.push_back(pair);
    return result;
}
}  // namespace

TEST_CASE("house conflicts: availability and empty page follow the supplied snapshot") {
    Fixture f("house_council.rml", icons);
    ui::HouseCouncilSnapshot book;
    book.house = "Example House";
    f.window->set_snapshot(book);
    f.window->open();
    f.settle();
    CHECK_FALSE(f.has("house-conflicts-link"));
    f.window->set_conflicts({});
    f.settle();
    REQUIRE(f.has("house-conflicts-link"));
    auto* label = f.el("house-conflicts-link-label");
    auto* link = f.el("house-conflicts-link");
    auto* art = f.el("house-council-art");
    auto* close = f.el("house-close");
    REQUIRE(label != nullptr);
    REQUIRE(link != nullptr);
    REQUIRE(art != nullptr);
    REQUIRE(close != nullptr);
    CHECK(label->GetOffsetWidth() > 0);
    CHECK(label->GetOffsetHeight() > 0);
    CHECK(link->GetAbsoluteLeft() + link->GetOffsetWidth() <= art->GetAbsoluteLeft());
    CHECK(link->GetAbsoluteLeft() + link->GetOffsetWidth() <= close->GetAbsoluteLeft());
    f.click(f.el("house-conflicts-link"));
    CHECK(f.window->page() == Page::Conflicts);
    CHECK(f.el("house-conflicts-empty")->IsVisible(true));
    f.window->clear_conflicts();
    f.settle();
    CHECK(f.window->page() == Page::Council);
    CHECK_FALSE(f.el("house-conflicts-empty")->IsVisible(true));
    CHECK_FALSE(f.has("house-conflicts-link"));
}

TEST_CASE("house conflicts: names open characters and mediation respects preview") {
    Fixture f("house_council.rml", icons);
    ui::HouseCouncilSnapshot book;
    book.house = "Example House";
    f.window->set_snapshot(book);
    f.window->set_conflicts(conflicts());
    bool allowed = false;
    int submitted = 0;
    ui::FamilyId opened;
    f.window->set_open_handler([&](ui::FamilyId id) { opened = id; });
    f.window->set_mediation_preview_handler([&](ui::FamilyId first, ui::FamilyId second) {
        CHECK(first == a);
        CHECK(second == b);
        ui::MediationPreview preview;
        preview.allowed = allowed;
        return preview;
    });
    f.window->set_mediation_handler([&](ui::FamilyId first, ui::FamilyId second) {
        CHECK(first == a);
        CHECK(second == b);
        ++submitted;
    });
    f.window->open(Page::Conflicts);
    f.settle();
    REQUIRE(f.has("house-conflict-a-0"));
    const auto summary = f.text("house-conflict-list");
    CHECK(summary.find("Спор за наследство · Обошли при назначении") != std::string::npos);
    CHECK(summary.find("Спор за наследство") == summary.rfind("Спор за наследство"));
    f.click(f.el("house-conflict-a-0"));
    CHECK(opened == a);
    f.window->resume_conflicts();
    allowed = true;
    f.window->set_conflicts(conflicts());
    f.settle();
    CHECK(f.window->page() == Page::Conflicts);
    CHECK(submitted == 0);
    f.click(f.el("house-conflict-mediate-0"));
    CHECK(submitted == 1);
}
