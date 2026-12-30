#include "pat/sim/army/front.hpp"

#include "pat/core/assert.hpp"
#include "pat/sim/calendar.hpp"
#include "pat/sim/court/servant_market.hpp"
#include "pat/sim/crisis/agenda.hpp"
#include "pat/sim/crisis/suspicion.hpp"
#include "pat/sim/economy/money.hpp"
#include "pat/sim/simulation.hpp"

#include <algorithm>
#include <limits>
#include <memory>
#include <utility>
#include <variant>
#include <vector>

#include "attrition_internal.hpp"
#include "battle_internal.hpp"
#include "front_internal.hpp"
#include "movement.hpp"
#include "upkeep_internal.hpp"

namespace pat::sim::army {
namespace {
using D = ArmyDenial;
using Step = cmd::FrontStep;
using Reason = cmd::FrontReason;
constexpr StandingReason kFrontService = 450;

Front transition(Front row, FrontState state, Date date) {
    if (row.state != state) {
        row.state = state;
        row.state_since = date;
        row.call_since = state == FrontState::War ? date : kNoDate;
        row.losses_month = 0;
        if (!active_front(row))
            row.band = 0;
    }
    return row;
}

// The agenda and the front both report on the first day. If the emperor has already voted
// this month, use that order instead of deferring its level change by an extra month.
FrontState
next_state(const World& world, const Front& before, const ArmyRules& rules, const TickContext& tick) {
    auto project = crisis::agenda_status(world, crisis::ProjectKind::War);
    if (world.crisis().realm.enabled) {
        for (const auto& order : tick.emitted) {
            if (const auto* ballot = std::get_if<cmd::SetEmperorAgenda>(&order.payload)) {
                for (const auto& slot : ballot->slots)
                    if (slot.project == crisis::ProjectKind::War &&
                        (!project || project->level != slot.level))
                        project = crisis::AgendaStatus{slot.level, 0};
            }
        }
        if (project && project->level >= 1)
            return FrontState::War;
        if (before.state == FrontState::War && project && project->level == 0 &&
            project->months >= rules.front_war_zero_months)
            return FrontState::Truce;
    }
    if (before.state == FrontState::Truce &&
        court_month(tick.date) - court_month(before.state_since) >= rules.front_truce_months)
        return FrontState::Peace;
    return before.state;
}

bool deployed(const Army& unit, const Front& front) {
    return unit.pos_kind == PosKind::OnFront && unit.front == front.front;
}

struct Service {
    FrontContribution row;
    std::uint32_t deployed_size = 0;
    std::int32_t honor = 0;
    bool favor = false;
    bool idle = false;
    bool refusal = false;
};

std::vector<Service> service(const World& world,
                             const Front& front,
                             const ArmyRules& rules,
                             std::span<const Army> units,
                             Date date,
                             const CommandContent& content) {
    std::vector<Service> ledger;
    if (front.state != FrontState::War)
        return ledger;
    const auto limit = static_cast<std::uint64_t>(rules.front_call_min_size);
    std::size_t free = kMaxFrontContributions - world.army().contributions.size();
    for (const auto& row : world.army().contributions) {
        if (row.front == front.front)
            ledger.push_back({row});
    }
    const bool called = front.call_since != kNoDate;
    const bool overdue = called && date - front.call_since >= rules.front_call_grace_days && content.crisis &&
                         world.crisis().realm.enabled;
    for (const auto& unit : units) {
        if (unit.owner_kind != OwnerKind::Dynasty || unit.pos_kind == PosKind::None)
            continue;
        const bool sent = deployed(unit, front);
        if (!sent) {
            if (!overdue)
                continue;
            Denials unavailable;
            front::check_contingent(world, rules, unit, date + 1, unavailable);
            if (!unavailable.empty())
                continue;
        }
        auto at = std::ranges::lower_bound(
            ledger, unit.owner, {}, [](const Service& item) { return item.row.dynasty; });
        if (at == ledger.end() || at->row.dynasty != unit.owner) {
            if (!free)
                continue;
            --free;
            Service item;
            item.row.front = front.front;
            item.row.dynasty = unit.owner;
            item.row.since = date;
            at = ledger.insert(at, item);
        }
        if (sent) {
            at->deployed_size += static_cast<std::uint32_t>(unit.size());
            const auto losses = army_size(front_loss(rules, front, unit));
            at->row.losses = static_cast<std::uint32_t>(
                std::min<std::uint64_t>(std::numeric_limits<std::uint32_t>::max(), at->row.losses + losses));
        } else {
            at->idle = true;
        }
    }
    for (auto& item : ledger) {
        auto& row = item.row;
        if (events_for(date).new_quarter)
            row.call_flags = 0;
        if (item.deployed_size >= limit) {
            const auto score = std::int64_t{row.points_x100} +
                               economy::mul_permille(item.deployed_size, rules.front_service_pm);
            item.honor =
                static_cast<std::int32_t>(std::min<std::int64_t>(rules.front_honor_cap, score / 100));
            row.points_x100 = static_cast<std::int32_t>(
                std::min<std::int64_t>(std::numeric_limits<std::int32_t>::max(), score - item.honor * 100));
            item.favor = called && content.court;
        } else if (item.deployed_size == 0 && item.idle && !(row.call_flags & kCallSuspicionCharged) &&
                   rules.front_call_suspicion_x100 > 0) {
            item.refusal = true;
            row.call_flags |= kCallSuspicionCharged;
        }
    }
    return ledger;
}

void emit_service(const World& world,
                  TickContext& tick,
                  const Front& front,
                  const ArmyRules& rules,
                  std::span<const Army> units,
                  const FrontMonth& outcome) {
    for (const auto& item : service(world, front, rules, units, tick.date, *tick.content)) {
        const auto house = item.row.dynasty;
        if (item.honor)
            tick.emit({{}, cmd::AdjustHonorWithReason{house, item.honor, kFrontService}});
        if (item.favor)
            tick.emit({{}, cmd::AdjustFavor{house, 100, 0, kFrontService, 0}});
        if (item.refusal)
            tick.emit(crisis::change_suspicion(
                house, rules.front_call_suspicion_x100, crisis::SuspicionReason::Front));
    }
    if (outcome.next.pressure_x100 >= front.pressure_x100)
        return;
    for (const auto& unit : units) {
        if (deployed(unit, front) && unit.commander.valid() && world.is_alive(unit.commander)) {
            const auto house = world.characters().dynasty[unit.commander.index()];
            if (world.exists(house))
                tick.emit({{}, cmd::AdjustHonorWithReason{house, 1, kFrontService}});
        }
    }
}

void recall_all(TickContext& tick, const Front& front, std::span<const Army> units) {
    for (const auto& unit : units) {
        if (deployed(unit, front))
            tick.emit({{}, cmd::RecallFromFront{unit.id, cmd::FrontRecall::Peace}});
    }
}

// A scripted armistice can arrive between two monthly calculations.
class FrontReturnSystem final : public System {
public:
    std::string_view name() const override { return "army.front.return"; }
    Cadence cadence() const override { return Cadence::Daily; }
    void run(World& world, TickContext& tick) override {
        if (!world.army_enabled() || !tick.content || tick.events.new_month ||
            tick.front_state_changes.empty())
            return;
        const auto* front = world.find_front(kNorthFront);
        if (!front || front->state == FrontState::War)
            return;
        recall_all(tick,
                   *front,
                   front::projected_forces(world,
                                           movement::rules_of(*tick.content),
                                           tick.content->army_routes,
                                           tick.emitted,
                                           tick.date + 1)
                       .units);
    }
};

class FrontSystem final : public System {
public:
    std::string_view name() const override { return "army.front"; }
    Cadence cadence() const override { return Cadence::Monthly; }
    void run(World& world, TickContext& tick) override {
        if (!world.army_enabled() || !tick.content || world.army().meta.last_front == tick.date)
            return;
        const auto* before = world.find_front(kNorthFront);
        if (!before)
            return;
        const auto& rules = movement::rules_of(*tick.content);
        const auto projection =
            front::projected_forces(world, rules, tick.content->army_routes, tick.emitted, tick.date + 1);
        const auto& units = projection.units;
        const auto state = next_state(world, *before, rules, tick);
        const auto front = transition(*before, state, tick.date + 1);
        if (before->state != state)
            tick.emit({{}, cmd::SetFrontState{kNorthFront, Step::State, state, Reason::Project}});
        if (state != FrontState::War)
            recall_all(tick, front, units);
        const auto forces = front::contingent(world, front, units);
        const auto roll = active_front(front) ? world.rng().stream("army.front").next_u64() : 0;
        const auto outcome = front_month(rules, front, forces, roll);
        const auto& month = outcome.next;
        tick.emit({{},
                   cmd::SetFrontState{kNorthFront,
                                      Step::Monthly,
                                      state,
                                      Reason::Threshold,
                                      month.pressure_x100,
                                      month.enemy_x100,
                                      month.fatigue_x100,
                                      month.losses_month,
                                      outcome.crossed}});
        if (state == FrontState::War)
            emit_service(world, tick, front, rules, units, outcome);
        if (world.crisis().realm.enabled) {
            tick.emit({{}, cmd::SetRealmInput{1, 1, month.fatigue_x100}});
            tick.emit({{}, cmd::SetRealmInput{3, 1, month.pressure_x100}});
            const std::uint8_t slot = state == FrontState::War ? 5 : 6;
            tick.emit({{}, cmd::SetRealmInput{slot, 1, crisis::kRealmAtWar}});
        }
    }
};

bool valid_month(const World& world,
                 const Front& front,
                 const ArmyRules& rules,
                 const cmd::SetFrontState& order) {
    const auto date = world.today() - 1;
    if (date.day() != 1 ||
        (world.army().meta.last_front != kNoDate && date <= world.army().meta.last_front) ||
        front.state != order.state || order.reason != Reason::Threshold)
        return false;
    const auto forces = front::contingent(world, front, world.army().armies);
    const auto expected = front_month(rules, front, forces, 0);
    const auto band = front_band(rules, front, order.pressure);
    return order.enemy == expected.next.enemy_x100 && order.losses == expected.next.losses_month &&
           order.fatigue == expected.next.fatigue_x100 &&
           possible_front_pressure(rules, front, expected, order.pressure) &&
           order.crossed == (band != front.band ? band : 0);
}

Army after_month(const ArmyRules& rules,
                 const Front& before,
                 const Army& unit,
                 const cmd::SetFrontState& receipt) {
    if (before.state != FrontState::War || !deployed(unit, before))
        return unit;
    auto next = attrition::after_losses(rules, unit, front_loss(rules, before, unit));
    if (receipt.pressure < before.pressure_x100)
        next.experience = static_cast<std::uint8_t>(std::min<int>(kMaxQuality, next.experience + 1));
    return next;
}

void apply_month(World& world,
                 const Front& front,
                 const cmd::SetFrontState& order,
                 const CommandContent& content,
                 UnitJournal journal) {
    const auto date = world.today() - 1;
    const auto& rules = movement::rules_of(content);
    if (front.state == FrontState::War) {
        // Preserve the month's cohort while removing formations that drop below minimum size.
        const auto units = world.army().armies;
        for (const auto& item : service(world, front, rules, units, date, content))
            PAT_VERIFY(world.set_front_contribution(item.row));
        for (const auto& unit : units) {
            if (!deployed(unit, front))
                continue;
            const auto next = after_month(rules, front, unit, order);
            if (next.pos_kind == PosKind::None)
                apply_command(
                    world, cmd::DisbandArmy{unit.id, cmd::ArmyDisbandReason::Dissolved}, content, journal);
            else if (next.comp != unit.comp || next.experience != unit.experience)
                PAT_VERIFY(world.update_army(next));
        }
    }
    PAT_VERIFY(world.set_army_monthly_dates(kNoDate, date));
}

}  // namespace

Front project_front_order(Front front, const cmd::SetFrontState& order, const ArmyRules& rules, Date date) {
    if (order.kind == Step::State)
        return transition(front, order.state, date);
    if (order.kind == Step::Monthly)
        front.losses_month = order.losses;
    front.band = front_band(rules, front, order.pressure);
    front.pressure_x100 = order.pressure;
    front.enemy_x100 = order.enemy;
    front.fatigue_x100 = order.fatigue;
    return front;
}

std::vector<FrontForce>
front::contingent(const World& world, const Front& front, std::span<const Army> units) {
    std::vector<FrontForce> result;
    if (front.state == FrontState::War) {
        for (const auto& unit : units) {
            if (deployed(unit, front))
                result.push_back({&unit, battle::commander_martial(world, unit.commander)});
        }
    }
    return result;
}

front::Projection front::projected_forces(const World& world,
                                          const ArmyRules& rules,
                                          const Routes* routes,
                                          std::span<const Command> pending,
                                          Date date) {
    const auto* opening = world.find_front(kNorthFront);
    if (!opening)
        return {};
    // Daily receipts precede army.front. Stop their projection at the first issued
    // monthly receipt so later contingent orders cannot change its casualty cohort.
    std::size_t prefix_size = 0;
    for (const auto& command : pending) {
        const auto* receipt = std::get_if<cmd::SetFrontState>(&command.payload);
        if (receipt && receipt->front == kNorthFront && receipt->kind == Step::Monthly)
            break;
        ++prefix_size;
    }
    const auto prefix = pending.first(prefix_size);
    Projection result{*opening, attrition::project_units(world, rules, routes, prefix)};
    const auto find = [&](ArmyId id) -> Army* {
        auto at = std::ranges::lower_bound(result.units, id, {}, &Army::id);
        return at != result.units.end() && at->id == id && at->pos_kind != PosKind::None ? &*at : nullptr;
    };
    bool after_monthly = false;
    for (const auto& command : pending) {
        if (const auto* send = std::get_if<cmd::AssignToFront>(&command.payload)) {
            if (auto* unit = find(send->army);
                unit && check_front_assignment(world, rules, command.actor, *send).empty())
                deploy(*unit, *send);
        } else if (const auto* recall = std::get_if<cmd::RecallFromFront>(&command.payload)) {
            if (auto* unit = find(recall->army); unit && unit->pos_kind == PosKind::OnFront)
                bring_home(*unit, rules, date);
        } else if (const auto* receipt = std::get_if<cmd::SetFrontState>(&command.payload)) {
            if (receipt->front != result.row.front)
                continue;
            if (receipt->kind == Step::Monthly) {
                for (auto& unit : result.units)
                    unit = after_month(rules, result.row, unit, *receipt);
                after_monthly = true;
            }
            result.row = project_front_order(result.row, *receipt, rules, date);
        } else if (after_monthly) {
            if (const auto* disband = std::get_if<cmd::DisbandArmy>(&command.payload)) {
                if (auto* unit = find(disband->army))
                    unit->pos_kind = PosKind::None;
            } else if (const auto* batch = std::get_if<cmd::ApplyArmyAttrition>(&command.payload)) {
                for (const auto& entry : batch->entries)
                    if (auto* unit = find(entry.army))
                        *unit = attrition::aftermath(rules, *unit, entry);
            }
        }
    }
    return result;
}

core::Result<void, CommandError> validate_command(const World& world,
                                                  DynastyId actor,
                                                  const cmd::SetFrontState& order,
                                                  const CommandContent& content) {
    if (actor.valid())
        return verdict({{D::NotSystem}});
    if (!world.army_enabled())
        return verdict({{D::ArmyOff}});
    const auto* front = world.find_front(order.front);
    const auto points = [](std::int32_t value) { return value >= 0 && value <= kMaxMoraleX100; };
    if (order.front != kNorthFront || !front || order.state < FrontState::Peace ||
        order.state > FrontState::Truce || order.reason < Reason::Project ||
        order.reason > Reason::Threshold || !points(order.pressure) || !points(order.enemy) ||
        !points(order.fatigue))
        return verdict({{D::BadArgument}});
    bool valid = false;
    switch (order.kind) {
        case Step::State:
            valid = order.state != front->state && !order.pressure && !order.enemy && !order.fatigue &&
                    !order.losses && !order.crossed;
            break;
        case Step::Monthly:
            valid = valid_month(world, *front, movement::rules_of(content), order);
            break;
        case Step::Adjust:
            valid = order.state == front->state && order.reason == Reason::Event && !order.losses &&
                    !order.crossed;
            break;
    }
    return valid ? core::Result<void, CommandError>::ok() : verdict({{D::BadArgument}});
}

void apply_command(World& world,
                   const cmd::SetFrontState& order,
                   const CommandContent& content,
                   UnitJournal journal) {
    auto front = *world.find_front(order.front);
    if (order.kind == Step::State) {
        // Suspicion already charged in an earlier war must not carry over to a new call.
        for (auto row : world.army().contributions) {
            if (row.front == order.front && row.call_flags) {
                row.call_flags = 0;
                PAT_VERIFY(world.set_front_contribution(row));
            }
        }
    } else if (order.kind == Step::Monthly) {
        apply_month(world, front, order, content, journal);
    }
    PAT_VERIFY(
        world.set_front(project_front_order(front, order, movement::rules_of(content), world.today())));
}

void install_army_front_system(Simulation& simulation) {
    simulation.add_system(std::make_unique<FrontReturnSystem>());
    simulation.add_system(std::make_unique<FrontSystem>());
}
}  // namespace pat::sim::army
