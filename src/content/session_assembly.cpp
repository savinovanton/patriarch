#include "pat/content/session_assembly.hpp"

#include "pat/content/dynasty_scenario.hpp"
#include "pat/content/scenario_content.hpp"
#include "pat/content/succession_events.hpp"
#include "pat/sim/army/advisor.hpp"
#include "pat/sim/army/battle_system.hpp"
#include "pat/sim/army/crown_commanders.hpp"
#include "pat/sim/army/front.hpp"
#include "pat/sim/army/rebels.hpp"
#include "pat/sim/army/siege.hpp"
#include "pat/sim/army/supply.hpp"
#include "pat/sim/army/upkeep.hpp"
#include "pat/sim/court/commands.hpp"
#include "pat/sim/court/servant_market.hpp"
#include "pat/sim/crisis/agenda.hpp"
#include "pat/sim/crisis/agenda_economy.hpp"
#include "pat/sim/crisis/stability.hpp"
#include "pat/sim/crisis/suspicion.hpp"
#include "pat/sim/crisis/throne.hpp"
#include "pat/sim/demo_scenario.hpp"
#include "pat/sim/dynasty_standing.hpp"
#include "pat/sim/economy/systems.hpp"
#include "pat/sim/family_systems.hpp"
#include "pat/sim/game/goal_system.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/game/score_system.hpp"
#include "pat/sim/mortality.hpp"
#include "pat/sim/opinion.hpp"
#include "pat/sim/relations_systems.hpp"
#include "pat/sim/religion/systems.hpp"
#include "pat/sim/succession_disputes.hpp"

#include <format>
#include <utility>

#include "campaign_army.hpp"
#include "campaign_rules.hpp"

