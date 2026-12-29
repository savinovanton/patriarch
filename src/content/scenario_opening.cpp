#include "scenario_opening.hpp"

#include "pat/content/ai_content.hpp"
#include "pat/content/army_content.hpp"
#include "pat/content/dynasty_scenario.hpp"
#include "pat/content/economy_content.hpp"
#include "pat/content/religion_content.hpp"
#include "pat/data/army_schemas.hpp"
#include "pat/data/m1_schemas.hpp"
#include "pat/data/religion_schemas.hpp"
#include "pat/data/scenario_schemas.hpp"
#include "pat/sim/economy/money.hpp"
#include "pat/sim/influence.hpp"

#include <algorithm>
#include <format>
#include <utility>

#include "opening_data.hpp"
#include "typed_accessors.hpp"

namespace pat::content {

namespace {

using data::ErrorCode;
using detail::house_error;
using detail::value_of;
using sim::economy::kKopecksPerRouble;

void read_house_domains(const data::ContentRegistry& registry,
                        std::span<const data::ContentObject* const> domains,
                        const ScenarioDefinition& definition,
                        ScenarioOpening& opening,
                        ErrorSink& errors) {
    // A standalone balance table must never enable a new system in an existing scenario.
    auto selected = [&](std::string_view kind) -> const data::ContentObject* {
        const auto it =
            std::ranges::find_if(domains, [&](const auto* row) { return row->object.kind == kind; });
        return it == domains.end() ? nullptr : *it;
    };
    auto bind = [&](auto result, auto& target) {
        if (result) {
            target = std::move(result).value();
        } else {
            for (auto& error : result.error()) {
                errors.add(std::move(error));
            }
        }
    };
    auto known_house = [&](std::string_view dynasty) {
        return std::ranges::find(definition.houses, dynasty, &ScenarioHouse::dynasty) !=
               definition.houses.end();
    };
    if (selected("ai_agent")) {
        bind(build_ai_agents(registry), opening.agents);
        for (const auto* domain : domains) {
            if (domain->object.kind != "ai_agent") {
                continue;
            }
            const auto& dynasty = *value_of<data::RefValue>(domain->object.body, "dynasty");
            if (!known_house(dynasty.id)) {
                errors.fail(*domain,
                            detail::field_pos(*domain, "dynasty"),
                            ErrorCode::ScenarioReference,
                            "AI agent needs a house in this scenario");
            }
        }
    }
    if (const auto* start = selected(data::kMilitarySetupKind)) {
        bind(build_army_content(registry), opening.army);
        if (opening.army) {
            for (const auto& army : opening.army->military.armies) {
                if (army.owner == MilitaryOwner::Dynasty && !known_house(army.dynasty)) {
                    errors.fail(*start,
                                start->object.pos,
                                ErrorCode::ScenarioReference,
                                std::format("army '{}' needs a house in this scenario", army.id));
                }
            }
        }
    }
    if (const auto* start = selected(data::kReligionSetupKind)) {
        bind(build_religion_content(registry), opening.religion);
        if (opening.religion && opening.religion->setup) {
            for (const auto& row : opening.religion->setup->dynasties) {
                if (!known_house(row.dynasty)) {
                    errors.fail(*start,
                                detail::field_pos(*start, "dynasties"),
                                ErrorCode::ScenarioReference,
                                std::format("invalid initial faith for dynasty '{}'", row.dynasty));
                }
            }
        }
        opening.religion_location = {start->root,
                                     registry.root_name(start->root),
                                     start->file,
                                     {start->object.pos, ErrorCode::ScenarioReference, {}}};
    }
}

void check_standing(const ScenarioDefinition& definition, ErrorSink& errors) {
    for (const auto& house : definition.houses) {
        for (std::string_view field : {"prestige", "unity"}) {
            const auto* target = value_of<std::int64_t>(house.fields, field);
            if (target && (*target < 0 || *target > sim::kScaleMax.to_int())) {
                errors.add(house_error(house, field, std::format("{} must be in 0..100", field)));
            }
        }
        const auto* influence = value_of<std::int64_t>(house.fields, "influence");
        if (influence && (*influence < 0 || *influence > sim::kMaxInfluenceX100 / 100)) {
            errors.add(house_error(house, "influence", "influence exceeds the starting balance range"));
        }
    }
}

void read_treasuries(const ScenarioDefinition& definition, ScenarioOpening& opening, ErrorSink& errors) {
    auto& amounts = opening.economy.dynasty_treasuries;
    for (const auto& house : definition.houses) {
        const auto* roubles = value_of<std::int64_t>(house.fields, "treasury_rub");
        if (!roubles) {
            continue;
        }
        if (!opening.rules) {
            errors.add(house_error(house, "treasury_rub", "house treasury requires economy_start"));
        } else if (*roubles > sim::economy::kMaxTreasuryKop / kKopecksPerRouble) {
            errors.add(house_error(house, "treasury_rub", "house treasury exceeds the account limit"));
        } else if (std::ranges::any_of(amounts,
                                       [&](const auto& entry) { return entry.first == house.dynasty; })) {
            errors.add(house_error(house, "treasury_rub", "house treasury is already set in economy_start"));
        } else {
            amounts.emplace_back(house.dynasty, *roubles * kKopecksPerRouble);
        }
    }
    std::ranges::sort(amounts);
}

void read_economy(const data::ContentRegistry& registry,
                  const data::ContentObject& start,
                  ScenarioOpening& opening,
                  ErrorSink& errors) {
    auto rules = build_economy_rules(registry);
    if (!rules) {
        for (const auto& error : rules.error()) {
            errors.add(error);
        }
        return;
    }
    auto content = build_m1_economy_content(registry, rules.value());
    if (!content) {
        for (const auto& error : content.error()) {
            errors.add(error);
        }
        return;
    }
    auto provinces = detail::opening_provinces(registry);
    if (!provinces) {
        errors.fail(start, start.object.pos, ErrorCode::ScenarioOwnership, provinces.error().message);
        return;
    }
    opening.provinces = std::move(provinces).value();
    opening.rules = std::make_shared<const sim::economy::EconomyRules>(std::move(rules).value());
    opening.economy = std::move(content).value();
    opening.economy_location = {
        start.root,
        registry.root_name(start.root),
        start.file,
        {detail::field_pos(start, "dynasty_treasuries"), ErrorCode::ScenarioOwnership, {}}};
    opening.content_hash = registry.content_hash();
}

}  // namespace

void detail::read_scenario_opening(const data::ContentRegistry& registry,
                                   std::span<const data::ContentObject* const> domains,
                                   const OpeningOwners& owners,
                                   ScenarioDefinition& definition,
                                   ErrorSink& errors) {
    auto opening = std::make_shared<ScenarioOpening>();
    read_opening_court(registry, domains, definition, opening->court, errors);
    for (const auto* row : domains) {
        if (row->object.kind != data::kScenarioWarKind) {
            continue;
        }
        const auto setup = std::ranges::find_if(domains, [&](const auto* candidate) {
            return candidate->object.kind == data::kMilitarySetupKind &&
                   candidate->object.id == definition.key;
        });
        if (definition.legacy_demo || definition.key != kCampaignKey || row->object.id != definition.key ||
            setup == domains.end() || opening->war) {
            errors.fail(*row,
                        row->object.pos,
                        ErrorCode::ScenarioOwnership,
                        "scenario_war requires a single matching M1 military_setup");
            return;
        }
        opening->war = true;
    }
    if (definition.legacy_demo || !errors.empty()) {
        return;
    }
    const auto start = std::ranges::find_if(
        domains, [](const auto* row) { return row->object.kind == data::kEconomyStartKind; });
    if (start != domains.end()) {
        read_economy(registry, **start, *opening, errors);
        if (!errors.empty()) {
            return;
        }
    } else if (!owners.empty()) {
        // Population-only rosters can declare holdings before enabling an economy. The manifest's
        // ownership and the province ids are still needed for founding and listed court seats.
        const auto& first = **std::ranges::find_if(
            domains, [](const auto* row) { return row->object.kind == data::kHoldingKind; });
        auto provinces = detail::opening_provinces(registry);
        if (!provinces) {
            errors.fail(first, first.object.pos, ErrorCode::ScenarioOwnership, provinces.error().message);
            return;
        }
        opening->provinces = std::move(provinces).value();
        for (auto& province : opening->provinces) {
            province.owner = owners.at(province.key);
        }
        opening->economy_location = {first.root,
                                     registry.root_name(first.root),
                                     first.file,
                                     {first.object.pos, ErrorCode::ScenarioOwnership, {}}};
    }
    check_standing(definition, errors);
    // Resolve only the objects selected by this manifest. The same starting balances are also
    // imported by m1_demo, whose accounts continue to use the original group rates.
    for (const auto* row : domains) {
        if (row->object.kind != data::kScenarioRevenueKind)
            continue;
        if (!opening->rules || definition.key != kCampaignKey || row->object.id != definition.key ||
            opening->previous_rules) {
            errors.fail(*row,
                        row->object.pos,
                        ErrorCode::ScenarioOwnership,
                        "scenario_revenue requires a single matching M1 economy");
            return;
        }
        auto current = std::make_shared<sim::economy::EconomyRules>(*opening->rules);
        current->production.owner_share_permille.fill(
            detail::i32_of(row->object.body, "owner_share_permille"));
        opening->previous_rules = std::exchange(opening->rules, std::move(current));
    }
    read_treasuries(definition, *opening, errors);
    read_house_domains(registry, domains, definition, *opening, errors);
    if (opening->rules || !opening->provinces.empty() || opening->has_court() || !opening->agents.empty() ||
        opening->army || opening->religion) {
        definition.opening = std::move(opening);
    }
}

std::shared_ptr<const sim::economy::EconomyRules>
detail::previous_campaign_economy(const ScenarioDefinition& definition) {
    return definition.opening ? definition.opening->previous_rules : nullptr;
}

std::span<const AiAgentDefinition> scenario_agents(const ScenarioDefinition& definition) noexcept {
    if (!definition.opening) {
        return {};
    }
    return definition.opening->agents;
}

const ArmyContent* scenario_army(const ScenarioDefinition& definition) noexcept {
    const auto& opening = definition.opening;
    return opening && opening->army ? &*opening->army : nullptr;
}

bool scenario_war(const ScenarioDefinition& definition) noexcept {
    return definition.opening && definition.opening->war;
}
}  // namespace pat::content
