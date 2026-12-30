#include "pat/content/dynasty_scenario.hpp"
#include "pat/game/autosave.hpp"
#include "pat/game/menu_campaign.hpp"
#include "pat/game/menu_restore.hpp"
#include "pat/game/menu_save.hpp"
#include "pat/game/menu_save_view.hpp"
#include "pat/game/save_loader.hpp"
#include "pat/game/start_game.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/game/founding.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/save.hpp"
#include "pat/ui/menu.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <thread>
#include <utility>

#include "start_examples.hpp"
#include "test_files.hpp"
#include "ui_loc_fixture.hpp"

namespace {

using namespace pat;
using content::StartStage;
using sim::game::GameDenial;
using sim::game::Goal;

constexpr auto kSeed = test::opening::kSeed;

ui::MenuStart named_start() {
    ui::MenuStart start;
    start.house_id = "golitsyn";
    start.goal_id = "office";
    start.secondary_goal_id = "survive";
    return start;
}

}  // namespace

TEST_CASE("Campaign menu: each playable house opens with the same goals and hash as the portable replay") {
    const game::StartOptions options{.data_root = PATRIARCH_DATA_DIR, .localizer = &test::ui_localizer()};
    for (const auto key : test::opening::kStarts) {
        if (key == "family")
            continue;  // the asynchronous custom menu case below uses this same reference
        CAPTURE(key);
        ui::MenuStart input;
        input.house_id = key;
        input.goal_id = "survive";
        auto started = game::start_new_game(input, test::opening::kSeed, options);
        REQUIRE_MESSAGE(started.has_value(), (started ? "" : started.error().message));
        test::opening::check_first_day(started.value().simulation, test::opening::expected(key));
    }
}

