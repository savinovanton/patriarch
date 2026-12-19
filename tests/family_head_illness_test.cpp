#include "pat/content/m1_hot_reload.hpp"
#include "pat/content/m1_scenario.hpp"
#include "pat/mapdata/map_gen.hpp"
#include "pat/sim/command_log.hpp"
#include "pat/sim/events/event_systems.hpp"
#include "pat/sim/simulation.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <memory>
#include <string_view>
#include <utility>
#include <vector>

#include "family_event_checks.hpp"
#include "state_sections_fixture.hpp"
#include "world_fixture.hpp"

namespace {

using namespace pat::sim;
namespace ev = pat::sim::events;
using pat::core::Fixed32;

constexpr auto kStart = Date::from_ymd(1703, 1, 1);
constexpr DynastyId kPlayer{0};
constexpr CharacterId kHead{0};
constexpr auto kPurse = economy::AccountRef::of(kPlayer);

World illness_world(int head_health, economy::Kopecks treasury) {
    World world{kStart, 7};
    REQUIRE(world.enable_dynasty_mode());
    REQUIRE(world.create_dynasty(pat::core::StringId(1)) == kPlayer);
    CharacterInit init;
    init.dynasty = kPlayer;
    init.birth_date = Date::from_ymd(1663, 1, 1);
    init.health = Fixed32::from_int(head_health);
    init.stress = Fixed32::from_int(20);
    REQUIRE(world.create_character(init) == kHead);
    REQUIRE(world.set_dynasty_head(kPlayer, kHead));
    init.health = Fixed32::from_int(30);  // An equally ill relative is not eligible.
    REQUIRE(world.create_character(init).valid());
    REQUIRE(world.enable_economy());
    REQUIRE(world.set_initial_treasury(kPurse, treasury));
    pat::test::start_game(world, kPlayer);
    return world;
}

Simulation run_illness(World world, const std::shared_ptr<const ev::EventSet>& set) {
    Simulation sim(std::move(world));
    (void)install_event_systems(sim, set, ev::Catalog::standard());
    return sim;
}

void await_offer(Simulation& sim) {
    for (int day = 0; day < 40 && sim.world().event_state().queue.empty(); ++day) {
        (void)sim.tick();
    }
}

void answer(Simulation& sim, std::uint8_t option, std::string_view chronicle_key) {
    const auto& queue = sim.world().event_state().queue;
    REQUIRE(queue.size() == 1);
    const auto from = sim.world().today() + 1;
    REQUIRE(sim.submit(Command{kPlayer, cmd::ChooseEventOption{queue.front().instance, option}}));
    sim.run_days(2);
    CHECK(sim.world().event_state().queue.empty());

    pat::test::require_decision_note(sim.world(), kPlayer, from, chronicle_key, kHead);
}

}  // namespace

TEST_CASE("Family head illness: natural offer, paid or free care, save and replay") {
    const pat::data::DirectorySource source{std::filesystem::path(PATRIARCH_DATA_DIR)};
    const auto map = pat::mapdata::generate_map(pat::content::m1_map_params());
    auto definitions = pat::content::load_m1_definitions(source, map);
    if (!definitions) {
        INFO(definitions.error().message);
        REQUIRE(definitions.has_value());
    }
    const auto compiled = pat::content::build_dev_event_set(definitions.value());
    if (!compiled) {
        INFO(compiled.error().message);
        REQUIRE(compiled.has_value());
    }
    const auto& set = compiled.value();
    REQUIRE(set->find(ev::event_key("life.head_illness")) != nullptr);

    auto healthy = run_illness(illness_world(46, 1'000), set);
    healthy.run_days(40);
    CHECK(healthy.world().event_state().queue.empty());

    auto original = run_illness(illness_world(30, 1'000), set);
    await_offer(original);
    const auto& offered = original.world().event_state().queue;
    REQUIRE(offered.size() == 1);
    CHECK(offered.front().scope == ev::Scope::make(ev::ScopeKind::Character, kHead.value()));
    CHECK(offered.front().event_key == ev::event_key("life.head_illness"));
    CHECK(offered.front().avail_mask == 0b11);
    auto loaded = pat::test::load_state(pat::test::state_bytes(original.world()));
    REQUIRE(loaded.has_value());
    auto restored = run_illness(illness_world(30, 1'000), set);
    restored.restore_state(
        std::move(loaded).value(),
        std::vector<Command>(original.pending_internal().begin(), original.pending_internal().end()));
    CHECK(restored.world().event_state().queue == offered);
    answer(original, 0, "chronicle.life_head_illness_doctor");
    answer(restored, 0, "chronicle.life_head_illness_doctor");
    CHECK(original.world().treasury(kPurse) == 500);
    CHECK(original.world().characters().health[kHead.index()] == Fixed32::from_int(38));
    CHECK(restored.world().compute_hash() == original.world().compute_hash());

    auto log = CommandLog::deserialize(original.command_log().serialize());
    REQUIRE(log.has_value());
    auto replay = run_illness(illness_world(30, 1'000), set);
    while (replay.world().today() < original.world().today()) {
        for (const Command& command : log.value().external_commands_on(replay.world().today() + 1)) {
            REQUIRE(replay.submit(command));
        }
        (void)replay.tick();
    }
    CHECK(replay.world().compute_hash() == original.world().compute_hash());
    CHECK(replay.world().event_state() == original.world().event_state());
    CHECK(std::ranges::equal(replay.world().chronicle(kPlayer), original.world().chronicle(kPlayer)));

    auto poor = run_illness(illness_world(30, 0), set);
    await_offer(poor);
    REQUIRE(poor.world().event_state().queue.size() == 1);
    CHECK(poor.world().event_state().queue.front().avail_mask == 0b10);
    answer(poor, 1, "chronicle.life_head_illness_rest");
    CHECK(poor.world().treasury(kPurse) == 0);
    CHECK(poor.world().characters().health[kHead.index()] == Fixed32::from_int(32));
    CHECK(poor.world().characters().stress[kHead.index()] == Fixed32::from_int(15));
    poor.run_days(60);
    CHECK(poor.world().event_state().queue.empty());  // Still below the threshold, but on cooldown.
}
