// E30-T19. New games start from the unbound observer and the commands of day one.
// A checkpoint two calendar years later must resume the same external decisions.
#include "pat/sim/command_log.hpp"
#include "pat/sim/economy/construction.hpp"
#include "pat/sim/economy/loans.hpp"
#include "pat/sim/economy/settlement.hpp"
#include "pat/sim/replay.hpp"
#include "pat/sim/save.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstddef>
#include <format>
#include <optional>
#include <string_view>
#include <utility>
#include <variant>

#include "save_replay.hpp"
#include "start_examples.hpp"

namespace {
using namespace pat;

void play_start(std::string_view key) {
    CAPTURE(key);
    const auto start = test::opening::choice(key);
    const auto hashes = test::opening::expected(key);
    const auto built =
        content::prepare_campaign(PATRIARCH_DATA_DIR, test::opening::kSeed, std::nullopt, &start);
    REQUIRE_MESSAGE(built.has_value(), (built ? "" : built.error().message));
    const auto& setup = built.value();
    REQUIRE_FALSE(setup.world.game().setup.present);
    REQUIRE(setup.commands.size() == 2);
    if (start.founder)
        CHECK(std::holds_alternative<sim::cmd::FoundDynasty>(setup.commands.front().payload));
    else
        CHECK(std::holds_alternative<sim::cmd::SetPlayerDynasty>(setup.commands.front().payload));
    REQUIRE(std::holds_alternative<sim::cmd::SetGoal>(setup.commands.back().payload));
    auto live = content::launch_campaign(setup.session, setup.world, setup.commands);
    test::opening::check_first_day(live, hashes);

    const auto& world = live.world();
    const auto player = sim::game::player_dynasty(world);
    const auto start_day = world.today();
    sim::ReplayRecorder recorder(test::opening::kSeed, setup.session.replay_id, start_day);
    recorder.after_tick(live);
    // Use this existing no-orders family run to test the first affordable day, not the next
    // opening of a monthly ledger. Buying the mill would change the continuation and replay.
    namespace econ = sim::economy;
    const auto account = econ::AccountRef::of(player);
    const auto* mill = econ::find_building(setup.session.economy_rules->buildings, 1);
    const bool founder = start.founder.has_value();
    if (founder) {
        REQUIRE(mill != nullptr);
        CHECK(mill->cost_kop == 4'000 * econ::kKopecksPerRouble);
        CHECK(world.treasury(account) == 420 * econ::kKopecksPerRouble);
    }
    std::optional<sim::Date> affordable;
    bool borrowed = false;
    const auto anniversary = sim::anniversary_in_year(start_day, start_day.year() + 2);
    for (int day = 0; day < anniversary - start_day; ++day) {
        (void)live.tick();
        if (founder && !affordable) {
            borrowed = borrowed || econ::dynasty_debt(world, player) > 0;
            if (econ::can_afford(world, account, mill->cost_kop))
                affordable = world.today();
        }
        recorder.after_tick(live);
    }
    if (founder) {
        REQUIRE(affordable.has_value());
        CHECK_FALSE(borrowed);
        CHECK(*affordable >= sim::Date::from_ymd(1703, 5, 1));
        CHECK(*affordable <= sim::Date::from_ymd(1703, 7, 1));
    }
    REQUIRE(world.today() == sim::Date::from_ymd(1705, 1, 1));
    CHECK(world.check_invariants().empty());
    const auto before = world.compute_hash();
    CHECK(std::format("{:016x}", before.total) == hashes.anniversary);

    const auto checkpoint = sim::serialize_save(world, live.pending_internal());
    auto loaded = sim::deserialize_save(checkpoint, setup.session.religion_rules.get());
    REQUIRE_MESSAGE(loaded.has_value(), (loaded ? "" : loaded.error().message));
    auto& save = loaded.value();
    REQUIRE(setup.session.save_error(save.world).empty());
    REQUIRE(setup.session.matches_crisis_hash(save.summary.crisis_hash));
    REQUIRE(save.world.compute_hash() == before);
    auto resumed =
        content::assemble_session(setup.session, std::move(save.world), std::move(save.pending_internal));
    const auto offset = live.command_log().size();
    REQUIRE(live.submit({player, sim::cmd::SetGoal{sim::game::kSecondarySlot, sim::game::Goal::Office}}));
    // Include a month boundary after the extra order so missed internal work is observable.
    for (int day = 0; day < 32; ++day) {
        const auto& tick = live.tick();
        if (day == 0)
            REQUIRE(tick.external_commands.applied == 1);
        recorder.after_tick(live);
    }
    std::size_t replayed = 0;
    for (int day = 0; day < 32; ++day)
        replayed += test::replay_saved_day(resumed, live.command_log());
    CHECK(replayed == 1);
    CHECK(std::ranges::equal(resumed.command_log().entries(), live.command_log().entries().subspan(offset)));
    CHECK(resumed.world().compute_hash() == world.compute_hash());
    CHECK(std::ranges::equal(resumed.pending_internal(), live.pending_internal()));

    auto replay = sim::deserialize_replay(sim::serialize_replay(recorder.finish(live)));
    REQUIRE(replay.has_value());
    const auto& orders = replay.value().commands;
    REQUIRE(orders.size() == setup.commands.size() + 1);
    for (std::size_t i = 0; i < setup.commands.size(); ++i) {
        CHECK(orders[i].date == start_day);
        CHECK(orders[i].command == setup.commands[i]);
    }
    CHECK(orders.back().date == anniversary + 1);
    auto fresh = content::assemble_session(setup.session, setup.world);
    const auto result = sim::play_replay(fresh, replay.value());
    REQUIRE_MESSAGE(result.ok, result.error);
    CHECK(fresh.world().compute_hash() == world.compute_hash());
    CHECK(std::ranges::equal(fresh.command_log().entries(), live.command_log().entries()));
    CHECK(std::ranges::equal(fresh.pending_internal(), live.pending_internal()));
}
}  // namespace

TEST_CASE("golden start: golitsyn two years, save, continuation and replay") {
    play_start("golitsyn");
}

TEST_CASE("golden start: sheremetev two years, save, continuation and replay") {
    play_start("sheremetev");
}

TEST_CASE("golden start: menshikov two years, save, continuation and replay") {
    play_start("menshikov");
}

TEST_CASE("golden start: family two years, save, continuation and replay") {
    play_start("family");
}
