#include "pat/content/session_assembly.hpp"
#include "pat/sim/influence.hpp"

#include <utility>

#include "opening_data.hpp"
#include "scenario_command.hpp"
#include "scenario_opening.hpp"
#include "scenario_people.hpp"
#include "typed_accessors.hpp"

namespace pat::content {
namespace {

using detail::house_error;
using detail::value_of;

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
    const auto throne = detail::opening_crown_account(setup.dynasties, *opening.rules, definition.crown);
    if (!throne) {
        return fail(throne.error().message);
    }
    if (!setup.world.enable_economy(throne.value())) {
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

ScenarioResult load_scenario(const data::ContentSource& source, std::string_view id) {
    return detail::read_scenario(source, id, build_scenario_world);
}

ScenarioResult load_scenario(const std::filesystem::path& root, std::string_view id) {
    return load_scenario(data::DirectorySource(root), id);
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
        if (opening->religion) {
            content.religion_rules =
                std::shared_ptr<const sim::religion::ReligionRules>(opening, &opening->religion->rules);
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
        if (const auto& religion = definition.opening->religion) {
            if (const auto seeded = seed_m1_religion(setup, *religion); !seeded) {
                auto failure = definition.opening->religion_location;
                failure.diagnostic.message = seeded.error().message;
                return ScenarioPeopleResult::err({std::move(failure)});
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
