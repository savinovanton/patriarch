#include "pat/content/campaign.hpp"
#include "pat/content/dynasty_scenario.hpp"
#include "pat/content/m1_scenario.hpp"
#include "pat/core/path_utf8.hpp"
#include "pat/game/autosave.hpp"
#include "pat/game/family_tree.hpp"
#include "pat/game/menu_save.hpp"
#include "pat/game/menu_save_view.hpp"
#include "pat/game/save_catalog.hpp"
#include "pat/game/save_loader.hpp"
#include "pat/game/succession_view.hpp"
#include "pat/mapdata/map_gen.hpp"
#include "pat/sim/demo_scenario.hpp"

#include <doctest/doctest.h>

#include <chrono>
#include <filesystem>
#include <optional>
#include <string>
#include <system_error>
#include <thread>
#include <utility>

#include "test_files.hpp"
#include "ui_loc_fixture.hpp"

using namespace pat;
using namespace std::chrono_literals;
using game::MenuSaveResult;
using game::SaveState;

namespace {

game::SaveStatus finish_save(game::MenuSave& save) {
    const auto deadline = std::chrono::steady_clock::now() + 10s;
    while (save.busy() && std::chrono::steady_clock::now() < deadline) {
        (void)save.poll();
        if (save.busy()) {
            std::this_thread::sleep_for(1ms);
        }
    }
    REQUIRE_FALSE(save.busy());
    return save.poll();
}

}  // namespace

TEST_CASE("menu save: a paused checkpoint resumes with its pending commands and matches the pause card") {
    test::TempDir dir("menu_checkpoint");
    sim::SimulationRunner runner(sim::demo::make_simulation({}));
    runner.start();
    runner.step(90);
    REQUIRE(runner.wait_for_ticks(90, 5000ms));
    game::MenuSave save;
    const auto folder = dir.path() / "saves";
    REQUIRE(save.begin_menu_save(&runner, folder, "Первая весна") == MenuSaveResult::Started);
    CHECK(save.busy());
    CHECK(save.begin_menu_save(&runner, folder, "Second") == MenuSaveResult::Busy);
    const auto status = finish_save(save);
    REQUIRE(status.state == SaveState::Done);
    CHECK(runner.running());
    CHECK(runner.speed() == sim::Speed::Paused);
    CHECK(runner.ticks_done() == 90);

    const auto& loc = test::ui_localizer();
    const auto card = game::current_menu_save(*runner.latest_snapshot(), loc);
    CHECK(card.name == "1 апреля 1703");
    const auto menu = game::menu_snapshot_from_catalog(game::scan_saves(folder), loc);
    REQUIRE(menu.saves.size() == 1);
    const auto& row = menu.saves.front();
    CHECK(row.name == "Первая весна");
    CHECK(row.date == card.date);
    CHECK(row.head == card.head);
    CHECK(row.season == card.season);
    CHECK(row.kind == ui::MenuSaveKind::Manual);

    auto loaded = game::load_game(status.path, content::SessionContent::demo());
    REQUIRE(loaded.simulation.has_value());
    REQUIRE_FALSE(loaded.simulation->pending_internal().empty());
    loaded.simulation->run_days(1);
    runner.step(1);
    REQUIRE(runner.wait_for_ticks(91, 5000ms));
    runner.stop();
    CHECK(runner.latest_snapshot()->compute_hash() == loaded.simulation->world().compute_hash());
}

