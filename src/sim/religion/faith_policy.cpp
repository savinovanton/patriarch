#include "pat/sim/religion/faith_policy.hpp"

#include "pat/sim/world.hpp"

namespace pat::sim::religion {
namespace {

enum class Pair { Same, Mixed, Incompatible };

Pair classify(const World& world, const DynastyFaithRow& a, const DynastyFaithRow& b) noexcept {
    const auto& content = world.religion_context();
    if (a.faith == 0 || b.faith == 0 || a.faith >= content.keys.size() || b.faith >= content.keys.size()) {
        return Pair::Incompatible;
    }
    if (a.faith == b.faith) {
        return Pair::Same;
    }
    return content.family[a.faith] == content.family[b.faith] && content.mixed_marriage[a.faith] &&
                   content.mixed_marriage[b.faith]
               ? Pair::Mixed
               : Pair::Incompatible;
}

}  // namespace

const FaithPolicy* ChurchFaithPolicy::active_or(const FaithPolicy* legacy) const& noexcept {
    return world_.religion_enabled() ? this : legacy;
}

std::string_view ChurchFaithPolicy::faith_of(DynastyId house) const noexcept {
    if (!world_.religion_enabled()) {
        return FaithPolicy::faith_of(house);
    }
    const auto faith = world_.dynasty_faith(house).faith;
    const auto& keys = world_.religion_context().keys;
    return faith < keys.size() ? std::string_view(keys[faith]) : std::string_view{};
}

bool ChurchFaithPolicy::allows(const World& world, CharacterId a, CharacterId b) const {
    if (!world.religion_enabled()) {
        return FaithPolicy::allows(world, a, b);
    }
    if (!world.exists(a) || !world.exists(b)) {
        return false;
    }
    const auto& houses = world.characters().dynasty;
    return classify(world, world.dynasty_faith(houses[a.index()]), world.dynasty_faith(houses[b.index()])) !=
           Pair::Incompatible;
}

std::int32_t mixed_marriage_penalty(const World& world, DynastyId view, DynastyId other) noexcept {
    if (!world.religion_enabled()) {
        return 0;
    }
    return classify(world, world.dynasty_faith(view), world.dynasty_faith(other)) == Pair::Mixed
               ? world.religion_context().marriage_mixed_penalty
               : 0;
}

DynastyId mixed_marriage_recipient(const World& world, DynastyId a, DynastyId b) noexcept {
    if (!world.religion_enabled()) {
        return {};
    }
    const auto first = world.dynasty_faith(a);
    const auto second = world.dynasty_faith(b);
    if (classify(world, first, second) == Pair::Mixed) {
        if (first.stance == FaithStance::Support && second.stance == FaithStance::Schism) {
            return a;
        }
        if (first.stance == FaithStance::Schism && second.stance == FaithStance::Support) {
            return b;
        }
    }
    return {};
}

}  // namespace pat::sim::religion
