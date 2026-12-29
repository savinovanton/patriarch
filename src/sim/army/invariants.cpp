// Rule-dependent army invariants (E16-T02, docs/dev/army-model.md section 13); see army/invariants.hpp.

#include "pat/sim/army/invariants.hpp"

#include "pat/sim/army/routes.hpp"
#include "pat/sim/army/tables.hpp"

#include <cstddef>
#include <cstdint>
#include <format>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace pat::sim::army {

std::vector<std::string>
check_army_invariants(const World& world, const ArmyRules& rules, const Routes* routes) {
    std::vector<std::string> bad;
    const auto fail = [&bad](std::string message) { bad.push_back(std::move(message)); };
    const State& s = world.army();
    if (s.meta.enabled == 0) {
        return bad;  // the structural check keeps the tables empty
    }

    if (routes) {
        if (const auto* problem = routes->state_problem(world))
            fail(problem);
    }

    // A-6: the limits per side (ascending dynasty id: deterministic messages).
    std::size_t crown = 0;
    std::size_t rebels = 0;
    std::map<DynastyId, std::size_t> houses;
    for (const Army& a : s.armies) {
        switch (a.owner_kind) {
            case OwnerKind::Crown:
                ++crown;
                break;
            case OwnerKind::Rebels:
                ++rebels;
                break;
            case OwnerKind::Dynasty:
                ++houses[a.owner];
                break;
            default:
                break;
        }
        // A-1: the largest army of the balance.
        if (a.size() > static_cast<std::uint64_t>(rules.limits_max_size)) {
            fail(std::format("A-1: army {} has {} people, above {}", a.id, a.size(), rules.limits_max_size));
        }
        // A-7: a levy serves at most levy.days.
        if (a.tag == ArmyTag::Levy && a.levy_until > a.raised_on + rules.levy_days) {
            fail(std::format("A-7: levy {} serves longer than {} days", a.id, rules.levy_days));
        }
    }
    const auto over = [](std::size_t count, std::int32_t limit) {
        return count > static_cast<std::size_t>(limit);
    };
    if (over(s.armies.size(), rules.limits_world)) {
        fail(std::format("A-6: {} armies, above the limit {}", s.armies.size(), rules.limits_world));
    }
    if (over(crown, rules.limits_crown)) {
        fail(std::format("A-6: the crown has {} armies, above {}", crown, rules.limits_crown));
    }
    if (over(rebels, rules.limits_rebels)) {
        fail(std::format("A-6: {} rebel armies, above {}", rebels, rules.limits_rebels));
    }
    for (const auto& [house, count] : houses) {
        if (over(count, rules.limits_dynasty)) {
            fail(std::format(
                "A-6: house {} has {} armies, above {}", house.value(), count, rules.limits_dynasty));
        }
    }
    return bad;
}

}  // namespace pat::sim::army
