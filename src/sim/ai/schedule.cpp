#include "pat/sim/ai/schedule.hpp"

#include "pat/core/assert.hpp"
#include "pat/sim/ai/budget.hpp"
#include "pat/sim/ai/command_sink.hpp"
#include "pat/sim/ai/tier_period.hpp"
#include "pat/sim/army/routes.hpp"
#include "pat/sim/command_changes.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/marriage_matchmaker.hpp"
#include "pat/sim/simulation.hpp"
#include "pat/sim/traits.hpp"

#include <algorithm>
#include <limits>
#include <map>
#include <tuple>

namespace pat::sim::ai {
cmd::SetAgentTier
promote_agent(const ScheduleRules& rules, const Agent& agent, std::uint8_t tier, Date today) noexcept {
    const auto until = agent.base_tier == tier ? kNoDate : today + std::max(2, rules.promotion_days);
    return {agent.dynasty, tier, until, 15};
}

cmd::SetAgentTier restore_tier(const Agent& agent) noexcept {
    return {agent.dynasty, agent.base_tier, kNoDate, 16};
}

std::int32_t significance(const ScheduleRules& rules, Significance facts) noexcept {
    return facts.claimant_or_candidate * rules.claim_weight + facts.plotter_in_crisis * rules.plotter_weight +
           facts.player_link * rules.player_link_weight + facts.honor_rank * rules.honor_rank_weight +
           facts.head_died * rules.head_died_weight;
}
std::uint8_t initial_tier(const ScheduleRules& rules,
                          std::int32_t score,
                          std::int32_t rank,
                          std::uint8_t force_tier) noexcept {
    if (force_tier >= 1 && force_tier <= kMaxTier) {
        return force_tier;
    }
    if (score >= rules.tier1_threshold || (rank > 0 && rank <= rules.tier1_top)) {
        return 1;
    }
    return score >= rules.tier2_threshold || (rank > 0 && rank <= rules.tier2_top) ? 2 : 3;
}

namespace {
struct Trigger {
    bool urgent = false;
    bool new_head = false;
};
struct Triggers {
    std::map<DynastyId, Trigger> houses;
    bool crisis = false;
};
Triggers significance_events(const World& world, const TickContext& tick) {
    Triggers events;
    const auto house = [&](CharacterId id) {
        return world.exists(id) ? world.characters().dynasty[id.value()] : DynastyId{};
    };
    const auto flag = [&](DynastyId id) {
        if (id.valid()) {
            events.houses[id].urgent = true;
        }
    };
    const auto head = [&](DynastyId id) { events.houses[id] = {true, true}; };
    const auto contact = [&](DynastyId a, DynastyId b) {
        if (a.valid() && b.valid() && a != b) {
            if (game::is_player(world, a)) {
                flag(b);
            }
            if (game::is_player(world, b)) {
                flag(a);
            }
        }
    };
    for (const auto& vacancy : tick.departed_heads) {
        flag(vacancy.dynasty);
    }
    for (const auto& applied : tick.applied_commands) {
        if (!applied.accepted()) {
            continue;
        }
        const auto& p = applied.command.payload;
        switch (type_of(applied.command)) {
            case CommandType::SetDynastyHead:
                head(std::get<cmd::SetDynastyHead>(p).dynasty);
                break;
            case CommandType::Succeed:
                head(std::get<cmd::Succeed>(p).dynasty);
                break;
            case CommandType::ResolveSuccessionDispute:
                head(std::get<cmd::ResolveSuccessionDispute>(p).dynasty);
                break;
            case CommandType::SetCrisisPhase: {
                const auto& shift = std::get<cmd::SetCrisisPhase>(p);
                events.crisis |= shift.phase >= 2 && shift.phase != shift.previous;
                break;
            }
            case CommandType::PressClaim:
                flag(applied.command.actor);
                flag(house(std::get<cmd::PressClaim>(p).claimant));
                break;
            case CommandType::StartPlot:
                flag(applied.command.actor);
                flag(house(std::get<cmd::StartPlot>(p).candidate));
                break;
            case CommandType::JoinPlot: {
                const auto& join = std::get<cmd::JoinPlot>(p);
                flag(applied.command.actor);
                flag(join.house);
                flag(house(join.character));
                break;
            }
            case CommandType::AdvancePlot: {
                const auto& update = std::get<cmd::AdvancePlot>(p);
                if (update.step == cmd::AdvancePlot::kDiscovered) {
                    for (const auto& member : world.crisis_plot_members(update.plot)) {
                        flag(member.dynasty);
                    }
                }
                break;
            }
            case CommandType::Denounce:
                contact(applied.command.actor, std::get<cmd::Denounce>(p).accused);
                break;
            case CommandType::SendMarriageEnvoy: {
                const auto& offer = std::get<cmd::SendMarriageEnvoy>(p);
                contact(house(offer.groom), house(offer.bride));
                break;
            }
            case CommandType::Marry: {
                const auto& marriage = std::get<cmd::Marry>(p);
                contact(house(marriage.a), house(marriage.b));
                break;
            }
            case CommandType::Betroth: {
                const auto& betrothal = std::get<cmd::Betroth>(p);
                contact(house(betrothal.groom), house(betrothal.bride));
                break;
            }
            default:
                break;
        }
    }
    // A plot can have been removed from World by the time systems run.
    for (const auto& change : tick.plot_changes) {
        if (change.command_index >= tick.applied_commands.size()) {
            continue;
        }
        const auto& order = tick.applied_commands[change.command_index];
        const auto* update = std::get_if<cmd::AdvancePlot>(&order.command.payload);
        if (order.accepted() && update && update->step == cmd::AdvancePlot::kDiscovered) {
            flag(change.organizer);
            flag(house(change.member));
            flag(house(change.candidate));
        }
    }
    return events;
}

void reconsider_archetype(const World& world, TickContext& tick, const AiRules& rules, const Agent& row) {
    const auto leader = world.dynasties().head[row.dynasty.value()];
    if (!rules.archetype_follows_head || !leader.valid() || !world.is_alive(leader) || !tick.content ||
        !tick.content->traits) {
        return;
    }
    std::array<std::int32_t, kArchetypeKeys.size()> scores{};
    for (auto trait : world.characters().traits[leader.value()]) {
        const auto* definition = trait == 0 ? nullptr : tick.content->traits->find(trait);
        if (!definition) {
            continue;
        }
        for (const auto& [key, strength] : definition->ai_hint) {
            const auto found = std::ranges::find(kArchetypeKeys, key);
            if (found != kArchetypeKeys.end()) {
                scores[static_cast<std::size_t>(found - kArchetypeKeys.begin())] += strength;
            }
        }
    }
    const auto best = std::ranges::max_element(scores);
    const auto current = scores[static_cast<std::size_t>(row.archetype) - 1];
    if (*best > current && *best - current >= rules.archetype_change.lead_pm) {
        const auto choice = static_cast<Archetype>(1 + (best - scores.begin()));
        tick.emit({{}, cmd::ConfigureAgent{row.dynasty, row.kind, row.mode, row.base_tier, choice}});
    }
}

struct Scheduled {
    Agent row;
    const Frame* resume = nullptr;
};
using Queue = std::vector<Scheduled>;

void order_passes(Queue& queue) {
    std::ranges::sort(queue, [](const Scheduled& a, const Scheduled& b) {
        const auto key = [](const Scheduled& entry) {
            return std::tuple(entry.resume == nullptr, entry.row.tier, entry.row.due, entry.row.dynasty);
        };
        return key(a) < key(b);
    });
    const auto duplicate =
        std::ranges::unique(queue, {}, [](const Scheduled& entry) { return entry.row.dynasty; });
    queue.erase(duplicate.begin(), duplicate.end());
}

/// A new observation can change utility, but must not redirect an unfinished search. The order of
/// goal slots in a frame is execution order. Command 193 separately requires ascending storage keys.
void choose_goals(const World& world,
                  const runtime::PassContext& context,
                  bool resuming,
                  Frame& frame,
                  runtime::GoalSet& goals) {
    if (resuming) {
        runtime::GoalSet selected;
        for (auto number : frame.goals) {
            if (number == 0) {
                continue;
            }
            const auto kind = static_cast<GoalKind>(number);
            const auto found = std::ranges::find(goals, kind, &Goal::goal);
            if (found != goals.end()) {
                selected.push_back(*found);
            } else if (const auto* previous = world.find_ai_goal(frame.dynasty, kind)) {
                selected.push_back(*previous);
            } else {
                Goal fallback;
                fallback.dynasty = frame.dynasty;
                fallback.goal = kind;
                selected.push_back(fallback);
            }
        }
        goals = std::move(selected);
    } else {
        const std::size_t limit = context.tier == 1 ? kFrameGoals : 1;
        std::size_t count = 0;
        for (auto goal : goals) {
            const auto number = static_cast<std::uint8_t>(goal.goal);
            if (!context.allows(goal.goal) || std::ranges::find(frame.goals, number) != frame.goals.end()) {
                continue;
            }
            goals[count] = goal;
            frame.goals[count++] = number;
            if (count == limit) {
                break;
            }
        }
        goals.resize(count);
    }
    for (auto& goal : goals) {
        goal.dynasty = frame.dynasty;
        goal.flags |= kGoalCurrent;
        if (goal.held_since == kNoDate) {
            const auto* old = world.find_ai_goal(frame.dynasty, goal.goal);
            goal.held_since = old && (old->flags & kGoalCurrent) ? old->held_since : world.today();
        }
    }
}

std::uint32_t run_day(const World& world,
                      const Queue& queue,
                      runtime::AgentRegistry& registry,
                      const AiRules& rules,
                      CommandContent content,
                      TickContext& tick,
                      core::RngStreams* streams,
                      ScheduleCounters* counters = nullptr) {
    content.ai = &rules;
    runtime::TickReservations reservations;
    std::vector<family::Negotiation> reserved_envoys;
    std::size_t visited = 0;
    WorkBudget wu;
    wu.reset(static_cast<std::uint64_t>(rules.budget.quota_wu) + world.ai().meta.wu_carry);
    if (counters) {
        counters->carry_in = world.ai().meta.wu_carry;
        counters->wu_available = wu.remaining();
        for (const auto& entry : queue) {
            if (registry.find(entry.row.kind)) {
                ++counters->scheduled;
                counters->oldest_overdue_days =
                    std::max(counters->oldest_overdue_days, world.today() - entry.row.due);
            }
        }
    }
    const auto overhead = pass_overhead(rules.budget);
    for (const auto& entry : queue) {
        const auto& row = entry.row;
        auto* agent = registry.find(row.kind);
        if (!agent) {
            continue;
        }
        const auto before = wu.used();
        if (!wu.try_spend(overhead)) {
            break;
        }
        Frame frame;
        if (entry.resume) {
            frame = *entry.resume;
        } else {
            frame.dynasty = row.dynasty;
            frame.started = world.today();
            if (streams) {
                frame.pass_seed = streams->stream("ai.agent", row.dynasty.value()).next_u64();
            }
        }

        const auto attention = pass_attention(world, row, rules, frame.ap_reserved);
        if (content.marriage && tick.emitted.size() > visited) {
            reserve_marriage_envoys(world,
                                    *content.marriage,
                                    content.faith,
                                    std::span<const Command>(tick.emitted).subspan(visited),
                                    reserved_envoys);
            visited = tick.emitted.size();
        }
        const auto* graph = content.army_routes ? &content.army_routes->graph() : nullptr;
        AiView view(
            world, row.dynasty, rules, content.marriage, graph, &content, reserved_envoys, &tick.emitted);
        runtime::DecisionLogWriter log(wu, rules.budget, before);
        runtime::CommandSink sink(
            world, row.dynasty, content, reservations, tick.emitted, log, attention.allowance);
        runtime::PassContext context{view, rules, wu, sink, log, frame.pass_seed, row.tier};
        context.commitment = {row.commit_goal, row.commit_object, row.commit_since, row.commit_utility};
        runtime::Knowledge knowledge;
        runtime::GoalSet goals;
        agent->perceive(context, knowledge);
        auto result = agent->survey(context, knowledge, frame);
        if (result == runtime::StepResult::NeedMoreBudget) {
            // A partial survey has not made a decision yet. Keep the previous goal dates and biases.
            for (const auto& goal : world.ai_goals_of(row.dynasty)) {
                if (goal.flags & kGoalCurrent) {
                    goals.push_back(goal);
                }
            }
        } else {
            const bool resuming_action = entry.resume && result == runtime::StepResult::Nothing;
            agent->deliberate(context, knowledge, goals);
            const bool ranked = !goals.empty();
            choose_goals(world, context, resuming_action, frame, goals);
            result =
                ranked && goals.empty() ? runtime::StepResult::Nothing : agent->act(context, goals, frame);
        }
        agent->explain(context, frame);
        cmd::AgentDeliberated completion;
        completion.dynasty = row.dynasty;
        completion.next_due = world.today() + tier_period_days(rules, row.tier);
        completion.ap = static_cast<std::uint16_t>(attention.stock - sink.spent());
        completion.ap_month = attention.month;
        completion.wu = static_cast<std::uint32_t>(wu.used() - before);
        completion.issued = sink.issued();
        std::ranges::sort(goals, {}, &Goal::goal);
        completion.goals = std::move(goals);
        completion.log.assign(log.entries().begin(), log.entries().end());
        for (auto& record : completion.log) {
            if (record.date == kNoDate) {
                record.date = world.today();
            }
        }
        const auto& commitment = context.commitment;
        if (commitment.goal != 0 && world.today() + 1 - commitment.since <= rules.commitment.max_days) {
            completion.commit_goal = commitment.goal;
            completion.commit_object = commitment.object;
            completion.commit_since = commitment.since;
            completion.commit_utility = commitment.utility;
        }
        for (auto& goal : completion.goals) {
            if (static_cast<std::uint8_t>(goal.goal) == completion.commit_goal) {
                goal.flags |= kGoalCommitted;
            } else {
                goal.flags &= static_cast<std::uint8_t>(~kGoalCommitted);
            }
        }
        completion.cooldowns = std::move(context.cooldowns);
        // A final attempt on the last valid date can still finish. Never enqueue a frame that
        // would fail I-5 when command 193 reaches the next boundary.
        const bool exhausted = result == runtime::StepResult::NeedMoreBudget;
        const bool partial = exhausted && world.today() - frame.started < rules.schedule.frame_max_age_days;
        if (counters) {
            ++counters->passes;
            counters->completed += exhausted ? 0U : 1U;
            counters->partial += partial ? 1U : 0U;
        }
        if (exhausted) {
            completion.next_due = world.today() + 1;
        }
        if (partial) {
            PAT_ASSERT(frame.goals[0] != 0, "A partial AI pass needs a resumable goal");
            frame.wu_spent += completion.wu;
            frame.ap_reserved += sink.spent();
            completion.outcome = cmd::AgentPassOutcome::Partial;
            completion.frame = frame;
        }
        tick.emit({DynastyId{}, std::move(completion)});
        if (exhausted) {
            break;
        }
    }
    tick.budget.spend(wu.used());
    const auto carry =
        static_cast<std::uint32_t>(std::min<std::uint64_t>(wu.remaining(), carry_limit(rules.budget)));
    if (counters) {
        counters->wu_used = wu.used();
        counters->peak_wu_used = std::max(counters->peak_wu_used, counters->wu_used);
        counters->carry_out = carry;
        counters->deferrals = counters->scheduled - counters->completed;
        counters->peak_overdue_days = std::max(counters->peak_overdue_days, counters->oldest_overdue_days);
    }
    return carry;
}

class ScheduleSystem final : public System {
public:
    ScheduleSystem(std::shared_ptr<Queue> day, std::shared_ptr<ScheduleCounters> counters)
        : day_(std::move(day)), counters_(std::move(counters)) {}
    std::string_view name() const override { return "ai.schedule"; }
    Cadence cadence() const override { return Cadence::Daily; }
    void on_state_restored(const World&) override {
        day_->clear();
        if (counters_) {
            *counters_ = {};
        }
    }
    void run(World& world, TickContext& tick) override {
        day_->clear();
        if (counters_) {
            const auto peak_wu = counters_->peak_wu_used;
            const auto peak_age = counters_->peak_overdue_days;
            *counters_ = {};
            counters_->date = world.today();
            counters_->peak_wu_used = peak_wu;
            counters_->peak_overdue_days = peak_age;
        }
        if (!world.ai_enabled()) {
            return;
        }
        const auto& rules = rules_or_default(tick.content ? tick.content->ai : nullptr);
        const auto today = world.today();
        runtime::queue_command_rejections(world, tick);
        (void)world.drop_expired_ai_cooldowns();
        const auto events = significance_events(world, tick);
        // A completion reaches World tomorrow. Retire a stale cursor before taking any frame pointers.
        for (std::size_t i = world.ai().frames.size(); i > 0; --i) {
            const Frame& frame = world.ai().frames[i - 1];
            if (today - frame.started > rules.schedule.frame_max_age_days) {
                (void)world.clear_ai_frame(frame.dynasty);
            }
        }
        for (auto row : world.ai().agents) {
            if (!is_ai_managed(world, row.dynasty)) {
                continue;
            }
            const auto found = events.houses.find(row.dynasty);
            const auto trigger = found != events.houses.end() ? found->second : Trigger{};
            if (trigger.new_head) {
                reconsider_archetype(world, tick, rules, row);
            }
            const bool urgent = trigger.urgent || events.crisis;
            if (urgent) {
                // Even at base tier 1, keep the urgent due date if another pass exhausts today's quota.
                row.tier = 1;
                tick.emit({{}, promote_agent(rules.schedule, row, row.tier, today)});
            } else if (row.tier_until != kNoDate && row.tier_until <= today + 1) {
                row.tier = row.base_tier;
                tick.emit({{}, restore_tier(row)});
            }
            const auto* frame = world.find_ai_frame(row.dynasty);
            if (frame || urgent || row.due <= today) {
                day_->push_back({row, frame});
            }
        }
        order_passes(*day_);
    }

private:
    std::shared_ptr<Queue> day_;
    std::shared_ptr<ScheduleCounters> counters_;
};

class RunSystem final : public System {
public:
    RunSystem(std::shared_ptr<Queue> day,
              runtime::AgentRegistry registry,
              std::shared_ptr<ScheduleCounters> counters)
        : day_(std::move(day)), registry_(std::move(registry)), counters_(std::move(counters)) {}
    std::string_view name() const override { return "ai.run"; }
    Cadence cadence() const override { return Cadence::Daily; }
    void run(World& world, TickContext& tick) override {
        if (!world.ai_enabled()) {
            return;
        }
        const auto content = tick.content ? *tick.content : CommandContent{};
        const auto carry = run_day(world,
                                   *day_,
                                   registry_,
                                   rules_or_default(content.ai),
                                   content,
                                   tick,
                                   &world.rng(),
                                   counters_.get());
        const bool stored = world.set_ai_wu_carry(carry);
        PAT_ASSERT(stored, "Enabled dynasty AI must retain its unused budget");
        (void)stored;
        day_->clear();
    }

private:
    std::shared_ptr<Queue> day_;
    runtime::AgentRegistry registry_;
    std::shared_ptr<ScheduleCounters> counters_;
};
}  // namespace

void install_ai_systems(Simulation& simulation,
                        std::shared_ptr<const AiRules> rules,
                        runtime::AgentRegistry registry,
                        std::shared_ptr<ScheduleCounters> counters) {
    if (counters) {
        *counters = {};
    }
    auto day = std::make_shared<Queue>();
    simulation.set_ai_rules(std::move(rules));
    simulation.add_system(std::make_unique<ScheduleSystem>(day, counters));
    simulation.add_system(
        std::make_unique<RunSystem>(std::move(day), std::move(registry), std::move(counters)));
}

void runtime::run_passes(const World& world,
                         std::span<const DynastyId> selected,
                         AgentRegistry& registry,
                         const AiRules& rules,
                         const CommandContent& content,
                         TickContext& tick) {
    if (!world.ai_enabled()) {
        return;
    }
    queue_command_rejections(world, tick);
    Queue day;
    for (auto house : selected) {
        if (is_ai_managed(world, house)) {
            day.push_back({*world.find_ai_agent(house), world.find_ai_frame(house)});
        }
    }
    order_passes(day);
    (void)run_day(world, day, registry, rules, content, tick, nullptr);
}
}  // namespace pat::sim::ai
