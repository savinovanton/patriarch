#pragma once

#include "pat/content/ai_content.hpp"
#include "pat/content/army_content.hpp"
#include "pat/content/religion_content.hpp"

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "opening_court.hpp"
#include "opening_economy.hpp"

namespace pat::content {

struct ScenarioOpening {
    detail::OpeningCourt court;
    std::shared_ptr<const sim::economy::EconomyRules> rules;
    std::shared_ptr<const sim::economy::EconomyRules> previous_rules;
    M1EconomyContent economy;
    std::vector<detail::ProvinceSeed> provinces;
    data::LoadError economy_location;
    std::vector<AiAgentDefinition> agents;
    std::optional<ArmyContent> army;
    bool war = false;
    std::optional<ReligionContent> religion;
    data::LoadError religion_location;
    std::uint64_t content_hash = 0;

    [[nodiscard]] bool has_court() const { return !court.assignments.empty() || !court.vacancies.empty(); }
};

namespace detail {

inline data::LoadError house_error(const ScenarioHouse& house, std::string_view field, std::string message) {
    const auto* value = house.fields.find(field);
    return {house.root,
            house.source,
            house.file,
            {value ? value->pos : house.pos, data::ErrorCode::ScenarioReference, std::move(message)}};
}

}  // namespace detail
}  // namespace pat::content
