#include "pat/sim/ai/political_planner.hpp"
#include "pat/sim/ai/political_view.hpp"

#include <algorithm>
#include <array>
#include <utility>

namespace pat::sim::ai::runtime {
namespace {
constexpr auto kPrepare = GoalKind::PreparePlot;
constexpr auto kProtect = GoalKind::ProtectSelf;
constexpr auto kFavor = GoalKind::GainFavor;
constexpr auto kContribution = CommandType::ContributeToPlot;

Plan from_choice(const AiView& view, PoliticalChoice choice) {
    Plan plan{std::move(choice.order), choice.starts_commitment, choice.assessment};
    if (choice.assessment.tag == static_cast<std::uint16_t>(kContribution)) {
        // Commands settle at the next day boundary. The last day may plan for the next month.
        const auto settles = view.today() + 1;
        plan.cooldown = Cooldown{view.viewer(),
                                 kPrepare,
                                 object_key(ObjKind::Dynasty, view.viewer().value()),
                                 settles.first_of_next_month() - 1};
    }
    return plan;
}
}  // namespace

std::span<const GoalKind> PoliticalPlanner::goals() const {
    static constexpr std::array supported{kPrepare, kProtect, kFavor};
    return supported;
}

void PoliticalPlanner::opportunities(const AiView& view, const AiRules&, GoalFacts& facts) const {
    view.political_opportunities(facts);
}

StepResult PoliticalPlanner::step(PassContext& context, GoalKind goal, PlanFrame& frame) {
    if (!context.allows(goal) || std::ranges::find(goals(), goal) == goals().end())
        return StepResult::Nothing;
    const auto& view = context.view;
    const auto fee = view.political_work(goal);
    if (!context.wu.try_spend(fee))
        return StepResult::NeedMoreBudget;
    if (frame.cursor) {
        // The political scan had finished and emission was deferred. Revalidate only its winner.
        if (frame.best_key && frame.best_key == frame.cursor) {
            const auto tag = static_cast<CommandType>(frame.best_tag);
            if (auto plan = materialize(view, goal, frame.best_key, tag)) {
                context.quotes.push_back(std::move(*plan));
                return StepResult::Done;
            }
            // A rival domain can legitimately have the same object. Its key is reconstructed there.
        }
        return StepResult::Nothing;
    }
    if (!fee)
        return StepResult::Nothing;
    bool offered = false;
    for (auto& action : view.political_actions(goal)) {
        const auto& candidate = action.assessment;
        const auto key = candidate.object;
        if (context.cooling_down(goal, key))
            continue;
        rank_candidate(context.decision_rules(),
                       context.goal_ap,
                       context.ratings[goal_index(goal)].net,
                       candidate,
                       frame);
        frame.cursor = key;
        if (frame.best_key == key && frame.best_tag == candidate.tag) {
            context.quotes.push_back(from_choice(view, std::move(action)));
            offered = true;
        }
    }
    return offered ? StepResult::Done : StepResult::Nothing;
}

std::optional<Plan> PoliticalPlanner::materialize(const AiView& view,
                                                  GoalKind goal,
                                                  std::uint64_t object,
                                                  CommandType tag) const {
    if (view.cooling_down(goal, object))
        return std::nullopt;
    for (auto& choice : view.political_actions(goal)) {
        if (choice.assessment.object == object && choice.assessment.tag == static_cast<std::uint16_t>(tag))
            return from_choice(view, std::move(choice));
    }
    return std::nullopt;
}
}  // namespace pat::sim::ai::runtime
