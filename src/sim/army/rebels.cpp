#include "pat/sim/army/rebels.hpp"

#include "pat/core/assert.hpp"
#include "pat/sim/army/commands.hpp"
#include "pat/sim/army/losses.hpp"
#include "pat/sim/army/rebel_math.hpp"
#include "pat/sim/command_changes.hpp"
#include "pat/sim/economy/money.hpp"
#include "pat/sim/simulation.hpp"

#include <algorithm>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <vector>

namespace pat::sim::army {
namespace {
using D = ArmyDenial;
constexpr Owner kRebels{OwnerKind::Rebels, {}};

struct Muster {
    RevoltPopulation population;
    std::uint32_t count = 0;
    std::uint32_t garrison = 0;
};

// A bare cooldown row has no garrison capacity. It must not be captured as a fortress.
std::uint32_t occupation(const ArmyRules& rules, const Fortress* fort, std::uint32_t total) {
    const auto minimum = minimum_army_size(rules, ArmyTag::Insurgents);
    if (!fort || fort->holder != FortHolder::Owner || fort->garrison >= total || !fort->garrison_max ||
        total <= minimum)
        return 0;
    const auto share =
        static_cast<std::uint32_t>(economy::mul_permille(total, rules.rebels_capture_garrison_pm));
    return std::min({share, fort->garrison_max, total - static_cast<std::uint32_t>(minimum)});
}

void release_expired_rows(World& world) {
    // Removing a row shifts all later fortresses, so visit the table backwards.
    for (auto i = world.army().fortresses.size(); i > 0; --i) {
        const auto& row = world.army().fortresses[i - 1];
        if (row.cooldown_only() && row.levy_cooldown_until <= world.today() &&
            row.rebel_cooldown_until <= world.today())
            PAT_VERIFY(world.remove_fortress(row.province));
    }
}

D muster(const World& world,
         const ArmyRules& rules,
         ProvinceId province,
         std::int32_t unrest,
         std::size_t reserved,
         std::size_t reserved_rows,
         Muster& result,
         std::optional<std::uint32_t> scripted_size = {}) {
    if (!world.exists(province))
        return D::UnknownProvince;
    Denials denials;
    check_capacity(world, rules, kRebels, denials, reserved);
    if (!denials.empty())
        return denials.front().code;
    const auto* fort = world.find_fortress(province);
    if (!world.can_reserve_fortresses(std::span(&province, 1), reserved_rows))
        return D::TableFull;
    if ((fort && fort->rebel_cooldown_until > world.today()) ||
        std::ranges::any_of(world.army().armies, [province](const Army& unit) {
            return unit.owner_kind == OwnerKind::Rebels &&
                   (unit.home == province ||
                    (unit.pos_kind == PosKind::InProvince && unit.province == province));
        }))
        return D::BadArgument;
    result.population = revolt_population(world, province);
    result.count = scripted_size ? *scripted_size : revolt_size(rules, result.population, unrest);
    if (result.count < minimum_army_size(rules, ArmyTag::Insurgents))
        return D::SizeTooSmall;
    result.garrison = occupation(rules, fort, result.count);
    return D::None;
}

// The roll belongs to the issuing system. A saved receipt contains the resulting troop counts,
// not another random draw. Cavalry is monotone in the second digit, including integer rounding.
bool possible_forces(const ArmyRules& rules, const Muster& plan, const cmd::SpawnInsurgents& order) {
    if (army_size(order.comp) != plan.count || order.capture_fortress != (plan.garrison != 0) ||
        order.quality < rules.rebels_quality_base ||
        order.quality >= rules.rebels_quality_base + rules.rebels_quality_range)
        return false;
    const auto forces = [&](std::uint32_t digit) {
        return revolt_forces_at_size(rules,
                                     plan.population,
                                     plan.count,
                                     1000ULL * digit + (order.quality - rules.rebels_quality_base));
    };
    const auto digits = std::views::iota(0U, 1000U);
    const auto it = std::ranges::lower_bound(
        digits, order.comp[1], {}, [&](std::uint32_t digit) { return forces(digit).comp[1]; });
    return it != digits.end() && forces(*it).comp == order.comp;
}

void after_suppression(TickContext& tick, const ArmyRules& rules) {
    for (const auto& end : tick.rebel_ends) {
        if (!end.suppressed)
            continue;
        if (rules.rebels_suppress_unrest && tick.content->economy)
            tick.emit({{},
                       cmd::AdjustProvinceUnrest{end.province,
                                                 core::Fixed32::from_int(rules.rebels_suppress_unrest)}});
        if (rules.rebels_suppress_control)
            tick.emit({{},
                       cmd::AdjustProvinceControl{end.province,
                                                  core::Fixed32::from_int(rules.rebels_suppress_control)}});
        if (end.lost_pm >= rules.rebels_cruel_loss_pm && rules.rebels_cruel_mood)
            tick.emit({{},
                       cmd::AdjustGroupMood{end.province,
                                            static_cast<std::uint8_t>(economy::Group::Peasants),
                                            core::Fixed32::from_int(rules.rebels_cruel_mood)}});
    }
}

constexpr auto kUprising = static_cast<std::uint8_t>(economy::IncidentKind::Uprising);

class RebelSystem final : public System {
public:
    std::string_view name() const override { return "army.rebels"; }
    Cadence cadence() const override { return Cadence::Daily; }
    void run(World& world, TickContext& tick) override {
        if (!world.army_enabled() || !world.economy_present() || !tick.content)
            return;
        const auto& rules = rules_or_defaults(tick.content->army);
        release_expired_rows(world);
        after_suppression(tick, rules);
        const auto cursor = world.army().meta.incident_cursor;
        const auto stop = world.economy().meta.next_incident_seq;
        if (cursor >= stop)
            return;

        // Both counters start at zero. Consume each incident once, even if an old entry has
        // rolled off the log or its district is ineligible. Reserve all pending slots together.
        const auto& log = world.economy().incidents;
        std::vector<ProvinceId> reserved;
        std::size_t reserved_rows = 0;
        for (auto i = static_cast<std::size_t>(std::ranges::lower_bound(log.seq, cursor) - log.seq.begin());
             i < log.size() && log.seq[i] < stop;
             ++i) {
            if (log.kind[i] != kUprising)
                continue;
            const auto home = log.province[i];
            if (std::ranges::find(reserved, home) != reserved.end())
                continue;
            Muster plan;
            if (muster(world, rules, home, log.param[i], reserved.size(), reserved_rows, plan) != D::None)
                continue;
            const auto roll = world.rng().stream("army.rebels").next_u64();
            const auto forces = revolt_forces(rules, plan.population, log.param[i], roll);
            tick.emit({{},
                       cmd::SpawnInsurgents{home,
                                            log.seq[i],
                                            forces.comp,
                                            forces.quality,
                                            static_cast<std::uint8_t>(plan.garrison != 0)}});
            reserved.push_back(home);
            if (!world.find_fortress(home))
                ++reserved_rows;
        }
        PAT_VERIFY(world.set_army_cursors(stop, world.army().meta.quota_cursor));
    }
};
}  // namespace

core::Result<void, CommandError> validate_command(const World& world,
                                                  DynastyId actor,
                                                  const cmd::SpawnInsurgents& order,
                                                  const CommandContent& content) {
    if (actor.valid())
        return verdict({{D::NotSystem}});
    if (!world.army_enabled() || !world.economy_present())
        return verdict({{D::ArmyOff}});
    const auto& rules = rules_or_defaults(content.army);
    if (order.incident_seq == kHistoricalUprising) {
        const auto count = army_size(order.comp);
        if (!world.event_state().meta.anchors_enabled ||
            count > static_cast<std::uint64_t>(rules.limits_max_size))
            return verdict({{D::BadArgument}});
        Muster plan;
        if (const auto denial =
                muster(world, rules, order.province, 0, 0, 0, plan, static_cast<std::uint32_t>(count));
            denial != D::None)
            return verdict({{denial}});
        if (!order.capture_fortress)
            plan.garrison = 0;
        if (!possible_forces(rules, plan, order))
            return verdict({{D::BadArgument}});
        return core::Result<void, CommandError>::ok();
    }
    const auto& log = world.economy().incidents;
    const auto found = std::ranges::lower_bound(log.seq, order.incident_seq);
    if (found == log.seq.end() || *found != order.incident_seq || *found >= world.army().meta.incident_cursor)
        return verdict({{D::BadArgument}});
    const auto i = static_cast<std::size_t>(found - log.seq.begin());
    if (log.kind[i] != kUprising || log.province[i] != order.province)
        return verdict({{D::BadArgument}});
    Muster plan;
    if (const auto denial = muster(world, rules, order.province, log.param[i], 0, 0, plan); denial != D::None)
        return verdict({{denial}});
    if (!possible_forces(rules, plan, order))
        return verdict({{D::BadArgument}});
    return core::Result<void, CommandError>::ok();
}

void apply_command(World& world, const cmd::SpawnInsurgents& order, const CommandContent& content) {
    const auto& rules = rules_or_defaults(content.army);
    const auto total = static_cast<std::uint32_t>(army_size(order.comp));
    const auto* fort = world.find_fortress(order.province);
    const auto garrison = order.capture_fortress ? occupation(rules, fort, total) : 0U;
    PAT_VERIFY(world.take_population(order.province, total) == total);
    Army unit;
    unit.owner_kind = OwnerKind::Rebels;
    unit.tag = ArmyTag::Insurgents;
    unit.pos_kind = PosKind::InProvince;
    unit.province = unit.home = order.province;
    unit.raised_on = world.today();
    unit.quality = order.quality;
    unit.morale_x100 = 7000;
    unit.supply_x100 = 6000;
    unit.comp = order.comp;
    if (garrison) {
        auto occupied = *fort;
        occupied.holder = FortHolder::Rebels;
        occupied.garrison = garrison;
        occupied.stores_days = static_cast<std::uint16_t>(rules.rebels_capture_stores_days);
        const auto detached = distribute_losses(rules, unit.comp, garrison);
        for (std::size_t k = 0; k < unit.comp.size(); ++k)
            unit.comp[k] -= detached[k];
        PAT_VERIFY(world.set_fortress(occupied));
    }
    PAT_VERIFY(world.create_army(unit).has_value());
}

void install_army_rebel_system(Simulation& simulation) {
    simulation.add_system(std::make_unique<RebelSystem>());
}
}  // namespace pat::sim::army