TEST_CASE("Campaign start selects a named house and resumes its opening autosave") {
    const test::TempDir dir("campaign_opening");
    const auto start = named_start();
    game::StartOptions options{.data_root = PATRIARCH_DATA_DIR,
                               .save_dir = dir.path() / "saves",
                               .localizer = &test::ui_localizer()};
    int progress = 0;
    options.callbacks.on_progress = [&](const content::StartProgress& update) {
        CHECK(update.percent >= progress);
        progress = update.percent;
    };
    auto started = game::start_new_game(start, kSeed, options);
    REQUIRE_MESSAGE(started.has_value(), (started.has_value() ? "" : started.error().message));
    auto& campaign = started.value();
    auto& running = campaign.simulation;
    const auto& world = running.world();
    const auto initial_hash = world.compute_hash();
    const auto opening_day = sim::Date::from_ymd(1703, 1, 1);
    CHECK(world.today() == opening_day);
    CHECK(running.tick_count() == 1);
    CHECK(world.event_state().meta.started == 1);
    CHECK(world.game().setup.scenario_key == content::kCampaignKey);
    CHECK(content::has_manual_marriages(world.game().setup.scenario_key));
    CHECK_FALSE(content::is_succession_scenario(world.game().setup.scenario_key));
    const auto player = sim::game::player_dynasty(world);
    REQUIRE(world.exists(player));
    CHECK_FALSE(sim::game::founded_house(world));

    const auto members = world.living();
    const auto& people = world.characters();
    const auto ivan = std::ranges::find_if(members, [&](sim::CharacterId person) {
        return people.dynasty[person.index()] == player &&
               people.birth_date[person.index()] == sim::Date::from_ymd(1679, 1, 1);
    });
    REQUIRE(ivan != members.end());
    const auto head = world.dynasties().head[player.index()];
    REQUIRE(world.is_alive(head));
    REQUIRE(campaign.session.marriage_rules != nullptr);
    const auto card = [&](sim::CharacterId person) {
        return game::character_snapshot(test::ui_localizer(),
                                        world,
                                        person,
                                        campaign.session.traits.get(),
                                        campaign.session.demography,
                                        campaign.session.marriage_rules.get(),
                                        &campaign.session.succession);
    };
    CHECK(card(*ivan).can_search_marriage);
    CHECK_FALSE(card(head).can_search_marriage);
    const auto* primary = sim::game::goal(world, sim::game::kPrimarySlot);
    const auto* secondary = sim::game::goal(world, sim::game::kSecondarySlot);
    REQUIRE(primary != nullptr);
    REQUIRE(secondary != nullptr);
    CHECK(primary->goal == Goal::Office);
    CHECK(secondary->goal == Goal::Survive);
    CHECK(primary->chosen == opening_day);
    CHECK(secondary->chosen == opening_day);
    CHECK(progress == 100);
    CHECK(campaign.autosave_error.empty());

    const auto saved = game::autosave_slot_path(*options.save_dir, 1);
    auto restored = game::load_game(saved, campaign.session);
    REQUIRE_MESSAGE(restored.outcome == game::LoadOutcome::Ok, restored.message);
    REQUIRE(restored.summary.has_value());
    CHECK(restored.summary->kind == sim::SaveKind::Auto);
    REQUIRE(restored.summary->crisis_hash != 0);
    CHECK(campaign.session.matches_crisis_hash(restored.summary->crisis_hash));
    const auto variant = dir.path() / "different_rules.psv";
    const auto load_variant = [&](std::uint64_t crisis_hash) {
        auto summary = *restored.summary;
        summary.crisis_hash = crisis_hash;
        const auto bytes = sim::serialize_save(world, running.pending_internal(), summary);
        REQUIRE(sim::write_file_atomic(variant, bytes).has_value());
        return game::load_game(variant, campaign.session);
    };
    const auto mismatch = load_variant(restored.summary->crisis_hash == 1 ? 2 : 1);
    CHECK(mismatch.outcome == game::LoadOutcome::Incompatible);
    CHECK(mismatch.reason == game::LoadReason::DifferentCrisisRules);
    CHECK_FALSE(mismatch.simulation.has_value());
    game::MenuRestore catalog(dir.path(), campaign.session, world.provinces().size());
    REQUIRE(catalog.entries().size() == 1);
    CHECK(catalog.entries().front().cls == game::SaveClass::ForeignCrisisRules);
    CHECK_FALSE(game::pick_continue_save(catalog.entries()).has_value());
    const auto menu = game::menu_snapshot_from_catalog(catalog.entries(), test::ui_localizer());
    REQUIRE(menu.saves.size() == 1);
    CHECK_FALSE(menu.saves.front().can_load());
    CHECK(menu.saves.front().unavailable_key() == "ui.menu.load.crisis_rules");
    auto legacy = load_variant(0);
    catalog.refresh(dir.path());
    CHECK(game::pick_continue_save(catalog.entries()) == variant);
    REQUIRE_MESSAGE(legacy.outcome == game::LoadOutcome::Ok, legacy.message);
    REQUIRE(legacy.simulation.has_value());
    CHECK(legacy.simulation->world().compute_hash() == initial_hash);
    CHECK(sim::summary_from_world(legacy.simulation->world()).crisis_hash == restored.summary->crisis_hash);
    REQUIRE(restored.summary->army_hash != 0);
    CHECK(campaign.session.matches_army_hash(restored.summary->army_hash));
    CHECK_FALSE(campaign.session.matches_army_hash(0));
    for (const std::uint64_t army_hash :
         {std::uint64_t{0}, restored.summary->army_hash == 1 ? std::uint64_t{2} : std::uint64_t{1}}) {
        CAPTURE(army_hash);
        auto summary = *restored.summary;
        summary.army_hash = army_hash;
        const auto bytes = sim::serialize_save(world, running.pending_internal(), summary);
        // The container reader keeps historic files loadable; the campaign enforces its active rules.
        REQUIRE(sim::deserialize_save(bytes).has_value());
        REQUIRE(sim::write_file_atomic(variant, bytes).has_value());
        const auto army_mismatch = game::load_game(variant, campaign.session);
        CHECK(army_mismatch.outcome == game::LoadOutcome::Incompatible);
        CHECK(army_mismatch.reason == game::LoadReason::DifferentArmyRules);
        CHECK_FALSE(army_mismatch.simulation.has_value());
        catalog.refresh(dir.path());
        REQUIRE(catalog.entries().size() == 1);
        CHECK(catalog.entries().front().cls == game::SaveClass::ForeignArmyRules);
        CHECK_FALSE(game::pick_continue_save(catalog.entries()).has_value());
        const auto army_menu = game::menu_snapshot_from_catalog(catalog.entries(), test::ui_localizer());
        REQUIRE(army_menu.saves.size() == 1);
        CHECK_FALSE(army_menu.saves.front().can_load());
        CHECK(army_menu.saves.front().unavailable_key() == "ui.menu.load.army_rules");
    }
    CHECK(restored.summary->dynasty_key == start.house_id);
    CHECK(restored.summary->head_name == "Матвей Иванович Голицын");
    CHECK(restored.summary->head_age == 55);
    CHECK(restored.summary->treasury == world.treasury(sim::economy::AccountRef::of(player)));
    REQUIRE(restored.simulation.has_value());
    CHECK(restored.simulation->world().compute_hash() == initial_hash);
    CHECK(std::ranges::equal(restored.simulation->pending_internal(), running.pending_internal()));

    // The rotation slot is free but its temporary file cannot be opened for writing.
    dir.write("blocked/_auto1.psv.tmp/keep", "occupied");
    game::StartOptions blocked{.data_root = PATRIARCH_DATA_DIR, .save_dir = dir.path() / "blocked"};
    auto again = game::start_new_game(start, kSeed, blocked);
    REQUIRE_MESSAGE(again.has_value(), (again.has_value() ? "" : again.error().message));
    CHECK_FALSE(again.value().autosave_error.empty());
    CHECK_FALSE(std::filesystem::exists(game::autosave_slot_path(*blocked.save_dir, 1)));
    CHECK(again.value().simulation.world().compute_hash() == initial_hash);

    // Cancel at the autosave boundary, before even creating its proposed directory.
    game::StartOptions cancelled{.data_root = PATRIARCH_DATA_DIR, .save_dir = dir.path() / "cancelled"};
    bool cancel = false;
    cancelled.callbacks.on_progress = [&](const content::StartProgress& update) {
        if (update.stage == StartStage::Autosave) {
            CHECK(update.percent == 94);
            cancel = true;
        }
    };
    cancelled.callbacks.cancelled = [&] { return cancel; };
    const auto stopped = game::start_new_game(start, kSeed, cancelled);
    REQUIRE_FALSE(stopped.has_value());
    CHECK(stopped.error().cancelled);
    CHECK(stopped.error().stage == StartStage::Autosave);
    CHECK_FALSE(std::filesystem::exists(*cancelled.save_dir));
    CHECK(running.world().compute_hash() == initial_hash);

    running.run_days(365);
    restored.simulation->run_days(365);
    CHECK(restored.simulation->world().compute_hash() == running.world().compute_hash());
    CHECK(std::ranges::equal(restored.simulation->pending_internal(), running.pending_internal()));
}

