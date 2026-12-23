#include "pat/core/fixed.hpp"
#include "pat/sim/court/appointment.hpp"
#include "pat/sim/court/eligibility.hpp"
#include "pat/sim/court/favor.hpp"
#include "pat/sim/court/parties.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <vector>

namespace pat::sim::court {
namespace {

constexpr std::int64_t kPoint = core::Fixed32::one_raw;
constexpr std::uint16_t kUtility = 14000;
constexpr std::uint16_t kPartyBalance = 14005;
constexpr std::uint16_t kPatronage = 14008;

std::int32_t honor_of(const World& world, DynastyId house) {
    return world.exists(house) ? world.dynasties().honor[house.index()] : 0;
}

std::int32_t ability(const World& world, const OfficeDef& office, CharacterId candidate) {
    const auto& skills = world.characters().skills[candidate.index()];
    std::int64_t total = 0;
    for (std::size_t i = 0; i < office.skill_weights.size(); ++i) {
        total += std::int64_t{office.skill_weights[i]} * skills[i].raw();
    }
    return static_cast<std::int32_t>(total / kPoint);
}

}  // namespace

Contender office_score(const World& world,
                       const CourtRules& rules,
                       const OfficeDef& office,
                       CharacterId candidate,
                       CharacterId emperor,
                       const PartyStandings& parties,
                       bool exceptional,
                       const Petition* petition) {
    if (!world.is_alive(candidate))
        return {};
    const auto house = world.characters().dynasty[candidate.index()];
    const auto& balance = rules.balance;
    const auto backing = party_utility(world,
                                       rules,
                                       parties,
                                       house,
                                       petition ? petition->petitioner : DynastyId{},
                                       petition ? petition->flags : std::uint8_t{0});
    const auto attitude = candidate_attitude(world, rules, house);
    const auto opinion = std::int64_t{world.get_opinion(emperor, candidate).raw()} *
                         balance.opinion_weight_permille / (1000 * kPoint);
    const auto rank = std::clamp(honor_of(world, house) / balance.honor_per_point, 0, balance.rank_cap) -
                      (exceptional ? balance.exceptional_penalty : 0);
    const auto gift =
        petition ? std::min<std::int64_t>(balance.gift_cap, petition->gift_kop / balance.gift_unit_kop) : 0;
    const auto service = petition && (petition->flags & kPetitionService) ? balance.service_points : 0;

    Contender contender;
    contender.candidate = candidate;
    contender.dynasty = house;
    contender.petition = petition ? petition->id : 0;
    contender.terms = {
        ability(world, office, candidate),
        static_cast<std::int32_t>(attitude.total() / kPoint),
        static_cast<std::int32_t>(opinion),
        rank,
        static_cast<std::int32_t>(backing.node(backing.find(kPartyBalance)).value / kPoint),
        static_cast<std::int32_t>(gift),
        service,
        static_cast<std::int32_t>(backing.node(backing.find(kPatronage)).value / kPoint),
    };
    contender.score = std::accumulate(contender.terms.begin(), contender.terms.end(), 0);
    return contender;
}

AppointmentEligibility appointment_eligibility(const World& world,
                                               const CourtRules& rules,
                                               const OfficeDef& office,
                                               std::uint32_t locus,
                                               CharacterId candidate,
                                               bool allow_exception,
                                               const TraitCatalog* traits,
                                               DynastyId petitioner) {
    const auto& people = world.characters();
    if (!world.is_alive(candidate) || !world.exists(people.dynasty[candidate.index()]) ||
        age_years(people.birth_date[candidate.index()], world.today()) < kComingOfAgeYears ||
        !office_trait_available(world, office, candidate, traits)) {
        return AppointmentEligibility::Ineligible;
    }
    const auto denials = check_office_eligibility(
        world, rules, office.slot, locus, candidate, {.petitioner = petitioner, .faith_reference = {}});
    if (denials.empty())
        return AppointmentEligibility::Regular;
    if (!allow_exception || office_denials_block(denials, true))
        return AppointmentEligibility::Ineligible;

    const auto& balance = rules.balance;
    const auto within_exception = [&](const OfficeDenial& denial) {
        if (denial.code == CourtDenial::RankTooLow)
            return denial.b - denial.a <= balance.exceptional_max_honor_gap;
        const auto skill = people.skills[candidate.index()][static_cast<std::size_t>(denial.a)];
        return skill >= core::Fixed32::from_int(denial.b - balance.exceptional_max_skill_gap);
    };
    return std::ranges::all_of(denials, within_exception) ? AppointmentEligibility::Exceptional
                                                          : AppointmentEligibility::Ineligible;
}

namespace {

struct Nomination {
    CharacterId candidate;
    std::int32_t priority;
};

bool nomination_precedes(const Nomination& first, const Nomination& second) {
    return first.priority != second.priority ? first.priority > second.priority
                                             : first.candidate < second.candidate;
}

void keep_nomination(std::vector<Nomination>& nominations, Nomination entry, std::size_t limit) {
    const auto position = std::ranges::lower_bound(nominations, entry, nomination_precedes);
    if (position == nominations.end() && nominations.size() >= limit)
        return;
    nominations.insert(position, entry);
    if (nominations.size() > limit)
        nominations.pop_back();
}

struct CandidatePool {
    std::vector<const Petition*> petitions;
    std::vector<Nomination> nominations;

