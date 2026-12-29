// SAVE-A2..A6 acceptance: real populated M1 sessions through the game save/menu services.
// Timer and wall clocks are supplied; worker completion is synchronized without real-time sleeps.
#include "pat/content/campaign.hpp"
#include "pat/content/m1_scenario.hpp"
#include "pat/content/session_assembly.hpp"
#include "pat/core/path_utf8.hpp"
#include "pat/game/autosave.hpp"
#include "pat/game/menu_restore.hpp"
#include "pat/game/menu_save.hpp"
#include "pat/game/menu_save_view.hpp"
#include "pat/game/save_catalog.hpp"
#include "pat/game/save_loader.hpp"
#include "pat/game/save_service.hpp"
#include "pat/sim/runner.hpp"
#include "pat/sim/save.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <utility>

#include "save_campaign_fixture.hpp"
#include "test_files.hpp"
#include "ui_loc_fixture.hpp"

namespace {
using namespace pat;
using namespace std::chrono_literals;
constexpr std::int64_t kInterval = 10 * 60'000;

game::SaveServiceOptions save_options(std::atomic<std::int64_t>& wall) {
    game::SaveServiceOptions options;
    options.busy_retry_delay_ms = 0;
    options.clock = [&wall] { return wall.load(); };
    return options;
}

struct RecoverySession {
    explicit RecoverySession(const char* tag)
        : directory(tag), scenario(test::prepare_save_campaign()), session(scenario.session),
          simulation(content::launch_campaign(session, std::move(scenario.world), scenario.commands)),
          service(save_options(wall)) {
        REQUIRE(simulation.world().provinces().size() == content::kM1ProvinceCount);
        REQUIRE(simulation.world().living().size() == 103);
        REQUIRE(simulation.world().game().setup.present);
        REQUIRE(simulation.world().crisis().realm.enabled == 1);
        REQUIRE(simulation.world().economy_present());
    }

    game::SaveContext context() const {
        game::SaveContext result;
        result.summary = game::menu_save_summary(
            simulation.world(), nullptr, scenario.definition.get(), &test::ui_localizer());
        result.mark.tick = simulation.world().calendar().tick_count();
        return result;
    }

    void finish() {
        REQUIRE(service.capture(simulation.snapshot(), simulation.pending_internal()));
        service.wait_idle();
        REQUIRE(service.status().state == game::SaveState::Done);
    }

