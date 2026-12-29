// E16-T20. The independent army golden pins the seven military domains before
// orders, after a monthly review and after a year with and without intervention.
#include "pat/content/campaign.hpp"
#include "pat/content/session_assembly.hpp"
#include "pat/sim/army/invariants.hpp"
#include "pat/sim/replay.hpp"
#include "pat/sim/save.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <string>
#include <utility>

#include "../src/content/campaign_army.hpp"
#include "army_campaign_fixture.hpp"
#include "world_fixture.hpp"

TEST_CASE("golden army: M1 goes to war and reproduces all seven military domains") {
    namespace sim = pat::sim;
    namespace content = pat::content;
    constexpr std::uint64_t seed = 7;
    const auto prepared = content::prepare_campaign(PATRIARCH_DATA_DIR, seed, std::nullopt, nullptr);
    REQUIRE_MESSAGE(prepared.has_value(), (prepared ? "" : prepared.error().message));
    const auto& start = prepared.value();
    REQUIRE(start.commands.empty());
    const auto& army = start.session.army;
    REQUIRE(army);
    REQUIRE(army->rules);
    REQUIRE(army->routes);
    REQUIRE(start.world.army_enabled());
    REQUIRE(start.world.army().armies.size() == 2);
    REQUIRE(start.world.army().fortresses.size() == 3);
    CHECK(start.world.army().meta.crown_manpower == 2000);
    const auto* north = start.world.find_front(sim::army::kNorthFront);
    REQUIRE(north);
    CHECK(north->state == sim::army::FrontState::War);
    CHECK(north->pressure_x100 == 5000);
    CHECK(north->enemy_x100 == 3000);

    auto live = content::assemble_session(start.session, start.world);
    sim::ReplayRecorder recorder(seed, start.session.replay_id, start.world.today());
    std::ifstream input(std::filesystem::path(PATRIARCH_TEST_DATA_DIR) / "army_m1_golden.txt");
    const auto compare = [&](const sim::World& world, int ticks) {
        CAPTURE(ticks);
        REQUIRE(sim::army::check_army_invariants(world, *army->rules, army->routes.get()).empty());
        const auto hash = world.compute_hash();
        for (auto part = static_cast<std::size_t>(sim::ExtPart::ArmyMeta);
             part <= static_cast<std::size_t>(sim::ExtPart::BattleLog);
             ++part) {
            CAPTURE(part);
            std::string expected;
            input >> expected;
            CHECK(std::format("{:016x}", hash.ext[part]) == expected);
        }
    };
    compare(live.world(), 0);
    const auto advance = [&](int count) {
        for (int day = 0; day < count; ++day) {
            (void)live.tick();
            recorder.after_tick(live);
        }
    };
    advance(17);
    const auto bytes = sim::serialize_save(live.world(), live.pending_internal());
    auto loaded =
        sim::deserialize_save(bytes, start.session.religion_rules.get(), start.session.army_routes());
    REQUIRE(loaded);
    auto& save = loaded.value();
    REQUIRE(start.session.save_error(save.world).empty());
    REQUIRE(start.session.matches_army_hash(save.summary.army_hash));
    REQUIRE(save.summary.army_hash != 0);
    const auto offset = live.command_log().entries().size();
    auto resumed =
        content::assemble_session(start.session, std::move(save.world), std::move(save.pending_internal));
    advance(28);
    resumed.run_days(28);
    compare(live.world(), 45);
    const auto final_state = live.world().compute_hash();
    CHECK(resumed.world().compute_hash() == final_state);
    CHECK(std::ranges::equal(resumed.pending_internal(), live.pending_internal()));
    CHECK(std::ranges::equal(resumed.command_log().entries(), live.command_log().entries().subspan(offset)));

    const auto replay = sim::deserialize_replay(sim::serialize_replay(recorder.finish(live)));
    REQUIRE(replay.has_value());
    auto copy = content::assemble_session(start.session, start.world);
    const auto result = sim::play_replay(copy, replay.value());
    REQUIRE_MESSAGE(result.ok, result.error);
    CHECK(copy.world().compute_hash() == final_state);
    CHECK(std::ranges::equal(copy.pending_internal(), live.pending_internal()));
    CHECK(std::ranges::equal(copy.command_log().entries(), live.command_log().entries()));

    const auto start_date = start.world.today();
    const auto anniversary = sim::anniversary_in_year(start_date, start_date.year() + 1);
    const auto year_days = anniversary - start_date;
    REQUIRE(live.next_tick_date() == start_date + 45);
    live.run_days(year_days - 45);
    REQUIRE(live.next_tick_date() == anniversary);
    compare(live.world(), year_days);

    // Controlled intervention on the same roster. A real uprising at the Crown holding
    // borders the Menshikov regiment. The replay contains only the house's march order,
    // never a fabricated external battle or an external order for the Crown.
    namespace fixture = pat::test::army_opening;
    const auto home = fixture::province(start, "ru_borovsk");
    const auto target = fixture::province(start, "ru_maloiaroslavets");
    auto opening = start.world;
    const auto owner = opening.provinces().owner[home.index()];
    REQUIRE(owner.valid());
    // This branch exercises a player's sanctioned house order. Without a selected player,
    // army.ai can deploy the new regiment to the active front before the day-three march.
    pat::test::start_game(opening, owner);
    REQUIRE((opening.crisis().realm.flags & sim::crisis::kRealmAtWar) != 0);
    const auto regiment = fixture::put_regiment(opening, home);
    REQUIRE(regiment);
    fixture::set_uprising_population(opening, target);
    REQUIRE(opening.log_incident(sim::economy::IncidentKind::Uprising, target, {}, 82));
    const sim::Command order{owner, sim::cmd::OrderMove{*regiment, target, 0}};
    auto field = content::assemble_session(start.session, opening);
    sim::ReplayRecorder relief(seed, start.session.replay_id, opening.today());
    bool fought = false;
    for (int day = 0; day < year_days; ++day) {
        if (day == 2)
            REQUIRE(field.submit(order));
        const auto& tick = field.tick();
        if (day == 2)
            REQUIRE(tick.external_commands.applied == 1);
        relief.after_tick(field);
        if (!fought) {
            fought = std::ranges::any_of(field.world().army().battle_log, [&](const auto& report) {
                return report.province == target &&
                       std::ranges::any_of(report.sides,
                                           [&](const auto& side) {
                                               return side.army == *regiment && side.owner == owner &&
                                                      side.owner_kind == sim::army::OwnerKind::Dynasty;
                                           }) &&
                       std::ranges::any_of(report.sides, [](const auto& side) {
                           return side.owner_kind == sim::army::OwnerKind::Rebels;
                       });
            });
        }
    }
    REQUIRE(field.next_tick_date() == anniversary);
    CHECK(fought);
    compare(field.world(), year_days);
    std::string extra;
    CHECK_FALSE(static_cast<bool>(input >> extra));
    const auto suppression = sim::deserialize_replay(sim::serialize_replay(relief.finish(field)));
    REQUIRE(suppression);
    REQUIRE(suppression.value().commands.size() == 1);
    REQUIRE(suppression.value().commands.front().command == order);
    auto repeat = content::assemble_session(start.session, std::move(opening));
    const auto checked = sim::play_replay(repeat, suppression.value());
    REQUIRE_MESSAGE(checked.ok, checked.error);
    CHECK(repeat.world().compute_hash() == field.world().compute_hash());
    CHECK(std::ranges::equal(repeat.pending_internal(), field.pending_internal()));
    CHECK(std::ranges::equal(repeat.command_log().entries(), field.command_log().entries()));
}
