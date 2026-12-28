#include "pat/sim/crisis/denunciation_math.hpp"
#include "pat/sim/crisis_rules.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <cstdint>

namespace pat::sim::crisis {

DenunciationChance denunciation_chance(const World& world,
                                       const CrisisRules& rules,
                                       const Denunciation& denunciation,
                                       economy::Breakdown* details) {
    const auto& balance = rules.balance;
    DenunciationChance result;
    const Plot* selected = nullptr;
    for (const Plot& plot : world.crisis().plots) {
        if ((denunciation.plot != 0 && plot.id != denunciation.plot) ||
            (plot.state != PlotState::Forming && plot.state != PlotState::Ready)) {
            continue;
        }
        for (const PlotMember& member : world.crisis_plot_members(plot.id)) {
            if (member.dynasty == denunciation.accused) {
                selected = &plot;
                break;
            }
        }
        if (selected) {
            break;  // Plots are sorted by ID.
        }
    }
    result.truth = selected != nullptr;
    result.plot = selected ? selected->id : 0;

    std::int32_t favor_term = 0;
    std::int32_t honor_term = 0;
    if (world.exists(denunciation.denouncer)) {
        favor_term = (world.court_favor_x100(denunciation.denouncer) - 5000) *
                     balance.suspicion_credibility_favor_k / 100;
        honor_term =
            world.dynasties().honor[denunciation.denouncer.index()] / balance.suspicion_credibility_honor_div;
    }
    const auto raw_credibility = favor_term + honor_term;
    result.credibility =
        std::clamp(raw_credibility, -balance.suspicion_credibility_cap, balance.suspicion_credibility_cap);
    const auto secrecy_term =
        selected ? (kMaxPointsX100 - selected->secrecy_x100) * balance.suspicion_confirm_secrecy_k / 100 : 0;
    const auto raw_confirm = balance.suspicion_confirm_base + secrecy_term + result.credibility;
    const auto raw_expose = balance.suspicion_false_expose_base - result.credibility;
    if (result.truth) {
        result.p_confirm = static_cast<std::uint16_t>(
            std::clamp(raw_confirm, balance.suspicion_confirm_min, balance.suspicion_confirm_max));
    } else {
        result.false_expose = static_cast<std::uint16_t>(
            std::clamp(raw_expose, balance.suspicion_false_expose_min, balance.suspicion_false_expose_max));
    }
    if (details) {
        const auto probability = result.truth ? result.p_confirm : result.false_expose;
        details->begin(result.truth ? 16210 : 16214, economy::Unit::Permille, probability);
        if (result.truth) {
            details->add_term(economy::kRootNode, 16211, balance.suspicion_confirm_base);
            details->add_term(economy::kRootNode, 16212, secrecy_term);
            details->add_term(economy::kRootNode, 16213, result.credibility);
            details->add_term(economy::kRootNode, 16215, result.p_confirm - raw_confirm);
        } else {
            details->add_term(economy::kRootNode, 16216, balance.suspicion_false_expose_base);
            details->add_term(economy::kRootNode, 16213, -result.credibility);
            details->add_term(economy::kRootNode, 16215, result.false_expose - raw_expose);
        }
    }
    return result;
}

std::uint8_t denunciation_verdict(const DenunciationChance& chance, std::uint16_t roll) noexcept {
    if (chance.truth) {
        return roll < chance.p_confirm ? 1 : 3;
    }
    return roll < chance.false_expose ? 2 : 3;
}

}  // namespace pat::sim::crisis
