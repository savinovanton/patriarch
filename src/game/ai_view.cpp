#include "pat/game/ai_view.hpp"

#include "pat/game/world_view.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/sim/ai/budget.hpp"
#include "pat/sim/ai/event_chooser.hpp"
#include "pat/sim/ai/schedule.hpp"
#include "pat/sim/ai/text.hpp"
#include "pat/sim/ai/utility.hpp"
#include "pat/sim/economy/breakdown.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <cstddef>
#include <map>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>

namespace pat::game {
namespace {
namespace ai = sim::ai;
using loc::Arg;
using loc::Localizer;

std::string value(const Localizer& loc, std::string_view key, std::uint16_t fallback) {
    return key.empty() ? loc.format("ui.ai.view.unknown", {Arg("code", fallback)}) : loc.format(key);
}

std::string mode(const Localizer& loc, sim::HouseAiMode current) {
    switch (current) {
        case sim::HouseAiMode::Player:
            return loc.format("ui.ai.view.player");
        case sim::HouseAiMode::Autopilot:
            return loc.format("ui.ai.view.autopilot");
        case sim::HouseAiMode::Agent:
            return loc.format("ui.ai.view.agent");
        case sim::HouseAiMode::Background:
            return loc.format("ui.ai.view.background");
        case sim::HouseAiMode::None:
            return loc.format("ui.ai.view.empty");
    }
    return {};
}

std::string_view outcome_key(ai::Outcome outcome) {
    switch (outcome) {
        case ai::Outcome::None:
            return "ui.ai.view.empty";
        case ai::Outcome::Issued:
            return "ui.ai.view.issued";
        case ai::Outcome::Skipped:
            return "ui.ai.view.skipped";
        case ai::Outcome::Deferred:
            return "ui.ai.view.deferred";
        case ai::Outcome::Rejected:
            return "ui.ai.view.rejected";
        case ai::Outcome::GoalChanged:
            return "ui.ai.view.goal_changed";
        case ai::Outcome::Held:
            return "ui.ai.view.held";
        case ai::Outcome::Declined:
            return "ui.ai.view.declined";
    }
    return {};
}

void append(const Localizer& loc, std::string& line, const std::string& part) {
    line = line.empty() ? part : loc.format("ui.ai.view.join", {Arg("first", line), Arg("next", part)});
}

std::string goal_name(const Localizer& loc, std::uint8_t number) {
    return value(loc, ai::goal_key(static_cast<ai::GoalKind>(number)), number);
}

ui::DecisionLogView describe(const Localizer& loc, const ai::LogEntry& entry) {
    ui::DecisionLogView row;
    row.sequence = entry.seq;
    row.date = format_date(loc, entry.date);
    row.decision = value(loc, outcome_key(entry.outcome), static_cast<std::uint8_t>(entry.outcome));
    if (entry.goal)
        append(loc, row.decision, goal_name(loc, entry.goal));
    if (entry.tag)
        append(loc, row.decision, loc.format("ui.ai.view.order", {Arg("tag", entry.tag)}));
    if (entry.object) {
        const auto key = ai::is_event_answer(entry) ? "ui.ai.view.event" : "ui.ai.view.object";
        append(loc, row.decision, loc.format(key, {Arg("object", std::to_string(entry.object))}));
    }
    row.reason = value(loc, ai::reason_key(entry.reason), entry.reason);
    row.cost = loc.format("ui.ai.view.cost",
                          {Arg("work", entry.wu), Arg("attention", entry.ap), Arg("value", entry.utility)});
    for (const auto& term : entry.top) {
        if (term.code == 0)
            continue;
        const auto label = value(loc, sim::economy::term_key(term.code), term.code);
        row.terms.push_back(loc.format("ui.ai.view.term", {Arg("name", label), Arg("value", term.value)}));
    }
    return row;
}

ui::AiBudgetView budget(const sim::World& world) {
    const auto& state = world.ai();
    std::map<sim::Date, std::uint64_t> by_day;
    std::uint64_t peak = 0;
    for (const auto& entry : state.log) {
        auto& work = by_day[entry.date];
        work += entry.wu;
        peak = std::max(peak, work);
    }
    return {std::to_string(by_day[world.today()]),
            std::to_string(peak),
            std::to_string(state.meta.wu_carry),
            std::to_string(state.meta.partial_passes)};
}

ui::AiAgentView details(const Localizer& loc,
                        const sim::World& world,
                        const sim::CommandContent& content,
                        const ai::Agent& agent) {
    ui::AiAgentView result;
    result.house = agent.dynasty.value();
    if (agent.commit_goal) {
        result.commitment = loc.format("ui.ai.view.commit",
                                       {Arg("name", goal_name(loc, agent.commit_goal)),
                                        Arg("object", std::to_string(agent.commit_object)),
                                        Arg("date", format_date(loc, agent.commit_since)),
                                        Arg("value", agent.commit_utility)});
    }
    if (const auto* frame = world.find_ai_frame(agent.dynasty)) {
        result.frame = loc.format("ui.ai.view.frame",
                                  {Arg("date", format_date(loc, frame->started)),
                                   Arg("planner", static_cast<std::uint8_t>(frame->planner)),
                                   Arg("step", frame->step),
                                   Arg("work", frame->wu_spent),
                                   Arg("attention", frame->ap_reserved)});
    }
    for (const auto& wait : world.ai_cooldowns_of(agent.dynasty)) {
        result.cooldowns.push_back(loc.format("ui.ai.view.cooldown",
                                              {Arg("name", loc.format(ai::goal_key(wait.goal))),
                                               Arg("object", std::to_string(wait.object)),
                                               Arg("date", format_date(loc, wait.until))}));
    }
    const auto log = world.ai_log_of(agent.dynasty);
    for (const auto& entry : log | std::views::reverse)
        result.log.push_back(describe(loc, entry));
    for (const auto& goal : world.ai_goals_of(agent.dynasty)) {
        auto name = loc.format(ai::goal_key(goal.goal));
        if ((goal.flags & ai::kGoalCurrent) && goal.held_since != sim::kNoDate)
            name = loc.format("ui.ai.view.held_since",
                              {Arg("name", name), Arg("date", format_date(loc, goal.held_since))});
        std::string line = loc.format("ui.ai.view.goal", {Arg("name", name), Arg("value", goal.utility)});
        // A stored score and the top factors from that same deliberation. Never re-score a
        // past choice using today's world, nor attach a command cost to the goal itself.
        if (goal.flags & ai::kGoalCurrent) {
            for (std::size_t i = 0; i < log.size(); ++i) {
                const auto& entry = log[log.size() - i - 1];
                if (entry.date < goal.held_since)
                    break;
                if (entry.goal != static_cast<std::uint8_t>(goal.goal) || entry.tag ||
                    (entry.outcome != ai::Outcome::GoalChanged && entry.outcome != ai::Outcome::Held))
                    continue;
                if (std::ranges::any_of(entry.top, [](const auto& t) {
                        return t.code >= ai::term::kUtility && t.code <= ai::term::kNoise;
                    })) {
                    for (const auto& term : result.log[i].terms)
                        append(loc, line, term);
                }
                break;
            }
        }
        result.goals.push_back(std::move(line));
    }
    const auto allowed = [&](ui::AiEdit edit, std::uint8_t tier = 0) {
        return ai_edit(true, world, content, {edit, result.house, tier}).has_value();
    };
    result.can_use_agent = allowed(ui::AiEdit::UseAgent);
    result.can_use_background = allowed(ui::AiEdit::UseBackground);
    for (std::uint8_t tier = 1; tier <= ai::kMaxTier; ++tier)
        if (allowed(ui::AiEdit::SetTier, tier))
            result.tier_mask |= static_cast<std::uint8_t>(1U << (tier - 1));
    return result;
}
}  // namespace

std::optional<ui::AiAgentListView> build_ai_view(bool developer_mode,
                                                 const Localizer& loc,
                                                 const sim::World& world,
                                                 const sim::CommandContent& content,
                                                 std::optional<std::uint32_t> selected,
                                                 const CampaignViewNames& names) {
    if (!developer_mode)
        return std::nullopt;
    ui::AiAgentListView result;
    result.date = format_date(loc, world.today());
    result.enabled = world.ai_enabled();
    if (!result.enabled)
        return result;
    result.budget = budget(world);
    const auto& state = world.ai();
    const auto cap = content.ai ? ai::attention_cap(*content.ai, state.meta.difficulty) : 0;
    for (const auto& agent : state.agents) {
        ui::AiAgentRow row;
        row.house = agent.dynasty.value();
        row.name = campaign_house_display_name(loc, world, agent.dynasty, names);
        row.mode = mode(loc, agent.mode);
        row.archetype = loc.format(ai::archetype_key(agent.archetype));
        row.attention = content.ai
                            ? loc.format("ui.ai.view.points", {Arg("stock", agent.ap), Arg("cap", cap)})
                            : std::to_string(agent.ap);
        row.due = format_date(loc, agent.due);
        row.tier = agent.tier;
        row.base_tier = agent.base_tier;
        if (agent.tier_until != sim::kNoDate)
            row.mode = loc.format("ui.ai.view.until",
                                  {Arg("name", row.mode), Arg("date", format_date(loc, agent.tier_until))});
        for (const auto& goal : world.ai_goals_of(agent.dynasty))
            if (goal.flags & ai::kGoalCurrent)
                append(loc, row.goals, loc.format(ai::goal_key(goal.goal)));
        result.rows.push_back(std::move(row));
    }
    const auto* agent = selected ? world.find_ai_agent(sim::DynastyId(*selected)) : nullptr;
    if (!agent && !state.agents.empty())
        agent = &state.agents.front();
    if (agent)
        result.selected = details(loc, world, content, *agent);
    return result;
}

std::optional<sim::Command> ai_edit(bool developer_mode,
                                    const sim::World& world,
                                    const sim::CommandContent& content,
                                    const ui::AiRequest& request) {
    if (!developer_mode || !world.ai_enabled() || !content.ai)
        return std::nullopt;
    const sim::DynastyId house(request.house);
    const auto* agent = world.find_ai_agent(house);
    if (!agent || sim::game::is_player(world, house))
        return std::nullopt;
    const auto accepted = [&](sim::Command command) -> std::optional<sim::Command> {
        if (!sim::validate(world, command, content, sim::CommandSource::External))
            return std::nullopt;
        return command;
    };
    switch (request.edit) {
        case ui::AiEdit::SetTier: {
            const auto tier = request.tier;
            if (tier == agent->tier || tier == 0 || tier > agent->base_tier)
                return std::nullopt;
            if (tier == agent->base_tier)
                return accepted({{}, ai::restore_tier(*agent)});
            return accepted({{}, ai::promote_agent(content.ai->schedule, *agent, tier, world.today())});
        }
        case ui::AiEdit::UseAgent:
        case ui::AiEdit::UseBackground: {
            const auto target =
                request.edit == ui::AiEdit::UseAgent ? sim::HouseAiMode::Agent : sim::HouseAiMode::Background;
            if (agent->mode == target)
                return std::nullopt;
            return accepted({{},
                             sim::cmd::ConfigureAgent{
                                 house, agent->kind, target, agent->base_tier, agent->archetype, 0}});
        }
    }
    return std::nullopt;
}

}  // namespace pat::game
