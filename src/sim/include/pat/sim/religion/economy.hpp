#pragma once

#include "pat/sim/economy/hooks.hpp"

#include <memory>

namespace pat::sim {
class World;

namespace religion {

struct ReligionRules;

/// A province group's conflict in points and its tax multiplier in permille (§10).
[[nodiscard]] economy::GroupReligionEffects religion_effects(const World& world,
                                                             const ReligionRules& rules,
                                                             ProvinceId province,
                                                             economy::Group group,
                                                             economy::Breakdown* conflict = nullptr,
                                                             economy::Breakdown* tax = nullptr);

/// Use the same calculation for all groups with a single read of the province's faith shares.
[[nodiscard]] std::shared_ptr<const economy::ReligionEffectSource>
make_religion_effect_source(std::shared_ptr<const ReligionRules> rules);

}  // namespace religion
}  // namespace pat::sim