#pragma once

#include "pat/core/fixed.hpp"
#include "pat/sim/events/event_set.hpp"
#include "pat/sim/events/state_effects.hpp"
#include "pat/sim/events/world_host.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace pat::sim::events {

inline constexpr std::uint16_t kOptionAiWeight = 13000;
inline constexpr std::uint16_t kMtthChance = 13100;
inline constexpr std::uint16_t kPoolWeight = 13200;
inline constexpr std::uint16_t kEventChance = 13300;

struct MtthPreview {
    PulseKind pulse = PulseKind::None;
    economy::Breakdown chance;
};

struct OptionPreview {
    bool visible = false;
    bool available = false;
    bool uncertain = false;  ///< A trigger contains a chance predicate.
    bool effect_aborted = false;
    std::optional<TraceLeaf> failed_requirement;
    economy::Kopecks shortfall = 0;
    PreviewRecorder effects{true};
    economy::Breakdown ai_weight;
    economy::Breakdown pool_weight;
    economy::Breakdown chance;
    std::vector<MtthPreview> mtth;
};

/// A read-only view over the option at the given scope and saved slots. For a live window, use the
/// Instance overload, which also supplies the availability mask recorded by the dispatcher.
[[nodiscard]] OptionPreview preview_option(const TriggerEnv& env,
                                           const Catalog& catalog,
                                           const EventSet& set,
                                           const EventDef& def,
                                           std::size_t option,
                                           Scope scope,
                                           const SavedSlots& saved = {});

[[nodiscard]] OptionPreview preview_option(const TriggerEnv& env,
                                           const Catalog& catalog,
                                           const EventSet& set,
                                           const Instance& instance,
                                           std::size_t option);

/// The implicit pay gate used by the dispatcher. Preview has no stream and creates no world state.
[[nodiscard]] economy::Kopecks option_payment_shortfall(const TriggerEnv& env,
                                                        const EventSettings& settings,
                                                        Vm& vm,
                                                        WorldVmHost& host,
                                                        const Program& effect,
                                                        Scope scope,
                                                        const SavedSlots& saved);

[[nodiscard]] std::uint32_t chance_ppm(core::Fixed64 percent) noexcept;

inline constexpr std::uint32_t kDefaultOptionWeight = 10U << 8;
[[nodiscard]] inline std::uint32_t option_weight(core::Fixed64 value) noexcept {
    const std::int64_t raw = value.raw() >> (core::Fixed64::frac_bits - 8);
    return static_cast<std::uint32_t>(std::clamp<std::int64_t>(raw, 0, 1 << 22));
}
[[nodiscard]] std::uint32_t pool_weight(core::Fixed64 value) noexcept;

/// The exact probability used by the dispatcher and, optionally, its additive breakdown.
template <class Test>
[[nodiscard]] std::uint32_t event_mtth_probability(const EventDef& def,
                                                   const EventSettings& settings,
                                                   PulseKind pulse,
                                                   std::int32_t frequency_permille,
                                                   Test&& test,
                                                   economy::Breakdown* breakdown = nullptr) {
    const auto clamp = [](std::int64_t p) { return std::clamp<std::int64_t>(p, 1, 1'000'000); };
    std::int64_t p = def.mtth_ppm[static_cast<std::size_t>(pulse)];
    if (p == 0) {
        p = mtth_ppm(settings.pulse_days(pulse), def.mtth_days);
    }
    if (breakdown != nullptr) {
        breakdown->begin(kMtthChance, economy::Unit::Ppm, p);
        breakdown->add_term(economy::kRootNode, kMtthChance + 1, p);
    }
    for (const MtthModifier& modifier : def.mtth_modifiers) {
        if (test(modifier.trigger)) {
            const std::int64_t next = clamp(p * 1000 / std::max<std::int32_t>(1, modifier.factor_permille));
            if (breakdown != nullptr) {
                breakdown->add_step(economy::kRootNode, kMtthChance + 2, p, next, modifier.factor_permille);
            }
            p = next;
        }
    }
    if (frequency_permille != 1000) {
        const std::int64_t next = clamp(p * frequency_permille / 1000);
        if (breakdown != nullptr) {
            breakdown->add_step(economy::kRootNode, kMtthChance + 3, p, next, frequency_permille);
        }
        p = next;
    }
    p = clamp(p);
    if (breakdown != nullptr) {
        breakdown->set_total(p);
    }
    return static_cast<std::uint32_t>(p);
}

}  // namespace pat::sim::events
