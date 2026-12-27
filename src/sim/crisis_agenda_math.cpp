#include "pat/core/assert.hpp"
#include "pat/sim/crisis/agenda_math.hpp"
#include "pat/sim/economy/money.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <cstddef>
#include <iterator>

namespace pat::sim::crisis {
namespace {

constexpr std::int32_t kHundredths = 100;
constexpr std::array kProjectKinds{ProjectKind::War, ProjectKind::Taxes, ProjectKind::Purges};

std::int32_t tax_need(economy::Kopecks treasury, const CrisisBalance& balance) {
    const auto pressure = balance.projects_taxes_low_kop - treasury;
    const std::int64_t floor = balance.projects_taxes_need_min * kHundredths;
    const std::int64_t ceiling = balance.projects_taxes_need_max * kHundredths;
    const auto score = economy::checked_mul_div(pressure, ceiling, balance.projects_taxes_low_kop);
    return static_cast<std::int32_t>(
        std::clamp(score.value_or(pressure < 0 ? floor : ceiling), floor, ceiling));
}

}  // namespace

std::int64_t
project_effect(const CrisisRules& rules, ProjectKind project, std::int8_t level, std::string_view effect) {
    const auto* definition = rules.find_project(project);
    if (definition == nullptr || level < definition->level_min || level > definition->level_max) {
        return 0;
    }
    const auto* values = definition->find_effect(effect);
    const auto index = static_cast<std::size_t>(level - definition->level_min);
    return values != nullptr && index < values->per_level.size() ? values->per_level[index] : 0;
}

economy::Kopecks
project_upkeep(const CrisisRules& rules, ProjectKind project, std::int8_t level, economy::Breakdown* cost) {
    economy::Kopecks amount = 0;
    if (project == ProjectKind::War)
        amount = project_effect(rules, project, level, "army_upkeep_kop");
    else if (project == ProjectKind::Purges)
        amount = project_effect(rules, project, level, "court_upkeep_kop");
    if (cost)
        cost->begin(16504, economy::Unit::Kopecks, amount);
    return amount;
}

AgendaProjection calculate_agenda(const World& world,
                                  const CrisisRules& rules,
                                  std::int16_t noise_points,
                                  std::array<economy::Breakdown, kProjectCount>* explanations) {
    const auto& balance = rules.balance;
    const auto& crisis = world.crisis();
    const auto& realm = crisis.realm;
    AgendaProjection result;

    std::int32_t max_suspicion = 0;
    std::int32_t target_suspicion = 0;
    for (const auto& row : crisis.suspicion) {
        max_suspicion = std::max(max_suspicion, row.value_x100);
        // The table is sorted by dynasty, so equal scores keep the lowest ID.
        if (row.dynasty != realm.throne_house && row.value_x100 > target_suspicion) {
            target_suspicion = row.value_x100;
            result.purge_target = row.dynasty;
        }
    }
    const auto known_plots =
        std::ranges::count_if(crisis.plots, [](const Plot& plot) { return (plot.known & kPlotKnown) != 0; });
    const auto counted_plots =
        std::min(static_cast<std::int32_t>(known_plots), balance.projects_purges_plot_cap);
    const std::array needs{
        (realm.flags & kRealmAtWar) != 0 ? balance.projects_war_need * kHundredths : 0,
        tax_need(world.treasury(economy::AccountRef::crown()), balance),
        max_suspicion * balance.projects_purges_susp_pm / economy::kPermilleOne +
            counted_plots * balance.projects_purges_plot_k * kHundredths,
    };
    const auto noise =
        std::clamp<std::int32_t>(noise_points, -balance.projects_noise_max, balance.projects_noise_max) *
        kHundredths;

    for (std::size_t i = 0; i < kProjectKinds.size(); ++i) {
        const auto kind = kProjectKinds[i];
        const auto* definition = rules.find_project(kind);
        PAT_VERIFY(definition != nullptr);
        const auto gap = std::max(0, definition->response_pivot * kHundredths - realm.stability_x100);
        const auto response = gap * definition->response_k_pm / economy::kPermilleOne;
        const auto score = needs[i] + response + noise;
        const auto next = std::ranges::lower_bound(
            definition->thresholds, score, {}, [](std::int32_t p) { return p * kHundredths; });
        const auto level = definition->level_min + std::distance(definition->thresholds.begin(), next);
        result.projects[i] = {kind, static_cast<std::int8_t>(level), score};

        if (explanations != nullptr) {
            auto& out = (*explanations)[i];
            out.begin(16500, economy::Unit::Hundredths, score);
            out.add_term(economy::kRootNode, 16501, needs[i]);
            out.add_term(economy::kRootNode, 16502, response);
            out.add_term(economy::kRootNode, 16503, noise);
        }
    }
    return result;
}

}  // namespace pat::sim::crisis
