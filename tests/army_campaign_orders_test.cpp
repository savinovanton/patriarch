#include "pat/content/campaign.hpp"
#include "pat/content/scenario_content.hpp"
#include "pat/sim/army/commands.hpp"
#include "pat/sim/army/invariants.hpp"
#include "pat/sim/army/rebel_math.hpp"
#include "pat/sim/army/rebels.hpp"
#include "pat/sim/army/routes.hpp"
#include "pat/sim/army/systems.hpp"
#include "pat/sim/command_log.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <string_view>
#include <utility>
#include <variant>

#include "../src/content/campaign_army.hpp"
#include "army_campaign_fixture.hpp"

namespace {
using namespace pat;
using namespace pat::sim;

using pat::test::army_opening::province;

// Exercise the complete production military pipeline in the real opening world. Economy and
// campaign decisions stay outside these bounded order tests so population receipts are exact.
Simulation military_simulation(content::PreparedCampaign& campaign) {
    REQUIRE(campaign.world.army_enabled());
    REQUIRE(campaign.session.army);
    SimulationConfig config;
    config.process_start_date = true;
    config.traits = campaign.session.traits;
    config.economy_rules = campaign.session.economy_rules;
    config.army_rules = campaign.session.army->rules;
    config.army_routes = campaign.session.army->routes;
    Simulation simulation(std::move(campaign.world), std::move(config));
    army::install_army_systems(simulation);
    army::install_army_rebel_orders(simulation);
    return simulation;
}
}  // namespace

TEST_CASE("campaign army MIL-A7 logs a refused foreign march and keeps the regiment home") {
    auto prepared = content::prepare_campaign(PATRIARCH_DATA_DIR, 7, std::nullopt, nullptr);
    REQUIRE_MESSAGE(prepared.has_value(), (prepared ? "" : prepared.error().message));
    auto& campaign = prepared.value();
    const auto home = province(campaign, "ru_iurev_polskii");
    const auto target = province(campaign, "ru_mozhaisk");
    const auto house = campaign.world.provinces().owner[home.index()];
    REQUIRE(house.valid());
    REQUIRE(campaign.world.provinces().owner[target.index()].valid());
    REQUIRE(campaign.world.provinces().owner[target.index()] != house);
    const auto id = test::army_opening::put_regiment(campaign.world, home);
    REQUIRE(id);
    auto simulation = military_simulation(campaign);
    const Command order{house, cmd::OrderMove{*id, target}};
    const auto denied = validate(simulation.world(), order, simulation.installed_rules());
    REQUIRE_FALSE(denied);
    CHECK(denied.error().code == static_cast<std::uint16_t>(army::ArmyDenial::ForeignTerritory));
    CHECK(denied.error().code == 26);
    REQUIRE(simulation.submit(order));
    (void)simulation.tick();
    const auto log = simulation.command_log().entries();
    const auto receipt = std::ranges::find(log, order, &LoggedCommand::command);
    REQUIRE(receipt != log.end());
    CHECK(receipt->source == CommandSource::External);
    CHECK(receipt->outcome == denied.error().reason);
    CHECK_FALSE(receipt->accepted());
    const auto* unit = simulation.world().find_army(*id);
    REQUIRE(unit);
    CHECK(unit->province == home);
    CHECK(unit->pos_kind == army::PosKind::InProvince);
    CHECK_FALSE(simulation.world().find_army_orders(*id));
    CHECK(simulation.world().check_invariants().empty());
}

TEST_CASE("campaign army MIL-A8 consumes an uprising and executes its insurgents spread order") {
    auto prepared = content::prepare_campaign(PATRIARCH_DATA_DIR, 7, std::nullopt, nullptr);
    REQUIRE_MESSAGE(prepared.has_value(), (prepared ? "" : prepared.error().message));
    auto& campaign = prepared.value();
    const auto home = province(campaign, "ru_maloiaroslavets");
    const auto neighbor = province(campaign, "ru_borovsk");
    auto& world = campaign.world;
    test::army_opening::set_uprising_population(world, home);
    world.economy_columns_mut().unrest[neighbor.index()] = core::Fixed32::from_int(82);
    const auto population = world.population_persons(home);
    const auto incident = world.log_incident(economy::IncidentKind::Uprising, home, {}, 82);
    REQUIRE(incident);
    const auto rules = campaign.session.army->rules;
    auto rng = world.rng();
    const auto expected =
        army::revolt_forces(*rules, {12000, 800, 1600}, 82, rng.stream("army.rebels").next_u64());
    REQUIRE(army::army_size(expected.comp) == 518);
    auto simulation = military_simulation(campaign);
    (void)simulation.tick();
    const auto pending = simulation.pending_internal();
    const auto spawn = std::ranges::find_if(pending, [](const Command& command) {
        return std::holds_alternative<cmd::SpawnInsurgents>(command.payload);
    });
    REQUIRE(spawn != pending.end());
    const auto& planned = std::get<cmd::SpawnInsurgents>(spawn->payload);
    CHECK(planned.incident_seq == *incident);
    CHECK(planned.comp == expected.comp);
    CHECK(simulation.world().army().meta.incident_cursor == *incident + 1);
    CHECK(simulation.world().population_persons(home) == population);
    (void)simulation.tick();
    CHECK(simulation.world().population_persons(home) == population - 518);
    const auto& units = simulation.world().army().armies;
    const auto rebel = std::ranges::find_if(units, [home](const army::Army& unit) {
        return unit.owner_kind == army::OwnerKind::Rebels && unit.home == home;
    });
    REQUIRE(rebel != units.end());
    const auto id = rebel->id;
    CHECK(rebel->tag == army::ArmyTag::Insurgents);
    CHECK(rebel->pos_kind == army::PosKind::InProvince);
    CHECK(rebel->comp == expected.comp);

    // One 28-day rebel slot plus the two command boundaries suffice for its first spread.
    bool ordered = false;
    bool departed = false;
    for (int day = 0; day < 31 && !departed; ++day) {
        const auto first = simulation.command_log().size();
        (void)simulation.tick();
        for (const auto& entry : simulation.command_log().entries().subspan(first)) {
            if (const auto* move = std::get_if<cmd::OrderMove>(&entry.command.payload);
                move && move->army == id) {
                CHECK(entry.source == CommandSource::Internal);
                CHECK(entry.accepted());
                CHECK_FALSE(entry.command.actor.valid());
                CHECK(move->target == neighbor);
                ordered = entry.accepted();
            }
        }
        const auto* unit = simulation.world().find_army(id);
        REQUIRE(unit);
        departed = unit->pos_kind == army::PosKind::OnEdge;
    }
    CHECK(ordered);
    CHECK(departed);
    CHECK(simulation.world().population_persons(home) == population - 518);
    CHECK(army::check_army_invariants(simulation.world(), *rules, simulation.installed_rules().army_routes)
              .empty());
}
