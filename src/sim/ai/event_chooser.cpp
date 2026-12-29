#include "pat/sim/ai/event_chooser.hpp"

#include "pat/sim/ai/utility.hpp"
#include "pat/sim/economy/money.hpp"
#include "pat/sim/house_ai_mode.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <limits>
#include <map>
#include <set>
#include <utility>

namespace pat::sim::ai {
namespace {
constexpr std::int32_t kNeutral = economy::kPermilleOne;
static_assert(events::kMaxEventOptions == 4);
// E11 draws a bounded 32-bit ticket. Keep even a full menu of heavily biased choices in range.
constexpr auto kWeightLimit =
    static_cast<std::int64_t>(std::numeric_limits<std::uint32_t>::max() / events::kMaxEventOptions);
}  // namespace

AiEventChooser::AiEventChooser(const events::EventSet& set,
                               const events::Catalog& catalog,
                               const AiRules& rules)
    : bonus_cap_pm_(rules.event_bonus_cap_pm) {
    std::map<std::uint16_t, std::vector<Signal>> effects;
    for (const auto& signature : rules.event_goal_signatures) {
        const auto* entry = catalog.find(events::NameSpace::Effect, signature.effect);
        if (entry)
            effects[entry->code].push_back({signature.goal, signature.weight_pm});
    }
    if (effects.empty())
        return;
    for (const auto& event : set.events) {
        Binding binding{event.key};
        bool matched = false;
        for (std::size_t i = 0; i < std::min(event.options.size(), events::kMaxEventOptions); ++i) {
            const auto& option = event.options[i];
            if (!option.effect)
                continue;
            // Each authored effect is a single signal, even inside several branches. Never dry-run
            // an option: it may draw randomness, spend money or change the event scope.
            std::set<std::uint16_t> seen;
            for (const auto& op : option.effect->code) {
                if (static_cast<events::Op>(op.op) != events::Op::kEmit || !seen.insert(op.a).second)
                    continue;
                if (const auto it = effects.find(op.a); it != effects.end()) {
                    auto& signals = binding.signals[i];
                    signals.insert(signals.end(), it->second.begin(), it->second.end());
                    matched = true;
                }
            }
        }
        if (matched)
            bindings_.push_back(std::move(binding));
    }
    std::ranges::sort(bindings_, {}, &Binding::key);
}

events::OptionSelection AiEventChooser::operator()(const World& world,
                                                   const events::EventDef& event,
                                                   events::Scope,
                                                   DynastyId recipient,
                                                   const events::OptionChoice& choice,
                                                   core::Pcg32& rng) const {
    if (!is_ai_managed(world, recipient) || !choice.avail_mask)
        return events::choose_by_ai_chance(choice, rng);

    auto weighted = choice;
    std::array<std::int32_t, events::kMaxEventOptions> multiplier;
    multiplier.fill(kNeutral);
    std::array<std::uint8_t, events::kMaxEventOptions> main_goal{};
    const auto it = std::ranges::lower_bound(bindings_, event.key, {}, &Binding::key);
    if (it != bindings_.end() && it->key == event.key) {
        // Current goals store net utility after archetype weighting. Applying it again here would
        // square the personality's preference. Event bias and held goals are already represented.
        std::array<std::int32_t, kLastGoalKind> utilities{};
        for (const auto& goal : world.ai_goals_of(recipient)) {
            if (goal.flags & kGoalCurrent)
                utilities[goal_index(goal.goal)] = goal.utility;
        }
        for (std::size_t i = 0; i < std::min<std::size_t>(choice.count, events::kMaxEventOptions); ++i) {
            if (!(choice.avail_mask & (1U << i)))
                continue;
            std::int64_t value = kNeutral;
            std::int64_t strongest = 0;
            for (const auto& signal : it->signals[i]) {
                const auto effect =
                    economy::mul_permille(utilities[goal_index(signal.goal)], signal.weight_pm);
                value += effect;
                const auto impact = effect < 0 ? -effect : effect;
                const auto goal = static_cast<std::uint8_t>(signal.goal);
                if (impact > strongest || (impact == strongest && goal < main_goal[i])) {
                    strongest = impact;
                    main_goal[i] = goal;
                }
            }
            if (bonus_cap_pm_ > 0)
                value = std::min(value, std::int64_t{kNeutral} + bonus_cap_pm_);
            multiplier[i] = static_cast<std::int32_t>(
                std::clamp<std::int64_t>(value, 0, std::numeric_limits<std::int32_t>::max()));
            weighted.weight[i] = static_cast<std::uint32_t>(
                std::min(kWeightLimit, economy::mul_permille(choice.weight[i], multiplier[i])));
        }
    }

    // One shared draw, including bounded(1) when all the available weights are zero.
    const auto index = events::choose_by_ai_chance(weighted, rng);
    if (index == events::kNoOption)
        return index;
    LogEntry receipt;
    receipt.dynasty = recipient;
    receipt.date = world.today();
    receipt.goal = main_goal[index];
    receipt.tag = static_cast<std::uint16_t>(CommandType::ChooseEventOption);
    receipt.reason = static_cast<std::uint16_t>(kFirstEventAnswerReason + index);
    receipt.outcome = Outcome::Issued;
    receipt.object = event.key;
    receipt.utility =
        static_cast<std::int32_t>(std::min<std::uint32_t>(weighted.weight[index] >> 8, kMaxUtility));
    receipt.top = {TopTerm{term::kEventChance, static_cast<std::int32_t>(choice.weight[index])},
                   TopTerm{term::kEventMultiplier, multiplier[index]},
                   TopTerm{term::kEventWeight, static_cast<std::int32_t>(weighted.weight[index])}};
    return {index, receipt};
}
}  // namespace pat::sim::ai
