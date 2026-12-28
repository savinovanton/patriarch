#include "pat/core/assert.hpp"
#include "pat/sim/command.hpp"
#include "pat/sim/court/party_weight.hpp"
#include "pat/sim/crisis/coup_math.hpp"
#include "pat/sim/crisis/plot_math.hpp"
#include "pat/sim/crisis/throne.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <cstddef>
#include <numeric>

namespace pat::sim::crisis {
namespace {

constexpr std::int32_t kHundredths = 100;

std::int32_t weighted(std::int32_t points_x100, std::int32_t weight_pm) {
    return static_cast<std::int32_t>(std::int64_t{points_x100} * weight_pm / kPermille);
}

std::int32_t loyal_factions_x100(const World& world, const CourtBalance& balance) {
    std::int64_t loyal = 0;
    std::int64_t total = 0;
    for (const auto& row : world.crisis().stances) {
        if (world.dynasty_extinct(row.dynasty)) {
            continue;
        }
        const auto weight = court::party_weight(world.dynasties().honor[row.dynasty.index()], balance);
        total += weight;
        if (row.stance == Stance::Loyalist) {
            loyal += weight;
        }
    }
    return total == 0 ? 0 : static_cast<std::int32_t>(kMaxPointsX100 * loyal / total);
}

std::int32_t strongest_rival_x100(const World& world,
                                  CharacterId candidate,
                                  CharacterId predecessor,
                                  const CommandContent& content) {
    std::int32_t strongest = 0;
    for (const Claim& claim : world.crisis().claims) {
        if (claim.claimant == candidate || !eligible_claimant(world, claim.claimant) ||
            world.characters().dynasty[claim.claimant.index()] != claim.house) {
            continue;
        }
        const auto rival = claim_strength(world, claim.claimant, predecessor, content);
        strongest = std::max(strongest, rival.strength_x100);
    }
    return strongest;
}

std::int32_t success_chance(std::int32_t diff_x100, const CrisisBalance& balance) {
    const auto& sigmoid = balance.sigmoid;
    constexpr std::size_t kCenter = kSigmoidPoints / 2;
    const auto step = balance.coup_sigmoid_step * kHundredths;
    const auto span = static_cast<std::int32_t>(kCenter) * step;
    const auto magnitude =
        std::clamp<std::int64_t>(diff_x100 < 0 ? -std::int64_t{diff_x100} : diff_x100, 0, span);
    const auto index = kCenter + static_cast<std::size_t>(magnitude / step);
    auto upper = sigmoid[index];
    if (index + 1 < sigmoid.size()) {
        upper += static_cast<std::int32_t>((sigmoid[index + 1] - upper) * (magnitude % step) / step);
    }
    const auto chance = diff_x100 < 0 ? kPermille - upper : upper;
    return chance;
}

}  // namespace

CoupInputs coup_inputs(const World& world, const Plot& plot, const CommandContent& content) {
    const auto& realm = world.crisis().realm;
    if (content.crisis == nullptr || realm.enabled == 0) {
        return {};
    }
    static constexpr CourtBalance kDefaultCourtBalance{};
    const auto& court_balance = content.court ? content.court->balance : kDefaultCourtBalance;
    const auto predecessor = throne_predecessor(world);
    const bool vacant = !realm.emperor.valid();
    return {
        .guard_control_x100 = realm.guard_control_x100,
        .guard_pull_x100 = plot_guard_pull_x100(world, plot.id, *content.crisis),
        .strength_x100 = plot_strength(world, plot.id) * kHundredths,
        .claim_strength_x100 = claim_strength(world, plot.candidate, predecessor, content).strength_x100,
        .secrecy_x100 = plot.secrecy_x100,
        .authority_x100 = realm.authority_x100,
        .loyal_factions_x100 = loyal_factions_x100(world, court_balance),
        .organizer_suspicion_x100 = world.crisis_suspicion_x100(plot.organizer),
        .rival_claim_x100 = vacant ? strongest_rival_x100(world, plot.candidate, predecessor, content) : 0,
        .known = plot.known != 0,
        .throne_vacant = vacant,
    };
}

CoupEstimate estimate_coup(const CoupInputs& in, const CrisisRules& rules) {
    const auto& b = rules.balance;
    const auto loyal_garrison = std::max(0, in.guard_control_x100 - in.guard_pull_x100);
    const auto alert =
        (in.known ? b.coup_alert_known : 0) +
        (in.organizer_suspicion_x100 >= b.coup_alert_susp_from * kHundredths ? b.coup_alert_susp : 0);
    CoupEstimate result;
    result.terms = {
        weighted(in.guard_pull_x100, b.coup_w_guard),
        weighted(in.strength_x100, b.coup_w_strength),
        weighted(in.claim_strength_x100, b.coup_w_legit),
        in.known ? 0 : b.coup_surprise_max * in.secrecy_x100 / kHundredths,
        weighted(loyal_garrison, b.coup_w_guard),
        in.throne_vacant ? 0 : weighted(in.authority_x100, b.coup_w_authority),
        weighted(in.loyal_factions_x100, b.coup_w_factions),
        alert * kHundredths,
        in.throne_vacant ? weighted(in.rival_claim_x100, b.coup_w_legit) : 0,
    };
    return coup_from_terms(result.terms, rules);
}

CoupEstimate coup_from_terms(const std::array<std::int32_t, kCoupTerms>& terms, const CrisisRules& rules) {
    const auto& b = rules.balance;
    CoupEstimate result;
    result.terms = terms;
    const auto split = result.terms.begin() + static_cast<std::size_t>(CoupTerm::LoyalGarrison);
    result.coup_power_x100 = std::accumulate(result.terms.begin(), split, 0);
    result.resist_power_x100 = std::accumulate(split, result.terms.end(), 0);
    result.diff_x100 = result.coup_power_x100 - result.resist_power_x100;
    const auto raw = success_chance(result.diff_x100, b);
    result.sigmoid_pm = static_cast<std::uint16_t>(raw);
    result.p_success = static_cast<std::uint16_t>(std::clamp(raw, b.coup_success_min, b.coup_success_max));
    const auto partial_share =
        std::clamp(b.coup_partial_base + b.coup_partial_slope * result.diff_x100 / kHundredths,
                   b.coup_partial_min,
                   b.coup_partial_max);
    result.partial_share_pm = static_cast<std::uint16_t>(partial_share);
    result.p_partial = static_cast<std::uint16_t>(weighted(kPermille - result.p_success, partial_share));
    return result;
}

CoupRoll roll_coup(const CoupEstimate& estimate, const CrisisRules& rules, std::uint16_t roll) {
    PAT_ASSERT(roll < kPermille);
    if (roll < estimate.p_success) {
        return {CoupOutcome::Success, 0};
    }
    if (roll < estimate.p_success + estimate.p_partial) {
        return {CoupOutcome::Partial, 0};
    }
    const bool hard = estimate.diff_x100 >= -rules.balance.coup_hard_margin * kHundredths;
    return {CoupOutcome::Failed, static_cast<std::uint8_t>(hard ? 2 : 1)};
}

}  // namespace pat::sim::crisis
