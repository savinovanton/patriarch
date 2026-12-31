#include "pat/content/campaign.hpp"

#include "pat/content/graph_content.hpp"
#include "pat/content/load_errors.hpp"
#include "pat/content/province_bindings.hpp"
#include "pat/content/scenario_content.hpp"
#include "pat/core/assert.hpp"
#include "pat/core/hash_stream.hpp"
#include "pat/core/rng.hpp"
#include "pat/data/content_source.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/mapdata/map_gen.hpp"
#include "pat/mapdata/map_migrate.hpp"
#include "pat/mapdata/map_validate.hpp"
#include "pat/sim/game/query.hpp"

#include <format>
#include <limits>
#include <utility>

#include "campaign_army.hpp"
#include "campaign_rules.hpp"
#include "opening_economy.hpp"
#include "scenario_command.hpp"

namespace pat::content {
namespace {

using sim::game::GameDenial;
using OrderResult = core::Result<ScenarioBuildLog, StartError>;

PreparedResult error(StartStage stage, std::string message) {
    return PreparedResult::err({stage, std::move(message)});
}

PreparedResult cancelled(StartStage stage) {
    return PreparedResult::err({stage, "campaign start cancelled", GameDenial::None, true});
}

OrderResult rejected(GameDenial denial, std::string message) {
    return OrderResult::err({StartStage::Orders, std::move(message), denial});
}

std::optional<std::uint16_t> given_name_index(const sim::NamePools& names, std::string_view key) {
    const auto* name = sim::find_given_name(names, key);
    if (!name) {
        return std::nullopt;
    }
    const auto index = name - names.given_names.data();
    if (index > std::numeric_limits<std::uint16_t>::max()) {
        return std::nullopt;
    }
    return static_cast<std::uint16_t>(index);
}

OrderResult opening_orders(const ScenarioDefinition& definition,
                           const ScenarioPeopleSetup& setup,
                           const SessionContent& session,
                           const CampaignChoice& choice) {
    const auto& founding = session.campaign->founding;
    if (choice.founder.has_value() == !choice.house.empty()) {
        return rejected(GameDenial::NotPlayable, "choose one playable house or one founder");
    }
    if (choice.ai_difficulty != 2) {
        return rejected(GameDenial::None, "AI difficulty requires an active AI scenario");
    }
    ScenarioBuildLog commands;
    if (choice.founder) {
        const auto& form = *choice.founder;
        const auto province = setup.provinces.find(form.province);
        if (!definition.custom_house || province == setup.provinces.end()) {
            return rejected(GameDenial::ProvinceNotFoundable, "unknown founding estate: " + form.province);
        }
        const auto name = given_name_index(*founding.birth.names, form.name);
        const auto father = given_name_index(*founding.birth.names, form.father);
        if (!name || !father) {
            return rejected(GameDenial::BadName, "unknown given name of the founder or his father");
        }
        commands.push_back(
            {{},
             sim::cmd::FoundDynasty{form.custom, *name, *father, form.faith, province->second, form.family}});
    } else {
        const auto house = setup.dynasties.find(choice.house);
        if (house == setup.dynasties.end())
            return rejected(GameDenial::NotPlayable, "unknown playable house: " + choice.house);
        commands.push_back({{}, sim::cmd::SetPlayerDynasty{house->second}});
    }

    const auto primary = choice.goal.empty() ? std::optional{founding.default_goal}
                                             : detail::campaign_goal(definition, choice.goal);
    if (!primary) {
        return rejected(GameDenial::UnknownGoal, "unknown goal: " + choice.goal);
    }
    commands.push_back({{}, sim::cmd::SetGoal{sim::game::kPrimarySlot, *primary}});
    if (!choice.secondary.empty()) {
        const auto secondary = detail::campaign_goal(definition, choice.secondary);
        if (!secondary) {
            return rejected(GameDenial::UnknownGoal, "unknown secondary goal: " + choice.secondary);
        }
        commands.push_back({{}, sim::cmd::SetGoal{sim::game::kSecondarySlot, *secondary}});
    }

    // Later commands depend on earlier ones. Keep domain error codes while using the real validators.
    // The command log records only generic rejection reasons and must belong to the live first tick.
    sim::CommandContent rules;
    rules.founding = &founding;
    rules.game_rules = &session.game_rules;
    rules.goals_enabled = true;
    rules.start_boundary = true;
    ScenarioPeopleSetup preview{setup.world, {}, {}, {}, {}};
    for (auto& command : commands) {
        auto verdict = detail::issue_scenario_command(preview, std::move(command), rules);
        if (!verdict) {
            return rejected(static_cast<GameDenial>(verdict.error().code), verdict.error().detail);
        }
    }
    return OrderResult::ok(std::move(preview.log));
}

}  // namespace

bool StartCallbacks::enter(StartStage stage, int percent) const {
    if (cancelled && cancelled())
        return false;
    if (on_progress)
        on_progress({stage, percent});
    return !cancelled || !cancelled();
}

PreparedResult prepare_campaign(const std::filesystem::path& data_root,
                                std::uint64_t seed,
                                const std::optional<std::filesystem::path>& map_path,
                                const CampaignChoice* choice,
                                const StartCallbacks& callbacks,
                                CampaignMapView loaded_map,
                                CampaignRecord record) {
    using enum StartStage;
    if (!callbacks.enter(Content, 0))
        return cancelled(Content);
    const data::DirectorySource source(data_root);
    auto strings = loc::load_localization(source);
    if (!strings.ok()) {
        std::string messages;
        for (const auto& issue : strings.errors)
            messages += issue.format() + '\n';
        return error(Content, std::move(messages));
    }

    if (!callbacks.enter(Map, 12))
        return cancelled(Map);
    mapdata::MapData owned_map;
    std::vector<std::string> owned_keys;
    if (!loaded_map.geometry && map_path) {
        auto loaded = mapdata::load_map(*map_path);
        if (!loaded)
            return error(Map, "cannot read M1 map: " + loaded.error().message);
        auto map_keys = mapdata::load_map_province_keys(*map_path);
        if (!map_keys)
            return error(Map, "cannot read M1 map keys: " + map_keys.error().message);
        owned_map = std::move(loaded).value();
        owned_keys = std::move(map_keys).value();
    } else if (!loaded_map.geometry) {
        owned_map = mapdata::generate_map(m1_map_params());
    }
    const auto& map = loaded_map.geometry ? *loaded_map.geometry : owned_map;
    const auto keys = loaded_map.geometry ? loaded_map.keys : std::span<const std::string>(owned_keys);
    if (keys.empty()) {
        if (auto validated = mapdata::validate_map(map); !validated)
            return error(Map, "invalid M1 map: " + validated.error().message);
    }

    if (!callbacks.enter(Scenario, 28))
        return cancelled(Scenario);
    auto manifest = load_scenario(source, kCampaignKey);
    if (!manifest)
        return error(Scenario, format_errors(manifest.error()));
    auto& definition = manifest.value();
    auto bindings = bind_scenario_provinces(*definition.registry, map, keys);
    if (!bindings)
        return error(Map, format_errors(bindings.error()));

    auto names = detail::opening_province_names(
        *definition.registry, bindings.value(), strings.localizer, map.province_list.size());
    if (!names)
        return error(Scenario, names.error().message);

    if (!callbacks.enter(World, 46))
        return cancelled(World);
    auto opened = build_scenario_world(definition, seed);
    if (!opened)
        return error(World, format_errors(opened.error()));
    auto& setup = opened.value();
    auto mapping = detail::opening_map_to_world(
        *definition.registry, bindings.value(), setup.provinces, map.province_list.size());
    if (!mapping)
        return error(Map, mapping.error().message);

    if (!callbacks.enter(Session, 62))
        return cancelled(Session);
    auto session = detail::campaign_session(definition, setup, strings.localizer);
    if (!session)
        return error(Session, session.error().message);
    if (auto previous = session.value().previous_campaign_for(record.id, record.identity)) {
        // Old replays address people by their original IDs. Recreate their actual initial
        // world, court and crisis before applying any orders, including the founding orders.
        bool trimmed = false;
        if (previous->campaign->original_roster) {
            for (auto& house : definition.houses) {
                if (house.branch_offset) {
                    house.people.resize(*house.branch_offset);
                    trimmed = true;
                }
            }
        }
        if (trimmed) {
            auto original = build_scenario_world(definition, seed);
            if (!original)
                return error(World, format_errors(original.error()));
            setup = std::move(original).value();
            auto rebound = detail::campaign_session(definition, setup, strings.localizer);
            if (!rebound)
                return error(Session, rebound.error().message);
            previous = rebound.value().previous_campaign_for(record.id, record.identity);
            if (!previous)
                return error(Session, "cannot restore the recorded M1 profile");
        }
        session.value() = *previous;
    } else if (scenario_war(definition)) {
        // All released civilian starts were handled above. The new opening hash without
        // its military binding is an intermediate value, never a playable civilian profile.
        auto graph = load_province_graph_content(source, kM1GraphId);
        if (!graph)
            return error(Session, format_errors(graph.error()));
        auto army =
            detail::prepare_campaign_army(setup.world, definition, sim::army::FrontState::War, graph.value());
        if (!army)
            return error(Session, army.error().message);
        auto& current = session.value();
        current.army = std::make_shared<const detail::CampaignArmy>(std::move(army).value());
        // The previous identity already binds the roster, military_setup and economy.
        // Add the real province graph and initial front to saves and to event-aware replays.
        const auto routes_hash = graph.value().graph.hash();
        const auto wartime_id = [&](std::uint64_t civilian) {
            core::HashStream hash;
            hash.u64(core::fnv1a64("m1.campaign.war.v1"));
            hash.u64(civilian);
            hash.u64(routes_hash);
            hash.u64(current.army->rules_hash);
            return hash.value();
        };
        const auto bind_war = [&](SessionContent& profile) {
            profile.army = current.army;
            profile.content_hash = wartime_id(profile.content_hash);
            profile.replay_id = wartime_id(profile.replay_id);
        };
        // The last military start predates inherited policies and neutral piety. It has the
        // same roster and army, and remains ahead of the published civilian predecessors.
        auto previous_war = std::make_shared<SessionContent>(*current.legacy_campaign);
        bind_war(*previous_war);
        previous_war->legacy_campaign = current.legacy_campaign;
        current.legacy_campaign = std::move(previous_war);
        bind_war(current);
        setup.world.set_army_rules_hash(current.army->rules_hash);
        if (auto saved_war = current.previous_campaign_for(record.id, record.identity)) {
            current = *saved_war;
        }
    }
    detail::install_campaign_opening(definition, setup, session.value().campaign->founding);
    setup.world.set_economy_rules_hash(session.value().content_hash);

    if (!callbacks.enter(StartStage::Orders, 74))
        return cancelled(StartStage::Orders);
    ScenarioBuildLog commands;
    if (choice) {
        auto orders = opening_orders(definition, setup, session.value(), *choice);
        if (!orders)
            return PreparedResult::err(orders.error());
        commands = std::move(orders).value();
    }
    return PreparedResult::ok({std::move(session).value(),
                               std::move(setup.world),
                               std::move(commands),
                               std::move(mapping).value(),
                               std::move(names).value(),
                               std::make_shared<const ScenarioDefinition>(std::move(manifest).value())});
}

sim::Simulation
launch_campaign(const SessionContent& session, sim::World world, std::span<const sim::Command> commands) {
    auto simulation = assemble_session(session, std::move(world));
    for (const auto& command : commands) {
        PAT_VERIFY(simulation.submit(command));
    }
    const auto& report = simulation.tick();
    PAT_VERIFY(report.external_commands.applied == commands.size());
    PAT_VERIFY(sim::game::has_game(simulation.world()));
    return simulation;
}

}  // namespace pat::content