TEST_CASE("Campaign saves restore and list the four published M1 military, roster and earnings profiles") {
    const test::TempDir dir("campaign_earnings_profiles");
    auto started = game::start_new_game(named_start(), kSeed, {.data_root = PATRIARCH_DATA_DIR});
    REQUIRE_MESSAGE(started.has_value(), (started ? "" : started.error().message));
    const auto& current = started.value().session;
    REQUIRE(current.legacy_campaign != nullptr);
    const auto& civilian = *current.legacy_campaign;
    REQUIRE(civilian.legacy_campaign != nullptr);
    const auto& middle = *civilian.legacy_campaign;
    REQUIRE(middle.legacy_campaign != nullptr);
    const auto& previous = *middle.legacy_campaign;
    REQUIRE(current.army != nullptr);
    for (const auto* profile : std::array{&civilian, &middle, &previous}) {
        REQUIRE(profile->army == nullptr);
        CHECK(profile->matches_army_hash(0));
        REQUIRE(current.content_hash != profile->content_hash);
        REQUIRE(current.replay_id != profile->replay_id);
        CHECK(current.previous_campaign_for(profile->replay_id, &content::SessionContent::replay_id).get() ==
              profile);
        CHECK(current.previous_campaign_for(profile->content_hash).get() == profile);
    }
    REQUIRE(civilian.content_hash != middle.content_hash);
    REQUIRE(civilian.content_hash != previous.content_hash);
    REQUIRE(civilian.replay_id != middle.replay_id);
    REQUIRE(civilian.replay_id != previous.replay_id);
    REQUIRE(previous.content_hash != middle.content_hash);
    REQUIRE(previous.replay_id != middle.replay_id);
    CHECK(current.previous_campaign_for(0) == nullptr);
    CHECK(previous.legacy_campaign == nullptr);
    CHECK(current.previous_campaign_for(current.content_hash) == nullptr);

    const auto write_save =
        [](const std::filesystem::path& path, const sim::Simulation& simulation, std::int64_t saved_at) {
            auto summary = sim::summary_from_world(simulation.world());
            // Mirror the display field that SaveService receives from the game menu.
            summary.scenario = game::menu_save_summary(simulation.world()).scenario;
            summary.saved_at = saved_at;
            REQUIRE(sim::write_file_atomic(
                        path, sim::serialize_save(simulation.world(), simulation.pending_internal(), summary))
                        .has_value());
        };
    const auto check_profile = [](const game::LoadResult& loaded,
                                  const content::SessionContent& expected,
                                  std::int32_t owner_share) {
        REQUIRE_MESSAGE(loaded.outcome == game::LoadOutcome::Ok, loaded.message);
        REQUIRE(loaded.summary.has_value());
        REQUIRE(loaded.simulation.has_value());
        const auto& simulation = *loaded.simulation;
        REQUIRE(simulation.installed_rules().economy != nullptr);
        CHECK(*simulation.installed_rules().economy == *expected.economy_rules);
        for (const auto share : simulation.installed_rules().economy->production.owner_share_permille) {
            CHECK(share == owner_share);
        }
        CHECK(loaded.summary->content_hash == expected.content_hash);
        CHECK(simulation.world().economy().meta.rules_hash == expected.content_hash);
        CHECK(simulation.world().game().setup.scenario_key == content::kCampaignKey);
        CHECK(simulation.world().army_enabled() == static_cast<bool>(expected.army));
        CHECK(expected.matches_army_hash(loaded.summary->army_hash));
        CHECK(simulation.world().army_rules_hash() == loaded.summary->army_hash);
        CHECK((loaded.summary->army_hash != 0) == static_cast<bool>(expected.army));
    };

    const auto historical_start = [&](const content::SessionContent& expected, std::size_t living) {
        const auto choice = test::opening::choice("golitsyn");
        auto historic = content::prepare_campaign(PATRIARCH_DATA_DIR,
                                                  kSeed,
                                                  std::nullopt,
                                                  &choice,
                                                  {},
                                                  {},
                                                  {expected.replay_id, &content::SessionContent::replay_id});
        REQUIRE_MESSAGE(historic.has_value(), (historic ? "" : historic.error().message));
        auto& start = historic.value();
        CHECK(start.session.content_hash == expected.content_hash);
        CHECK(start.world.living().size() == living);
        CHECK(start.world.army_enabled() == static_cast<bool>(expected.army));
        return content::launch_campaign(start.session, std::move(start.world), start.commands);
    };
    CHECK(started.value().simulation.world().living().size() == 103);
    const auto* north = started.value().simulation.world().find_front(sim::army::kNorthFront);
    REQUIRE(north != nullptr);
    CHECK(north->state == sim::army::FrontState::War);
    auto old_simulation = historical_start(previous, 57);
    auto intermediate = historical_start(middle, 57);
    auto civilian_simulation = historical_start(civilian, 103);
    const auto pending = old_simulation.pending_internal();
    const auto current_path = dir.path() / "current.psv";
    const auto previous_path = dir.path() / "previous.psv";
    const auto middle_path = dir.path() / "regional.psv";
    const auto civilian_path = dir.path() / "civilian.psv";
    write_save(current_path, started.value().simulation, 10);
    write_save(middle_path, intermediate, 15);
    write_save(civilian_path, civilian_simulation, 17);
    write_save(previous_path, old_simulation, 20);

    const auto restored_current = game::load_game(current_path, current);
    check_profile(restored_current, current, 10);
    auto restored_middle = game::load_game(middle_path, current);
    check_profile(restored_middle, middle, 10);
    auto restored_civilian = game::load_game(civilian_path, current);
    check_profile(restored_civilian, civilian, 10);
    CHECK(restored_civilian.simulation->world().living().size() == 103);
    CHECK(restored_civilian.simulation->world().compute_hash() == civilian_simulation.world().compute_hash());
    CHECK(std::ranges::equal(restored_civilian.simulation->pending_internal(),
                             civilian_simulation.pending_internal()));
    CHECK(restored_current.simulation->world().living().size() == 103);
    CHECK(restored_middle.simulation->world().living().size() == 57);
    CHECK(restored_middle.simulation->world().compute_hash() == intermediate.world().compute_hash());
    auto restored_previous = game::load_game(previous_path, current);
    check_profile(restored_previous, previous, 1000);
    CHECK(restored_previous.simulation->world().compute_hash() == old_simulation.world().compute_hash());
    CHECK(std::ranges::equal(restored_previous.simulation->pending_internal(), pending));

    game::MenuRestore catalog(dir.path(), current, started.value().simulation.world().provinces().size());
    REQUIRE(catalog.entries().size() == 4);
    for (const auto& entry : catalog.entries()) {
        CHECK(entry.cls == game::SaveClass::Compatible);
    }
    CHECK(game::pick_continue_save(catalog.entries()) == previous_path);
    check_profile(game::continue_game(dir.path(), current), previous, 1000);

    // Saving a restored old game keeps its old identity and rules on the next restore.
    write_save(civilian_path, *restored_civilian.simulation, 23);
    check_profile(game::load_game(civilian_path, current), civilian, 10);
    write_save(middle_path, *restored_middle.simulation, 25);
    check_profile(game::load_game(middle_path, current), middle, 10);
    write_save(previous_path, *restored_previous.simulation, 30);
    check_profile(game::load_game(previous_path, current), previous, 1000);
    write_save(current_path, *restored_current.simulation, 40);
    check_profile(game::continue_game(dir.path(), current), current, 10);

    // An approved header cannot make the other profile's body compatible.
    auto mismatched_summary = sim::summary_from_world(started.value().simulation.world());
    mismatched_summary.content_hash = previous.content_hash;
    mismatched_summary.army_hash = 0;
    const auto mismatch = dir.path() / "mismatched.psv";
    REQUIRE(sim::write_file_atomic(mismatch,
                                   sim::serialize_save(started.value().simulation.world(),
                                                       started.value().simulation.pending_internal(),
                                                       mismatched_summary))
                .has_value());
    const auto rejected_body = game::load_game(mismatch, current);
    CHECK(rejected_body.outcome == game::LoadOutcome::Incompatible);
    CHECK(rejected_body.reason == game::LoadReason::DifferentContent);

    const test::TempDir foreign_dir("campaign_unknown_profile");
    auto foreign_world = old_simulation.world();
    const auto unknown_hash = current.content_hash ^ previous.content_hash;
    REQUIRE(unknown_hash != 0);
    foreign_world.set_economy_rules_hash(unknown_hash);
    auto foreign_summary = sim::summary_from_world(foreign_world);
    const auto foreign_path = foreign_dir.path() / "unknown.psv";
    REQUIRE(sim::write_file_atomic(foreign_path, sim::serialize_save(foreign_world, pending, foreign_summary))
                .has_value());
    const auto rejected_unknown = game::load_game(foreign_path, current);
    CHECK(rejected_unknown.outcome == game::LoadOutcome::Incompatible);
    CHECK(rejected_unknown.reason == game::LoadReason::DifferentContent);
    CHECK_FALSE(rejected_unknown.simulation.has_value());
    const auto unknown_entries = game::scan_session_saves(foreign_dir.path(), current, false);
    REQUIRE(unknown_entries.size() == 1);
    CHECK(unknown_entries.front().cls == game::SaveClass::ForeignContent);
    CHECK(game::continue_game(foreign_dir.path(), current).outcome == game::LoadOutcome::NothingToLoad);
}