namespace pat::content {

std::shared_ptr<const SessionContent>
SessionContent::previous_campaign_for(std::uint64_t recorded,
                                      std::uint64_t SessionContent::* identity) const noexcept {
    if (identity == nullptr || recorded == 0)
        return {};
    for (auto profile = legacy_campaign; profile; profile = profile->legacy_campaign) {
        if (recorded == (*profile).*identity)
            return profile;
    }
    return {};
}

const sim::game::FoundingRules* SessionContent::founding_rules() const {
    return campaign ? &campaign->founding : nullptr;
}

const sim::PortfolioRules* SessionContent::campaign_portfolios() const {
    return campaign ? campaign->portfolios.get() : nullptr;
}

SessionContent SessionContent::demo() {
    SessionContent content;
    content.replay_id = sim::demo::kScenarioId;
    return content;
}

SessionContent SessionContent::dynasty() {
    SessionContent content;
    content.dynasty_systems = true;
    content.replay_id = 0xD6E162A8B829CE99ULL;  // Legacy CLI dynasty-mode session.
    return content;
}

SessionContent SessionContent::dynasty_v1() {
    SessionContent content = dynasty();
    content.dynasty_scenario_systems = true;
    content.marriage_rules = dynasty_marriage_rules();
    content.replay_id = kDynastyScenarioId;
    return content;
}

SessionContent SessionContent::dynasty_calibration(const sim::DemographyRules& rules) {
    SessionContent content = dynasty_v1();
    content.demography = rules;
    content.replay_id = 0;
    return content;
}

SessionContent SessionContent::succession_v1() {
    SessionContent content = dynasty();
    content.dynasty_scenario_systems = true;
    content.demography = sim::kLegacyDemography;
    content.succession_scenario_systems = true;
    content.succession_scenario_key = kSuccessionScenarioKey;
    content.replay_id = kSuccessionScenarioId;
    return content;
}

SessionContent SessionContent::succession_v2() {
    SessionContent content = succession_v1();
    content.succession_scenario_key = kSuccessionV2ScenarioKey;
    content.marriage_rules = succession_v2_marriage_rules();
    content.replay_id = kSuccessionV2ScenarioId;
    return content;
}

SessionContent SessionContent::succession_v3() {
    SessionContent content = dynasty_v1();
    content.succession_scenario_systems = true;
    content.succession_scenario_key = kSuccessionV3ScenarioKey;
    content.replay_id = kSuccessionV3ScenarioId;
    return content;
}

std::optional<SessionContent> SessionContent::for_succession_scenario(std::string_view scenario_key) {
    if (scenario_key == kSuccessionScenarioKey) {
        return succession_v1();
    }
    if (scenario_key == kSuccessionV2ScenarioKey) {
        return succession_v2();
    }
    if (scenario_key == kSuccessionV3ScenarioKey) {
        return succession_v3();
    }
    return std::nullopt;
}

namespace {

template <class Metadata>
SessionContent
m1_session_content(const Metadata& metadata, std::uint64_t replay_id, std::uint64_t content_hash) {
    SessionContent content;
    content.has_content = true;
    content.demography = metadata.demography;
    content.traits = metadata.traits;
    content.economy_rules = metadata.economy_rules;
    content.game_rules = metadata.game_rules;
    content.replay_id = replay_id;
    content.content_hash = content_hash;
    return content;
}

}  // namespace

SessionContent SessionContent::from_scenario(const M1Scenario& scenario) {
    return m1_session_content(scenario, scenario.replay_id, scenario.content_hash);
}

SessionContent SessionContent::from_m1_world(const M1Definitions& definitions, const M1World& initial) {
    return m1_session_content(definitions, initial.replay_id, initial.content_hash);
}

std::optional<sim::game::Goal> resolve_goal_preset(const ScenarioGoalPreset& preset) {
    for (std::uint8_t kind = 1; kind <= sim::game::kLastGoal; ++kind) {
        const auto goal = static_cast<sim::game::Goal>(kind);
        if (sim::game::goal_key(goal) == preset.type)
            return goal;
    }
    return std::nullopt;
}

bool SessionContent::bind_score_roster(const ScenarioDefinition& definition,
                                       const ScenarioPeopleSetup& setup) {
    std::vector<sim::DynastyId> houses;
    houses.reserve(definition.scored.size());
    for (const auto& key : definition.scored) {
        const auto it = setup.dynasties.find(key);
        if (it == setup.dynasties.end() || !setup.world.exists(it->second))
            return false;
        houses.push_back(it->second);
    }
    if (!definition.goal_presets.empty()) {
        auto offered = game_rules.offered_goals;
        offered.fill(false);
        for (const auto& preset : definition.goal_presets) {
            const auto goal = resolve_goal_preset(preset);
            if (!goal)
                return false;
            offered[static_cast<std::uint8_t>(*goal)] = true;
        }
        game_rules.offered_goals = offered;
    }
    roster_goals = true;
    scored = std::move(houses);
    succession =
        definition.people_rules ? definition.people_rules->succession : sim::SuccessionRules::defaults();
    return true;
}

bool SessionContent::matches_succession_scenario(std::string_view scenario_key) const {
    if (campaign) {
        return scenario_key == campaign->founding.scenario_key;
    }
    if (succession_scenario_systems) {
        return scenario_key == succession_scenario_key;
    }
    return !is_succession_scenario(scenario_key);
}

bool SessionContent::supports_economy_state() const {
    return has_content ||
           (succession_scenario_systems && succession_scenario_key == kSuccessionV3ScenarioKey);
}

bool SessionContent::matches_crisis_hash(std::uint64_t saved) const noexcept {
    return saved == 0 || (campaign && campaign->crisis && campaign->crisis->hash() == saved);
}

std::string SessionContent::save_error(const sim::World& world, bool ignore_hash) const {
    const auto& setup = world.game().setup;
    // The full M1 observer has the same crisis and rules hash as the playable
    // scenario, but never issues SetPlayerDynasty or FoundDynasty.
    const bool observer = campaign && campaign->crisis && !setup.present && setup.scenario_key.empty() &&
                          world.crisis().realm.enabled;
    if ((!observer && !matches_succession_scenario(setup.scenario_key)) ||
        (!campaign && setup.present && setup.scenario_key == kCampaignKey)) {
        return "the save was made with another scenario";
    }
    if (dynasty_systems && !has_content && !world.dynasty_mode()) {
        return "the save is not in dynasty mode";
    }
    if (!has_content) {
        if (succession_scenario_systems && supports_economy_state() != world.economy_present()) {
            return "the succession version and the house treasuries disagree";
        }
        if (succession_scenario_systems && world.economy_present() && world.economy().meta.rules_hash != 0) {
            return "the succession scenario cannot resume an M1 economy";
        }
        return {};
    }
    if (!world.economy_present()) {
        return "the save has no M1 economy state";
    }
    const std::uint64_t saved_hash = world.economy().meta.rules_hash;
    if (!ignore_hash && saved_hash != content_hash) {
        return std::format(
            "M1 save content hash mismatch: saved {:016x}, loaded {:016x}", saved_hash, content_hash);
    }
    if (traits) {
        for (const sim::CharacterId id : world.living()) {
            if (sim::check_trait_set(*traits, world.characters().traits[id.index()]) !=
                sim::TraitStatus::Ok) {
                return std::format("M1 save has an incompatible trait set for character {}", id.value());
            }
        }
    }
    return {};
}

namespace {

// Court appointments and salaries precede military commands/payroll; the front then supplies
// the war inputs consumed by the crisis monthly review. All installers use production systems.
void install_campaign_army_systems(sim::Simulation& simulation) {
    sim::army::install_army_commander_system(simulation);
    sim::army::install_army_muster_system(simulation);
    sim::army::install_army_rebel_system(simulation);
    sim::army::install_army_movement_system(simulation);
    sim::army::install_army_battle_system(simulation);
    sim::army::install_army_supply_system(simulation);
    sim::army::install_army_siege_system(simulation);
    sim::army::install_army_ledger_systems(simulation);
    sim::army::install_army_front_system(simulation);
}

// The throne reacts to the family before settlement. Its projects contribute
// expenses to that same settlement. The monthly review needs the closed ledger.
void install_crisis_systems(sim::Simulation& simulation,
                            const CampaignRules& campaign,
                            sim::economy::ExpenseSources& expenses) {
    sim::crisis::install_throne_system(simulation, campaign.crisis);
    expenses.push_back(sim::crisis::make_agenda_expense_source(campaign.crisis));
}

void install_crisis_ledger_systems(sim::Simulation& simulation, const SessionContent& content) {
    const auto& campaign = *content.campaign;
    sim::crisis::install_monthly_system(
        simulation, campaign.crisis, content.economy_rules, campaign.events.succession);
    simulation.add_system(sim::crisis::make_suspicion_system(campaign.portfolios));
    simulation.add_system(sim::crisis::make_agenda_system(campaign.crisis));
}

}  // namespace

sim::Simulation assemble_session(const SessionContent& content,
                                 sim::World world,
                                 std::vector<sim::Command> pending_internal) {
    sim::SimulationConfig config;
    // A playable roster also uses the M1 goals, independently of the economy.
    // Unbound dynasty sessions and the short succession alpha keep their own outcomes.
    const bool goals_enabled = content.has_content || content.roster_goals;
    config.goals_enabled = goals_enabled;
    config.traits = content.traits;
    if (content.campaign) {
        config.process_start_date = true;
        if (content.army) {
            config.army_rules = content.army->rules;
            config.army_routes = content.army->routes;
        }
        config.founding_rules =
            std::shared_ptr<const sim::game::FoundingRules>(content.campaign, &content.campaign->founding);
        config.influence_rules = content.campaign->events.influence;
        if (content.campaign->founding.scenario_key == kCampaignKey) {
            config.court_region = content.campaign->court_region;
        }
    }
    if (goals_enabled || content.succession_scenario_key == kSuccessionV3ScenarioKey) {
        config.game_rules = std::make_shared<const sim::game::GameRules>(content.game_rules);
    }
    // The systems are installed on an empty placeholder world (they read no world state when installed)
    // and the real state is restored last: the same path for a new game and for a load.
    sim::Simulation simulation(sim::World(sim::Date{}, 0), std::move(config));
    if (content.has_content || content.dynasty_systems) {
        simulation.add_system(sim::make_mortality_system(content.demography, content.traits));
        simulation.add_system(sim::make_opinion_system());
        simulation.add_system(sim::make_dynasty_standing_system());
    } else {
        sim::demo::install_systems(simulation);
    }
    const bool monthly_matchmaking = content.marriage_rules != nullptr;
    if (content.dynasty_scenario_systems || content.campaign) {
        install_dynasty_scenario_systems(simulation,
                                         content.demography,
                                         !monthly_matchmaking,
                                         content.campaign ? &content.campaign->founding.birth : nullptr);
    }
    if (content.succession_scenario_systems || monthly_matchmaking) {
        auto succession = std::make_shared<const sim::SuccessionRules>(content.succession);
        if (monthly_matchmaking) {
            sim::install_family_systems(
                simulation, content.marriage_rules, {}, std::move(succession), sim::Matchmaking::Monthly);
        } else {
            sim::install_succession_systems(simulation, std::move(succession));
        }
    }
    const bool succession_v3 = content.succession_scenario_key == kSuccessionV3ScenarioKey;
    if (succession_v3) {
        sim::install_relations_systems(simulation);
    }
    sim::economy::ExpenseSources expenses;
    if (content.campaign && content.campaign->crisis) {
        install_crisis_systems(simulation, *content.campaign, expenses);
    }
    if (content.campaign && content.army) {
        expenses.push_back(sim::army::make_army_expense_source(content.army->rules));
    }
    if (content.has_content) {
        sim::economy::install_economy_systems(
            simulation, *content.economy_rules, nullptr, std::move(expenses));
    }
    if (content.court_rules) {
        // Use the campaign's interned names on both new games and reloads. The market
        // seed already belongs to the world, so assembling the view consumes no RNG.
        std::shared_ptr<const sim::ServantNames> names;
        if (const auto* founding = content.founding_rules()) {
            const auto& birth = founding->birth;
            names = std::make_shared<const sim::ServantNames>(birth.names, birth.given_name_ids);
        }
        const auto petitions = content.campaign ? sim::CourtPetitions::Monthly : sim::CourtPetitions::Manual;
        sim::install_court_systems(
            simulation, content.court_rules, content.emperor_source, std::move(names), petitions);
    }
    if (content.campaign) {
        if (content.army) {
            install_campaign_army_systems(simulation);
        }
        if (content.campaign->crisis) {
            install_crisis_ledger_systems(simulation, content);
        }
        detail::install_campaign_house_systems(simulation, *content.campaign);
    }
    if (content.religion_rules) {
        sim::install_religion_systems(simulation, content.religion_rules);
    }
    if (content.campaign && content.army) {
        sim::army::install_army_rebel_orders(simulation);
        sim::army::install_army_ai_system(simulation);
    }
    if (content.has_content || content.dynasty_systems)
        simulation.add_system(
            sim::game::make_score_system(content.game_rules, content.scored, content.succession));
    if (goals_enabled) {
        simulation.add_system(sim::game::make_goals_system());
        simulation.add_system(sim::game::make_game_end_system());
    }
    // E11 consumes the day's facts after the other systems, including on the first day after a load.
    if (content.campaign) {
        detail::install_campaign_events(simulation, content);
    } else if (succession_v3) {
        install_succession_events(simulation, content);
    }
    // A replay regenerates the same authored day-one events. A load already has its own queue.
    if (content.campaign && world.calendar().tick_count() == 0 && !world.game().setup.present &&
        pending_internal.empty()) {
        pending_internal = content.campaign->start_events;
    }
    simulation.restore_state(std::move(world), std::move(pending_internal));
    return simulation;
}

}  // namespace pat::content
