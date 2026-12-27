#pragma once

#include "pat/sim/crisis/tables.hpp"
#include "pat/sim/crisis_rules.hpp"
#include "pat/sim/economy/breakdown.hpp"

#include <array>
#include <cstdint>
#include <string_view>

namespace pat::sim {
class World;

namespace crisis {

struct AgendaProjectProjection {
    ProjectKind project = ProjectKind::War;
    std::int8_t level = 0;
    std::int32_t score_x100 = 0;
};

struct AgendaProjection {
    std::array<AgendaProjectProjection, kProjectCount> projects{};
    DynastyId purge_target;
};

/// Evaluate the three projects in slot order with a shared noise draw in whole points. `rules` must
/// be validated and the caller supplies the draw. Each optional breakdown is in hundredths of a point.
[[nodiscard]] AgendaProjection
calculate_agenda(const World& world,
                 const CrisisRules& rules,
                 std::int16_t noise_points,
                 std::array<economy::Breakdown, kProjectCount>* explanations = nullptr);

/// Monthly expense in kopecks, separate from the score in hundredths of a point.
[[nodiscard]] economy::Kopecks project_upkeep(const CrisisRules& rules,
                                              ProjectKind project,
                                              std::int8_t level,
                                              economy::Breakdown* cost = nullptr);

/// Read a named effect at its project level. An absent project, effect, or level contributes zero.
[[nodiscard]] std::int64_t
project_effect(const CrisisRules& rules, ProjectKind project, std::int8_t level, std::string_view effect);

}  // namespace crisis
}  // namespace pat::sim