TEST_CASE("Campaign start returns the denial for an invalid house or goal choice") {
    const game::StartOptions options{.data_root = PATRIARCH_DATA_DIR};
    auto start = named_start();
    auto expected_denial = GameDenial::NotPlayable;
    SUBCASE("a named house can exist without being playable") {
        start.house_id = "naryshkin";
    }
    SUBCASE("an unknown goal is rejected") {
        start.goal_id = "unknown";
        expected_denial = GameDenial::UnknownGoal;
    }
    const auto rejected = game::start_new_game(start, kSeed, options);
    REQUIRE_FALSE(rejected.has_value());
    CHECK(rejected.error().stage == StartStage::Orders);
    CHECK(rejected.error().denial == expected_denial);
    CHECK_FALSE(rejected.error().cancelled);
    CHECK_FALSE(rejected.error().message.empty());
}

TEST_CASE("Campaign start reports where malformed content was found") {
    const test::TempDir dir("campaign_malformed");
    dir.write("scenarios/m1/scenario.pd", "format_version = 1\nscenario \"m1\" {}\n");
    dir.write("loc/ru/test.pd", "format_version = 1\nscenario.test = \"Сценарий\"\n");
    dir.write("names/given_male.pd", "format_version = 1\ngiven_name \"ivan\" {\n");
    const game::StartOptions options{.data_root = dir.path()};
    const auto rejected = game::start_new_game(named_start(), kSeed, options);
    REQUIRE_FALSE(rejected.has_value());
    CHECK_FALSE(rejected.error().cancelled);
    CHECK(rejected.error().message.find("given_male.pd") != std::string::npos);
    CHECK(rejected.error().message.find("unclosed") != std::string::npos);
}