TEST_CASE("menu save: succession keeps a named house and cannot overwrite a demo slot") {
    test::TempDir dir("menu_succession");
    game::MenuSave save;
    const auto& loc = test::ui_localizer();
    sim::SimulationRunner demo(sim::demo::make_simulation({}));
    demo.start();
    REQUIRE(save.begin_menu_save(&demo, dir.path(), "Завещание") == MenuSaveResult::Started);
    REQUIRE(finish_save(save).state == SaveState::Done);
    demo.stop();

    bool new_version = false;
    SUBCASE("legacy short scenario") {}
    SUBCASE("short scenario with manual marriage") {
        new_version = true;
    }
    const auto* house = content::succession_house("golitsyn");
    REQUIRE(house != nullptr);
    std::string legacy_id;
    if (new_version) {
        sim::SimulationRunner legacy(content::assemble_session(content::SessionContent::succession_v1(),
                                                               content::make_succession_scenario(7)));
        legacy.start();
        REQUIRE(save.begin_menu_save(&legacy, dir.path(), "Завещание") == MenuSaveResult::Started);
        const auto status = finish_save(save);
        REQUIRE(status.state == SaveState::Done);
        legacy_id = core::path_to_utf8(status.path.stem());
        legacy.stop();
    }
    const auto session =
        new_version ? content::SessionContent::succession_v2() : content::SessionContent::succession_v1();
    auto initial = new_version ? content::make_succession_v2_scenario(1, house->dynasty)
                               : content::make_succession_scenario(1, house->dynasty);
    sim::SimulationRunner runner(content::assemble_session(session, std::move(initial)));
    runner.start();
    const auto card = game::current_menu_save(*runner.latest_snapshot(), loc);
    CHECK(card.house == loc.format("dynasty.golitsyn.name"));
    REQUIRE(save.begin_menu_save(&runner, dir.path(), "Завещание") == MenuSaveResult::Started);
    const auto status = finish_save(save);
    REQUIRE(status.state == SaveState::Done);
    if (new_version) {
        CHECK(save.begin_menu_save(&runner, dir.path(), "Завещание", legacy_id) ==
              MenuSaveResult::Unavailable);
    }
    runner.stop();

    const auto entries = game::scan_saves(dir.path());
    CHECK(entries.size() == (new_version ? 3 : 2));
    auto loaded = game::load_game(status.path, session);
    REQUIRE(loaded.simulation.has_value());
    REQUIRE(loaded.summary.has_value());
    CHECK(loaded.summary->scenario == session.succession_scenario_key);
    CHECK(loaded.summary->dynasty_key == "golitsyn");
    const auto& restored = loaded.simulation->world();
    CHECK(game::viewpoint_dynasty(restored) == house->dynasty);
    const auto restored_card = game::current_menu_save(restored, loc);
    CHECK(restored_card.house == card.house);
    CHECK(restored_card.head == card.head);
    const auto setup_menu = game::succession_menu(loc, restored);
    CHECK(setup_menu.scenario_only);
    REQUIRE(setup_menu.houses.size() == content::kSuccessionHouses.size());
    CHECK(setup_menu.houses[house->dynasty.index()].id == house->key);
    CHECK(setup_menu.houses[house->dynasty.index()].name == card.house);

    auto without_head = restored;
    const auto head = without_head.dynasties().head[house->dynasty.index()];
    REQUIRE(without_head.die(head, sim::CauseOfDeath::OldAge));
    REQUIRE_FALSE(without_head.dynasties().head[house->dynasty.index()].valid());
    CHECK(game::family_tree_snapshot(loc, without_head).house == card.house);
    const auto hud = game::succession_hud(loc, restored);
    CHECK(hud.house == card.house_gen);
    REQUIRE(hud.resources.size() == 6);
    CHECK_FALSE(hud.resources[0].ready);
    CHECK(hud.resources[1].ready);
    CHECK(hud.resources[1].value == restored.dynasties().prestige[house->dynasty.index()].to_int());
    CHECK_FALSE(hud.resources[2].ready);
    CHECK_FALSE(hud.resources[3].ready);
    CHECK_FALSE(hud.resources[4].ready);
    CHECK_FALSE(hud.resources[5].ready);
    const auto owned = restored.provinces_of(house->dynasty);
    REQUIRE(owned.size() == 1);
    CHECK(game::succession_holding_name(loc, owned.front()) == loc.format("province.ru_tver.name"));
    CHECK(restored.compute_hash() == runner.latest_snapshot()->compute_hash());
}

TEST_CASE(
    "menu save: a founded campaign keeps the real head and house on the pause card and in the catalog") {
    test::TempDir dir("menu_founded_campaign");
    content::CampaignChoice choice;
    auto& founder = choice.founder.emplace();
    founder.custom = {"Соколин", "Соколиных", {}};
    founder.name = "ivan";
    founder.father = "petr";
    founder.province = "ru_tver";
    auto prepared = content::prepare_campaign(PATRIARCH_DATA_DIR, 7, std::nullopt, &choice);
    REQUIRE(prepared.has_value());
    auto& campaign = prepared.value();
    const auto* definition = campaign.definition.get();
    REQUIRE(definition != nullptr);
    sim::SimulationRunner runner(
        content::launch_campaign(campaign.session, std::move(campaign.world), campaign.commands));
    runner.start();

    const auto& loc = test::ui_localizer();
    const auto card = game::current_menu_save(*runner.latest_snapshot(), loc, nullptr, definition);
    CHECK(card.house == "Соколин");
    CHECK(card.house_gen == "Соколиных");
    CHECK(card.head == "Иван Петрович Соколин");
    CHECK(card.treasury != loc.format("ui.menu.load.unknown"));

    game::MenuSave save;
    REQUIRE(save.begin_menu_save(&runner, dir.path(), card.name, {}, nullptr, nullptr, definition, &loc) ==
            MenuSaveResult::Started);
    REQUIRE(finish_save(save).state == SaveState::Done);
    const auto entries = game::scan_saves(dir.path(), game::ScanOptions{campaign.session.content_hash});
    REQUIRE(entries.size() == 1);
    REQUIRE(entries[0].summary.has_value());
    CHECK(entries[0].summary->dynasty_key == "custom_house");
    CHECK(entries[0].summary->head_age == 30);
    const auto menu = game::menu_snapshot_from_catalog(entries, loc);
    REQUIRE(menu.saves.size() == 1);
    CHECK(menu.saves[0].house == card.house);
    CHECK(menu.saves[0].house_gen == card.house_gen);
    CHECK(menu.saves[0].head == card.head);
    CHECK(menu.saves[0].treasury == card.treasury);
}

