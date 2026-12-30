#include "campaign_rules.hpp"

#include "pat/content/army_content.hpp"
#include "pat/content/crisis_content.hpp"
#include "pat/content/event_content.hpp"
#include "pat/content/game_score_content.hpp"
#include "pat/content/influence_content.hpp"
#include "pat/content/load_errors.hpp"
#include "pat/content/opening_crisis.hpp"
#include "pat/content/portfolio_content.hpp"
#include "pat/content/relations_content.hpp"
#include "pat/core/hash_stream.hpp"
#include "pat/core/rng.hpp"
#include "pat/data/economy_schemas.hpp"
#include "pat/data/event_schemas.hpp"
#include "pat/data/scenario_schemas.hpp"
#include "pat/sim/crisis/emperor.hpp"
#include "pat/sim/crisis/stability.hpp"
#include "pat/sim/economy/policy.hpp"
#include "pat/sim/events/event_systems.hpp"
#include "pat/sim/influence_systems.hpp"
#include "pat/sim/relations_systems.hpp"

#include <algorithm>
#include <format>
#include <utility>

#include "campaign_army.hpp"
#include "campaign_events.hpp"
#include "campaign_identity.hpp"
#include "scenario_command.hpp"
#include "scenario_opening.hpp"
#include "typed_accessors.hpp"

namespace pat::content {

std::vector<sim::ProvinceId> campaign_start_region(const ScenarioDefinition& definition,
                                                   const sim::World& opening_world) {
    std::vector<sim::ProvinceId> region;
    if (definition.key != kCampaignKey || !definition.registry || !opening_world.economy_present()) {
        return region;
    }
    // Background crown holdings can also be towns or rural provinces. The opening region is
    // identified by the house estates, military capital and counties offered to a new founder.
    const auto* army = scenario_army(definition);
    const auto& provinces = opening_world.provinces();
    const auto& ids = definition.registry->ids();
    for (std::size_t i = 0; i < provinces.size(); ++i) {
        const auto name = provinces.name[i];
        if (!name.valid() || name.index() >= ids.size())
            continue;
        const auto key = ids.view(name);
        if (provinces.owner[i].valid() || (army && army->military.capital == key) ||
            std::ranges::find(definition.foundable_provinces, key) != definition.foundable_provinces.end()) {
            region.emplace_back(static_cast<std::uint32_t>(i));
        }
    }
    return region;
}

}  // namespace pat::content

