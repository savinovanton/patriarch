#include "pat/content/army_content.hpp"
#include "pat/content/campaign.hpp"
#include "pat/content/dynasty_scenario.hpp"
#include "pat/content/graph_content.hpp"
#include "pat/sim/ai/army_planner.hpp"
#include "pat/sim/ai/dynasty_planner.hpp"
#include "pat/sim/ai/invariants.hpp"
#include "pat/sim/ai/schedule.hpp"
#include "pat/sim/army/advisor.hpp"
#include "pat/sim/army/battle_system.hpp"
#include "pat/sim/army/crown_commanders.hpp"
#include "pat/sim/army/front.hpp"
#include "pat/sim/army/rebels.hpp"
#include "pat/sim/army/routes.hpp"
#include "pat/sim/army/siege.hpp"
#include "pat/sim/army/supply.hpp"
#include "pat/sim/army/upkeep.hpp"
#include "pat/sim/court/commands.hpp"
#include "pat/sim/crisis/agenda.hpp"
#include "pat/sim/crisis/agenda_economy.hpp"
#include "pat/sim/crisis/stability.hpp"
#include "pat/sim/crisis/suspicion.hpp"
#include "pat/sim/crisis/throne.hpp"
#include "pat/sim/dynasty_standing.hpp"
#include "pat/sim/economy/systems.hpp"
#include "pat/sim/family_systems.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/mortality.hpp"
#include "pat/sim/opinion.hpp"
#include "pat/sim/religion/systems.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "ai_campaign_roster.hpp"
#include "army_command_target.hpp"
// T20 has not yet connected E16 to assemble_session. Reuse its ordinary M1 installers below.
#include "../src/content/campaign_rules.hpp"

namespace {
using namespace pat;
using namespace pat::sim;
namespace runtime = pat::sim::ai::runtime;

enum class AcceptanceMode { Disabled, Timed, WorldOnly };

AcceptanceMode acceptance_mode() {
    const auto* value = std::getenv("PAT_AI_ARMY_ACCEPTANCE");
    if (value && std::string_view(value) == "1")
        return AcceptanceMode::Timed;
    if (value && std::string_view(value) == "world-only")
        return AcceptanceMode::WorldOnly;
    return AcceptanceMode::Disabled;
}

struct Counts {
    std::uint64_t issued = 0, accepted = 0, rejected = 0, move = 0, siege = 0, front = 0, recall = 0,
                  raise = 0, disband = 0;
    void add(CommandType tag) {
        move += tag == CommandType::OrderMove;
        siege += tag == CommandType::OrderSiege;
        front += tag == CommandType::AssignToFront;
        recall += tag == CommandType::RecallFromFront;
        raise += tag == CommandType::RaiseArmy;
        disband += tag == CommandType::DisbandArmy;
    }
};

bool choice(CommandType tag) {
    return tag == CommandType::OrderMove || tag == CommandType::OrderSiege ||
           tag == CommandType::AssignToFront || tag == CommandType::RecallFromFront ||
           tag == CommandType::RaiseArmy || tag == CommandType::DisbandArmy;
}

using pat::test::army::ordered_army;

struct Month {
    Date date;
    int minimum = 10000, maximum = 0;
    std::uint64_t crown_orders = 0, house_orders = 0, rejected = 0, spawns = 0, defeated = 0, dissolved = 0,
                  battles = 0;
    bool crown_candidate = false, house_candidate = false;
};

void print_month(const Month& month,
                 const army::Front& front,
                 std::uint64_t zero_streak,
                 std::uint64_t full_streak) {
    std::cout << "ai_army_month date=" << to_string(month.date) << " state=" << static_cast<int>(front.state)
              << " pressure_min_x100=" << month.minimum << " pressure_max_x100=" << month.maximum
              << " pressure_close_x100=" << front.pressure_x100 << " zero_month_streak=" << zero_streak
              << " full_month_streak=" << full_streak << " crown_candidate=" << month.crown_candidate
              << " house_candidate=" << month.house_candidate << " crown_orders=" << month.crown_orders
              << " house_orders=" << month.house_orders << " rejected_orders=" << month.rejected
              << " spawns=" << month.spawns << " battles=" << month.battles << " defeated=" << month.defeated
              << " dissolved=" << month.dissolved << '\n';
}
}  // namespace

