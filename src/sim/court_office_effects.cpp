#include "pat/sim/court/commands.hpp"
#include "pat/sim/court/eligibility.hpp"
#include "pat/sim/court/invariants.hpp"
#include "pat/sim/court/office_effects.hpp"
#include "pat/sim/economy/money.hpp"
#include "pat/sim/marriage_envoy.hpp"
#include "pat/sim/relations_rules.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>

namespace pat::sim::court {
namespace {
template <class Visit>
void visit_seats(const World& world, const OfficeDef& def, Visit visit) {
    for (const auto& seat : world.court_seats_of_type(def.slot)) {
        const auto* office = world.find_court_office(seat.second);
        if (office != nullptr && active_office(world, def, *office)) {
            visit(office->holder);
        }
    }
}
}  // namespace

bool active_office(const World& world, const OfficeDef& def, const Office& office) {
    return office.type == def.slot && office.since <= world.today() && world.is_alive(office.holder) &&
           !world.is_tonsured(office.holder) &&
           office_date_denial(def, world.today()).code == CourtDenial::None &&
           court_seat_problem(world, def, office.locus, nullptr) == nullptr;
}

OfficeEffects office_effects(const World& world, const CourtRules& rules) {
    // Keep fractional contributions until the sum, then truncate toward zero and clamp.
    std::int64_t income = 0, expenses = 0, cohesion = 0, votes = 0;
    for (const auto& def : rules.offices) {
        if (!def.crown_income_permille && !def.crown_expense_permille && !def.court_cohesion_x100 &&
            !def.council_vote_weight) {
            continue;
        }
        visit_seats(world, def, [&](CharacterId holder) {
            const auto factor =
                std::int64_t{cooperation_with_head(world, holder, CooperationKind::Office).factor_permille};
            income += def.crown_income_permille * factor;
            expenses += def.crown_expense_permille * factor;
            cohesion += def.court_cohesion_x100 * factor;
            votes += def.council_vote_weight * factor;
        });
    }
    return {
        static_cast<std::int32_t>(std::clamp<std::int64_t>(income / economy::kPermilleOne, -1000, 1000)),
        static_cast<std::int32_t>(std::clamp<std::int64_t>(expenses / economy::kPermilleOne, -1000, 1000)),
        static_cast<std::int32_t>(std::clamp<std::int64_t>(cohesion / economy::kPermilleOne, -10000, 10000)),
        static_cast<std::int32_t>(votes / economy::kPermilleOne)};
}

std::vector<CharacterId> guard_commanders(const World& world, const CourtRules& rules) {
    std::vector<CharacterId> out;
    for (const auto& def : rules.offices) {
        if (def.guard_commander) {
            visit_seats(world, def, [&](CharacterId holder) { out.push_back(holder); });
        }
    }
    return out;
}

std::optional<std::int32_t> guard_commander_loyalty(const World& world,
                                                    const CourtRules& rules,
                                                    OfficeTypeId type,
                                                    std::uint32_t locus,
                                                    const EmperorSource* emperor) {
    const auto* def = rules.find_office(type);
    const auto* office = world.court_office_at(type, locus);
    if (!def || !def->guard_commander || !office || !active_office(world, *def, *office)) {
        return std::nullopt;
    }
    const auto house = world.characters().dynasty[office->holder.index()];
    const auto head = family_acting_head(world, house);
    return world.get_opinion(head, court_emperor(world, emperor)).to_int();
}
}  // namespace pat::sim::court