    [[nodiscard]] bool empty() const { return petitions.empty() && nominations.empty(); }
};

std::array<CandidatePool, 2> candidate_pools(const World& world,
                                             const CourtRules& rules,
                                             const OfficeDef& office,
                                             const Vacancy& vacancy,
                                             const TraitCatalog* traits) {
    std::array<CandidatePool, 2> pools;
    const bool allow_exception = world.today() - vacancy.opened >= rules.balance.relax_after_days;
    std::vector<CharacterId> petition_candidates;
    for (const auto& petition : world.court().petitions) {
        if (petition.vacancy != vacancy.id)
            continue;
        const auto qualified = appointment_eligibility(world,
                                                       rules,
                                                       office,
                                                       vacancy.locus,
                                                       petition.candidate,
                                                       allow_exception,
                                                       traits,
                                                       petition.petitioner);
        if (qualified == AppointmentEligibility::Ineligible)
            continue;
        pools[qualified == AppointmentEligibility::Exceptional].petitions.push_back(&petition);
        petition_candidates.push_back(petition.candidate);
    }
    std::ranges::sort(petition_candidates);
    const auto limit = static_cast<std::size_t>(rules.balance.candidate_prefilter);
    for (const auto candidate : world.living()) {
        const auto house = world.characters().dynasty[candidate.index()];
        if (std::ranges::binary_search(petition_candidates, candidate) ||
            (game::is_player(world, house) &&
             world.court_favor_x100(house) < 100 * rules.balance.self_nomination_min_favor)) {
            continue;
        }
        const auto qualified =
            appointment_eligibility(world, rules, office, vacancy.locus, candidate, allow_exception, traits);
        if (qualified != AppointmentEligibility::Ineligible) {
            keep_nomination(pools[qualified == AppointmentEligibility::Exceptional].nominations,
                            {candidate, ability(world, office, candidate) + honor_of(world, house) / 10},
                            limit);
        }
    }
    return pools;
}

std::vector<Contender> rank_candidates(const World& world,
                                       const CourtRules& rules,
                                       const OfficeDef& office,
                                       const CandidatePool& pool,
                                       CharacterId emperor,
                                       bool exceptional) {
    const auto parties = party_standing(world, rules, emperor);
    std::vector<Contender> ranked;
    ranked.reserve(pool.petitions.size() + pool.nominations.size());
    for (const auto* petition : pool.petitions)
        ranked.push_back(
            office_score(world, rules, office, petition->candidate, emperor, parties, exceptional, petition));
    for (const auto entry : pool.nominations)
        ranked.push_back(
            office_score(world, rules, office, entry.candidate, emperor, parties, exceptional, nullptr));
    std::ranges::sort(ranked, [&](const Contender& first, const Contender& second) {
        if (first.score != second.score)
            return first.score > second.score;
        const auto first_honor = honor_of(world, first.dynasty);
        const auto second_honor = honor_of(world, second.dynasty);
        return first_honor != second_honor ? first_honor > second_honor : first.candidate < second.candidate;
    });
    if (ranked.size() > kDecisionContenders) {
        const auto player_petition = std::ranges::find_if(ranked, [&](const Contender& contender) {
            return contender.petition != 0 && game::is_player(world, contender.dynasty);
        });
        if (player_petition != ranked.end() && player_petition >= ranked.begin() + kDecisionContenders)
            ranked[kDecisionContenders - 1] = *player_petition;
        ranked.resize(kDecisionContenders);
    }
    return ranked;
}

}  // namespace

Contender office_score(const World& world,
                       const CourtRules& rules,
                       const OfficeDef& office,
                       CharacterId candidate,
                       CharacterId emperor,
                       bool exceptional,
                       const Petition* petition) {
    return office_score(world,
                        rules,
                        office,
                        candidate,
                        emperor,
                        party_standing(world, rules, emperor),
                        exceptional,
                        petition);
}

economy::Breakdown office_score_breakdown(const Contender& contender) {
    economy::Breakdown result;
    result.begin(kUtility, economy::Unit::Points, contender.score * kPoint);
    for (std::size_t i = 0; i < contender.terms.size(); ++i) {
        result.add_term(
            economy::kRootNode, static_cast<std::uint16_t>(kUtility + 1 + i), contender.terms[i] * kPoint);
    }
    return result;
}

std::optional<cmd::DecideAppointment> appointment_decision(const World& world,
                                                           const CourtRules& rules,
                                                           const Vacancy& vacancy,
                                                           CharacterId emperor,
                                                           const TraitCatalog* traits) {
    const auto* current = world.find_court_vacancy(vacancy.id);
    const auto* office = current ? rules.find_office(current->type) : nullptr;
    if (office == nullptr || office->appointer != OfficeAppointer::Emperor || !world.is_alive(emperor) ||
        !court_seat_open(world, *office, current->locus))
        return std::nullopt;

    cmd::DecideAppointment decision{.vacancy = current->id, .result = DecisionResult::NoCandidate};
    const auto pools = candidate_pools(world, rules, *office, *current, traits);
    if (pools[0].empty() && pools[1].empty())
        return decision;

    const bool exceptional = pools[0].empty();
    decision.contenders = rank_candidates(world, rules, *office, pools[exceptional], emperor, exceptional);
    const bool postpone = decision.contenders.front().score < rules.balance.min_utility &&
                          current->postponed < rules.balance.max_postponements;
    decision.result = postpone ? DecisionResult::Postponed : DecisionResult::Appointed;
    decision.exceptional = !postpone && exceptional;
    return decision;
}

}  // namespace pat::sim::court