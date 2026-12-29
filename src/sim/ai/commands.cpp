#include "pat/sim/ai/commands.hpp"

#include "pat/core/assert.hpp"
#include "pat/sim/ai/budget.hpp"
#include "pat/sim/ai/invariants.hpp"
#include "pat/sim/ai/tier_period.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/house_ai_mode.hpp"

#include <algorithm>
#include <limits>
#include <type_traits>

#include "state_edits.hpp"

namespace pat::sim::ai {
namespace {
using Verdict = core::Result<void, CommandError>;
Verdict fail(Denial denial) {
    return Verdict::err({Rejection::InvalidState, "AI command rejected", static_cast<std::uint16_t>(denial)});
}
Verdict ok() {
    return Verdict::ok();
}
const AiRules& rules_of(const CommandContent& content) {
    return rules_or_default(content.ai);
}

// Only AI rows are staged. All row/reference checks remain World storage invariants.
class Editor {
public:
    const World& source;
    State state;
    explicit Editor(const World& world) : source(world), state(world.ai()) {}
    Date today() const { return source.today(); }
    bool exists(DynastyId house) const { return source.exists(house); }
    bool dynasty_mode() const { return source.dynasty_mode(); }
    bool ai_enabled() const { return state.meta.enabled != 0; }
    const State& ai() const { return state; }
    const Agent* find_ai_agent(DynastyId house) const {
        return pat::sim::detail::find_row(state.agents, house, &Agent::dynasty);
    }
    const Goal* find_ai_goal(DynastyId house, GoalKind goal) const {
        return pat::sim::detail::find_row(
            state.goals, std::pair{house, static_cast<std::uint8_t>(goal)}, &Goal::key);
    }
    std::span<const Goal> ai_goals_of(DynastyId house) const {
        return pat::sim::detail::span_of(state.goals, house);
    }
    bool set_ai_agent(const Agent& row) {
        pat::sim::detail::replace_row(state.agents, row, &Agent::dynasty);
        return true;
    }
    bool set_ai_goal(const Goal& row) {
        pat::sim::detail::replace_row(state.goals, row, &Goal::key);
        return true;
    }
    bool set_ai_frame(const Frame& row) {
        pat::sim::detail::replace_row(state.frames, row, &Frame::dynasty);
        return true;
    }
    bool clear_ai_frame(DynastyId house) {
        return pat::sim::detail::erase_row(state.frames, house, &Frame::dynasty);
    }
    bool remove_ai_goal(DynastyId house, GoalKind goal) {
        return pat::sim::detail::erase_row(
            state.goals, std::pair{house, static_cast<std::uint8_t>(goal)}, &Goal::key);
    }
    bool remove_ai_agent(DynastyId house) {
        if (!pat::sim::detail::erase_row(state.agents, house, &Agent::dynasty)) {
            return false;
        }
        pat::sim::detail::erase_rows_of(state.goals, house);
        pat::sim::detail::erase_rows_of(state.frames, house);
        pat::sim::detail::erase_rows_of(state.cooldowns, house);
        pat::sim::detail::erase_rows_of(state.log, house);
        return true;
    }
    bool set_ai_cooldown(const Cooldown& row) { return detail::store_cooldown(state, row); }
    auto append_ai_log(LogEntry row) { return detail::append_log(state, row); }
    bool
    set_ai_counters(std::uint32_t emit, std::uint32_t race, std::uint32_t passes, std::uint32_t partial) {
        state.meta.emit_rejected = emit;
        state.meta.race_rejected = race;
        state.meta.passes = passes;
        state.meta.partial_passes = partial;
        return true;
    }
    void disable_ai() { state = {}; }
    bool set_ai_options(Difficulty difficulty, std::uint8_t flags) {
        if ((flags & kAllowPlayerAutopilot) == 0 && std::ranges::any_of(state.agents, [](const auto& a) {
                return a.mode == HouseAiMode::Autopilot;
            })) {
            return false;
        }
        state.meta.difficulty = difficulty;
        state.meta.flags = flags;
        return true;
    }
    bool enable_ai(Difficulty difficulty, std::uint8_t flags) {
        state.meta.enabled = 1;
        state.meta.started_on = today();
        return set_ai_options(difficulty, flags);
    }
};

Verdict transition(Editor& world, const cmd::SetAiOptions& c, const CommandContent& content) {
    if (c.enabled > 1 || static_cast<unsigned>(c.difficulty) < 1 ||
        static_cast<unsigned>(c.difficulty) > kLastDifficulty || (c.flags & ~kMetaFlagMask) != 0) {
        return fail(Denial::BadEnum);
    }
    if (!world.dynasty_mode()) {
        return fail(Denial::AiDisabled);
    }
    if (world.ai_enabled() && c.difficulty != world.ai().meta.difficulty &&
        world.today() != world.ai().meta.started_on && c.enabled != 0 && !content.developer_mode) {
        return fail(Denial::DifficultyLocked);
    }
    if (c.enabled == 0) {
        world.disable_ai();
        return ok();
    }
    const bool changed = world.ai_enabled() ? world.set_ai_options(c.difficulty, c.flags)
                                            : world.enable_ai(c.difficulty, c.flags);
    return changed ? ok() : fail(Denial::PlayerHouseNotAllowed);
}

Verdict transition(Editor& world, const cmd::ConfigureAgent& c, const CommandContent& content) {
    if (!world.exists(c.dynasty)) {
        return fail(Denial::NoSuchDynasty);
    }
    if ((c.flags & ~(cmd::kResetAgent | cmd::kRemoveAgent)) != 0) {
        return fail(Denial::BadEnum);
    }
    const Agent* existing = world.find_ai_agent(c.dynasty);
    if ((c.flags & cmd::kRemoveAgent) != 0) {
        return world.remove_ai_agent(c.dynasty) ? ok() : fail(Denial::NoAgent);
    }
    if (c.kind != AgentKind::Dynasty) {
        return fail(Denial::KindReserved);
    }
    if (c.base_tier < 1 || c.base_tier > kMaxTier) {
        return fail(Denial::TierOutOfRange);
    }
    if (static_cast<unsigned>(c.archetype) < 1 || static_cast<unsigned>(c.archetype) > kLastArchetype) {
        return fail(Denial::ArchetypeUnknown);
    }
    if (static_cast<unsigned>(c.mode) < 1 || static_cast<unsigned>(c.mode) > kLastHouseAiMode) {
        return fail(Denial::BadEnum);
    }
    if ((game::is_player(world.source, c.dynasty) && c.mode != HouseAiMode::Player &&
         c.mode != HouseAiMode::Autopilot) ||
        (c.mode == HouseAiMode::Player && !game::is_player(world.source, c.dynasty)) ||
        (c.mode == HouseAiMode::Autopilot && (world.ai().meta.flags & kAllowPlayerAutopilot) == 0)) {
        return fail(Denial::PlayerHouseNotAllowed);
    }
    if (!existing && world.ai().agents.size() == kMaxAgents) {
        return fail(Denial::TableFull);
    }
    Agent row = existing ? *existing : Agent{};
    row.dynasty = c.dynasty;
    row.kind = c.kind;
    row.mode = c.mode;
    row.archetype = c.archetype;
    row.base_tier = c.base_tier;
    if (!existing || row.tier_until == kNoDate || row.tier >= row.base_tier) {
        row.tier = row.base_tier;
        row.tier_until = kNoDate;
    }
    if (!existing) {
        const int period = tier_period_days(rules_of(content), c.base_tier);
        row.due = world.today() + static_cast<int>(c.dynasty.value() % static_cast<unsigned>(period));
    }
    if ((c.flags & cmd::kResetAgent) != 0) {
        for (const Goal& goal :
             std::vector<Goal>(world.ai_goals_of(c.dynasty).begin(), world.ai_goals_of(c.dynasty).end())) {
            (void)world.remove_ai_goal(c.dynasty, goal.goal);
        }
        (void)world.clear_ai_frame(c.dynasty);
        detail::clear_commitment(row);
    }
    return world.set_ai_agent(row) ? ok() : fail(Denial::NoSuchDynasty);
}

Verdict transition(Editor& world, const cmd::AgentDeliberated& c, const CommandContent& content) {
    const Agent* current = world.find_ai_agent(c.dynasty);
    if (!current) {
        return fail(Denial::NoAgent);
    }
    if (c.goals.size() > kLastGoalKind || c.log.size() > 8 || c.cooldowns.size() > 8 ||
        (c.outcome != cmd::AgentPassOutcome::Complete && c.outcome != cmd::AgentPassOutcome::Partial)) {
        return fail(Denial::BadEnum);
    }
    // Internal 193 is committed one boundary after deliberation. The existing journal date is its
    // wire source date; an empty journal still belongs to the previous tick. Undated explain rows
    // inherit that common date, while contradictory source dates are rejected atomically.
    Date pass_date = world.today() - 1;
    bool dated = false;
    for (const auto& entry : c.log) {
        if (entry.date == kNoDate) {
            continue;
        }
        if (dated && entry.date != pass_date) {
            return fail(Denial::BadDue);
        }
        pass_date = entry.date;
        dated = true;
    }
    if (!is_sane_date(pass_date) || pass_date < world.today() - 1 || pass_date > world.today() ||
        c.next_due <= pass_date || c.next_due < world.today()) {
        return fail(Denial::BadDue);
    }
    const auto& rules = rules_of(content);
    const auto cap = attention_cap(rules, world.ai().meta.difficulty);
    if (c.ap > cap) {
        return fail(Denial::ApOverCap);
    }
    Agent row = *current;
    row.due = c.next_due;
    row.ap = c.ap;
    row.ap_month = c.ap_month;
    row.last_pass = pass_date;
    if (c.issued != 0) {
        row.last_command = pass_date;
    }
    row.commit_goal = c.commit_goal;
    row.commit_object = c.commit_object;
    row.commit_since = c.commit_since;
    row.commit_utility = c.commit_utility;
    // A death between the read-only pass and this boundary has already removed references
    // from the live tables. Do not put them back from the queued receipt. Historical log
    // entries keep their target; unknown keys and earlier deaths still fail validation.
    const auto died_during_pass = [&](std::uint64_t key) {
        if (object_kind(key) != ObjKind::Person || !object_key_well_formed(key))
            return false;
        const CharacterId person(object_id(key));
        if (!world.source.is_archived(person))
            return false;
        const auto death = world.source.characters().death_date[person.index()];
        return pass_date <= death && death <= world.today();
    };
    const bool lost_commitment =
        died_during_pass(row.commit_object) && detail::commitment_values_ok(row, pass_date);
    if (lost_commitment)
        detail::clear_commitment(row);
    if (!world.set_ai_agent(row)) {
        return fail(Denial::BadEnum);
    }
    std::uint8_t previous = 0;
    for (const Goal& input : c.goals) {
        if (static_cast<std::uint8_t>(input.goal) <= previous) {
            return fail(Denial::BadEnum);
        }
        previous = static_cast<std::uint8_t>(input.goal);
    }
    // Keep event biases while replacing the current selection.
    for (Goal old :
         std::vector<Goal>(world.ai_goals_of(c.dynasty).begin(), world.ai_goals_of(c.dynasty).end())) {
        old.flags = 0;
        old.held_since = kNoDate;
        if (!world.set_ai_goal(old)) {
            return fail(Denial::BadEnum);
        }
    }
    for (Goal goal : c.goals) {
        goal.dynasty = c.dynasty;
        if (lost_commitment && static_cast<std::uint8_t>(goal.goal) == c.commit_goal)
            goal.flags &= static_cast<std::uint8_t>(~kGoalCommitted);
        const Goal* old = world.find_ai_goal(c.dynasty, goal.goal);
        goal.bias_pm = old ? old->bias_pm : 0;
        goal.bias_until = old ? old->bias_until : kNoDate;
        if (!world.set_ai_goal(goal)) {
            return fail(Denial::BadEnum);
        }
    }
    if (c.outcome == cmd::AgentPassOutcome::Partial) {
        Frame frame = c.frame;
        frame.dynasty = c.dynasty;
        if (died_during_pass(frame.best_key) && detail::utility_ok(frame.best_score))
            detail::clear_candidate(frame);
        if (!world.set_ai_frame(frame)) {
            return fail(Denial::FrameMismatch);
        }
    } else {
        (void)world.clear_ai_frame(c.dynasty);
    }
    for (Cooldown cd : c.cooldowns) {
        cd.dynasty = c.dynasty;
        if (died_during_pass(cd.object) && detail::goal_number_ok(static_cast<std::uint8_t>(cd.goal)) &&
            detail::cooldown_values_ok(cd, world.today()))
            continue;
        if (!world.set_ai_cooldown(cd)) {
            return fail(Denial::BadEnum);
        }
    }
    std::uint32_t emit_errors = 0;
    for (LogEntry entry : c.log) {
        if (entry.reason == 9) {
            ++emit_errors;
        }
        entry.dynasty = c.dynasty;
        if (entry.date == kNoDate) {
            entry.date = pass_date;
        }
        entry.seq = 0;
        if (!world.append_ai_log(entry)) {
            return fail(Denial::TableFull);
        }
    }
    const Meta meta = world.ai().meta;
    const bool partial = c.outcome == cmd::AgentPassOutcome::Partial;
    if (meta.emit_rejected > std::numeric_limits<std::uint32_t>::max() - emit_errors ||
        meta.passes == std::numeric_limits<std::uint32_t>::max() ||
        (partial && meta.partial_passes == std::numeric_limits<std::uint32_t>::max()) ||
        !world.set_ai_counters(meta.emit_rejected + emit_errors,
                               meta.race_rejected,
                               meta.passes + 1,
                               meta.partial_passes + (partial ? 1U : 0U))) {
        return fail(Denial::TableFull);
    }
    return check_ai_invariants(world.source, rules, &world.state).empty() ? ok()
                                                                          : fail(Denial::FrameMismatch);
}

Verdict transition(Editor& world, const cmd::AgentCommandRejected& c, const CommandContent& content) {
    if (!world.find_ai_agent(c.dynasty)) {
        return fail(Denial::NoAgent);
    }
    if (c.tag == 0 || c.goal > kLastGoalKind || (c.object != 0 && !object_key_well_formed(c.object)) ||
        ((c.goal == 0) != (c.object == 0))) {
        return fail(Denial::BadEnum);
    }
    LogEntry entry;
    entry.dynasty = c.dynasty;
    const Date rejected_on = world.today() - 1;
    entry.date = rejected_on;
    entry.goal = c.goal;
    entry.outcome = Outcome::Rejected;
    entry.reason = 8;
    entry.tag = c.tag;
    entry.object = c.object;
    if (!world.append_ai_log(entry)) {
        return fail(Denial::TableFull);
    }
    if (c.goal != 0 && world.source.ai_object_ok(c.object) &&
        !world.set_ai_cooldown({c.dynasty,
                                static_cast<GoalKind>(c.goal),
                                c.object,
                                rejected_on + rules_of(content).cooldowns.race_days})) {
        return fail(Denial::BadEnum);
    }
    const Meta meta = world.ai().meta;
    if (meta.race_rejected == std::numeric_limits<std::uint32_t>::max() ||
        !world.set_ai_counters(
            meta.emit_rejected, meta.race_rejected + 1, meta.passes, meta.partial_passes)) {
        return fail(Denial::TableFull);
    }
    return ok();
}

Verdict transition(Editor& world, const cmd::AdjustAgentGoal& c, const CommandContent&) {
    if (!world.find_ai_agent(c.dynasty))
        return fail(Denial::NoAgent);
    if (game::is_player(world.source, c.dynasty) || !is_ai_managed(world.source, c.dynasty))
        return fail(Denial::PlayerHouseNotAllowed);
    if (c.goal == 0 || c.goal > kLastGoalKind)
        return fail(Denial::BadEnum);
    if (c.bias_pm < -kMaxBiasPm || c.bias_pm > kMaxBiasPm)
        return fail(Denial::BiasOutOfRange);
    if (c.until <= world.today())
        return fail(Denial::BadDue);

    const auto kind = static_cast<GoalKind>(c.goal);
    const auto* previous = world.find_ai_goal(c.dynasty, kind);
    Goal row = previous ? *previous : Goal{};
    row.dynasty = c.dynasty;
    row.goal = kind;
    row.bias_pm = c.bias_pm;
    row.bias_until = c.bias_pm != 0 ? c.until : kNoDate;
    return world.set_ai_goal(row) ? ok() : fail(Denial::TableFull);
}

Verdict transition(Editor& world, const cmd::SetAgentTier& c, const CommandContent&) {
    const Agent* existing = world.find_ai_agent(c.dynasty);
    if (!existing) {
        return fail(Denial::NoAgent);
    }
    if (c.tier < 1 || c.tier > existing->base_tier ||
        (c.tier < existing->base_tier && c.until <= world.today()) ||
        (c.tier == existing->base_tier && c.until != kNoDate)) {
        return fail(Denial::TierOutOfRange);
    }
    Agent row = *existing;
    row.tier = c.tier;
    row.tier_until = c.until;
    // A scheduled promotion is applied one day after the event. An interrupted or unserved
    // house must already be eligible at that boundary. Restoration keeps its earned due date.
    if (c.reason != 16) {
        row.due = c.reason == 15 ? world.today() : world.today() + 1;
    }
    return world.set_ai_agent(row) ? ok() : fail(Denial::TierOutOfRange);
}
}  // namespace

core::Result<void, CommandError> validate_command(const World& world,
                                                  DynastyId actor,
                                                  const FrameworkCommand auto& c,
                                                  const CommandContent& content) {
    if (actor.valid()) {
        return fail(Denial::NotSystem);
    }
    if constexpr (!std::same_as<std::remove_cvref_t<decltype(c)>, cmd::SetAiOptions>) {
        if (!world.ai_enabled()) {
            return fail(Denial::AiDisabled);
        }
    }
    // World writers are the authority for structural and referential validation. Stage the transition
    // so a late invalid row never leaks a partial update into the live world.
    Editor staged(world);
    const auto result = transition(staged, c, content);
    if (!result) {
        return result;
    }
    return world.validate_ai_state(staged.state).empty() ? ok() : fail(Denial::BadEnum);
}
void apply_command(World& world, const FrameworkCommand auto& c, const CommandContent& content) {
    Editor staged(world);
    const auto result = transition(staged, c, content);
    PAT_VERIFY(result.has_value());
    PAT_VERIFY(world.replace_ai_state(std::move(staged.state)));
}

#define PAT_AI_INSTANTIATE(C)                                                                                \
    template core::Result<void, CommandError> validate_command(                                              \
        const World&, DynastyId, const cmd::C&, const CommandContent&);                                      \
    template void apply_command(World&, const cmd::C&, const CommandContent&);
PAT_AI_INSTANTIATE(ConfigureAgent)
PAT_AI_INSTANTIATE(AgentDeliberated)
PAT_AI_INSTANTIATE(AgentCommandRejected)
PAT_AI_INSTANTIATE(SetAgentTier)
PAT_AI_INSTANTIATE(SetAiOptions)
PAT_AI_INSTANTIATE(AdjustAgentGoal)
#undef PAT_AI_INSTANTIATE
}  // namespace pat::sim::ai
