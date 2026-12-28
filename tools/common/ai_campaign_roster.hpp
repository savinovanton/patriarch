#pragma once

#include "pat/content/ai_content.hpp"
#include "pat/content/scenario_content.hpp"
#include "pat/sim/ai/schedule.hpp"
#include "pat/sim/command.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pat::tools {
/// A profile bound to the opening world. Used by the planner comparison and the M1 observer.
/// Keep the campaign's scored cohort separate from the small landless houses. A crown without
/// a profile stays under the normal E12 and E16 systems.
struct CampaignAgent {
    std::string key;
    sim::cmd::ConfigureAgent order;
    bool scored = false;
};

[[nodiscard]] inline std::vector<CampaignAgent> campaign_agents(const sim::World& world,
                                                                const content::ScenarioDefinition& definition,
                                                                const sim::ai::AiRules& rules,
                                                                std::string_view autopilot = {}) {
    const auto& names = world.dynasties().name;
    std::vector<CampaignAgent> rows;
    for (const auto& profile : content::scenario_agents(definition)) {
        const auto& key = profile.dynasty;
        const bool player = key == autopilot;
        if (profile.mode != content::AiAgentMode::Agent && !player)
            continue;
        const auto house = std::ranges::find(definition.houses, key, &content::ScenarioHouse::dynasty);
        if (house == definition.houses.end())
            return {};
        const auto name = std::ranges::find(names, house->dynasty_name);
        if (name == names.end())
            return {};
        CampaignAgent row;
        row.key = key;
        row.order.dynasty = sim::DynastyId(static_cast<std::uint32_t>(name - names.begin()));
        if (std::ranges::any_of(rows,
                                [&](const auto& other) { return other.order.dynasty == row.order.dynasty; }))
            return {};
        row.scored = std::ranges::find(definition.scored, key) != definition.scored.end();
        row.order.mode = player ? sim::HouseAiMode::Autopilot : sim::HouseAiMode::Agent;
        row.order.archetype = profile.archetype;
        row.order.base_tier = profile.force_tier;
        rows.push_back(std::move(row));
    }
    if (!autopilot.empty() &&
        std::ranges::none_of(rows, [&](const auto& row) { return row.key == autopilot; }))
        return {};
    const auto& honor = world.dynasties().honor;
    std::ranges::sort(rows, [&](const CampaignAgent& a, const CampaignAgent& b) {
        const auto lhs = honor[a.order.dynasty.index()];
        const auto rhs = honor[b.order.dynasty.index()];
        return lhs != rhs ? lhs > rhs : a.order.dynasty < b.order.dynasty;
    });
    const auto& crisis = world.crisis();
    for (std::size_t i = 0; i < rows.size(); ++i) {
        auto& order = rows[i].order;
        sim::ai::Significance facts;
        facts.honor_rank = static_cast<std::int32_t>(rows.size() - i);
        facts.claimant_or_candidate =
            std::ranges::any_of(crisis.claims, [&](const auto& c) { return c.house == order.dynasty; });
        order.base_tier = sim::ai::initial_tier(rules.schedule,
                                                sim::ai::significance(rules.schedule, facts),
                                                static_cast<std::int32_t>(i + 1),
                                                order.base_tier);
    }
    std::ranges::sort(rows, {}, [](const CampaignAgent& row) { return row.order.dynasty; });
    return rows;
}
}  // namespace pat::tools
