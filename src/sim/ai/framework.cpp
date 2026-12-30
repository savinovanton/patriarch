#include "pat/core/assert.hpp"
#include "pat/sim/ai/budget.hpp"
#include "pat/sim/ai/command_sink.hpp"
#include "pat/sim/economy/settlement.hpp"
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
                             std::span<const Reservation> extra,
                             bool resumed,
                             bool has_detail,
                             economy::Kopecks payment,
                             economy::Kopecks reserve) {
    Command command{actor_, std::move(payload)};
    LogEntry entry;
    entry.dynasty = actor_;
    entry.date = world_.today();
    entry.goal = goal;
    entry.object = object;
    const auto tag = type_of(command);
    entry.tag = static_cast<std::uint16_t>(tag);
    const auto& rules = rules_or_default(content_.ai);
    if (!log_.begin_emit(static_cast<std::uint32_t>(rules.budget.emit_wu), has_detail)) {
        return EmitResult::NeedMoreBudget;
    }
    const auto cost = attention_cost(rules.command_costs, tag);
    if (cost > available()) {
        entry.outcome = Outcome::Skipped;
        entry.reason = 2;
        (void)log_.append(entry);
        return EmitResult::NoAp;
    }
    const auto verdict = validate(world_, command, content_, CommandSource::Internal);
    const bool allowed = is_ai_managed(world_, actor_) && verdict.has_value() &&
                         issued_ != std::numeric_limits<std::uint8_t>::max();
    // The domain can have changed between the saved evaluation and today's validation.
    if (!verdict && resumed) {
        entry.outcome = Outcome::Skipped;
        entry.reason = 3;
        (void)log_.append(entry);
        return EmitResult::Stale;
    }
    if (!allowed) {
        ++rejected_;
        entry.outcome = Outcome::Rejected;
        entry.reason = 9;
        (void)log_.append(entry);
        PAT_ASSERT(allowed, "AI emitted a command rejected by shared validation");
        return EmitResult::Rejected;
    }
    // Both goals quote the same treasury before any of the day's orders have reached the ledger.
    const auto floor = std::max(reserve_kop_, reserve);
    const auto left = std::numeric_limits<economy::Kopecks>::max() - committed_kop_;
    if (payment < 0 || reserve < 0 || payment > left || floor > left - payment ||
        ((payment > 0 || reserve > 0) &&
         !economy::can_afford(world_, economy::AccountRef::of(actor_), committed_kop_ + payment + floor))) {
        entry.outcome = Outcome::Skipped;
        entry.reason = 4;
        (void)log_.append(entry);
        return EmitResult::Reserved;
    }
    std::vector<Reservation> needed(extra.begin(), extra.end());
    const auto reserve_province = [&](ProvinceId province) {
        if (province.valid()) {
            needed.push_back({ObjKind::Province, province.value()});
        }
    };
    const auto reserve_army = [&](army::ArmyId army) {
        if (army != 0) {
            needed.push_back({ObjKind::Army, army});
        }
    };
    std::visit(
        [&](const auto& c) {
            using C = std::decay_t<decltype(c)>;
            if constexpr (requires { c.province; }) {
                reserve_province(c.province);
            }
            if constexpr (std::same_as<C, cmd::OrderMove>) {
                reserve_province(c.target);
            }
            if constexpr (std::same_as<C, cmd::OrderMove> || std::same_as<C, cmd::OrderSiege> ||
                          std::same_as<C, cmd::AssignToFront> || std::same_as<C, cmd::RecallFromFront> ||
                          std::same_as<C, cmd::DisbandArmy> || std::same_as<C, cmd::AssignCommander> ||
                          std::same_as<C, cmd::SplitArmy>) {
                reserve_army(c.army);
            }
            if constexpr (std::same_as<C, cmd::MergeArmies>) {
                reserve_army(c.into);
                reserve_army(c.from);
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
            if constexpr (std::same_as<C, cmd::StartPlot>) {
                needed.push_back({ObjKind::Person, c.organizer_char.value()});
            }
            if constexpr (std::same_as<C, cmd::JoinPlot>) {
                needed.push_back({ObjKind::Plot, c.plot});
            }
            if constexpr (std::same_as<C, cmd::SetHeir>) {
                needed.push_back({ObjKind::Person, c.heir.value()});
            }
            if constexpr (std::same_as<C, cmd::PetitionForOffice>) {
                needed.push_back({ObjKind::Person, c.candidate.value()});
                needed.push_back({ObjKind::Vacancy, c.vacancy});
            }
            if constexpr (std::same_as<C, cmd::AssignOffice>) {
                needed.push_back({ObjKind::Vacancy, (static_cast<std::uint64_t>(c.type) << 32) | c.locus});
            }
        },
        command.payload);
    std::ranges::sort(
        needed, {}, [](const Reservation& resource) { return std::pair{resource.kind, resource.id}; });
    needed.erase(std::unique(needed.begin(), needed.end()), needed.end());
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
    spent_ += cost;
    committed_kop_ += payment;
    reserve_kop_ = floor;
    entry.ap = static_cast<std::uint8_t>(cost);
    entry.outcome = Outcome::Issued;
    entry.reason = 1;
    (void)log_.append(entry);
    return EmitResult::Issued;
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
