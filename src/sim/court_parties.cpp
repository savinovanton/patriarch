#include "pat/sim/court/favor.hpp"
#include "pat/sim/court/office_effects.hpp"
#include "pat/sim/court/parties.hpp"
#include "pat/sim/court/party_weight.hpp"
#include "pat/sim/crisis_rules.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <array>
#include <numeric>
#include <optional>
#include <vector>

namespace pat::sim::court {
namespace {

constexpr auto kScale = core::Fixed32::one_raw;
constexpr std::int32_t kNeutralCohesion = 500;

std::size_t party_index(Party party) {
    return static_cast<std::size_t>(party) - 1;
}

// Heads arrive in DynastyId order. Visit directed pairs in that order, up to the data cap.
std::int32_t cohesion(const World& world, const std::vector<CharacterId>& heads, int cap) {
    std::int64_t sum = 0;
    int pairs = 0;
    for (const auto from : heads) {
        if (pairs >= cap)
            break;
        for (const auto to : heads) {
            if (from != to) {
                sum += world.get_opinion(from, to).raw();
                if (++pairs == cap)
                    break;
            }
        }
    }
    if (!pairs)
        return kNeutralCohesion;
    const auto value = kNeutralCohesion + sum * 5 / (static_cast<std::int64_t>(pairs) * kScale);
    return static_cast<std::int32_t>(std::clamp<std::int64_t>(value, 0, 1000));
}

void allocate_shares(PartyStandings& result, std::int64_t total) {
    if (total == 0)
        return;
    std::array<std::size_t, kLastParty> order{};
    std::iota(order.begin(), order.end(), std::size_t{0});
    int left = 100;
    for (auto& row : result.rows) {
        row.share_pm = static_cast<std::int32_t>(row.strength * 1000 / total);
        row.share_percent = static_cast<std::int32_t>(row.strength * 100 / total);
        left -= row.share_percent;
    }
    std::ranges::sort(order, [&](auto a, auto b) {
        const auto lhs = result.rows[a].strength * 100 % total;
        const auto rhs = result.rows[b].strength * 100 % total;
        return lhs != rhs ? lhs > rhs : a < b;
    });
    for (int i = 0; i < left; ++i)
        ++result.rows[order[static_cast<std::size_t>(i)]].share_percent;
}

std::optional<std::int64_t> eligible_opinion_threshold_raw(const PartyStanding& row,
                                                           const crisis::CrisisBalance& balance) {
    if (row.heads <= 0 || row.share_pm < balance.phases_p1_opposition_share * 10)
        return std::nullopt;
    return static_cast<std::int64_t>(balance.phases_p1_opposition_opinion) * kScale * row.heads;
}

}  // namespace

std::int32_t PartyStanding::loyalty_term_x100(const crisis::CrisisBalance& balance) const {
    const auto cutoff = eligible_opinion_threshold_raw(*this, balance);
    if (!cutoff || opinion_sum_raw == 0)
        return 0;
    const auto threshold = std::max(*cutoff, -*cutoff);
    if (opinion_sum_raw <= -threshold)
        return -balance.stance_party_cap * 100;
    if (opinion_sum_raw >= threshold)
        return balance.stance_party_cap * 100;
    return 0;
}

const PartyStanding* PartyStandings::find(Party party) const {
    const auto i = party_index(party);
    return i < rows.size() ? &rows[i] : nullptr;
}

std::int32_t PartyStandings::opposition_share_pm(const crisis::CrisisBalance& balance) const {
    std::int32_t result = 0;
    for (const auto& row : rows) {
        const auto cutoff = eligible_opinion_threshold_raw(row, balance);
        if (cutoff && row.opinion_sum_raw <= *cutoff)
            result += row.share_pm;
    }
    return result;
}

Party party_of(const World& world, DynastyId dynasty) {
    if (!world.exists(dynasty) || world.dynasty_extinct(dynasty))
        return Party::None;
    const auto* row = world.court_favor_row(dynasty);
    return row == nullptr ? Party::None : row->party;
}

PartyStandings party_standing(const World& world, const CourtRules& rules, CharacterId sovereign) {
    PartyStandings result;
    std::array<std::vector<CharacterId>, kLastParty> heads;
    std::array<std::int64_t, kLastParty> seats{};
    std::int64_t total = 0;
    for (const auto& member : world.court().favor) {
        if (member.party == Party::None || world.dynasty_extinct(member.dynasty))
            continue;
        const auto slot = party_index(member.party);
        auto& row = result.rows[slot];
        const auto index = member.dynasty.index();
        const auto weight = party_weight(world.dynasties().honor[index], rules.balance);
        row.strength += weight;
        total += weight;
        ++row.houses;
        const auto head = world.dynasties().head[index];
        if (world.is_alive(head)) {
            heads[slot].push_back(head);
            if (world.is_alive(sovereign) && sovereign != head) {
                row.opinion_sum_raw += world.get_opinion(head, sovereign).raw();
                ++row.heads;
            }
        }
    }
    std::int64_t active = 0;
    for (const auto& office : world.court().offices) {
        const auto* def = rules.find_office(office.type);
        if (!def || !active_office(world, *def, office))
            continue;
        ++active;
        const auto party = party_of(world, world.characters().dynasty[office.holder.index()]);
        if (party != Party::None)
            ++seats[party_index(party)];
    }
    allocate_shares(result, total);
    for (std::size_t i = 0; i < heads.size(); ++i) {
        auto& row = result.rows[i];
        row.cohesion_pm = cohesion(world, heads[i], rules.balance.cohesion_pair_cap);
        if (active > 0)
            row.office_share_pm = static_cast<std::int32_t>(seats[i] * 1000 / active);
    }
    return result;
}

economy::Breakdown party_standing_breakdown(const PartyStanding& row) {
    economy::Breakdown result;
    result.begin(14500, economy::Unit::Permille, row.share_percent * 10);
    result.add_term(economy::kRootNode, 14501, row.share_pm);
    result.add_remainder(economy::kRootNode, 14503);
    return result;
}

std::int32_t party_support_days_left(const World& world, const CourtRules& rules, DynastyId petitioner) {
    const auto* row = world.court_favor_row(petitioner);
    if (!row || row->party_support_on == kNoDate)
        return 0;
    const auto next = row->party_support_on + rules.balance.party_support_cooldown_days;
    return world.today() < next ? next - world.today() : 0;
}

CourtDenial party_support_denial(const World& world, const CourtRules& rules, DynastyId petitioner) {
    if (party_of(world, petitioner) == Party::None)
        return CourtDenial::NoParty;
    return party_support_days_left(world, rules, petitioner) > 0 ? CourtDenial::PartySupportCooldown
                                                                 : CourtDenial::None;
}

economy::Breakdown party_utility(const World& world,
                                 const CourtRules& rules,
                                 const PartyStandings& standings,
                                 DynastyId candidate,
                                 DynastyId petitioner,
                                 std::uint8_t flags) {
    const auto& balance = rules.balance;
    std::int32_t adjustment = 0;
    if (const auto* row = standings.find(party_of(world, candidate))) {
        constexpr std::int32_t target = 1000 / kLastParty;
        const auto cap = balance.party_balance_points;
        adjustment = std::clamp(cap * (target - row->office_share_pm) / target, -cap, cap);
    }
    auto patronage = favourite_candidate_bonus(world, rules, petitioner);
    // A filed petition already consumed its cooldown. Only validation checks availability.
    if (flags & kPetitionParty) {
        if (const auto* row = standings.find(party_of(world, petitioner)))
            patronage += balance.party_support_points * row->cohesion_pm / 1000;
    }
    economy::Breakdown result;
    result.begin(14000, economy::Unit::Points, core::Fixed32::from_int(adjustment + patronage).raw());
    result.add_term(economy::kRootNode, 14005, core::Fixed32::from_int(adjustment).raw());
    result.add_term(economy::kRootNode, 14008, core::Fixed32::from_int(patronage).raw());
    return result;
}

}  // namespace pat::sim::court
