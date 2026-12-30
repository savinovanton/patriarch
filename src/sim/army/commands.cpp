#include "pat/sim/army/commands.hpp"

#include "pat/core/assert.hpp"
#include "pat/sim/army/front.hpp"
#include "pat/sim/army/text.hpp"
#include "pat/sim/command_changes.hpp"
#include "pat/sim/court/office_effects.hpp"
#include "pat/sim/court_rules.hpp"
#include "pat/sim/economy/mood.hpp"
#include "pat/sim/economy/settlement.hpp"
#include "pat/sim/marriage_check.hpp"
#include "pat/sim/simulation.hpp"

#include <algorithm>
#include <limits>
#include <type_traits>

#include "front_internal.hpp"
#include "movement.hpp"

namespace pat::sim::army {
namespace {
using D = ArmyDenial;
class MusterSystem final : public System {
public:
    std::string_view name() const override { return "army.muster"; }
    Cadence cadence() const override { return Cadence::Daily; }
    void run(World& world, TickContext& context) override {
        if (!world.army_enabled())
            return;
        for (const auto& row : world.army().armies) {
            if (row.expired(world.today())) {
                context.emit({{}, cmd::DisbandArmy{row.id, cmd::ArmyDisbandReason::Expired}});
                continue;
            }
            if (row.ready_on == kNoDate || row.ready_on > world.today())
                continue;
            const auto finish = [&](cmd::ArmyStepKind kind) {
                context.emit({{}, cmd::StepArmy{row.id, kind, {}, kNoDate, row.supply_x100}});
            };
            if (row.flags & kArmyTraining)
                finish(cmd::ArmyStepKind::Ready);
            if (row.flags & kArmyResting)
                finish(cmd::ArmyStepKind::RestEnd);
        }
    }
};
void add(Denials& out, D code, std::int64_t a = 0, std::int64_t b = 0) {
    out.push_back({code, a, b});
}
Denials sorted(Denials out) {
    std::ranges::sort(
        out, [](const Denial& a, const Denial& b) { return a.code != b.code ? a.code < b.code : a.a < b.a; });
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}
void append(Denials& out, const Denials& more) {
    out.insert(out.end(), more.begin(), more.end());
}
economy::AccountRef account(Owner owner) {
    return owner.kind == OwnerKind::Crown ? economy::AccountRef::crown()
                                          : economy::AccountRef::of(owner.dynasty);
}
bool available(const World& world, Denials& out) {
    if (!world.dynasty_mode() || !world.army_enabled() || !world.economy_present()) {
        add(out, D::ArmyOff);
        return false;
    }
    return true;
}
const Army* owned(const World& world, DynastyId actor, ArmyId id, Denials& out) {
    const Army* row = world.find_army(id);
    if (!row) {
        add(out, D::UnknownArmy);
        return nullptr;
    }
    if (row->owner_kind == OwnerKind::Rebels && actor.valid())
        add(out, D::RebelsNotOrderable);
    if (actor.valid() && (row->owner_kind != OwnerKind::Dynasty || row->owner != actor))
        add(out, D::NotOwner);
    return row;
}
bool leads_siege(const World& world, ArmyId id) {
    return std::ranges::any_of(world.army().sieges, [id](const Siege& s) { return s.lead_army == id; });
}
void readiness(const World& world, const Army& row, Denials& out) {
    if (row.flags & kArmyTraining)
        add(out, D::Training, std::max(0, row.ready_on - world.today()));
    if (row.flags & kArmyResting)
        add(out, D::Resting, std::max(0, row.ready_on - world.today()));
    if (row.flags & kArmyUnreliable)
        add(out, D::Unreliable);
}
void idle(const World& world, const Army& row, Denials& out) {
    readiness(world, row, out);
    if (row.pos_kind != PosKind::InProvince || world.find_army_orders(row.id) || leads_siege(world, row.id))
        add(out, D::NotIdle);
}
}  // namespace

void check_capacity(
    const World& world, const ArmyRules& rules, Owner owner, Denials& out, std::size_t reserved) {
    if (world.army().armies.size() + reserved >= static_cast<std::size_t>(rules.limits_world))
        add(out, D::WorldArmyLimit, rules.limits_world);
    const auto limit = owner.kind == OwnerKind::Crown    ? rules.limits_crown
                       : owner.kind == OwnerKind::Rebels ? rules.limits_rebels
                                                         : rules.limits_dynasty;
    if (world.army_count(owner) + reserved >= static_cast<std::size_t>(limit))
        add(out, owner.kind == OwnerKind::Rebels ? D::InsurgentLimit : D::OwnerArmyLimit, limit);
    if (reserved >= std::numeric_limits<ArmyId>::max() - world.army().meta.next_army_id)
        add(out, D::TableFull);
}

std::uint64_t minimum_army_size(const ArmyRules& rules, ArmyTag tag) {
    if (tag == ArmyTag::Insurgents)
        return static_cast<std::uint64_t>(rules.limits_min_rebels);
    return static_cast<std::uint64_t>(tag == ArmyTag::Levy ? rules.levy_min_size : rules.limits_min_size);
}

namespace movement {
const ArmyRules& rules_of(const CommandContent& content) {
    return rules_or_defaults(content.army);
}

Denials check_actor(const World& world, DynastyId actor, ArmyId id, bool issuing_assault) {
    Denials out;
    if (!available(world, out))
        return out;
    if (const auto* row = owned(world, actor, id, out)) {
        readiness(world, *row, out);
        if (row->pos_kind == PosKind::OnFront || (!issuing_assault && leads_siege(world, id)) ||
            (row->pos_kind == PosKind::InProvince &&
             std::ranges::binary_search(world.army_index().contested, row->province))) {
            add(out, D::NotIdle);
        }
    }
    return sorted(std::move(out));
}
}  // namespace movement
using movement::rules_of;

RaisePlan plan_raise(const World& world, const ArmyRules& rules, const cmd::RaiseArmy& command) {
    RaisePlan plan;
    plan.province = command.province;
    plan.comp = command.comp;
    if (command.tag == ArmyTag::Levy) {
        plan.comp = {};
        plan.province = {};
        if (!world.economy_present() || !world.exists(command.dynasty))
            return plan;
        auto provinces = world.provinces_of(command.dynasty);
        std::vector<ProvinceId> ordered(provinces.begin(), provinces.end());
        std::ranges::sort(ordered);
        std::uint64_t size = 0;
        std::uint32_t largest = 0;
        for (const ProvinceId p : ordered) {
            const auto* fortress = world.find_fortress(p);
            if (fortress && fortress->levy_cooldown_until > world.today())
                continue;
            const auto nobles = world.economy().groups.size[p.index() * economy::kGroupCount +
                                                            economy::index_of(economy::Group::Nobility)];
            const auto count = static_cast<std::uint64_t>(nobles) * rules.levy_share / 1000;
            if (count == 0)
                continue;
            plan.levy_sources.push_back(p);
            size += count * rules.levy_retainers;
            if (!plan.province.valid() || nobles > largest) {
                largest = nobles;
                plan.province = p;
            }
        }
        // Four u32 input counts are accepted by the wire. Keep an oversized plan representable so
        // check_raise reports SizeTooLarge, without truncating it into a valid army.
        const auto cavalry = size * rules.levy_cavalry_pm / 1000;
        plan.comp[1] = static_cast<std::uint32_t>(
            std::min<std::uint64_t>(cavalry, std::numeric_limits<std::uint32_t>::max()));
        plan.comp[3] = static_cast<std::uint32_t>(
            std::min<std::uint64_t>(size - cavalry, std::numeric_limits<std::uint32_t>::max()));
        return plan;
    }
    const auto size = army_size(plan.comp);
    for (std::size_t k = 0; k < kBranchCount; ++k) {
        plan.equipment_kop += static_cast<std::int64_t>(plan.comp[k]) * rules.branches[k].equip_kop;
        if (plan.comp[k] != 0 &&
            static_cast<std::uint64_t>(plan.comp[k]) * 1000 >= size * rules.muster_train_share_pm)
            plan.training_days = std::max(plan.training_days, rules.branches[k].train_days);
    }
    return plan;
}

Denials check_commander(const World& world,
                        const ArmyRules& rules,
                        const CourtRules* court,
                        Owner owner,
                        CharacterId person,
                        ArmyId except,
                        ArmyTag tag) {
    Denials out;
    if (!person.valid())
        return out;
    if (!world.exists(person)) {
        add(out, D::CommanderUnknown);
        return out;
    }
    const auto i = person.index();
    const auto* status = world.family_status(person);
    const auto* disgrace = world.court_disgrace(person);
    if (!world.is_alive(person) || world.is_tonsured(person) || world.commander_recovering(person) ||
        age_years(world.characters().birth_date[i], world.today()) < rules.muster_commander_age ||
        world.characters().skills[i][static_cast<std::size_t>(Skill::Martial)] <
            core::Fixed32::from_int(rules.muster_commander_martial) ||
        (status && (status->flags & family::kPersonDisowned)) ||
        (disgrace && disgrace->until > world.today()) ||
        (owner.kind == OwnerKind::Dynasty && world.characters().dynasty[i] != owner.dynasty))
        add(out, D::CommanderInvalid);
    for (const auto& army : world.army().armies)
        if (army.id != except && army.commander == person)
            add(out, D::CommanderBusy);
    if (owner.kind == OwnerKind::Crown) {
        bool military = false;
        for (const auto id : world.court_offices_of(person)) {
            const auto* office = world.find_court_office(id);
            const auto* def = court ? court->find_office(office->type) : nullptr;
            if (def && court::active_office(world, *def, *office) &&
                (def->id == "guards_colonel" ||
                 (tag != ArmyTag::Guard && (def->id == "general" || def->id == "fortress_commandant"))))
                military = true;
        }
        if (!military)
            add(out, D::CommanderNotOffice);
    }
    return sorted(std::move(out));
}

Denials check_raise(const World& world,
                    const ArmyRules& rules,
                    const CourtRules* court,
                    DynastyId actor,
                    const cmd::RaiseArmy& command) {
    Denials out;
    if (!available(world, out))
        return out;
    const Owner owner{command.owner_kind, command.dynasty};
    const bool dynasty = owner.kind == OwnerKind::Dynasty && world.exists(owner.dynasty);
    const bool crown = owner.kind == OwnerKind::Crown && !owner.dynasty.valid();
    if (!dynasty && !crown)
        add(out, D::BadArgument);
    if (command.flags & ~cmd::kRaiseArmyFree)
        add(out, D::BadArgument);
    if (actor.valid() && (!dynasty || owner.dynasty != actor))
        add(out, D::NotOwner);
    if (actor.valid() && (command.flags & cmd::kRaiseArmyFree))
        add(out, D::NotSystem);
    if ((command.tag != ArmyTag::Regular && command.tag != ArmyTag::Levy && command.tag != ArmyTag::Guard) ||
        (command.tag == ArmyTag::Levy && !dynasty) ||
        (command.tag == ArmyTag::Guard && (!crown || actor.valid())))
        add(out, D::TagNotAllowed);
    check_capacity(world, rules, owner, out);
    const auto plan = plan_raise(world, rules, command);
    const auto size = army_size(plan.comp);
    if (size == 0)
        add(out, D::EmptyArmy);
    if (size < minimum_army_size(rules, command.tag))
        add(out,
            command.tag == ArmyTag::Levy ? D::LevyNoNobles : D::SizeTooSmall,
            minimum_army_size(rules, command.tag),
            size);
    if (size > static_cast<std::uint64_t>(rules.limits_max_size))
        add(out, D::SizeTooLarge, rules.limits_max_size);
    if (command.tag == ArmyTag::Levy) {
        if (!world.can_reserve_fortresses(plan.levy_sources))
            add(out, D::TableFull);
        if (plan.levy_sources.empty() && dynasty) {
            for (auto p : world.provinces_of(owner.dynasty)) {
                const auto* f = world.find_fortress(p);
                if (f && f->levy_cooldown_until > world.today())
                    add(out, D::LevyCooldown, f->levy_cooldown_until - world.today());
            }
        }
        if (!is_sane_date(world.today() + std::max(rules.levy_days, rules.levy_cooldown_days)))
            add(out, D::BadArgument);
    } else {
        if (!world.exists(command.province))
            add(out, D::UnknownProvince);
        else {
            const auto p = command.province.index();
            const bool own = dynasty ? world.provinces().owner[p] == owner.dynasty
                                     : crown && world.economy().provinces.owner_kind[p] ==
                                                    static_cast<std::uint8_t>(economy::OwnerKind::Crown);
            if (!own)
                add(out, D::NotOwnProvince);
            if (command.tag == ArmyTag::Guard && command.province != world.army().meta.capital)
                add(out, D::NotOwnProvince);
        }
        if (!(command.flags & cmd::kRaiseArmyFree)) {
            if (size > world.manpower(owner))
                add(out, D::NoManpower, size, world.manpower(owner));
            const auto payer = account(owner);
            if (!economy::can_afford(world, payer, plan.equipment_kop) ||
                world.preview_money_posting(payer, economy::LedgerCode::ArmyUpkeep, -plan.equipment_kop) !=
                    -plan.equipment_kop)
                add(out, D::CannotAfford);
        }
        if (!is_sane_date(world.today() + plan.training_days))
            add(out, D::BadArgument);
    }
    append(out, check_commander(world, rules, court, owner, command.commander, 0, command.tag));
    return sorted(std::move(out));
}

Denials
check_disband(const World& world, const ArmyRules&, DynastyId actor, const cmd::DisbandArmy& command) {
    Denials out;
    if (!available(world, out))
        return out;
    const auto* row = owned(world, actor, command.army, out);
    if (command.reason < cmd::ArmyDisbandReason::Owner || command.reason > cmd::ArmyDisbandReason::Event)
        add(out, D::BadArgument);
    if (actor.valid() && command.reason != cmd::ArmyDisbandReason::Owner)
        add(out, D::NotSystem);
    if (row) {
        if (leads_siege(world, row->id) && command.reason != cmd::ArmyDisbandReason::Expired)
            add(out, D::NotIdle);
        if (command.reason == cmd::ArmyDisbandReason::Expired &&
            (row->tag != ArmyTag::Levy || row->levy_until > world.today()))
            add(out, D::BadArgument);
        if ((row->tag == ArmyTag::Regular || row->tag == ArmyTag::Guard) &&
            command.reason != cmd::ArmyDisbandReason::Defeated &&
            command.reason != cmd::ArmyDisbandReason::Dissolved &&
            row->size() > std::numeric_limits<std::uint32_t>::max() - world.manpower(row->side()))
            add(out, D::BadArgument);
    }
    return sorted(std::move(out));
}
Denials
check_merge(const World& world, const ArmyRules& rules, DynastyId actor, const cmd::MergeArmies& command) {
    Denials out;
    if (!available(world, out))
        return out;
    const auto* a = owned(world, actor, command.into, out);
    const auto* b = owned(world, actor, command.from, out);
    if (a)
        idle(world, *a, out);
    if (b)
        idle(world, *b, out);
    if (a && b) {
        if (a->id == b->id || a->tag != b->tag)
            add(out, D::BadArgument);
        if (a->side() != b->side())
            add(out, D::DifferentOwner);
        if (a->province != b->province)
            add(out, D::DifferentProvince);
        if (a->size() + b->size() > static_cast<std::uint64_t>(rules.limits_max_size))
            add(out, D::SizeTooLarge);
        // The levy term must never be extended by recombining older and newer levies.
        if (a->tag == ArmyTag::Levy && std::min(a->levy_until, b->levy_until) < a->raised_on)
            add(out, D::BadArgument);
    }
    return sorted(std::move(out));
}
Denials check_split(const World& world,
                    const ArmyRules& rules,
                    const CourtRules* court,
                    DynastyId actor,
                    const cmd::SplitArmy& command) {
    Denials out;
    if (!available(world, out))
        return out;
    const auto* row = owned(world, actor, command.army, out);
    if (!row)
        return sorted(std::move(out));
    idle(world, *row, out);
    check_capacity(world, rules, row->side(), out);
    const auto size = army_size(command.comp);
    if (size == 0)
        add(out, D::EmptyArmy);
    if (size < minimum_army_size(rules, row->tag) || size > row->size() ||
        row->size() - std::min(size, row->size()) < minimum_army_size(rules, row->tag))
        add(out, D::SizeTooSmall);
    for (std::size_t k = 0; k < kBranchCount; ++k)
        if (command.comp[k] > row->comp[k])
            add(out, D::BadArgument);
    append(out, check_commander(world, rules, court, row->side(), command.commander, 0, row->tag));
    return sorted(std::move(out));
}
Denials check_assign(const World& world,
                     const ArmyRules& rules,
                     const CourtRules* court,
                     DynastyId actor,
                     const cmd::AssignCommander& command) {
    Denials out;
    if (!available(world, out))
        return out;
    const auto* row = owned(world, actor, command.army, out);
    if (row)
        append(out, check_commander(world, rules, court, row->side(), command.character, row->id, row->tag));
    return sorted(std::move(out));
}
core::Result<void, CommandError> verdict(const Denials& out) {
    using R = core::Result<void, CommandError>;
    if (out.empty())
        return R::ok();
    const auto code = out.front().code;
    auto reason = Rejection::InvalidState;
    switch (code) {
        case D::UnknownArmy:
        case D::UnknownProvince:
        case D::CommanderUnknown:
            reason = Rejection::UnknownEntity;
            break;
        case D::NotOwner:
        case D::NotSystem:
        case D::DifferentOwner:
        case D::RebelsNotOrderable:
            reason = Rejection::NotAuthorized;
            break;
        case D::SizeTooSmall:
        case D::SizeTooLarge:
        case D::EmptyArmy:
        case D::BadArgument:
            reason = Rejection::InvalidArgument;
            break;
        default:
            break;
    }
    return R::err({reason,
                   code == D::CannotAfford ? "cannot afford army equipment"
                                           : denial_key(static_cast<std::uint8_t>(code)).data(),
                   static_cast<std::uint16_t>(code)});
}
void front::check_contingent(
    const World& world, const ArmyRules& rules, const Army& row, Date date, Denials& out) {
    if (row.owner_kind == OwnerKind::Rebels)
        add(out, D::RebelsNotOrderable);
    if (row.pos_kind == PosKind::OnFront)
        add(out, D::AlreadyOnFront);
    else {
        idle(world, row, out);
        if (row.expired(date) || std::ranges::binary_search(world.army_index().contested, row.province))
            add(out, D::NotIdle);
    }
    if (row.size() < static_cast<std::uint64_t>(rules.front_call_min_size))
        add(out, D::FrontMinSize, rules.front_call_min_size, static_cast<std::int64_t>(row.size()));
    if (row.owner_kind == OwnerKind::Dynasty && !world.find_front_contribution(kNorthFront, row.owner) &&
        world.army().contributions.size() >= kMaxFrontContributions)
        add(out, D::TableFull);
}

void front::deploy(Army& row, const cmd::AssignToFront& c) {
    row.pos_kind = PosKind::OnFront;
    row.front = c.front;
}

void front::bring_home(Army& row, const ArmyRules& rules, Date date) {
    row.pos_kind = PosKind::InProvince;
    row.province = row.home;
    row.front = 0;
    const auto days = rules.front_return_days;
    if (days) {
        row.flags |= kArmyResting;
        row.ready_on = date + days;
    }
}

Denials check_front_assignment(const World& world,
                               const ArmyRules& rules,
                               DynastyId actor,
                               const cmd::AssignToFront& order) {
    Denials out;
    if (!available(world, out))
        return out;
    const auto* front = world.find_front(order.front);
    if (order.front != kNorthFront || !front || front->state != FrontState::War)
        add(out, D::FrontNotWar);
    if (const auto* row = owned(world, actor, order.army, out))
        front::check_contingent(world, rules, *row, world.today(), out);
    return sorted(std::move(out));
}

Denials check_front_recall(const World& world,
                           const ArmyRules& rules,
                           DynastyId actor,
                           const cmd::RecallFromFront& order) {
    Denials out;
    if (order.reason == cmd::FrontRecall::Peace && actor.valid())
        return {{D::NotSystem}};
    if (!available(world, out))
        return out;
    if (order.reason != cmd::FrontRecall::Owner && order.reason != cmd::FrontRecall::Peace)
        add(out, D::BadArgument);
    if (const auto* row = owned(world, actor, order.army, out)) {
        if (row->pos_kind != PosKind::OnFront || row->front != kNorthFront)
            add(out, D::NotOnFront);
        else if (order.reason == cmd::FrontRecall::Peace) {
            const auto* front = world.find_front(row->front);
            if (!front || front->state == FrontState::War)
                add(out, D::BadArgument);
        }
        if (!is_sane_date(world.today() + rules.front_return_days))
            add(out, D::BadArgument);
    }
    return sorted(std::move(out));
}

bool requires_internal(const Command& command) {
    return std::visit(
        [&](const auto& payload) {
            using T = std::decay_t<decltype(payload)>;
            if constexpr (ArmyCommand<T>)
                return !command.actor.valid();
            else
                return false;
        },
        command.payload);
}
#define PAT_ARMY_VALIDATE(T, expression)                                                                     \
    core::Result<void, CommandError> validate_command(                                                       \
        const World& world, DynastyId actor, const cmd::T& c, const CommandContent& content) {               \
        return verdict(expression);                                                                          \
    }
PAT_ARMY_VALIDATE(RaiseArmy, check_raise(world, rules_of(content), content.court, actor, c))
PAT_ARMY_VALIDATE(DisbandArmy, check_disband(world, rules_of(content), actor, c))
PAT_ARMY_VALIDATE(MergeArmies, check_merge(world, rules_of(content), actor, c))
PAT_ARMY_VALIDATE(SplitArmy, check_split(world, rules_of(content), content.court, actor, c))
PAT_ARMY_VALIDATE(AssignCommander, check_assign(world, rules_of(content), content.court, actor, c))
PAT_ARMY_VALIDATE(AssignToFront, check_front_assignment(world, rules_of(content), actor, c))
PAT_ARMY_VALIDATE(RecallFromFront, check_front_recall(world, rules_of(content), actor, c))
#undef PAT_ARMY_VALIDATE

namespace {
void record_unit(UnitJournal journal, const Army& row, ArmyChange::Kind kind, std::uint8_t value) {
    if (!journal.changes)
        return;
    const auto owner = row.owner_kind == OwnerKind::Dynasty ? row.owner : DynastyId{};
    // A formation away on the abstract front has no district there. Its home receives the news.
    const auto place = row.pos_kind == PosKind::OnFront ? row.home : row.province;
    journal.changes->army_changes.push_back(
        {journal.index - journal.changes->begin, kind, place, owner, row.commander, value});
}
}  // namespace

void UnitJournal::raised(const Army& row) const {
    record_unit(*this, row, ArmyChange::Kind::Raised, static_cast<std::uint8_t>(row.tag));
}
void UnitJournal::disbanded(const Army& row, cmd::ArmyDisbandReason reason) const {
    record_unit(*this, row, ArmyChange::Kind::Disbanded, static_cast<std::uint8_t>(reason));
}
void UnitJournal::unreliable(const Army& row) const {
    record_unit(*this, row, ArmyChange::Kind::Unreliable, row.pay_arrears_months);
}

void apply_command(World& world, const cmd::AssignToFront& c, const CommandContent&) {
    auto row = *world.find_army(c.army);
    front::deploy(row, c);
    PAT_VERIFY(world.update_army(row));
    if (row.owner_kind == OwnerKind::Dynasty && !world.find_front_contribution(c.front, row.owner)) {
        FrontContribution contribution;
        contribution.front = c.front;
        contribution.dynasty = row.owner;
        contribution.since = world.today();
        PAT_VERIFY(world.set_front_contribution(contribution));
    }
}

void apply_command(World& world, const cmd::RecallFromFront& c, const CommandContent& content) {
    auto row = *world.find_army(c.army);
    front::bring_home(row, rules_of(content), world.today());
    PAT_VERIFY(world.update_army(row));
}

void apply_command(World& world, const cmd::RaiseArmy& command, const CommandContent& content) {
    const auto& rules = rules_of(content);
    const auto plan = plan_raise(world, rules, command);
    Army row;
    row.owner_kind = command.owner_kind;
    row.owner = command.dynasty;
    row.tag = command.tag;
    row.province = row.home = plan.province;
    row.pos_kind = PosKind::InProvince;
    row.comp = plan.comp;
    row.commander = command.commander;
    row.raised_on = world.today();
    row.supply_x100 = kMaxMoraleX100;
    row.morale_x100 = command.tag == ArmyTag::Levy ? rules.levy_morale_x100 : 8000;
    row.quality = static_cast<std::uint8_t>(command.tag == ArmyTag::Levy ? rules.levy_quality
                                                                         : rules.muster_quality_new);
    if (command.tag == ArmyTag::Levy) {
        row.levy_until = world.today() + rules.levy_days;
    } else {
        row.flags = kArmyTraining;
        row.ready_on = world.today() + plan.training_days;
    }
    PAT_VERIFY(world.create_army(row).has_value());
    if (command.tag == ArmyTag::Levy) {
        for (const auto p : plan.levy_sources) {
            Fortress f;
            if (const auto* old = world.find_fortress(p))
                f = *old;
            f.province = p;
            f.levy_cooldown_until = world.today() + rules.levy_cooldown_days;
            PAT_VERIFY(world.set_fortress(f));
            (void)economy::shift_group_mood(
                world, p, economy::Group::Nobility, core::Fixed32::from_int(rules.levy_mood_nobles));
        }
    } else if (!(command.flags & cmd::kRaiseArmyFree)) {
        PAT_VERIFY(world.spend_manpower(row.side(), static_cast<std::uint32_t>(row.size())) == row.size());
        PAT_VERIFY(world.post_money(account(row.side()),
                                    economy::LedgerCode::ArmyUpkeep,
                                    -plan.equipment_kop) == -plan.equipment_kop);
    }
}
void apply_command(World& world,
                   const cmd::DisbandArmy& c,
                   const CommandContent& content,
                   UnitJournal journal) {
    const Army row = *world.find_army(c.army);
    if (c.reason == cmd::ArmyDisbandReason::Expired) {
        if (const auto* siege = world.find_siege_at(row.province); siege && siege->lead_army == c.army)
            PAT_VERIFY(world.remove_siege(siege->id));
    }
    PAT_VERIFY(world.remove_army(c.army));
    journal.disbanded(row, c.reason);
    if (row.owner_kind == OwnerKind::Rebels && c.reason == cmd::ArmyDisbandReason::Dissolved &&
        !world.find_siege_at(row.home)) {
        const auto* fort = world.find_fortress(row.home);
        if (fort && fort->holder == FortHolder::Rebels &&
            std::ranges::none_of(world.army().armies, [&](const Army& other) {
                return other.owner_kind == OwnerKind::Rebels && other.home == row.home;
            })) {
            auto returned = *fort;
            returned.holder = FortHolder::Owner;
            PAT_VERIFY(world.set_fortress(returned));
        }
    }
    if (row.owner_kind == OwnerKind::Rebels && c.reason == cmd::ArmyDisbandReason::Defeated) {
        Fortress cooldown;
        if (const auto* old = world.find_fortress(row.home))
            cooldown = *old;
        cooldown.province = row.home;
        const auto until = world.today() + rules_of(content).rebels_cooldown_days;
        if (is_sane_date(until)) {
            cooldown.rebel_cooldown_until = until;
            PAT_VERIFY(world.set_fortress(cooldown));
        }
    }
    if ((row.tag == ArmyTag::Regular || row.tag == ArmyTag::Guard) &&
        c.reason != cmd::ArmyDisbandReason::Defeated && c.reason != cmd::ArmyDisbandReason::Dissolved)
        PAT_VERIFY(world.add_manpower(row.side(), static_cast<std::uint32_t>(row.size())) == row.size());
}
void apply_command(World& world, const cmd::MergeArmies& c, const CommandContent&) {
    const Army into = *world.find_army(c.into);
    const auto commander = into.commander;
    const auto levy_until = std::min(into.levy_until, world.find_army(c.from)->levy_until);
    PAT_VERIFY(world.merge_armies(c.into, c.from));
    if (into.tag == ArmyTag::Levy) {
        Army merged = *world.find_army(c.into);
        merged.levy_until = levy_until;
        PAT_VERIFY(world.update_army(merged));
    }
    if (!commander.valid() && world.find_army(c.into)->commander.valid()) {
        PAT_VERIFY(world.assign_army_commander(c.into, {}));
    }
}
void apply_command(World& world, const cmd::SplitArmy& c, const CommandContent&) {
    Army source = *world.find_army(c.army);
    Army part = source;
    part.comp = c.comp;
    part.commander = c.commander;
    for (std::size_t k = 0; k < kBranchCount; ++k)
        source.comp[k] -= c.comp[k];
    PAT_VERIFY(world.update_army(source));
    PAT_VERIFY(world.create_army(part).has_value());
}
void apply_command(World& world, const cmd::AssignCommander& c, const CommandContent&) {
    PAT_VERIFY(world.assign_army_commander(c.army, c.character));
}
void install_army_muster_system(Simulation& simulation) {
    simulation.add_system(std::make_unique<MusterSystem>());
}
}  // namespace pat::sim::army
