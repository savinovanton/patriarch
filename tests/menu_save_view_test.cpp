#include "pat/core/path_utf8.hpp"
#include "pat/game/menu_save_view.hpp"
#include "pat/sim/date.hpp"
#include "pat/sim/save.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <array>
#include <cstdint>
#include <limits>
#include <string_view>

#include "test_files.hpp"
#include "ui_loc_fixture.hpp"

using namespace pat;

TEST_CASE("menu saves: an empty catalogue is a real first run") {
    const auto menu = game::menu_snapshot_from_catalog({}, test::ui_localizer());
    CHECK_FALSE(menu.placeholder);
    CHECK(menu.saves.empty());
}

TEST_CASE("menu saves: the file stem identifies a real save and the summary supplies localized fields") {
    test::TempDir dir("menu_save_view");
    const sim::World world(sim::Date::from_ymd(1703, 1, 1), 7);
    auto summary = sim::summary_from_world(world);
    summary.dynasty_key = "golitsyn";
    summary.head_name = "Михаил Голицын";
    summary.name = "Первая зима";
    summary.treasury = 124899;
    const auto path = dir.path() / core::path_from_utf8("Летопись.psv");
    const auto bytes = sim::serialize_save(world, {}, summary);
    REQUIRE(sim::write_file_atomic(path, bytes).has_value());

    const auto catalog = game::scan_saves(dir.path());
    const auto menu = game::menu_snapshot_from_catalog(catalog, test::ui_localizer());
    REQUIRE(menu.saves.size() == 1);
    CHECK_FALSE(menu.placeholder);
    const auto& save = menu.saves.front();
    CHECK(save.compatible);
    CHECK_FALSE(save.corrupt);
    CHECK_FALSE(save.foreign_content);
    CHECK(save.kind == ui::MenuSaveKind::Manual);
    CHECK(save.id == "Летопись");
    CHECK(save.name == "Первая зима");
    CHECK(save.house == "Голицыны");
    CHECK(save.house_gen == "Голицыных");
    CHECK(save.head == "Михаил Голицын");
    CHECK(save.date == "1 января 1703");
    CHECK(save.season == "Зима");
    CHECK(save.treasury == "1\u00a0248 ₽");
}

TEST_CASE("menu saves: catalogue order and reasons for blocked saves survive projection") {
    std::array<game::SaveEntry, 4> catalog{};
    catalog[0].file_stem = "broken";
    catalog[0].cls = game::SaveClass::Corrupt;
    catalog[1].file_stem = "future";
    catalog[1].cls = game::SaveClass::Newer;
    catalog[1].summary.emplace().kind = sim::SaveKind::AutoExit;
    catalog[2].file_stem = "foreign";
    catalog[2].cls = game::SaveClass::ForeignContent;
    catalog[2].summary.emplace().kind = sim::SaveKind::Quick;
    catalog[3].file_stem = "current";
    catalog[3].cls = game::SaveClass::Compatible;
    auto& summary = catalog[3].summary.emplace();
    summary.kind = sim::SaveKind::Auto;
    summary.date = sim::Date::from_ymd(1703, 5, 1).days();
    summary.dynasty_key = "unknown_house";
    auto english = test::load_ui_localizer_with_english();
    const std::string_view chain[] = {"en", "ru"};
    REQUIRE(english.set_chain(chain) == 2);
    const auto menu = game::menu_snapshot_from_catalog(catalog, english);
    REQUIRE(menu.saves.size() == 4);
    const auto& saves = menu.saves;
    CHECK(saves[0].name == "broken");
    CHECK_FALSE(saves[0].compatible);
    CHECK(saves[0].corrupt);
    CHECK_FALSE(saves[0].foreign_content);
    CHECK(saves[1].id == "future");
    CHECK_FALSE(saves[1].compatible);
    CHECK_FALSE(saves[1].corrupt);
    CHECK_FALSE(saves[1].foreign_content);
    CHECK(saves[1].kind == ui::MenuSaveKind::AutoExit);
    CHECK(saves[2].id == "foreign");
    CHECK_FALSE(saves[2].compatible);
    CHECK_FALSE(saves[2].corrupt);
    CHECK(saves[2].foreign_content);
    CHECK(saves[2].kind == ui::MenuSaveKind::Quick);
    CHECK(saves[3].id == "current");
    CHECK(saves[3].compatible);
    CHECK(saves[3].kind == ui::MenuSaveKind::Auto);
    CHECK(saves[3].name.empty());
    CHECK(saves[3].date == "May 1, 1703");
    CHECK(saves[3].season == "Весна");
    CHECK(saves[3].house == "—");
    CHECK(saves[3].house_gen == "—");
    CHECK(saves[3].treasury == "—");
    CHECK(saves[3].head == "—");
}

TEST_CASE("menu saves: legacy files show a file date and untrusted numbers stay safe") {
    std::array<game::SaveEntry, 3> catalog{};
    for (auto& entry : catalog) {
        entry.cls = game::SaveClass::Compatible;
    }
    catalog[0].file_stem = "legacy";
    catalog[0].format_version = sim::kSaveFormatVersionLegacy;
    catalog[0].file_mtime = 1704067200;
    catalog[1].file_stem = "untitled";
    auto& summary = catalog[1].summary.emplace();
    summary.date = std::numeric_limits<std::int32_t>::min();
    summary.treasury = std::numeric_limits<std::int64_t>::min();
    catalog[2].summary.emplace().treasury = 0;
    const auto menu = game::menu_snapshot_from_catalog(catalog, test::ui_localizer());
    REQUIRE(menu.saves.size() == 3);
    const auto& saves = menu.saves;
    CHECK(saves[0].compatible);
    CHECK(saves[0].name == "legacy");
    CHECK(saves[0].date == "2024-01-01");
    CHECK(saves[0].season == "Старое сохранение");
    CHECK(saves[1].name == "untitled");
    CHECK(saves[1].date == "—");
    CHECK(saves[1].season == "—");
    CHECK(saves[1].treasury == "—");
    CHECK(saves[2].treasury == "0 ₽");
}
