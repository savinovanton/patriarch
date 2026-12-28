#include "pat/sim/command.hpp"
#include "pat/sim/court/office_effects.hpp"
#include "pat/sim/court/party_weight.hpp"
#include "pat/sim/crisis/claims.hpp"
#include "pat/sim/crisis_rules.hpp"
#include "pat/sim/kinship.hpp"
#include "pat/sim/religion/favor.hpp"
#include "pat/sim/religion/rules.hpp"
#include "pat/sim/succession.hpp"
#include "pat/sim/traits.hpp"
#include "pat/sim/visibility.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <array>
#include <iterator>
#include <numeric>

#include "crisis_points.hpp"

namespace pat::sim::crisis {
namespace {

constexpr std::uint16_t kStrength = 16000;
constexpr std::uint16_t kChurch = 16009;
constexpr std::uint16_t kOutsideLine = 16011;
constexpr std::uint16_t kClamp = 16013;
// Preserve the guard (16018) and phase (16019) codes. Relief applies in the order of section 8.4.
constexpr std::array<std::uint16_t, 7> kOutsideLineCodes{16014, 16015, 16016, 16017, 16020, 16018, 16019};
constexpr std::uint16_t kChurchWeight = 16021;

struct ChurchSupport {
    std::int32_t blessing = 0;
    std::int32_t weight_pm = 0;
    bool enabled = false;
};

struct SupportShare {
    std::int64_t supporting = 0;
    std::int64_t total = 0;

    void add(bool supports_claimant, std::int32_t weight) {
        total += weight;
        if (supports_claimant) {
            supporting += weight;
        }
    }

