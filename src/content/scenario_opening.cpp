#include "scenario_opening.hpp"

#include "pat/content/economy_content.hpp"
#include "pat/content/session_assembly.hpp"
#include "pat/data/m1_schemas.hpp"
#include "pat/sim/economy/money.hpp"
#include "pat/sim/influence.hpp"

#include <algorithm>
#include <format>
#include <utility>

#include "opening_court.hpp"
#include "opening_economy.hpp"
#include "scenario_command.hpp"
#include "scenario_people.hpp"
#include "typed_accessors.hpp"

namespace pat::content {

struct ScenarioOpening {
    detail::OpeningCourt court;
    std::shared_ptr<const sim::economy::EconomyRules> rules;
    M1EconomyContent economy;
    std::vector<detail::ProvinceSeed> provinces;
    data::LoadError economy_location;
    std::uint64_t content_hash = 0;

    [[nodiscard]] bool has_court() const { return !court.assignments.empty() || !court.vacancies.empty(); }
};

namespace {

using data::ErrorCode;
using detail::value_of;
using sim::economy::kKopecksPerRouble;

data::LoadError house_error(const ScenarioHouse& house, std::string_view field, std::string message) {
    const auto* value = house.fields.find(field);
    return {house.root,
            house.source,
            house.file,
            {value ? value->pos : house.pos, ErrorCode::ScenarioReference, std::move(message)}};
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
        for (auto& error : rules.error()) {
            errors.add(std::move(error));
        }
        return;
    }
    auto content = build_m1_economy_content(registry, rules.value());
    if (!content) {
        for (auto& error : content.error()) {
            errors.add(std::move(error));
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
    opening.economy_location = {start.root,
                                registry.root_name(start.root),
                                start.file,
                                {start.object.pos, ErrorCode::ScenarioOwnership, {}}};
    opening.content_hash = registry.content_hash();
}

using Errors = std::vector<data::LoadError>;

void install_standing(const ScenarioDefinition& definition, ScenarioPeopleSetup& setup, Errors& errors) {
    for (const auto& house : definition.houses) {
        const auto dynasty = setup.dynasties.at(house.dynasty);
        const auto& houses = setup.world.dynasties();
        const auto issue = [&](std::string_view field, sim::Command order) {
            auto result = detail::issue_scenario_command(setup, std::move(order), {});
            if (!result) {
                errors.push_back(house_error(house, field, result.error().detail));
            }
        };
        if (const auto* honor = value_of<std::int64_t>(house.fields, "honor")) {
            const auto delta = static_cast<std::int32_t>(*honor) - houses.honor[dynasty.index()];
            if (delta != 0) {
                issue("honor", {{}, sim::cmd::AdjustHonor{dynasty, delta}});
            }
        }
        const auto scale = [&](std::string_view field, core::Fixed32 current, auto change) {
            if (const auto* target = value_of<std::int64_t>(house.fields, field)) {
                if (*target < 0 || *target > sim::kScaleMax.to_int()) {
                    errors.push_back(house_error(house, field, std::format("{} must be in 0..100", field)));
                    return;
                }
                change.dynasty = dynasty;
                change.delta = core::Fixed32::from_int(static_cast<std::int32_t>(*target)) - current;
                if (change.delta != core::Fixed32::zero()) {
                    issue(field, {{}, change});
                }
            }
        };
        scale("prestige", houses.prestige[dynasty.index()], sim::cmd::AdjustPrestige{});
        scale("unity", houses.unity[dynasty.index()], sim::cmd::AdjustUnity{});
        if (const auto* influence = value_of<std::int64_t>(house.fields, "influence")) {
            if (*influence < 0 || *influence > sim::kMaxInfluenceX100 / 100) {
                errors.push_back(
                    house_error(house, "influence", "influence exceeds the starting balance range"));
                continue;
            }
            const auto delta =
                static_cast<std::int32_t>(*influence * 100) - setup.world.influence_x100(dynasty);
            if (delta != 0) {
                issue("influence", {{}, sim::cmd::AdjustInfluence{dynasty, delta}});
            }
        }
    }
}

void install_parties(const ScenarioDefinition& definition, ScenarioPeopleSetup& setup, Errors& errors) {
    for (const auto& house : definition.houses) {
        if (house.party == sim::court::Party::None) {
            continue;
        }
        static const auto defaults = sim::CourtRules::defaults();
        sim::CommandContent content;
        content.court = definition.opening && definition.opening->has_court()
                            ? &definition.opening->court.rules
                            : &defaults;
        const auto dynasty = setup.dynasties.at(house.dynasty);
        auto result =
            detail::issue_scenario_command(setup, {{}, sim::cmd::AssignParty{dynasty, house.party}}, content);
        if (!result) {
            errors.push_back(house_error(house, "party", result.error().detail));
        }
    }
}

std::optional<data::LoadError> install_finances(const ScenarioDefinition& definition,
                                                ScenarioPeopleSetup& setup) {
    const auto& opening = *definition.opening;
    auto fail = [&](std::string message) {
        auto error = opening.economy_location;
        error.diagnostic.message = std::move(message);
        return error;
    };
    if (!opening.rules) {
        auto provinces = detail::install_opening_provinces(setup.world, setup.dynasties, opening.provinces);
        if (!provinces) {
            return fail(provinces.error().message);
        }
        setup.provinces = std::move(provinces).value();
        return std::nullopt;
    }
    sim::DynastyId throne;
    if (opening.rules->crown_account_mode == sim::economy::CrownAccountMode::EmperorDynasty) {
        const auto crown = setup.dynasties.find(definition.crown);
        if (crown == setup.dynasties.end()) {
            return fail("the shared crown account requires a crown house");
        }
        throne = crown->second;
    }
    if (!setup.world.enable_economy(throne)) {
        return fail("cannot initialize the scenario economy");
    }
    setup.world.set_economy_rules_hash(opening.content_hash);
    auto provinces = detail::install_opening_economy(
        setup.world, setup.dynasties, opening.provinces, *opening.rules, opening.economy);
    if (!provinces) {
        return fail(provinces.error().message);
    }
    setup.provinces = std::move(provinces).value();
    return std::nullopt;
}

}  // namespace

void detail::read_scenario_opening(const data::ContentRegistry& registry,
                                   std::span<const data::ContentObject* const> domains,
                                   const OpeningOwners& owners,
                                   ScenarioDefinition& definition,
                                   ErrorSink& errors) {
    auto opening = std::make_shared<ScenarioOpening>();
    read_opening_court(registry, domains, definition, opening->court, errors);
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
    read_treasuries(definition, *opening, errors);
    if (opening->rules || !opening->provinces.empty() || opening->has_court()) {
        definition.opening = std::move(opening);
    }
}

SessionContent SessionContent::from_roster(const ScenarioDefinition& definition,
                                           const ScenarioPeopleSetup& setup) {
    auto content = dynasty();
    if (definition.people_rules) {
        const auto& people = *definition.people_rules;
        content.demography = people.demography;
        content.traits = std::make_shared<const sim::TraitCatalog>(people.traits);
        content.succession = people.succession;
    }
    if (const auto& opening = definition.opening) {
        if (opening->rules) {
            content.has_content = true;
            content.economy_rules = opening->rules;
            content.content_hash = opening->content_hash;
        }
        if (opening->has_court()) {
            content.court_rules = std::shared_ptr<const sim::CourtRules>(opening, &opening->court.rules);
            content.emperor_source = detail::opening_emperor(definition, setup);
        }
    }
    return content;
}

ScenarioPeopleResult build_people(const ScenarioDefinition& definition, std::uint64_t seed) {
    auto result = detail::build_population(definition, seed);
    if (!result) {
        return result;
    }
    Errors errors;
    install_parties(definition, result.value(), errors);
    if (!errors.empty()) {
        return ScenarioPeopleResult::err(std::move(errors));
    }
    return result;
}

ScenarioPeopleResult build_scenario_world(const ScenarioDefinition& definition, std::uint64_t seed) {
    auto result = detail::build_population(definition, seed);
    if (!result) {
        return result;
    }
    auto& setup = result.value();
    Errors errors;
    install_standing(definition, setup, errors);
    if (!errors.empty()) {
        return ScenarioPeopleResult::err(std::move(errors));
    }
    if (definition.opening) {
        if (definition.opening->rules || !definition.opening->provinces.empty()) {
            if (auto error = install_finances(definition, setup)) {
                return ScenarioPeopleResult::err({std::move(*error)});
            }
        }
        errors = detail::install_opening_court(definition.opening->court, setup, setup.provinces, definition);
    }
    install_parties(definition, setup, errors);
    if (!errors.empty()) {
        return ScenarioPeopleResult::err(std::move(errors));
    }
    return result;
}

}  // namespace pat::content
