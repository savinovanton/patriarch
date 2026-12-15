// Rule-dependent AI invariants (E17-T02, docs/dev/ai-model.md section 14); see ai/invariants.hpp.

#include "pat/sim/ai/invariants.hpp"

#include "pat/sim/ai/tables.hpp"

#include <cstddef>
#include <cstdint>
#include <format>
#include <string>
#include <utility>
#include <vector>

namespace pat::sim::ai {

std::vector<std::string> check_ai_invariants(const World& world, const AiRules& rules, const State* state) {
    std::vector<std::string> bad;
    const auto fail = [&bad](std::string message) { bad.push_back(std::move(message)); };
    const State& s = state ? *state : world.ai();
    if (s.meta.enabled == 0) {
        return bad;  // the structural check keeps the tables empty
    }
    const Date today = world.today();

    // I-3: the cap of the attention points (section 6.3: 2 x the refill, the refill times the difficulty).
    const auto level = static_cast<std::size_t>(s.meta.difficulty);
    if (level >= 1 && level <= rules.difficulty.size()) {
        const std::int64_t cap = static_cast<std::int64_t>(rules.attention.cap_mult) *
                                 rules.attention.max_refill * rules.difficulty[level - 1].ap_mult_pm / 1000;
        for (const Agent& a : s.agents) {
            if (a.ap > cap) {
                fail(std::format(
                    "I-3: house {} has {} attention points, above the cap {}", a.dynasty.value(), a.ap, cap));
            }
        }
    }

    // I-11: the carried quota.
    const std::int64_t carry_cap =
        static_cast<std::int64_t>(rules.budget.quota_wu) * rules.budget.carry_pm / 1000;
    if (s.meta.wu_carry > carry_cap) {
        fail(std::format("I-11: the carried quota {} is above {}", s.meta.wu_carry, carry_cap));
    }

    // I-5: the age of a frame; I-8: the age of a commitment.
    for (const Frame& f : s.frames) {
        if (today - f.started > rules.schedule.frame_max_age_days) {
            fail(std::format("I-5: the frame of house {} is older than {} days",
                             f.dynasty.value(),
                             rules.schedule.frame_max_age_days));
        }
    }
    for (const Agent& a : s.agents) {
        if (a.commit_goal != 0 && today - a.commit_since > rules.commitment.max_days) {
            fail(std::format("I-8: the commitment of house {} is older than {} days",
                             a.dynasty.value(),
                             rules.commitment.max_days));
        }
    }
    return bad;
}

}  // namespace pat::sim::ai
