#include "pat/core/assert.hpp"
#include "pat/sim/ai/command_sink.hpp"
#include "pat/sim/ai/tier_period.hpp"
#include "pat/sim/house_ai_mode.hpp"

#include <algorithm>
#include <limits>
#include <map>
#include <tuple>
#include <type_traits>

namespace pat::sim::ai::runtime {
bool AgentRegistry::add(std::unique_ptr<Agent> agent) {
    if (!agent || agent->kind() != AgentKind::Dynasty || find(agent->kind())) {
        return false;
    }
    const auto index = static_cast<std::size_t>(agent->kind());
    agents_[index] = std::move(agent);
    return true;
}
Agent* AgentRegistry::find(AgentKind kind) const {
    const auto index = static_cast<std::size_t>(kind);
    return index < agents_.size() ? agents_[index].get() : nullptr;
}

EmitResult CommandSink::emit(CommandPayload payload,
                             std::uint8_t goal,
                             std::uint64_t object,
                             std::span<const Reservation> extra) {
    Command command{actor_, std::move(payload)};
    LogEntry entry;
    entry.dynasty = actor_;
    entry.date = world_.today();
    entry.goal = goal;
    entry.object = object;
    entry.tag = static_cast<std::uint16_t>(type_of(command));
    const auto verdict = validate(world_, command, content_, CommandSource::Internal);
    const bool allowed = is_ai_managed(world_, actor_) && verdict.has_value() &&
                         issued_ != std::numeric_limits<std::uint8_t>::max();
    if (!allowed) {
        ++rejected_;
        entry.outcome = Outcome::Rejected;
        entry.reason = 9;
        (void)log_.append(entry);
        PAT_ASSERT(allowed, "AI emitted a command rejected by shared validation");
        return EmitResult::Rejected;
    }
    std::vector<Reservation> needed(extra.begin(), extra.end());
    std::visit(
        [&](const auto& c) {
            using C = std::decay_t<decltype(c)>;
            if constexpr (requires { c.province; }) {
                needed.push_back({ObjKind::Province, c.province.value()});
            }
            if constexpr (requires { c.child; }) {
                needed.push_back({ObjKind::Person, c.child.value()});
            }
            if constexpr (requires { c.character; }) {
                if (c.character.valid()) {
                    needed.push_back({ObjKind::Person, c.character.value()});
                }
            }
            if constexpr (std::same_as<C, cmd::SendMarriageEnvoy> || std::same_as<C, cmd::Betroth>) {
                needed.push_back({ObjKind::Person, c.groom.value()});
                needed.push_back({ObjKind::Person, c.bride.value()});
            }
            if constexpr (std::same_as<C, cmd::SetHeir>) {
                needed.push_back({ObjKind::Person, c.heir.value()});
            }
            if constexpr (std::same_as<C, cmd::AssignOffice>) {
                needed.push_back({ObjKind::Vacancy, (static_cast<std::uint64_t>(c.type) << 32) | c.locus});
            }
        },
        command.payload);
    for (const Reservation& resource : needed) {
        if (std::ranges::find(reservations_.resources, resource) != reservations_.resources.end()) {
            entry.outcome = Outcome::Skipped;
            entry.reason = 4;
            (void)log_.append(entry);
            return EmitResult::Reserved;
        }
    }
    reservations_.resources.insert(reservations_.resources.end(), needed.begin(), needed.end());
    commands_.push_back(std::move(command));
    ++issued_;
    entry.outcome = Outcome::Issued;
    entry.reason = 1;
    (void)log_.append(entry);
    return EmitResult::Issued;
}

void run_passes(const World& snapshot,
                std::span<const DynastyId> selected,
                AgentRegistry& registry,
                const AiRules& rules,
                const CommandContent& content,
                TickContext& tick) {
    if (!snapshot.ai_enabled()) {
        return;
    }
    queue_command_rejections(snapshot, tick);
    std::vector<ai::Agent> ordered;
    for (auto house : selected) {
        if (is_ai_managed(snapshot, house)) {
            if (const auto* row = snapshot.find_ai_agent(house)) {
                ordered.push_back(*row);
            }
        }
    }
    std::ranges::sort(ordered, [](const auto& a, const auto& b) {
        return std::tuple(a.tier, a.due, a.dynasty) < std::tuple(b.tier, b.due, b.dynasty);
    });
    ordered.erase(std::unique(ordered.begin(),
                              ordered.end(),
                              [](const auto& a, const auto& b) { return a.dynasty == b.dynasty; }),
                  ordered.end());
    TickReservations reservations;
    CommandContent ai_content = content;
    ai_content.ai = &rules;
    WorkBudget wu;
    wu.reset(static_cast<std::uint64_t>(rules.budget.quota_wu));
    for (const auto& row : ordered) {
        Agent* agent = registry.find(row.kind);
        if (!agent) {
            continue;
        }
        AiView view(snapshot, row.dynasty, rules, content.marriage);
        DecisionLogWriter log;
        CommandSink sink(snapshot, row.dynasty, ai_content, reservations, tick.emitted, log);
        PassContext context{view, rules, wu, sink, log, 0};
        Knowledge knowledge;
        GoalSet goals;
        Frame frame;
        frame.dynasty = row.dynasty;
        frame.started = snapshot.today();
        agent->perceive(context, knowledge);
        agent->deliberate(context, knowledge, goals);
        const auto result = agent->act(context, goals, frame);
        agent->explain(context, frame);
        cmd::AgentDeliberated completion;
        completion.dynasty = row.dynasty;
        completion.next_due = snapshot.today() + tier_period_days(rules, row.tier);
        completion.ap = row.ap;
        completion.ap_month = row.ap_month;
        completion.issued = sink.issued();
        completion.goals = std::move(goals);
        completion.log.assign(log.entries().begin(), log.entries().end());
        for (auto& entry : completion.log) {
            if (entry.date == kNoDate) {
                entry.date = snapshot.today();
            }
        }
        completion.commit_goal = row.commit_goal;
        completion.commit_object = row.commit_object;
        completion.commit_since = row.commit_since;
        completion.commit_utility = row.commit_utility;
        if (result == StepResult::NeedMoreBudget) {
            completion.outcome = cmd::AgentPassOutcome::Partial;
            completion.frame = frame;
            completion.next_due = snapshot.today() + 1;
        }
        tick.emit({DynastyId{}, std::move(completion)});
    }
}

void queue_command_rejections(const World& world, TickContext& tick) {
    if (!world.ai_enabled()) {
        return;
    }
    std::map<std::pair<DynastyId, std::uint16_t>, std::size_t> ordinals;
    for (const auto& applied : tick.applied_commands) {
        if (applied.source != CommandSource::Internal || !is_ai_managed(world, applied.command.actor)) {
            continue;
        }
        const auto tag = static_cast<std::uint16_t>(type_of(applied.command));
        const auto ordinal = ordinals[{applied.command.actor, tag}]++;
        if (applied.accepted()) {
            continue;
        }
        const auto journal = world.ai_log_of(applied.command.actor);
        std::size_t matching = 0;
        const LogEntry* issued = nullptr;
        for (const auto& entry : journal) {
            if (entry.tag == tag && entry.outcome == Outcome::Issued && entry.reason == 1 &&
                entry.date == applied.date - 1) {
                if (matching++ == ordinal) {
                    issued = &entry;
                    break;
                }
            }
        }
        // A persisted Issued record proves the emission and preserves the goal/object even when
        // several commands with the same tag were issued; accepted predecessors advance the ordinal.
        if (!issued) {
            continue;
        }
        tick.emit({DynastyId{},
                   cmd::AgentCommandRejected{applied.command.actor,
                                             tag,
                                             static_cast<std::uint16_t>(applied.outcome),
                                             issued->goal == 0 ? 0 : issued->object,
                                             issued->goal}});
    }
}
}  // namespace pat::sim::ai::runtime
