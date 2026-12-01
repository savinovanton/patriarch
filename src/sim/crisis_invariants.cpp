// Rule-dependent crisis invariants (E12-T02, docs/dev/throne-crisis-model.md section 12); see
// crisis/invariants.hpp.

#include "pat/sim/crisis/invariants.hpp"
#include "pat/sim/crisis/tables.hpp"

#include <algorithm>
#include <cstdint>
#include <format>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace pat::sim {

std::vector<std::string> check_crisis_invariants(const World& world, const crisis::CrisisRules& rules) {
    std::vector<std::string> bad;
    const auto fail = [&bad](std::string message) { bad.push_back(std::move(message)); };
    const crisis::State& s = world.crisis();
    const crisis::Realm& realm = s.realm;
    if (realm.enabled == 0) {
        return bad;  // C-13 (structural) keeps the tables empty
    }

    // C-3: base + the contributions explain the stability exactly (once a recalculation has run).
    if (realm.last_calc != kNoDate) {
        std::int64_t sum = std::int64_t{rules.balance.stability_base} * 100;
        for (const std::int32_t contribution : realm.contrib_x100) {
            sum += contribution;
        }
        const std::int64_t expected = std::clamp<std::int64_t>(sum, 0, crisis::kMaxPointsX100);
        if (expected != realm.stability_x100) {
            fail(std::format(
                "C-3: stability {} differs from base + contributions {}", realm.stability_x100, sum));
        }
    }

    // The agenda: each level within the levels of its project.
    for (const crisis::AgendaItem& item : realm.agenda) {
        if (item.project == 0) {
            continue;
        }
        const crisis::ProjectDef* def = rules.find_project(static_cast<crisis::ProjectKind>(item.project));
        if (def == nullptr || item.level < def->level_min || item.level > def->level_max) {
            fail(std::format("C-2: the agenda level {} of project {} is outside its levels",
                             static_cast<int>(item.level),
                             static_cast<int>(item.project)));
        }
    }

    // C-6: members per plot within the balance.
    for (const crisis::Plot& plot : s.plots) {
        const auto members = static_cast<std::int64_t>(world.crisis_plot_members(plot.id).size());
        if (members > rules.balance.plot_max_members) {
            fail(std::format("C-6: plot {} has more than plot.max_members", plot.id));
        }
    }

    // C-9: claims per house within the balance.
    std::map<DynastyId, std::int32_t> per_house;
    for (const crisis::Claim& claim : s.claims) {
        if (++per_house[claim.house] == rules.claims.basis_max_per_house + 1) {
            fail(std::format("C-9: house {} presses more than basis.max_per_house claims",
                             claim.house.value()));
        }
    }
    return bad;
}

}  // namespace pat::sim
