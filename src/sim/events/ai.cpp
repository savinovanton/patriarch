#include "pat/sim/events/ai.hpp"

#include "pat/sim/ai/schedule.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/house_ai_mode.hpp"
#include "pat/sim/marriage_rules.hpp"

#include <algorithm>
#include <limits>
#include <utility>

namespace pat::sim::events {
namespace {
constexpr TriggerResult kAbsent{0, false};

TriggerResult number(std::int32_t value) {
    return {word_from_int(value), true};
}

TriggerResult test(bool value) {
    return {value ? Word{1} : Word{0}, true};
}
}  // namespace

std::optional<TriggerResult>
eval_ai(const TriggerEnv& env, Scope scope, std::uint16_t code, std::span<const Word> args) {
    if (code < kTrigHasAiArchetype || code > kTrigAiMayProposeToPlayer)
        return {};
    if (!env.world || !env.world->ai_enabled())
        return kAbsent;
    const auto& world = *env.world;
    if (scope.kind == ScopeKind::Realm) {
        if (!args.empty())
            return kAbsent;
        switch (code) {
            case kValAiDifficulty:
                return number(static_cast<std::int32_t>(world.ai().meta.difficulty));
            case kTrigAiMayProposeToPlayer:
                return env.marriage ? test(env.marriage->matchmaker.ai_may_propose_to_player) : kAbsent;
            default:
                return kAbsent;
        }
    }
    const DynastyId house{scope.id};
    if (scope.kind != ScopeKind::Dynasty || !world.exists(house))
        return kAbsent;
    const auto* agent = world.find_ai_agent(house);
    if (!agent)
        return kAbsent;
    if (code == kTrigHasAiArchetype || code == kTrigHasAiGoal || code == kValAiGoalUtility ||
        code == kTrigAiCommittedTo) {
        if (args.size() != 1)
            return kAbsent;
        const auto key = whole_argument(
            args.front(), 0, (code == kTrigHasAiArchetype ? ai::kLastArchetype : ai::kLastGoalKind) - 1);
        if (!key)
            return kAbsent;
        if (code == kTrigHasAiArchetype)
            return test(static_cast<std::int32_t>(agent->archetype) == *key + 1);
        if (code == kTrigAiCommittedTo)
            return test(agent->commit_goal == *key + 1);
        const auto* goal = world.find_ai_goal(house, static_cast<ai::GoalKind>(*key + 1));
        return code == kValAiGoalUtility ? number(goal ? goal->utility : 0)
                                         : test(goal && (goal->flags & ai::kGoalCurrent) != 0);
    }
    if (!args.empty())
        return kAbsent;
    switch (code) {
        case kValAiTier:
            return number(agent->tier);
        case kTrigIsAiAgent:
            return test(is_ai_managed(world, house));
        case kValAiAttention:
            return number(agent->ap);
        default:
            return kAbsent;
    }
}

std::optional<EffectStatus> ai_effect_commands(const EffectEnv& env,
                                               std::uint16_t code,
                                               Scope target,
                                               std::span<const Word> args,
                                               std::vector<Command>& out) {
    if (code < kEffSetAiTier || code > kEffSetAiArchetype)
        return {};
    const auto* world = env.triggers.world;
    const DynastyId house{target.id};
    if (!world || !world->ai_enabled() || target.kind != ScopeKind::Dynasty || !world->exists(house))
        return EffectStatus::BadScope;
    const auto* agent = world->find_ai_agent(house);
    if (!agent)
        return EffectStatus::BadScope;
    if (game::is_player(*world, house) || !is_ai_managed(*world, house))
        return EffectStatus::BadArgument;
    const auto issue = [&](CommandPayload payload) {
        out.push_back({{}, std::move(payload)});
        return EffectStatus::Issued;
    };
    if (code == kEffSetAiArchetype) {
        if (args.size() != 1)
            return EffectStatus::BadArgument;
        const auto key = whole_argument(args[0], 0, ai::kLastArchetype - 1);
        if (!key)
            return EffectStatus::BadArgument;
        return issue(cmd::ConfigureAgent{
            house, agent->kind, agent->mode, agent->base_tier, static_cast<ai::Archetype>(*key + 1), 0});
    }
    const bool tier_effect = code == kEffSetAiTier;
    if (args.size() != (tier_effect ? 2 : 3))
        return EffectStatus::BadArgument;
    // Effects cross a tick boundary before applying; at least one full day must remain afterwards.
    const auto max_days = std::numeric_limits<std::int32_t>::max() - std::max(0, world->today().days());
    const auto days = whole_argument(args[tier_effect ? 1 : 2], 2, max_days);
    if (!days || !is_sane_date(world->today() + *days))
        return EffectStatus::BadArgument;
    if (tier_effect) {
        const auto tier = whole_argument(args[0], 1, agent->base_tier);
        if (!tier)
            return EffectStatus::BadArgument;
        return issue(ai::promote_agent(ai::ScheduleRules{.promotion_days = *days},
                                       *agent,
                                       static_cast<std::uint8_t>(*tier),
                                       world->today()));
    }
    const auto goal = whole_argument(args[0], 0, ai::kLastGoalKind - 1);
    const auto value = whole_argument(args[1], -ai::kMaxBiasPm, ai::kMaxBiasPm);
    if (!goal || !value)
        return EffectStatus::BadArgument;
    return issue(
        cmd::AdjustAgentGoal{house, static_cast<std::uint8_t>(*goal + 1), *value, world->today() + *days});
}

}  // namespace pat::sim::events