TEST_CASE("menu save: M1 keeps its house and balance after the scenario world moves into the runner") {
    test::TempDir dir("menu_m1");
    const auto map = mapdata::generate_map(content::m1_map_params());
    auto loaded = content::load_m1_scenario(PATRIARCH_DATA_DIR, map, 7);
    REQUIRE(loaded.has_value());
    auto& scenario = loaded.value();
    const auto session = content::SessionContent::from_scenario(scenario);
    sim::SimulationRunner runner(content::assemble_session(session, std::move(scenario.world)));
    runner.start();
    const auto& loc = test::ui_localizer();
    const auto card = game::current_menu_save(*runner.latest_snapshot(), loc, &scenario.registry);
    CHECK(card.house != loc.format("ui.menu.load.unknown"));
    CHECK(card.treasury != loc.format("ui.menu.load.unknown"));
    game::MenuSave save;
    REQUIRE(save.begin_menu_save(&runner, dir.path(), card.name, {}, &scenario.registry) ==
            MenuSaveResult::Started);
    const auto status = finish_save(save);
    REQUIRE(status.state == SaveState::Done);
    const auto catalog = game::scan_saves(dir.path(), game::ScanOptions{session.content_hash});
    const auto menu = game::menu_snapshot_from_catalog(catalog, loc);
    REQUIRE(menu.saves.size() == 1);
    CHECK(menu.saves.front().house == card.house);
    CHECK(menu.saves.front().treasury == card.treasury);
    CHECK(game::load_game(status.path, session).outcome == game::LoadOutcome::Ok);
}

TEST_CASE("menu save: only the confirmed manual row can be replaced and its backup remains readable") {
    test::TempDir dir("menu_overwrite");
    sim::SimulationRunner runner(sim::demo::make_simulation({}));
    runner.start();
    game::MenuSave save;
    const auto& folder = dir.path();
    REQUIRE(save.begin_menu_save(&runner, folder, "A/B") == MenuSaveResult::Started);
    const auto first = finish_save(save);
    REQUIRE(first.state == SaveState::Done);
    const auto id = core::path_to_utf8(first.path.stem());
    const auto shown = game::scan_saves(folder);
    REQUIRE(shown.size() == 1);

    CHECK(save.begin_menu_save(&runner, folder, "A/B") == MenuSaveResult::ConfirmOverwrite);
    CHECK(save.begin_menu_save(&runner, folder, "A/B", "../wrong") == MenuSaveResult::Unavailable);
    CHECK(save.begin_menu_save(&runner, folder, "New", id) == MenuSaveResult::Unavailable);
    CHECK_FALSE(std::filesystem::exists(game::backup_path_of(first.path)));
    // A different display name sanitizes to the same stem, so it gets a new file.
    REQUIRE(save.begin_menu_save(&runner, folder, "A:B") == MenuSaveResult::Started);
    const auto other = finish_save(save);
    REQUIRE(other.state == SaveState::Done);
    CHECK(other.path != first.path);

    runner.step(1);
    REQUIRE(runner.wait_for_ticks(1, 5000ms));
    REQUIRE(save.begin_menu_save(&runner, folder, "A/B", id, nullptr, &shown.front()) ==
            MenuSaveResult::Started);
    const auto second = finish_save(save);
    REQUIRE(second.state == SaveState::Done);
    CHECK(second.path == first.path);
    // The slot still has the same name and id, but an old confirmation no longer describes it.
    CHECK(save.begin_menu_save(&runner, folder, "A/B", id, nullptr, &shown.front()) ==
          MenuSaveResult::ConfirmOverwrite);
    const auto before = sim::read_save_summary(game::backup_path_of(first.path));
    const auto after = sim::read_save_summary(first.path);
    REQUIRE(before.has_value());
    REQUIRE(after.has_value());
    REQUIRE(before.value().summary.has_value());
    REQUIRE(after.value().summary.has_value());
    CHECK(before.value().summary->tick == 0);
    CHECK(after.value().summary->tick == 1);
}