TEST_CASE("Campaign menu starts a founded house and publishes the queued game once") {
    const test::TempDir dir("campaign_founder_autosave");
    game::MenuCampaign menu(
        {.data_root = PATRIARCH_DATA_DIR, .save_dir = dir.path(), .localizer = &test::ui_localizer()}, kSeed);
    const auto named = named_start();
    menu.request(named);
    REQUIRE(menu.progress().has_value());
    menu.cancel();
    CHECK_FALSE(menu.progress().has_value());
    CHECK_FALSE(menu.poll().has_value());

    ui::MenuStart custom;
    custom.custom = true;
    custom.goal_id = "survive";
    custom.custom_house.surname = "Соколин";
    custom.custom_house.house_name = "Соколиных";
    custom.custom_house.name = "ivan";
    custom.custom_house.patronymic = "petr";
    custom.custom_house.province = "ru_tver";
    custom.custom_house.family = 1;
    custom.custom_house.faith = 0;
    custom.custom_house.look = 0;
    custom.custom_house.coat = 0;
    menu.request(custom);
    menu.request(named);  // Preserve the request that is already queued.

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    std::optional<game::StartResult> completed;
    while (std::chrono::steady_clock::now() < deadline) {
        completed = menu.poll();
        if (completed) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    REQUIRE(completed.has_value());
    REQUIRE_MESSAGE(completed->has_value(), (completed->has_value() ? "" : completed->error().message));
    test::opening::check_first_day(completed->value().simulation, test::opening::expected("family"));
    const auto& world = completed->value().simulation.world();
    REQUIRE(sim::game::founded_house(world));
    const auto* texts = sim::game::custom_texts(world);
    REQUIRE(texts != nullptr);
    CHECK(texts->surname == "Соколин");
    CHECK(texts->house_genitive == "Соколиных");

    const auto player = sim::game::player_dynasty(world);
    REQUIRE(world.exists(player));
    const auto& setup = world.game().setup;
    REQUIRE(setup.founder.valid());
    CHECK(setup.founder == world.dynasties().head[player.index()]);
    const auto* rules = completed->value().session.founding_rules();
    REQUIRE(rules != nullptr);
    REQUIRE(rules->birth.names != nullptr);
    const auto& names = rules->birth.names->given_names;
    const auto father = std::ranges::find(names, "petr", &sim::GivenName::id);
    REQUIRE(father != names.end());
    CHECK(setup.founder_father_name ==
          rules->birth.given_name_ids[static_cast<std::size_t>(father - names.begin())]);
    CHECK(world.members_of(player).size() == 4);
    CHECK(world.provinces_of(player).size() == 1);
    CHECK(world.dynasty_faith(player).faith == 1);

    const auto restored =
        game::load_game(game::autosave_slot_path(dir.path(), 1), completed->value().session);
    REQUIRE_MESSAGE(restored.outcome == game::LoadOutcome::Ok, restored.message);
    REQUIRE(restored.summary.has_value());
    CHECK(restored.summary->dynasty_key == "custom_house");
    CHECK(restored.summary->custom_house == "Соколин");
    CHECK(restored.summary->custom_house_genitive == "Соколиных");
    CHECK(restored.summary->head_name == "Иван Петрович Соколин");
    CHECK(restored.summary->head_age == 30);
    CHECK(restored.summary->treasury == world.treasury(sim::economy::AccountRef::of(player)));
    CHECK_FALSE(menu.progress().has_value());
    CHECK_FALSE(menu.poll().has_value());
}