    [[nodiscard]] std::int32_t share_of(std::int32_t maximum_x100, std::int32_t multiplier = 1) const {
        return total == 0 ? 0
                          : static_cast<std::int32_t>(maximum_x100 *
                                                      std::min(multiplier * supporting, total) / total);
    }
};

bool supports(const World& world, DynastyId house, CharacterId claimant) {
    const auto* support = world.find_crisis_claim_support(house);
    return support != nullptr && support->claimant == claimant;
}

SupportShare council_seats(const World& world, CharacterId claimant, const CourtRules& rules) {
    const auto& offices = rules.offices;
    const auto def =
        std::ranges::find_if(offices, [](const OfficeDef& office) { return office.id == "duma_boyar"; });
    SupportShare seats;
    if (def == offices.end()) {
        return seats;
    }
    for (const auto& seat : world.court_seats_of_type(def->slot)) {
        const auto* office = world.find_court_office(seat.second);
        if (office == nullptr || !court::active_office(world, *def, *office)) {
            continue;
        }
        const auto house = world.characters().dynasty[office->holder.index()];
        seats.add(supports(world, house, claimant), 1);
    }
    return seats;
}

SupportShare house_weights(const World& world, CharacterId claimant, const CourtBalance& balance) {
    SupportShare houses;
    // Party membership stands in for major-house status. Extinct houses may retain a favor row.
    for (const auto& favor : world.court().favor) {
        if (favor.party == court::Party::None || world.dynasty_extinct(favor.dynasty)) {
            continue;
        }
        const auto honor = world.dynasties().honor[favor.dynasty.index()];
        houses.add(supports(world, favor.dynasty, claimant), court::party_weight(honor, balance));
    }
    return houses;
}

bool disgraced(const World& world, CharacterId claimant, const TraitCatalog* traits) {
    if (const auto* row = world.court_disgrace(claimant); row != nullptr && row->until > world.today()) {
        return true;
    }
    return traits != nullptr &&
           std::ranges::any_of(world.characters().traits[claimant.index()], [&](auto id) {
               const auto* trait = traits->find(id);
               return trait != nullptr && trait->key == "disgraced";
           });
}

using ScoreTerms = std::array<std::int32_t, 12>;
using PenaltyTerms = std::array<std::int32_t, kOutsideLineCodes.size()>;

PenaltyTerms outside_line_penalty(const ClaimRules& rules,
                                  const Realm& realm,
                                  DynastyId house,
                                  DynastyId spouse_house,
                                  bool designated,
                                  const SupportShare& council,
                                  bool church_relief,
                                  std::int32_t guard_x100) {
    if (house == realm.line_house) {
        return {};
    }
    PenaltyTerms terms{
        rules.penalty_outside_line * 100,
        spouse_house == realm.line_house ? rules.penalty_relief_marriage * 100 : 0,
        designated ? rules.penalty_relief_appointment * 100 : 0,
        council.share_of(rules.penalty_relief_council_max * 100, 2),
        church_relief ? rules.penalty_relief_church * 100 : 0,
        guard_x100 >= rules.penalty_relief_guard_from * 100 ? rules.penalty_relief_guard * 100 : 0,
        0,
    };
    // Relief cancels an existing penalty and cannot create an outside-line bonus.
    auto penalty = terms.front();
    for (std::size_t i = 1; i < terms.size() - 1; ++i) {
        terms[i] = std::min(terms[i], -penalty);
        penalty += terms[i];
    }
    if (realm.phase == 4) {
        terms.back() = penalty * rules.penalty_phase4_pm / 1000 - penalty;
    }
    return terms;
}

void explain_score(economy::Breakdown& explanation,
                   std::int32_t strength,
                   const ScoreTerms& terms,
                   const PenaltyTerms& penalty,
                   ChurchSupport church = {}) {
    explanation.begin(kStrength, economy::Unit::Points, points_raw(strength));
    for (std::size_t i = 0; i < terms.size(); ++i) {
        const auto code = static_cast<std::uint16_t>(kStrength + i + 1);
        const auto term = explanation.add_term(economy::kRootNode, code, points_raw(terms[i]));
        if (code == kChurch && church.enabled) {
            const auto before = points_raw(church.blessing * 100);
            explanation.add_term(term, religion::kBlessing, before);
            explanation.add_step(term, kChurchWeight, before, points_raw(terms[i]), church.weight_pm);
        }
        if (code == kOutsideLine && penalty.front() != 0) {
            std::int32_t subtotal = 0;
            for (std::size_t j = 0; j < penalty.size(); ++j) {
                if (penalty[j] != 0) {
                    const auto previous = subtotal;
                    subtotal += penalty[j];
                    explanation.add_step(
                        term, kOutsideLineCodes[j], points_raw(previous), points_raw(subtotal));
                }
            }
        }
    }
    // The correction also reconciles rounding when converting the hundredths to Q16.16.
    explanation.add_remainder(economy::kRootNode, kClamp);
}

}  // namespace

std::int32_t plot_guard_pull_x100(const World& world, PlotId plot, const CrisisRules& rules) {
    const auto members = world.crisis_plot_members(plot);
    constexpr auto access = static_cast<std::size_t>(Contribution::Access);
    const auto contributed = std::accumulate(
        members.begin(), members.end(), std::int64_t{0}, [](auto sum, const PlotMember& member) {
            return sum + member.contrib[access];
        });
    return static_cast<std::int32_t>(std::min<std::int64_t>(
        world.crisis().realm.guard_control_x100, contributed * rules.balance.guard_access_to_guard_pm / 10));
}

bool eligible_claimant(const World& world, CharacterId claimant) {
    if (!world.is_alive(claimant) || !world.exists(world.characters().dynasty[claimant.index()])) {
        return false;
    }
    const auto* status = world.family_status(claimant);
    return status == nullptr || (status->flags & family::kPersonStatusFlags) == 0;
}

ClaimStrength claim_strength(const World& world,
                             CharacterId claimant,
                             CharacterId predecessor,
                             const CommandContent& content,
                             economy::Breakdown* explanation,
                             economy::Breakdown* blessing,
                             DynastyId viewer) {
    if (blessing != nullptr)
        *blessing = {};
    const auto& state = world.crisis();
    const auto& realm = state.realm;
    ClaimStrength result;
    if (content.crisis == nullptr || !realm.enabled || !world.is_alive(claimant) || claimant == predecessor ||
        claimant == realm.emperor) {
        if (explanation != nullptr) {
            explain_score(*explanation, 0, {}, {});
        }
        return result;
    }

    const auto& rules = content.crisis->claims;
    const auto index = claimant.index();
    const auto& people = world.characters();
    const auto house = people.dynasty[index];
    if (!world.exists(house)) {
        if (explanation != nullptr) {
            explain_score(*explanation, 0, {}, {});
        }
        return result;
    }
    const auto spouse = people.spouse[index];
    const auto spouse_house = world.is_alive(spouse) ? people.dynasty[spouse.index()] : DynastyId{};
    const auto in_royal_house = [&](DynastyId dynasty) {
        return dynasty == realm.line_house || dynasty == realm.throne_house;
    };
    const auto blood = kin::blood_degree(world, claimant, predecessor);
    const bool married = in_royal_house(spouse_house);
    const auto* succession = world.family_succession(realm.throne_house);
    const bool designated = succession != nullptr && succession->designated_heir == claimant;
    const auto law = world.dynasties().succession_law[realm.throne_house.index()];

    if (house == realm.throne_house) {
        const auto& succession_rules = succession_or_default(content.succession);
        const auto order = resolve_successor(world, succession_rules, realm.throne_house, predecessor);
        const auto place = std::ranges::find(order.order, claimant, &SuccessionCandidate::character);
        if (place != order.order.end()) {
            result.rank = static_cast<std::uint32_t>(std::distance(order.order.begin(), place) + 1);
        }
    }

    std::int32_t guard_x100 = 0;
    for (const auto& plot : state.plots) {
        if (plot.candidate == claimant && (!viewer.valid() || plot_insider(world, viewer, plot.id))) {
            guard_x100 = std::max(guard_x100, plot_guard_pull_x100(world, plot.id, *content.crisis));
        }
    }
    const auto supporters = std::ranges::count(state.support, claimant, &ClaimSupport::claimant);
    if (eligible_claimant(world, claimant)) {
        result.blood = in_royal_house(house) && blood > 0 && blood <= rules.basis_kin_max_degree;
        result.marriage = married;
        result.force =
            guard_x100 >= rules.basis_force_min * 100 && supporters >= rules.basis_force_supporters;
    }

    static const CourtRules default_court = CourtRules::defaults();
    const auto& court_rules = content.court != nullptr ? *content.court : default_court;
    const auto council = council_seats(world, claimant, court_rules);
    const auto houses = house_weights(world, claimant, court_rules.balance);
    const auto prestige_x100 =
        static_cast<std::int32_t>(std::int64_t{world.dynasties().prestige[house.index()].raw()} * 100 /
                                  (core::Fixed32::one_raw * rules.support_prestige_div));
    ChurchSupport church;
    bool church_relief = false;
    if (content.religion != nullptr && world.religion_enabled()) {
        church.enabled = true;
        church.blessing = religion::church_blessing(world, *content.religion, house, blessing);
        church.weight_pm = rules.support_w_church_pm;
        church_relief = church.blessing > 0 && church.blessing >= content.religion->blessing_soften_min;
    }
    const auto penalty = outside_line_penalty(
        rules, realm, house, spouse_house, designated, council, church_relief, guard_x100);
    const ScoreTerms terms{
        blood > 0 ? rules.blood[std::min<std::size_t>(blood, rules.blood.size()) - 1] * 100 : 0,
        married && blood == 0 ? rules.basis_marriage * 100 : 0,
        designated ? (law == SuccessionLaw::Appointment ? rules.basis_designation_appointment
                                                        : rules.basis_designation_other) *
                         100
                   : 0,
        result.rank > 0 && result.rank <= rules.legal.size() ? rules.legal[result.rank - 1] * 100 : 0,
        std::min(rules.support_guard_cap * 100, guard_x100 * rules.support_guard_k_pm / 1000),
        houses.share_of(rules.support_houses_max * 100),
        council.share_of(rules.support_council_max * 100),
        0,                                                  // public
        (church.blessing * church.weight_pm / 1000) * 100,  // Whole points, religion-model section 11.3.
        std::min(rules.support_prestige_cap * 100, prestige_x100),
        std::accumulate(penalty.begin(), penalty.end(), 0),
        ((people.legitimacy[index] == Legitimacy::Illegitimate ? rules.penalty_illegitimate : 0) +
         (disgraced(world, claimant, content.traits) ? rules.penalty_disgraced : 0)) *
            100,
    };
    result.strength_x100 = std::clamp(std::accumulate(terms.begin(), terms.end(), 0), 0, kMaxPointsX100);
    if (explanation != nullptr) {
        explain_score(*explanation, result.strength_x100, terms, penalty, church);
    }
    return result;
}

}  // namespace pat::sim::crisis