namespace pat::content::detail {
namespace {

using Result = core::Result<SessionContent>;

Result invalid(std::string message) {
    return Result::err({1, std::move(message)});
}

template <class Slot>
void event_slots(const data::ContentRegistry& registry, std::string_view kind, std::vector<Slot>& slots) {
    if (const auto* table = registry.table(kind)) {
        for (const auto& entry : table->objects()) {
            slots.push_back(static_cast<Slot>(int_of(entry.object.body, "slot")));
        }
    }
}

void reserve_names(sim::game::FoundingRules& rules,
                   const data::ContentRegistry& registry,
                   const loc::Localizer& localizer) {
    const auto reserve = [&](std::string_view key) {
        std::string name;
        if (localizer.format_to(name, key).ok() && !name.empty()) {
            rules.reserved_names.push_back(std::move(name));
        }
    };
    for (const auto& surname : rules.birth.names->surnames) {
        rules.reserved_names.push_back(surname.dynasty_id);
        reserve(surname.male_key);
        reserve(surname.female_key);
        if (const auto* entry = registry.find("dynasty", surname.dynasty_id)) {
            if (const auto* key = value_of<std::string>(entry->object.body, "name_key")) {
                reserve(*key);
            }
        }
    }
}

}  // namespace

std::optional<sim::game::Goal> campaign_goal(const ScenarioDefinition& definition, std::string_view key) {
    const auto found = std::ranges::find(definition.goal_presets, key, &ScenarioGoalPreset::key);
    return found == definition.goal_presets.end() ? std::nullopt : resolve_goal_preset(*found);
}

core::Result<SessionContent> campaign_session(const ScenarioDefinition& definition,
                                              ScenarioPeopleSetup& setup,
                                              const loc::Localizer& localizer) {
    auto content = SessionContent::from_roster(definition, setup);
    if (!definition.registry || !definition.people_rules || !content.has_content || !content.court_rules) {
        return invalid("M1 requires a roster, economy and court");
    }
    const auto& registry = *definition.registry;
    auto game = build_game_score_rules(registry);
    if (!game) {
        return invalid(format_errors(game.error()));
    }
    content.game_rules = std::move(game).value();
    if (!content.bind_score_roster(definition, setup)) {
        return invalid("cannot bind the named houses or goals of M1");
    }
    const auto default_goal = campaign_goal(definition, definition.default_goal);
    if (!default_goal) {
        return invalid("invalid default goal: " + definition.default_goal);
    }
    auto campaign = std::make_shared<CampaignRules>();
    campaign->registry = definition.registry;
    campaign->court_region = campaign_start_region(definition, setup.world);
    if (registry.table(data::kScenarioCrisisKind)) {
        auto rules = build_crisis_rules(registry);
        if (!rules)
            return invalid(format_errors(rules.error()));
        auto opening = read_opening_crisis(definition, setup, rules.value());
        if (!opening)
            return Result::err(opening.error());
        if (opening.value()) {
            auto portfolios = build_portfolio_rules(registry);
            if (!portfolios)
                return invalid(format_errors(portfolios.error()));
            campaign->portfolios = std::make_shared<const sim::PortfolioRules>(std::move(portfolios).value());
            campaign->crisis = std::make_shared<const sim::crisis::CrisisRules>(std::move(rules).value());
            const auto& snapshot = *opening.value();
            const auto issue = [&](sim::Command order) {
                sim::CommandContent context{};
                context.crisis = campaign->crisis.get();
                return issue_scenario_command(setup, std::move(order), context, sim::CommandSource::Internal);
            };
            if (const auto verdict = issue({{}, sim::crisis::opening_realm_command(snapshot.realm)});
                !verdict)
                return invalid(verdict.error().detail);
            for (const auto& stance : snapshot.stances) {
                if (const auto verdict =
                        issue({{}, sim::cmd::SetStance{stance.dynasty, stance.stance, stance.loyalty_x100}});
                    !verdict)
                    return invalid(verdict.error().detail);
            }
            for (const auto& suspicion : snapshot.suspicions) {
                if (!setup.world.set_crisis_suspicion(suspicion))
                    return invalid("cannot assign the opening suspicion");
            }
            // The court must follow the actual sovereign across succession and save/load.
            content.emperor_source = std::make_shared<const sim::crisis::RealmEmperorSource>();
        }
    }
    auto& founding = campaign->founding;
    founding.scenario_key = definition.key;
    founding.default_goal = *default_goal;
    for (const auto& key : definition.playable) {
        const auto it = setup.dynasties.find(key);
        if (it == setup.dynasties.end())
            return invalid("unknown playable dynasty: " + key);
        founding.playable.push_back(it->second);
    }
    const auto& people = *definition.people_rules;
    founding.birth = {content.demography,
                      content.traits,
                      std::make_shared<const sim::NamePools>(people.names),
                      people.name_ids};
    if (definition.custom_house) {
        const auto* placeholder = registry.find("dynasty", "custom_house");
        if (!placeholder || setup.dynasties.contains(placeholder->object.id)) {
            return invalid("M1 requires a reserved custom_house definition for new founders");
        }
        // The first campaign offers one neutral appearance and the basic coat only.
        founding.custom_name = placeholder->id;
        founding.looks.emplace_back();
        founding.coat_count = 1;
        for (const auto& key : definition.foundable_provinces) {
            const auto it = setup.provinces.find(key);
            if (it == setup.provinces.end())
                return invalid("unknown founding province: " + key);
            founding.foundable_provinces.push_back(it->second);
        }
        reserve_names(founding, registry, localizer);
    }
    content.marriage_rules = std::make_shared<const sim::MarriageRules>(people.marriage);

    auto relations = build_relations_rules(registry);
    if (!relations)
        return invalid(format_errors(relations.error()));
    campaign->relations = std::make_shared<const sim::RelationsRules>(std::move(relations).value());

    auto influence = build_influence_rules(registry);
    if (!influence)
        return invalid(format_errors(influence.error()));
    auto& events = campaign->events;
    events.traits = content.traits;
    events.marriage = content.marriage_rules;
    events.court = content.court_rules;
    events.succession = std::make_shared<const sim::SuccessionRules>(content.succession);
    events.influence = std::make_shared<const sim::InfluenceRules>(std::move(influence).value());
    event_slots(registry, "trait", events.trait_slots);
    event_slots(registry, data::kBuildingKind, events.building_slots);
    auto compiled = build_event_set(registry, sim::events::Catalog::standard());
    if (!compiled)
        return invalid(format_errors(compiled.error()));
    campaign->event_set = std::make_shared<const sim::events::EventSet>(std::move(compiled).value());

    auto opening = opening_events(definition, setup.world, *campaign->event_set);
    if (!opening)
        return Result::err(opening.error());
    campaign->start_events = std::move(opening).value();

    // Event content has its own ABI (ADR-0008). Replays bind both the roster and event set.
    content.content_hash = registry.content_hash_excluding(campaign_exclusions());
    content.campaign = std::move(campaign);
    const auto replay_id = [&](std::uint64_t content_hash) {
        core::HashStream replay;
        // v2 preserves the founding patronymic. Both versions use this command format.
        replay.u64(core::fnv1a64("m1.campaign.v2"));
        replay.u64(content_hash);
        replay.u64(content.campaign->event_set->hash());
        return replay.value();
    };
    content.replay_id = replay_id(content.content_hash);
    // Respect the actual release order. Never accept an expanded roster with pre-revenue
    // prices as a predecessor. All unrelated content remains part of each identity.
    auto excluded = campaign_exclusions();
    const auto predecessor = [&](std::string_view addition) {
        excluded.push_back(addition);
        auto profile = std::make_shared<SessionContent>(content);
        profile->content_hash = registry.content_hash_excluding(excluded);
        profile->replay_id = replay_id(profile->content_hash);
        auto historical_campaign = std::make_shared<CampaignRules>(*profile->campaign);
        historical_campaign->original_roster =
            std::ranges::find(excluded, data::kScenarioBranchKind) != excluded.end();
        profile->campaign = std::move(historical_campaign);
        return profile;
    };
    std::shared_ptr<SessionContent> original_roster;
    if (std::ranges::any_of(definition.houses,
                            [](const auto& house) { return house.branch_offset.has_value(); })) {
        original_roster = predecessor(data::kScenarioBranchKind);
    }
    if (auto original = previous_campaign_economy(definition)) {
        auto previous = predecessor(data::kScenarioRevenueKind);
        previous->economy_rules = std::move(original);
        (original_roster ? *original_roster : content).legacy_campaign = std::move(previous);
    }
    if (original_roster)
        content.legacy_campaign = std::move(original_roster);

    // A data pack without scenario_war predates all military starts. It must still be able
    // to produce its original world and replay, even when opened without an existing save.
    if (!scenario_war(definition))
        return Result::ok(std::move(content));

    // Keep every published identity intact. The new initialization is part of compatibility,
    // even though it changes neither the serialized World layout nor the command format.
    content.legacy_campaign = std::make_shared<const SessionContent>(content);
    auto current_campaign = std::make_shared<CampaignRules>(*content.campaign);
    current_campaign->founding.inherited_opening = true;
    content.campaign = std::move(current_campaign);
    core::HashStream opening_hash;
    opening_hash.u64(core::fnv1a64("m1.campaign.opening.v1"));
    opening_hash.u64(content.content_hash);
    content.content_hash = opening_hash.value();
    content.replay_id = replay_id(content.content_hash);
    return Result::ok(std::move(content));
}

void install_campaign_opening(const ScenarioDefinition& definition,
                              ScenarioPeopleSetup& setup,
                              const sim::game::FoundingRules& rules) {
    if (!rules.inherited_opening)
        return;
    auto& world = setup.world;
    for (std::size_t p = 0; p < world.provinces().size(); ++p) {
        sim::economy::inherit_province_policies(world, sim::ProvinceId(static_cast<std::uint32_t>(p)));
    }
    for (const auto& house : definition.houses) {
        for (const auto& person : house.people) {
            if (!person.piety) {
                world.set_character_piety(setup.people.at(house.key + "." + person.key),
                                          rules.opening_piety());
            }
        }
    }
}

void install_campaign_house_systems(sim::Simulation& simulation, const CampaignRules& campaign) {
    sim::install_relations_systems(simulation, campaign.relations, campaign.events.succession);
    sim::install_influence_systems(simulation, *campaign.events.influence, *campaign.events.marriage);
}

void install_campaign_events(sim::Simulation& simulation, const SessionContent& content) {
    // The event set is shared, but its costs and predicates follow the selected save or replay.
    auto events = content.campaign->events;
    events.economy = content.economy_rules;
    if (content.army) {
        events.army = content.army->rules;
        events.army_routes = content.army->routes;
    }
    (void)sim::install_event_systems(
        simulation, content.campaign->event_set, sim::events::Catalog::standard(), std::move(events));
}

}  // namespace pat::content::detail