TEST_CASE("menu save: invalid names, a missing runner and protected slots cannot trigger overwrites") {
    test::TempDir dir("menu_slots");
    const auto& folder = dir.path();
    game::MenuSave save;
    CHECK(save.begin_menu_save(nullptr, folder, "Name") == MenuSaveResult::Unavailable);
    sim::SimulationRunner runner(sim::demo::make_simulation({}));
    runner.start();
    CHECK(save.begin_menu_save(&runner, {}, "Name") == MenuSaveResult::Unavailable);
    CHECK(save.begin_menu_save(&runner, folder, " ") == MenuSaveResult::InvalidName);
    CHECK(save.begin_menu_save(&runner, folder, std::string(65, 'x')) == MenuSaveResult::InvalidName);
    const auto quick = game::quick_save_path(folder);
    const auto snapshot = runner.latest_snapshot();
    auto summary = sim::summary_from_world(*snapshot);
    summary.kind = sim::SaveKind::Quick;
    const auto bytes = sim::serialize_save(*snapshot, {}, summary);
    REQUIRE(sim::write_file_atomic(quick, bytes).has_value());
    CHECK(save.begin_menu_save(&runner, folder, "_quick", "_quick") == MenuSaveResult::Unavailable);
    REQUIRE(save.begin_menu_save(&runner, folder, "_quick") == MenuSaveResult::Started);
    const auto status = finish_save(save);
    REQUIRE(status.state == SaveState::Done);
    CHECK(status.path != quick);
    const auto untouched = sim::read_file(quick);
    REQUIRE(untouched.has_value());
    CHECK(untouched.value() == bytes);
}

TEST_CASE("menu save: a destination that appears before capture is preserved") {
    test::TempDir dir("menu_race");
    game::MenuSave save;
    sim::SimulationRunner runner(sim::demo::make_simulation({}));
    runner.start();
    REQUIRE(save.begin_menu_save(&runner, dir.path(), "One") == MenuSaveResult::Started);
    const auto path = dir.path() / "One.psv";
    test::write_text(path, "unexpected file");
    CHECK(finish_save(save).state == SaveState::Failed);
    CHECK(test::read_text(path) == "unexpected file");
}

TEST_CASE("menu save: a slot changed while writing is not replaced or moved over its backup") {
    test::TempDir dir("menu_sync");
    sim::SimulationRunner runner(sim::demo::make_simulation({}));
    runner.start();
    game::MenuSave first;
    REQUIRE(first.begin_menu_save(&runner, dir.path(), "One") == MenuSaveResult::Started);
    const auto previous = finish_save(first);
    REQUIRE(previous.state == SaveState::Done);
    const auto backup = game::backup_path_of(previous.path);
    test::write_text(backup, "previous backup");
    game::SaveServiceOptions options;
    options.writer = [](const auto& path, auto bytes, const auto& policy) {
        test::write_text(path, "external change");
        return core::write_file_atomic(path, bytes, policy);
    };
    game::MenuSave writer(std::move(options));
    REQUIRE(writer.begin_menu_save(&runner, dir.path(), "One", "One") == MenuSaveResult::Started);
    const auto rejected = finish_save(writer);
    CHECK(rejected.state == SaveState::Failed);
    CHECK(rejected.error == game::SaveErrorClass::SlotChanged);
    CHECK(test::read_text(previous.path) == "external change");
    CHECK(test::read_text(backup) == "previous backup");
    CHECK_FALSE(std::filesystem::exists(dir.path() / "One.psv.tmp"));
}

TEST_CASE("menu save: a failed write never signals that leaving is safe") {
    test::TempDir dir("menu_disk_failure");
    game::SaveServiceOptions options;
    options.writer = [](const auto&, auto, const auto&) {
        return core::Result<void, core::FileIoError>::err(core::FileIoError{
            core::FileIoStage::kWrite, std::make_error_code(std::errc::no_space_on_device)});
    };
    game::MenuSave save(std::move(options));
    sim::SimulationRunner runner(sim::demo::make_simulation({}));
    runner.start();
    REQUIRE(save.begin_menu_save(&runner, dir.path(), "One") == MenuSaveResult::Started);
    const auto status = finish_save(save);
    CHECK(status.state == SaveState::Failed);
    CHECK(status.error == game::SaveErrorClass::DiskFull);
    CHECK(save.poll().state == SaveState::Failed);
    CHECK(runner.running());
    CHECK_FALSE(std::filesystem::exists(status.path));
}