TEST_CASE("ai army acceptance: one no-player M1 twenty year campaign") {
    const auto mode = acceptance_mode();
    if (mode == AcceptanceMode::Disabled)
        return;
    const bool timed = mode == AcceptanceMode::Timed;
    constexpr std::uint64_t seed = 1;
    auto prepared = content::prepare_campaign(PATRIARCH_DATA_DIR, seed, std::nullopt, nullptr);
    REQUIRE_MESSAGE(prepared.has_value(), (prepared ? "" : prepared.error().message));
    auto& session = prepared.value().session;
    auto world = std::move(prepared.value().world);
    REQUIRE_FALSE(game::player_dynasty(world).valid());
    REQUIRE(session.campaign);
    const auto& campaign = *session.campaign;
    REQUIRE(campaign.crisis);
    const auto& registry = *prepared.value().definition->registry;
    const auto province = [&](std::string_view key) {
        const auto* definition = registry.find("province", key);
        REQUIRE(definition);
        const auto found = std::ranges::find(world.provinces().name, definition->id);
        REQUIRE(found != world.provinces().name.end());
        return ProvinceId(static_cast<std::uint32_t>(found - world.provinces().name.begin()));
    };

    const data::DirectorySource source(PATRIARCH_DATA_DIR);
    auto military = content::load_army_content(source);
    REQUIRE_MESSAGE(military.has_value(), (military ? "" : content::format_errors(military.error())));
    const auto rules = std::make_shared<const army::ArmyRules>(military.value().rules);
    auto graph_content = content::load_province_graph_content(source, content::kM1GraphId);
    REQUIRE(graph_content.has_value());
    auto nodes = std::vector<army::GraphNode>(graph_content.value().graph.nodes().begin(),
                                              graph_content.value().graph.nodes().end());
    // Rebind symbolic graph keys into the prepared campaign's own interned ID space.
    for (std::size_t n = 0; n < nodes.size(); ++n)
        nodes[n].definition = world.provinces().name[province(graph_content.value().keys[n]).index()];
    auto graph =
        army::ProvinceGraph::build(std::move(nodes),
                                   std::vector<army::GraphEdge>(graph_content.value().graph.edges().begin(),
                                                                graph_content.value().graph.edges().end()));
    REQUIRE(graph.has_value());
    std::vector<army::Terrain> terrain(world.provinces().size(), army::Terrain::Plain);
    for (const auto& row : military.value().military.provinces)
        terrain[province(row.province).index()] = row.terrain;
    REQUIRE(world.enable_army(province(military.value().military.capital)));
    REQUIRE(world.add_manpower({army::OwnerKind::Crown, {}}, military.value().military.crown_manpower) ==
            military.value().military.crown_manpower);
    for (const auto& row : military.value().military.provinces) {
        if (!row.has_fortress)
            continue;
        army::Fortress fort;
        fort.province = province(row.province);
        fort.level = static_cast<std::uint8_t>(row.fortress.level);
        fort.garrison = static_cast<std::uint32_t>(row.fortress.garrison);
        fort.garrison_max = fort.garrison;
        fort.stores_days = static_cast<std::uint16_t>(row.fortress.stores_days);
        fort.wall_pm = static_cast<std::uint16_t>(row.fortress.wall_pm);
        REQUIRE(world.set_fortress(fort));
    }
    for (const auto& row : military.value().military.armies) {
        army::Army unit;
        unit.owner_kind = army::OwnerKind::Crown;
        unit.tag = static_cast<army::ArmyTag>(row.tag);
        unit.pos_kind = army::PosKind::InProvince;
        unit.home = unit.province = province(row.province);
        for (std::size_t k = 0; k < unit.comp.size(); ++k)
            unit.comp[k] = static_cast<std::uint32_t>(row.comp[k]);
        unit.quality = static_cast<std::uint8_t>(row.quality);
        unit.experience = static_cast<std::uint8_t>(row.experience);
        unit.morale_x100 = row.morale_x100;
        unit.supply_x100 = row.supply_x100;
        unit.raised_on = world.today();
        REQUIRE(world.create_army(unit));
    }
    const auto ai_rules = std::make_shared<const ai::AiRules>(ai::AiRules::defaults());
    REQUIRE(world.enable_ai(ai::Difficulty::Realistic, 0));
    const auto roster = tools::campaign_agents(world, *prepared.value().definition, *ai_rules);
    REQUIRE_FALSE(roster.empty());
    DynastyId house;
    for (const auto& row : roster) {
        const Command order{{}, row.order};
        REQUIRE(validate(world, order, {.ai = ai_rules.get()}));
        apply(world, order, {.ai = ai_rules.get()});
        if (row.key == "sheremetev")
            house = row.order.dynasty;
    }
    REQUIRE(house.valid());
    army::Army contingent;
    contingent.owner_kind = army::OwnerKind::Dynasty;
    contingent.owner = house;
    contingent.tag = army::ArmyTag::Regular;
    contingent.pos_kind = army::PosKind::InProvince;
    contingent.home = contingent.province = province("ru_iurev_polskii");
    contingent.comp = {2000, 0, 0, 0};
    contingent.quality = 55;
    contingent.experience = 10;
    contingent.morale_x100 = 8500;
    contingent.supply_x100 = 10000;
    contingent.raised_on = world.today();
    // Its ordinary training completes after army.rebels has applied the two opening incidents.
    contingent.flags = army::kArmyTraining;
    contingent.ready_on = world.today() + 2;
    REQUIRE(world.provinces().owner[contingent.home.index()] == house);
    REQUIRE(world.create_army(contingent));

    army::Front north;
    north.front = army::kNorthFront;
    north.state = army::FrontState::War;
    north.state_since = north.call_since = world.today();
    north.pressure_x100 = 5000;
    north.enemy_x100 = 6000;
    REQUIRE(world.set_front(north));
    // Two one-off MIL-A8 starts. Economy, not the fixture, controls all later unrest/incidents.
    const std::array revolt_homes{province("ru_maloiaroslavets"), province("ru_suzdal")};
    for (const auto home : revolt_homes) {
        world.set_group_size(home, economy::Group::Peasants, 12000);
        world.set_group_size(home, economy::Group::Townsfolk, 800);
        world.set_group_size(home, economy::Group::Cossacks, 1600);
        world.economy_columns_mut().unrest[home.index()] = core::Fixed32::from_int(82);
        REQUIRE(world.log_incident(economy::IncidentKind::Uprising, home, {}, 82).has_value());
    }
    std::cout << "ai_army_initial seed=" << seed << " authority_x100=" << world.crisis().realm.authority_x100
              << " crown_upkeep_kop=" << army::account_upkeep(world, *rules, economy::AccountRef::crown())
              << " house_upkeep_kop=" << army::account_upkeep(world, *rules, economy::AccountRef::of(house))
              << " pressure_x100=" << north.pressure_x100 << " scripted_uprisings=2\n";
    auto routes = army::Routes::build(
        world, std::make_shared<const army::ProvinceGraph>(std::move(graph).value()), terrain, *rules);
    REQUIRE(routes.has_value());
    SimulationConfig config;
    config.process_start_date = true;
    config.traits = session.traits;
    config.army_rules = rules;
    config.army_routes = std::make_shared<const army::Routes>(std::move(routes).value());
    config.court_region = campaign.court_region;
    config.influence_rules = campaign.events.influence;
    config.founding_rules = std::shared_ptr<const game::FoundingRules>(session.campaign, &campaign.founding);
    Simulation simulation(std::move(world), std::move(config));
    // Ordinary M1 family, court, economy, religion, throne/agenda and events, plus all E16 passes.
    // Goal/scoring/UI systems are omitted; no player is installed and E12 decisions stay autonomous.
    simulation.add_system(make_mortality_system(session.demography, session.traits));
    simulation.add_system(make_opinion_system());
    simulation.add_system(make_dynasty_standing_system());
    content::install_dynasty_scenario_systems(
        simulation, session.demography, false, &campaign.founding.birth);
    install_family_systems(simulation,
                           session.marriage_rules,
                           {},
                           std::make_shared<const SuccessionRules>(session.succession),
                           Matchmaking::Monthly);
    crisis::install_throne_system(simulation, campaign.crisis);
    economy::ExpenseSources expenses{crisis::make_agenda_expense_source(campaign.crisis),
                                     army::make_army_expense_source(rules)};
    economy::install_economy_systems(simulation, *session.economy_rules, nullptr, std::move(expenses));
    install_court_systems(
        simulation, session.court_rules, session.emperor_source, {}, CourtPetitions::Monthly);
    army::install_army_commander_system(simulation);
    army::install_army_muster_system(simulation);
    army::install_army_rebel_system(simulation);
    army::install_army_movement_system(simulation);
    army::install_army_battle_system(simulation);
    army::install_army_supply_system(simulation);
    army::install_army_siege_system(simulation);
    army::install_army_ledger_systems(simulation);
    army::install_army_front_system(simulation);
    crisis::install_monthly_system(
        simulation, campaign.crisis, session.economy_rules, campaign.events.succession);
    simulation.add_system(crisis::make_suspicion_system(campaign.portfolios));
    simulation.add_system(crisis::make_agenda_system(campaign.crisis));
    content::detail::install_campaign_house_systems(simulation, campaign);
    install_religion_systems(simulation, session.religion_rules);
    army::install_army_rebel_orders(simulation);
    army::install_army_ai_system(simulation);
    runtime::PlannerRegistry planners;
    REQUIRE(planners.add(std::make_unique<runtime::DynastyPlanner>()));
    REQUIRE(planners.add(std::make_unique<runtime::ArmyPlanner>()));
    runtime::AgentRegistry agents;
    REQUIRE(agents.add(std::make_unique<runtime::DynastyAgent>(std::move(planners))));
    ai::install_ai_systems(simulation, ai_rules, std::move(agents));
    content::detail::install_campaign_events(simulation, campaign);
    simulation.restore_state(simulation.world(), campaign.start_events);

    const auto start = simulation.world().today();
    const auto finish = date_plus_months(start, 240);
    // The single approved timing capture uses the existing per-system timer for the entire campaign.
    // world-only runs the identical scenario and world checks without installing a timing observer.
    if (timed)
        REQUIRE(simulation.enable_telemetry(static_cast<std::size_t>(finish - start) + 1).has_value());
    Counts crown, dynasty;
    std::map<army::ArmyId, army::Army> known;
    std::set<army::ArmyId> ended_rebels;
    std::array<std::uint64_t, 5> state_months{};
    std::uint64_t months = 0, zero = 0, full = 0, max_zero = 0, max_full = 0, zero_months = 0,
                  full_months = 0, spawns = 0, defeated = 0, dissolved = 0, crown_candidate_months = 0,
                  house_candidate_months = 0;
    Month month{start};
    const auto close_month = [&] {
        const auto& front = *simulation.world().find_front(army::kNorthFront);
        ++months;
        ++state_months[static_cast<std::size_t>(front.state)];
        zero = front.pressure_x100 == 0 ? zero + 1 : 0;
        full = front.pressure_x100 == 10000 ? full + 1 : 0;
        zero_months += front.pressure_x100 == 0;
        full_months += front.pressure_x100 == 10000;
        max_zero = std::max(max_zero, zero);
        max_full = std::max(max_full, full);
        crown_candidate_months += month.crown_candidate;
        house_candidate_months += month.house_candidate;
        print_month(month, front, zero, full);
    };
    while (simulation.next_tick_date() < finish) {
        const auto date = simulation.next_tick_date();
        if (date.month() != month.date.month() || date.year() != month.date.year()) {
            close_month();
            month = Month{date};
        }
        for (const auto& row : simulation.world().army().armies) {
            known[row.id] = row;
            const bool available = row.tag == army::ArmyTag::Regular &&
                                   row.pos_kind == army::PosKind::InProvince &&
                                   !(row.flags & army::kArmyFlagMask);
            month.crown_candidate |= available && row.owner_kind == army::OwnerKind::Crown;
            month.house_candidate |=
                available && row.owner_kind == army::OwnerKind::Dynasty && row.owner == house;
        }
        const auto begin = simulation.command_log().size();
        const auto& report = simulation.tick();
        CAPTURE(report.date.days());
        REQUIRE_FALSE(game::player_dynasty(simulation.world()).valid());
        for (const auto& row : simulation.world().army().armies)
            known[row.id] = row;
        for (const auto& entry : simulation.command_log().entries().subspan(begin)) {
            const auto tag = type_of(entry.command);
            if (tag == CommandType::SetFrontState && entry.accepted()) {
                const auto& order = std::get<cmd::SetFrontState>(entry.command.payload);
                if (order.kind == cmd::FrontStep::State)
                    std::cout << "ai_army_front_transition date=" << to_string(entry.date)
                              << " state=" << static_cast<int>(order.state)
                              << " reason=" << static_cast<int>(order.reason) << '\n';
            }
            if (tag == CommandType::SpawnInsurgents && entry.accepted()) {
                ++spawns;
                ++month.spawns;
            }
            if (tag == CommandType::ResolveBattle && entry.accepted()) {
                ++month.battles;
                const auto& battle = std::get<cmd::ResolveBattle>(entry.command.payload).report;
                REQUIRE(battle);
                for (const auto& side : battle->sides) {
                    if (side.owner_kind != army::OwnerKind::Rebels ||
                        simulation.world().find_army(side.army) || !ended_rebels.insert(side.army).second)
                        continue;
                    ++defeated;
                    ++month.defeated;
                    const auto rebel = known.find(side.army);
                    REQUIRE(rebel != known.end());
                    std::cout << "ai_army_rebel_end date=" << to_string(entry.date)
                              << " home=" << rebel->second.home.value() << " reason=battle_defeated\n";
                }
            }
            if (const auto* disband = std::get_if<cmd::DisbandArmy>(&entry.command.payload)) {
                const auto row = known.find(disband->army);
                if (entry.accepted() && row != known.end() &&
                    row->second.owner_kind == army::OwnerKind::Rebels &&
                    ended_rebels.insert(disband->army).second) {
                    defeated += disband->reason == cmd::ArmyDisbandReason::Defeated;
                    dissolved += disband->reason == cmd::ArmyDisbandReason::Dissolved;
                    month.defeated += disband->reason == cmd::ArmyDisbandReason::Defeated;
                    month.dissolved += disband->reason == cmd::ArmyDisbandReason::Dissolved;
                    std::cout << "ai_army_rebel_end date=" << to_string(entry.date)
                              << " home=" << row->second.home.value()
                              << " reason=" << static_cast<int>(disband->reason) << '\n';
                }
            }
            if (!choice(tag))
                continue;
            Counts* owner = nullptr;
            if (entry.command.actor == house)
                owner = &dynasty;
            else if (!entry.command.actor.valid()) {
                const auto unit = known.find(ordered_army(entry.command));
                if (unit != known.end() && unit->second.owner_kind == army::OwnerKind::Crown)
                    owner = &crown;
                if (const auto* raise = std::get_if<cmd::RaiseArmy>(&entry.command.payload);
                    raise && raise->owner_kind == army::OwnerKind::Crown)
                    owner = &crown;
            }
            if (!owner)
                continue;
            ++owner->issued;
            if (entry.accepted()) {
                ++owner->accepted;
                owner->add(tag);
                (owner == &crown ? month.crown_orders : month.house_orders)++;
            } else {
                ++owner->rejected;
                ++month.rejected;
            }
            std::cout << "ai_army_order date=" << to_string(entry.date)
                      << " owner=" << (owner == &crown ? "crown" : "E17") << " tag=" << to_string(tag)
                      << " army=" << ordered_army(entry.command)
                      << " rejection=" << static_cast<int>(entry.outcome) << '\n';
        }
        const auto pressure = simulation.world().find_front(army::kNorthFront)->pressure_x100;
        month.minimum = std::min(month.minimum, pressure);
        month.maximum = std::max(month.maximum, pressure);
    }
    close_month();
    std::cout << "ai_army_acceptance seed=" << seed << " player=absent from=" << to_string(start)
              << " until_exclusive=" << to_string(finish) << " months=" << months
              << " war_months=" << state_months[3] << " tension_months=" << state_months[2]
              << " peace_months=" << state_months[1] << " truce_months=" << state_months[4]
              << " zero_months=" << zero_months << " full_months=" << full_months
              << " max_zero_streak=" << max_zero << " max_full_streak=" << max_full
              << " crown_candidate_months=" << crown_candidate_months
              << " house_candidate_months=" << house_candidate_months << " spawns=" << spawns
              << " defeated=" << defeated << " dissolved=" << dissolved << '\n';
    for (const auto& [name, count] : std::array{std::pair{"crown", crown}, std::pair{"E17", dynasty}})
        std::cout << "ai_army_actions owner=" << name << " issued=" << count.issued
                  << " accepted=" << count.accepted << " rejected=" << count.rejected
                  << " move=" << count.move << " siege=" << count.siege << " front=" << count.front
                  << " recall=" << count.recall << " raise=" << count.raise << " disband=" << count.disband
                  << '\n';
    if (timed) {
        // Keep telemetry access, timing output and the CPU-budget assertion exclusive to the original mode.
        const auto snapshot = simulation.telemetry()->snapshot(true);
        const auto metric = [&](std::string_view name) -> const core::MetricSummary& {
            const auto found = std::ranges::find(snapshot.metrics, name, &core::MetricSummary::name);
            REQUIRE(found != snapshot.metrics.end());
            return *found;
        };
        const auto& weekly = metric("system.army.ai");
        const auto& e17 = metric("system.ai.run");
        REQUIRE(weekly.history.size() == e17.history.size());
        std::vector<std::uint64_t> combined;
        for (std::size_t day = 0; day < weekly.history.size(); ++day)
            combined.push_back(weekly.history[day].duration_ns + e17.history[day].duration_ns);
        const auto timing = core::duration_distribution(combined);
        std::cout << "ai_army_timing samples=" << timing.samples
                  << " denominator=all_campaign_ticks army_ai_mean_ns=" << weekly.per_tick.mean_ns
                  << " E17_mean_ns=" << e17.per_tick.mean_ns << " combined_mean_ns=" << timing.mean_ns
                  << " combined_p95_ns=" << timing.p95_ns << " combined_max_ns=" << timing.max_ns
                  << " budget_ns=1000000 target_met=" << (timing.mean_ns <= 1'000'000) << '\n';
        CHECK(timing.mean_ns <= 1'000'000);
    }
    for (const auto home : revolt_homes) {
        const auto& final_world = simulation.world();
        const auto present = std::ranges::count_if(final_world.army().armies, [home](const auto& row) {
            return row.owner_kind == army::OwnerKind::Rebels && row.home == home;
        });
        std::cout << "ai_army_revolt_close home=" << home.value() << " surviving_rebels=" << present
                  << " unrest_raw=" << final_world.economy().provinces.unrest[home.index()].raw()
                  << " control_raw=" << final_world.economy().provinces.control[home.index()].raw() << '\n';
    }
    CHECK(months == 240);
    CHECK(spawns >= 2);
    CHECK(crown.move > 0);
    CHECK(dynasty.move > 0);
    CHECK(crown.rejected == 0);
    CHECK(dynasty.rejected == 0);
    CHECK(simulation.world().check_invariants().empty());
    CHECK(ai::check_ai_invariants(simulation.world(), *ai_rules).empty());
}
