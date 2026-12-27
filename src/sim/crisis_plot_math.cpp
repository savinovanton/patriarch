#include "pat/sim/command.hpp"
#include "pat/sim/court/favor.hpp"
#include "pat/sim/court/office_effects.hpp"
#include "pat/sim/court/parties.hpp"
#include "pat/sim/court/party_weight.hpp"
#include "pat/sim/crisis/guard.hpp"
#include "pat/sim/crisis/plot_math.hpp"
#include "pat/sim/crisis_rules.hpp"
#include "pat/sim/economy/money.hpp"
#include "pat/sim/marriage_envoy.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <limits>
#include <numeric>

#include "crisis_points.hpp"

namespace pat::sim::crisis {
namespace {

constexpr std::int32_t kHundredths = 100;

template <std::size_t N, typename Convert>
void add_terms(economy::Breakdown& result,
               std::uint16_t first_code,
               const std::array<std::int32_t, N>& terms,
               Convert convert) {
    // Taking differences after conversion preserves the exact sum across fractional terms.
    std::int32_t total = 0;
    for (std::size_t i = 0; i < terms.size(); ++i) {
        const auto before = convert(total);
        total += terms[i];
        result.add_step(
            economy::kRootNode, static_cast<std::uint16_t>(first_code + i), before, convert(total));
    }
}

std::int32_t invite_score(const World& world,
                          const Plot& plot,
                          DynastyId house,
                          Stance stance,
                          std::int32_t loyalty_x100,
                          const CrisisRules& rules,
                          economy::Breakdown* explanation) {
    const auto& balance = rules.balance;
    std::int32_t stance_bonus = 0;
    if (stance == Stance::Plotter) {
        stance_bonus = balance.plot_stance_plotter;
    } else if (stance == Stance::Loyalist) {
        stance_bonus = balance.plot_stance_loyalist;
    }

    const auto party = court::party_of(world, house);
    const auto candidate_house =
        world.is_alive(plot.candidate) ? world.characters().dynasty[plot.candidate.index()] : DynastyId{};
    const bool party_candidate =
        party != court::Party::None && party == court::party_of(world, candidate_house);
    const bool order = world.crisis().realm.stability_x100 >= balance.bands_order_min * kHundredths;

    const std::array<std::int32_t, 5> terms{
        stance_bonus * kHundredths,
        -loyalty_x100 * balance.plot_loyalty_k_pm / economy::kPermilleOne,
        court::household(world, house).disgraced > 0 ? balance.plot_disgraced_member * kHundredths : 0,
        party_candidate ? balance.plot_party_candidate * kHundredths : 0,
        order ? -balance.plot_order_penalty * kHundredths : 0,
    };
    const auto score = std::accumulate(terms.begin(), terms.end(), 0);
    if (explanation) {
        explanation->begin(16300, economy::Unit::Points, points_raw(score));
        add_terms(*explanation, 16301, terms, points_raw);
    }
    return score;
}

}  // namespace

std::int32_t plot_strength(const World& world, PlotId plot) {
    std::int32_t strength = 0;
    for (const PlotMember& member : world.crisis_plot_members(plot)) {
        strength = std::accumulate(member.contrib.begin(), member.contrib.end(), strength);
    }
    return std::min(kMaxPointsX100 / kHundredths, strength);
}

std::int64_t contribution_cost(Contribution kind, std::int16_t points, const CrisisBalance& rules) {
    return kind == Contribution::Money && points > 0 ? std::int64_t{points} * rules.plot_money_per_point_kop
                                                     : 0;
}

std::int32_t plot_capacity(const World& world,
                           DynastyId house,
                           Contribution kind,
                           const CrisisRules& rules,
                           const CourtRules& court_rules) {
    if (!world.exists(house) || world.dynasty_extinct(house)) {
        return 0;
    }
    const auto& balance = rules.balance;
    const auto honor = world.dynasties().honor[house.index()];
    std::int32_t capacity = 0;
    switch (kind) {
        case Contribution::Money: {
            // Money already pledged has been paid out of the treasury.
            const auto funds = world.treasury(economy::AccountRef::of(house));
            return static_cast<std::int32_t>(std::clamp<std::int64_t>(
                funds / balance.plot_money_per_point_kop, 0, std::numeric_limits<std::int32_t>::max()));
        }
        case Contribution::Forces:
            capacity = court::party_weight(honor, court_rules.balance) / balance.plot_forces_div;
            break;
        case Contribution::Influence:
            capacity = honor / balance.plot_honor_div;
            break;
        case Contribution::Access: {
            std::int32_t seats = 0;
            if (const auto* office = capital_guard_office(court_rules)) {
                for (const auto& seat : world.court_seats_of_type(office->slot)) {
                    const auto* row = world.find_court_office(seat.second);
                    if (row && court::active_office(world, *office, *row) &&
                        world.characters().dynasty[row->holder.index()] == house) {
                        ++seats;
                    }
                }
            }
            capacity = seats > 0 ? seats * balance.plot_access_per_guard_seat : balance.plot_access_other;
            break;
        }
        case Contribution::Information: {
            const auto head = family_acting_head(world, house);
            constexpr auto intrigue = static_cast<std::size_t>(Skill::Intrigue);
            if (world.is_alive(head)) {
                capacity = world.characters().skills[head.index()][intrigue].to_int();
            }
            break;
        }
        default:
            return 0;
    }

    const auto slot = static_cast<std::size_t>(kind);
    for (const PlotMember& member : world.crisis().members) {
        if (member.dynasty == house) {
            capacity -= member.contrib[slot];
        }
    }
    return std::max(0, capacity);
}

std::int32_t invite_score_x100(const World& world,
                               const Plot& plot,
                               DynastyId house,
                               const CrisisRules& rules,
                               const CourtRules&,
                               economy::Breakdown* explanation) {
    const auto* stance = world.find_crisis_stance(house);
    return invite_score(world,
                        plot,
                        house,
                        stance ? stance->stance : Stance::Opportunist,
                        stance ? stance->loyalty_x100 : 0,
                        rules,
                        explanation);
}

std::int32_t invite_score_x100(const World& world,
                               const Plot& plot,
                               const cmd::SetStance& projected,
                               const CrisisRules& rules,
                               const CourtRules&,
                               economy::Breakdown* explanation) {
    return invite_score(
        world, plot, projected.dynasty, projected.stance, projected.loyalty_x100, rules, explanation);
}

PlotWeek calculate_plot_week(const World& world,
                             const Plot& plot,
                             const CrisisRules& rules,
                             economy::Breakdown* explanation) {
    const auto& balance = rules.balance;
    const auto members = world.crisis_plot_members(plot.id);
    const auto count = static_cast<std::int32_t>(members.size());
    const auto extra_members = std::max(0, count - 2);
    const auto age_days = std::max(0, world.today() - plot.created);
    const std::array band_multipliers{balance.bands_plot_ready_order_pm,
                                      balance.bands_plot_ready_tension_pm,
                                      balance.bands_plot_ready_crisis_pm,
                                      balance.bands_plot_ready_collapse_pm};
    const auto band = world.crisis().realm.band;
    const auto strength_pm = std::clamp(plot_strength(world, plot.id) * economy::kPermilleOne / 50,
                                        balance.plot_strength_lo_pm,
                                        balance.plot_strength_hi_pm);
    const auto readiness_gain =
        static_cast<std::int32_t>(std::int64_t{balance.plot_prep_per_week_x100} * strength_pm *
                                  band_multipliers[band] / (economy::kPermilleOne * economy::kPermilleOne));
    constexpr auto info_slot = static_cast<std::size_t>(Contribution::Information);
    const auto information =
        std::accumulate(members.begin(), members.end(), 0, [](auto sum, const PlotMember& row) {
            return sum + row.contrib[info_slot];
        });
    const std::array<std::int32_t, 6> risk_x100{
        balance.plot_detect_base * kHundredths,
        balance.plot_detect_member * extra_members * kHundredths,
        balance.plot_detect_age * std::min(balance.plot_detect_age_cap, age_days / 7) * kHundredths,
        plot.exposure_x100,
        world.crisis_suspicion_x100(plot.organizer) / balance.plot_detect_susp_div,
        -plot.secrecy_x100 / balance.plot_detect_secrecy_div,
    };
    const auto raw_risk = std::accumulate(risk_x100.begin(), risk_x100.end(), 0);
    const auto capped_risk = std::clamp(raw_risk, 0, balance.plot_detect_cap * kHundredths);
    const auto order_pm = band == 0 ? balance.bands_detect_order_pm : economy::kPermilleOne;
    const auto detect_pm =
        std::min(economy::kPermilleOne, capped_risk * order_pm / (kHundredths * economy::kPermilleOne));
    if (explanation) {
        explanation->begin(16310, economy::Unit::Permille, detect_pm);
        const auto whole_pm = [](std::int32_t value) { return value / kHundredths; };
        add_terms(*explanation, 16311, risk_x100, whole_pm);
        // The last step accounts for the bounds as well as the Order multiplier.
        explanation->add_step(economy::kRootNode, 16317, whole_pm(raw_risk), detect_pm, order_pm);
    }
    const auto info_gain =
        balance.plot_secrecy_info_gain_x100 * std::min(balance.plot_secrecy_info_cap, information);
    const auto secrecy = plot.secrecy_x100 - balance.plot_secrecy_loss_x100 -
                         balance.plot_secrecy_member_loss_x100 * extra_members + info_gain;
    const auto exposure_gain =
        balance.plot_exposure_base * kHundredths + count * kHundredths / balance.plot_exposure_member_div;
    return {std::min(kMaxPointsX100, plot.readiness_x100 + readiness_gain),
            std::clamp(secrecy, 0, kMaxPointsX100),
            std::min(kMaxPointsX100, plot.exposure_x100 + exposure_gain),
            detect_pm,
            count < 2 && age_days > balance.plot_idle_days};
}

}  // namespace pat::sim::crisis