    test::TempDir directory;
    content::PreparedCampaign scenario;
    const content::SessionContent& session;
    sim::Simulation simulation;
    std::atomic<std::int64_t> wall{1'700'000'000};
    game::SaveService service;
};

// Menu adapters expose frame polling rather than a blocking wait. Yield lets their workers progress;
// the deadline is only a deadlock guard, not an assertion about save/load performance.
game::SaveStatus finish_menu_save(game::MenuSave& save) {
    const auto deadline = std::chrono::steady_clock::now() + 30s;
    while (save.busy() && std::chrono::steady_clock::now() < deadline) {
        (void)save.poll();
        std::this_thread::yield();
    }
    REQUIRE_FALSE(save.busy());
    return save.poll();
}

std::unique_ptr<game::LoadResult> finish_menu_restore(game::MenuRestore& menu) {
    const auto deadline = std::chrono::steady_clock::now() + 30s;
    while (std::chrono::steady_clock::now() < deadline) {
        if (auto result = menu.poll()) {
            return result;
        }
        std::this_thread::yield();
    }
    REQUIRE_MESSAGE(false, "menu restore worker did not complete");
    return {};
}
}  // namespace

TEST_CASE("SAVE-A2/A3: populated M1 rotates three autosaves and Continue skips a damaged latest header") {
    RecoverySession f("save_acceptance_rotation");
    game::AutosaveScheduler scheduler(f.service, f.directory.path(), game::AutosaveSettings{10, true});
    scheduler.start(0, f.context().mark);
    std::array<sim::WorldHash, 4> saved{};
    for (std::size_t round = 0; round < saved.size(); ++round) {
        f.simulation.run_days(3);
        saved[round] = f.simulation.world().compute_hash();
        f.wall = 1'700'000'000 + 100 * static_cast<std::int64_t>(round + 1);
        const auto requested = scheduler.poll(kInterval * static_cast<std::int64_t>(round + 1), f.context());
        REQUIRE(requested.has_value());
        REQUIRE(*requested == game::RequestOutcome::Queued);
        f.finish();
    }
    const auto catalog = game::scan_saves(f.directory.path(), game::ScanOptions{f.session.content_hash});
    REQUIRE(catalog.size() == 3);
    const std::array<std::size_t, 3> rounds{3, 1, 2};
    std::array<std::string, 3> unchanged{};
    for (int slot = 1; slot <= 3; ++slot) {
        const auto index = static_cast<std::size_t>(slot - 1);
        const auto path = game::autosave_slot_path(f.directory.path(), slot);
        auto restored = game::load_game(path, f.session);
        REQUIRE(restored.outcome == game::LoadOutcome::Ok);
        REQUIRE(restored.simulation.has_value());
        REQUIRE(restored.summary.has_value());
        CHECK(restored.summary->kind == sim::SaveKind::Auto);
        CHECK(restored.summary->saved_at ==
              1'700'000'000 + 100 * static_cast<std::int64_t>(rounds[index] + 1));
        CHECK(restored.simulation->world().compute_hash() == saved[rounds[index]]);
        unchanged[index] = test::read_text(path);
    }
    const auto sequence = f.service.status().sequence;
    CHECK_FALSE(scheduler.poll(5 * kInterval, f.context()).has_value());
    CHECK_FALSE(scheduler.save_on_exit(f.context()).has_value());
    CHECK(f.service.status().sequence == sequence);
    for (int slot = 1; slot <= 3; ++slot) {
        CHECK(test::read_text(game::autosave_slot_path(f.directory.path(), slot)) ==
              unchanged[static_cast<std::size_t>(slot - 1)]);
    }

    // Payload damage is discovered after selection: report it for the menu's existing previous-save
    // offer, rather than silently presenting an older checkpoint as the latest.
    const auto damaged = game::autosave_slot_path(f.directory.path(), 1);
    auto payload_damage = unchanged[0];
    REQUIRE_FALSE(payload_damage.empty());
    payload_damage.back() = static_cast<char>(payload_damage.back() ^ 0x5A);
    test::write_text(damaged, payload_damage);
    game::MenuRestore menu(f.directory.path(), f.session, f.simulation.world().provinces().size());
    CHECK(game::pick_continue_save(menu.entries()) == damaged);
    menu.request();
    const auto failed = finish_menu_restore(menu);
    CHECK(failed->outcome == game::LoadOutcome::Corrupt);
    CHECK(failed->reason == game::LoadReason::Damaged);
    CHECK(failed->path == damaged);
    CHECK_FALSE(failed->simulation.has_value());

    // An interrupted header is already classified by the catalog, so Continue selects the previous
    // intact slot directly. The menu component separately tests offering it after payload failure.
    test::write_text(damaged, unchanged[0].substr(0, 30));
    const auto previous = game::autosave_slot_path(f.directory.path(), 3);
    menu.refresh(f.directory.path());
    REQUIRE(menu.entries().size() == 3);
    const auto broken = std::ranges::find(menu.entries(), damaged, &game::SaveEntry::path);
    REQUIRE(broken != menu.entries().end());
    CHECK(broken->cls == game::SaveClass::Corrupt);
    CHECK(game::pick_continue_save(menu.entries()) == previous);
    menu.request();
    auto restored = finish_menu_restore(menu);
    REQUIRE(restored->outcome == game::LoadOutcome::Ok);
    REQUIRE(restored->simulation.has_value());
    CHECK(restored->path == previous);
    CHECK(restored->simulation->world().compute_hash() == saved[2]);
    auto continued = game::continue_game(f.directory.path(), f.session);
    REQUIRE(continued.outcome == game::LoadOutcome::Ok);
    REQUIRE(continued.simulation.has_value());
    CHECK(continued.path == previous);
    CHECK(continued.simulation->world().compute_hash() == saved[2]);

    f.simulation.run_days(1);
    const auto exiting = scheduler.save_on_exit(f.context());
    REQUIRE(exiting.has_value());
    REQUIRE(*exiting == game::RequestOutcome::Queued);
    f.finish();
    auto on_exit = game::load_game(game::autosave_exit_path(f.directory.path()), f.session);
    REQUIRE(on_exit.outcome == game::LoadOutcome::Ok);
    REQUIRE(on_exit.summary.has_value());
    REQUIRE(on_exit.simulation.has_value());
    CHECK(on_exit.summary->kind == sim::SaveKind::AutoExit);
    CHECK(on_exit.simulation->world().compute_hash() == f.simulation.world().compute_hash());
    CHECK(game::scan_saves(f.directory.path()).size() == 4);
    CHECK(test::read_text(damaged) == unchanged[0].substr(0, 30));
}

TEST_CASE("SAVE-A4/A5: Cyrillic M1 manual slot requires confirmation and newer files leave it loadable") {
    RecoverySession f("save_acceptance_manual");
    const auto opening_tick = f.simulation.tick_count();
    sim::SimulationRunner runner(std::move(f.simulation));
    runner.start();
    runner.step(3);
    REQUIRE(runner.wait_for_ticks(opening_tick + 3, 30s));
    constexpr auto name = "Перед заговором 1703";
    game::MenuSave save;
    REQUIRE(save.begin_menu_save(&runner,
                                 f.directory.path(),
                                 name,
                                 {},
                                 nullptr,
                                 nullptr,
                                 f.scenario.definition.get(),
                                 &test::ui_localizer()) == game::MenuSaveResult::Started);
    const auto status = finish_menu_save(save);
    REQUIRE(status.state == game::SaveState::Done);
    const auto saved = runner.latest_snapshot()->compute_hash();
    const auto bytes = test::read_text(status.path);
    CHECK(core::path_to_utf8(status.path.filename()) == std::string(name) + ".psv");
    CHECK(save.begin_menu_save(&runner, f.directory.path(), name) == game::MenuSaveResult::ConfirmOverwrite);
    CHECK(test::read_text(status.path) == bytes);
    const auto catalog = game::scan_saves(f.directory.path(), game::ScanOptions{f.session.content_hash});
    const auto rows = game::menu_snapshot_from_catalog(catalog, test::ui_localizer());
    REQUIRE(rows.saves.size() == 1);
    CHECK(rows.saves[0].name == name);
    CHECK(rows.saves[0].compatible);
    game::MenuRestore menu(f.directory.path(), f.session, runner.latest_snapshot()->provinces().size());
    menu.request(core::path_to_utf8(status.path.stem()));
    auto restored = finish_menu_restore(menu);
    REQUIRE(restored->outcome == game::LoadOutcome::Ok);
    REQUIRE(restored->simulation.has_value());
    CHECK(restored->simulation->world().compute_hash() == saved);
    restored->simulation->run_days(3);
    runner.step(3);
    REQUIRE(runner.wait_for_ticks(opening_tick + 6, 30s));
    // Tick completion precedes publication. Join the worker so the comparison uses its final snapshot.
    runner.stop();
    CHECK(restored->simulation->world().compute_hash() == runner.latest_snapshot()->compute_hash());

    auto future = bytes;
    REQUIRE(future.size() > 6);
    const auto next_version = static_cast<std::uint16_t>(sim::kSaveFormatVersion + 1);
    future[4] = static_cast<char>(next_version & 0xFF);
    future[5] = static_cast<char>(next_version >> 8);
    const auto newer = f.directory.path() / "future.psv";
    test::write_text(newer, future);
    const auto refused = game::load_game(newer, f.session);
    CHECK(refused.outcome == game::LoadOutcome::NeedsNewerGame);
    CHECK(refused.reason == game::LoadReason::NewerFormat);
    CHECK_FALSE(refused.simulation.has_value());
    CHECK_FALSE(refused.message.empty());
    CHECK(test::read_text(newer) == future);
    auto foreign = f.session;
    foreign.content_hash ^= 0x10;
    const auto mismatch = game::load_game(status.path, foreign);
    CHECK(mismatch.outcome == game::LoadOutcome::Incompatible);
    CHECK(mismatch.reason == game::LoadReason::DifferentContent);
    CHECK_FALSE(mismatch.simulation.has_value());
    CHECK(test::read_text(status.path) == bytes);
    menu.refresh(f.directory.path());
    REQUIRE(menu.entries().size() == 2);
    const auto unavailable = std::ranges::find(menu.entries(), newer, &game::SaveEntry::path);
    REQUIRE(unavailable != menu.entries().end());
    CHECK(unavailable->cls == game::SaveClass::Newer);
    const auto listed = game::menu_snapshot_from_catalog(menu.entries(), test::ui_localizer());
    const auto unavailable_row = std::ranges::find(listed.saves, std::string("future"), &ui::MenuSave::id);
    REQUIRE(unavailable_row != listed.saves.end());
    CHECK_FALSE(unavailable_row->compatible);
    menu.request();
    restored = finish_menu_restore(menu);
    REQUIRE(restored->outcome == game::LoadOutcome::Ok);
    REQUIRE(restored->simulation.has_value());
    CHECK(restored->path == status.path);
    CHECK(restored->simulation->world().compute_hash() == saved);
}

TEST_CASE("SAVE-A6: populated M1 quick save restores the same slot and continues identically") {
    RecoverySession f("save_acceptance_quick");
    game::AutosaveScheduler scheduler(f.service, f.directory.path(), game::AutosaveSettings{0, false});
    scheduler.start(0, f.context().mark);
    CHECK_FALSE(scheduler.quick_load_path().has_value());
    f.simulation.run_days(30);
    const auto saved = f.simulation.world().compute_hash();
    REQUIRE(scheduler.quick_save(f.context()) == game::RequestOutcome::Queued);
    f.finish();
    const auto path = scheduler.quick_load_path();
    REQUIRE(path.has_value());
    CHECK(*path == game::quick_save_path(f.directory.path()));
    f.simulation.run_days(7);
    auto restored = game::load_game(*path, f.session);
    REQUIRE(restored.outcome == game::LoadOutcome::Ok);
    REQUIRE(restored.simulation.has_value());
    REQUIRE(restored.summary.has_value());
    CHECK(restored.summary->kind == sim::SaveKind::Quick);
    CHECK(restored.simulation->world().compute_hash() == saved);
    restored.simulation->run_days(7);
    CHECK(restored.simulation->world().compute_hash() == f.simulation.world().compute_hash());
    REQUIRE(scheduler.quick_save(f.context()) == game::RequestOutcome::Queued);
    f.finish();
    REQUIRE(scheduler.quick_load_path() == path);
    auto replaced = game::load_game(*path, f.session);
    REQUIRE(replaced.outcome == game::LoadOutcome::Ok);
    REQUIRE(replaced.simulation.has_value());
    CHECK(replaced.simulation->world().compute_hash() == f.simulation.world().compute_hash());
    auto backup = game::load_game(game::backup_path_of(*path), f.session);
    REQUIRE(backup.outcome == game::LoadOutcome::Ok);
    REQUIRE(backup.simulation.has_value());
    CHECK(backup.simulation->world().compute_hash() == saved);
}
