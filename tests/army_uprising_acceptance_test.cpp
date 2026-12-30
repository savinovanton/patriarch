#include "pat/sim/army/commands.hpp"
#include "pat/sim/army/rebel_math.hpp"
#include "pat/sim/army/rebels.hpp"
#include "pat/sim/command_log.hpp"
#include "pat/sim/economy/unrest.hpp"
#include "pat/sim/game/query.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <optional>
#include <string_view>
#include <variant>

#include "army_route_fixture.hpp"

namespace {
using namespace pat::sim;
using namespace pat::sim::army;

bool enabled() {
    const auto* value = std::getenv("PAT_ARMY_UPRISING_ACCEPTANCE");
    return value != nullptr && std::string_view(value) == "1";
}
}  // namespace

TEST_CASE("army uprising acceptance: one unsuppressed revolt over twenty calendar years") {
    if (!enabled()) {
        return;
    }

    const auto start = Date::from_ymd(1703, 7, 1);
    const auto finish = date_plus_months(start, 20 * 12);
    pat::test::army::MovementFixture scene(start);
    scene.config.process_start_date = true;
    scene.config.economy_rules =
        std::make_shared<const economy::EconomyRules>(economy::EconomyRules::defaults());
    REQUIRE(scene.world.remove_army(scene.id));
    REQUIRE_FALSE(game::player_dynasty(scene.world).valid());
    REQUIRE(scene.world.set_group_size(ProvinceId(0), economy::Group::Peasants, 12000) == 12000);
    REQUIRE(scene.world.set_group_size(ProvinceId(0), economy::Group::Townsfolk, 800) == 800);
    REQUIRE(scene.world.set_group_size(ProvinceId(0), economy::Group::Cossacks, 1600) == 1600);
    // Initial unrest provides a real destination, without issuing any later uprising stimuli.
    scene.world.economy_columns_mut().unrest[1] = pat::core::Fixed32::from_int(80);
    Fortress fort;
    fort.province = ProvinceId(0);
    fort.level = 1;
    fort.holder = FortHolder::Owner;
    fort.garrison = 1;
    fort.garrison_max = 100;
    REQUIRE(scene.world.set_fortress(fort));
    const auto incident = scene.world.log_incident(economy::IncidentKind::Uprising, ProvinceId(0), {}, 82);
    REQUIRE(incident.has_value());
    CHECK(*incident == 0);
    auto expected_rng = scene.world.rng();
    const auto expected = revolt_forces(
        *scene.config.army_rules, {12000, 800, 1600}, 82, expected_rng.stream("army.rebels").next_u64());
    const auto muster_size = army_size(expected.comp);
    REQUIRE(muster_size == 518);

    Simulation simulation(scene.world, scene.config);
    install_army_rebel_system(simulation);
    install_army_movement_system(simulation);
    install_army_rebel_orders(simulation);
    std::uint64_t days = 0;
    std::uint64_t spawns = 0;
    std::uint64_t moves = 0;
    std::uint64_t steps = 0;
    std::uint64_t dissolutions = 0;
    std::uint64_t rejected = 0;
    std::uint64_t peak_size = 0;
    std::uint64_t rebound_days = 0;
    std::optional<Date> raised;
    std::optional<Date> collapsed;
    bool captured = false;
    bool released = false;
    while (simulation.next_tick_date() < finish) {
        const auto first_entry = simulation.command_log().size();
        const auto& report = simulation.tick();
        ++days;
        rejected += report.internal_commands.rejected + report.external_commands.rejected;
        for (const auto& entry : simulation.command_log().entries().subspan(first_entry)) {
            if (!entry.accepted())
                continue;
            if (const auto* spawn = std::get_if<cmd::SpawnInsurgents>(&entry.command.payload)) {
                ++spawns;
                CHECK(spawn->comp == expected.comp);
                CHECK(spawn->capture_fortress == 1);
            }
            moves += std::holds_alternative<cmd::OrderMove>(entry.command.payload) ? 1U : 0U;
            steps += std::holds_alternative<cmd::StepArmy>(entry.command.payload) ? 1U : 0U;
            if (const auto* disband = std::get_if<cmd::DisbandArmy>(&entry.command.payload)) {
                CHECK(disband->reason == cmd::ArmyDisbandReason::Dissolved);
                ++dissolutions;
            }
        }
        const auto& world = simulation.world();
        const auto count = world.army_count({OwnerKind::Rebels, {}});
        CHECK(count <= 1);
        CHECK(world.army_count({OwnerKind::Dynasty, DynastyId(0)}) == 0);
        for (const auto& unit : world.army().armies) {
            REQUIRE(unit.owner_kind == OwnerKind::Rebels);
            if (!raised) {
                raised = unit.raised_on;
                CHECK(unit.size() == muster_size - fort.garrison_max);
            }
            CHECK(unit.size() > 0);
            CHECK(unit.size() <= muster_size);
            peak_size = std::max(peak_size, static_cast<std::uint64_t>(unit.size()));
        }
        if (raised && count == 0 && !collapsed) {
            collapsed = world.today();
            CHECK(*collapsed <= date_plus_months(*raised, 24) + 1);
        }
        if (collapsed && count != 0)
            ++rebound_days;
        const auto* current_fort = world.find_fortress(ProvinceId(0));
        REQUIRE(current_fort != nullptr);
        captured = captured || current_fort->holder == FortHolder::Rebels;
        if (collapsed) {
            CHECK(current_fort->holder == FortHolder::Owner);
            released = current_fort->holder == FortHolder::Owner;
        }
    }
    REQUIRE(raised.has_value());
    REQUIRE(collapsed.has_value());
    CHECK(spawns == 1);
    CHECK(moves > 0);
    CHECK(steps > 0);
    CHECK(dissolutions == 1);
    CHECK(captured);
    CHECK(released);
    CHECK(rejected == 0);
    CHECK(rebound_days == 0);
    CHECK(simulation.world().economy().meta.next_incident_seq == 1);
    CHECK_FALSE(game::player_dynasty(simulation.world()).valid());
    CHECK(simulation.world().check_invariants().empty());
    std::cout << "army_uprising_acceptance seed=7 interval=[1703-07-01,1723-07-01) calendar=Julian"
              << " player=absent suppressing_armies=0 days=" << days << " spawns=" << spawns
              << " muster_size=" << muster_size << " peak_field_size=" << peak_size << " moves=" << moves
              << " steps=" << steps << " dissolutions=" << dissolutions
              << " lifetime_days=" << (*collapsed - *raised) << " fort_captured=" << captured
              << " fort_released=" << released << " rejected=" << rejected << " rebound_days=" << rebound_days
              << '\n';
}
