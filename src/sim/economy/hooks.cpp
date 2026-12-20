#include "pat/sim/economy/hooks.hpp"

#include "pat/sim/world.hpp"

namespace pat::sim::economy {

ProvinceReligionEffects
province_religion_effects(const World& world, ProvinceId province, ReligionBreakdowns* explain) {
    ProvinceReligionEffects effects;
    if (const auto& source = world.economy_hooks().religion) {
        source->province_effects(world, province, effects, explain);
    } else if (explain) {
        *explain = {};
    }
    return effects;
}

}  // namespace pat::sim::economy
