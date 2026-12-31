#include "pat/sim/events/effects.hpp"

#include "pat/sim/economy/money.hpp"
#include "pat/sim/events/ai.hpp"
#include "pat/sim/events/army_effects.hpp"
#include "pat/sim/events/character_effects.hpp"
#include "pat/sim/events/court.hpp"
#include "pat/sim/events/crisis.hpp"
#include "pat/sim/events/realm_effects.hpp"
#include "pat/sim/events/religion_effects.hpp"

#include <optional>

namespace pat::sim::events {

std::uint8_t key_decision_weight(std::span<const Word> args) noexcept {
    if (args.size() != 1) {
        return 0;
    }
    const auto weight = int_from_word(args.front());
    if (!valid_key_decision_weight(weight) || args.front() != word_from_int(weight)) {
        return 0;
    }
    return static_cast<std::uint8_t>(weight);
}

const char* effect_status_name(EffectStatus status) noexcept {
    switch (status) {
        case EffectStatus::Issued:
            return "issued";
        case EffectStatus::Stub:
            return "stub";
        case EffectStatus::BadScope:
            return "bad_scope";
        case EffectStatus::BadArgument:
            return "bad_argument";
        case EffectStatus::Unknown:
            return "unknown";
    }
    return "unknown";
}

std::optional<Scope> effect_scope_arg(std::span<const Word> args, std::size_t at, ScopeKind kind) {
    const Scope s = Scope::from_word(effect_arg(args, at));
    if (!s.empty() && s.kind != kind) {
        return std::nullopt;
    }
    return s;
}

std::optional<std::int32_t> point_delta(std::span<const Word> args, std::size_t at) {
    if (at >= args.size())
        return {};
    const auto value = fixed_from_word(args[at]);
    constexpr auto max = core::Fixed64::from_int(100);
    if (value < -max || value > max)
        return {};
    return static_cast<std::int32_t>(economy::roubles_to_kopecks(value));
}

core::Fixed32 effect_delta(Word w) {
    return core::clamp(fixed32_from_word(w), -cmd::kMaxVitalDelta, cmd::kMaxVitalDelta);
}

EffectStatus effect_commands(const EffectEnv& env,
                             std::uint16_t code,
                             Scope target,
                             std::span<const Word> args,
                             std::vector<Command>& out) {
    if (code == kEffRecordKeyDecision) {
        // The dispatcher handles this marker when it resolves a player's queued choice.
        return key_decision_weight(args) != 0 ? EffectStatus::Issued : EffectStatus::BadArgument;
    }
    // Known religion effects retain their scope verdict even without a world.
    if (const auto status = religion_effect_commands(env, code, target, args, out)) {
        return *status;
    }
    if (env.triggers.world == nullptr) {
        return EffectStatus::Unknown;
    }
    // The blocks in turn (later epics add theirs here).
    if (const std::optional<EffectStatus> s = character_effect_commands(env, code, target, args, out)) {
        return *s;
    }
    if (const std::optional<EffectStatus> s = realm_effect_commands(env, code, target, args, out)) {
        return *s;
    }
    if (const auto status = crisis_effect_commands(env, code, target, args, out)) {
        return *status;
    }
    if (const auto status = army_effect_commands(env, code, target, args, out)) {
        return *status;
    }
    if (const auto status = ai_effect_commands(env, code, target, args, out)) {
        return *status;
    }
    if (code == kEffAdjustFavor) {
        return adjust_favor_effect(*env.triggers.world, target, args, out);
    }
    if (code == kEffAdjustServantLoyalty) {
        return adjust_servant_loyalty_effect(*env.triggers.world, target, args, out);
    }
    return EffectStatus::Unknown;
}

std::size_t effects_to_commands(const EffectEnv& env,
                                const OpBuffer& effects,
                                std::vector<Command>& out,
                                std::vector<EffectIssue>* issues) {
    const std::size_t before = out.size();
    for (std::size_t i = 0; i < effects.size(); ++i) {
        const OpBuffer::Entry& e = effects.entry(i);
        const EffectStatus status = effect_commands(env, e.code, e.target, effects.args_of(i), out);
        if (status != EffectStatus::Issued && issues != nullptr) {
            issues->push_back(EffectIssue{static_cast<std::uint32_t>(i), e.code, status});
        }
    }
    return out.size() - before;
}

}  // namespace pat::sim::events
