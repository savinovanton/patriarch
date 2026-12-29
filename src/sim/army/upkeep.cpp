#include "pat/sim/army/upkeep.hpp"

#include "pat/core/assert.hpp"
#include "pat/sim/army/losses.hpp"
#include "pat/sim/simulation.hpp"

#include <algorithm>
#include <limits>
#include <memory>
#include <utility>

#include "movement.hpp"
#include "upkeep_internal.hpp"

namespace pat::sim::army {
namespace {
bool changed(const Army& before, const cmd::AttritionEntry& after) {
    return after.arrears != before.pay_arrears_months || after.morale_delta != 0 || after.flags_set ||
           after.flags_clear || army_size(after.loss);
}

class ArmyExpenses final : public economy::ExpenseSource {
public:
    explicit ArmyExpenses(std::shared_ptr<const ArmyRules> rules) : rules_(std::move(rules)) {}

    void collect(const World& world,
                 economy::AccountRef account,
                 Date,
                 std::vector<economy::ExpenseLine>& out) const override {
        const auto cost = account_upkeep(world, *rules_, account);
        if (cost > 0)
            out.push_back({economy::LedgerCode::ArmyUpkeep, cost});
    }

private:
    std::shared_ptr<const ArmyRules> rules_;
};

class UpkeepSystem final : public System {
public:
    std::string_view name() const override { return "army.upkeep"; }
    Cadence cadence() const override { return Cadence::Monthly; }
    void run(World& world, TickContext& tick) override {
        if (!world.army_enabled() || !world.economy_present() || !tick.content)
            return;
        const auto& ledger = world.economy().meta;
        if (ledger.closed_months == 0 || ledger.open_month_start != tick.date ||
            world.army().meta.last_upkeep == tick.date)
            return;

        const auto& rules = movement::rules_of(*tick.content);
        const auto units = upkeep::payroll_rows(world, rules, tick.content->army_routes, tick.emitted);
        cmd::ApplyArmyAttrition batch{{}, cmd::AttritionReason::Pay, {}};
        for (const auto& unit : units) {
            const auto entry = pay_step(rules, unit, world.treasury(*upkeep_account(unit)) < 0);
            if (!changed(unit, entry))
                continue;
            if (!batch.entries.empty() &&
                (batch.province != unit.province || batch.entries.size() == cmd::kMaxAttritionEntries)) {
                tick.emitted.push_back({{}, std::move(batch)});
                batch = {{}, cmd::AttritionReason::Pay, {}};
            }
            batch.province = unit.province;
            batch.entries.push_back(entry);
        }
        if (!batch.entries.empty())
            tick.emitted.push_back({{}, std::move(batch)});
        PAT_VERIFY(world.set_army_monthly_dates(tick.date, kNoDate));
    }
};
}  // namespace

cmd::AttritionEntry pay_step(const ArmyRules& rules, const Army& unit, bool unpaid) noexcept {
    cmd::AttritionEntry entry;
    entry.army = unit.id;
    entry.supply_x100 = unit.supply_x100;
    entry.arrears = unit.pay_arrears_months;
    if (!upkeep_account(unit))
        return entry;
    constexpr int max_months = std::numeric_limits<std::uint8_t>::max();
    entry.arrears = unpaid ? static_cast<std::uint8_t>(std::min(max_months, 1 + unit.pay_arrears_months))
                           : std::uint8_t{0};
    const auto& step = rules.arrears[std::min<std::size_t>(entry.arrears, rules.arrears.size() - 1)];
    const auto delta =
        unpaid ? step.morale
               : (unit.supply_x100 >= rules.upkeep_paid_supply_x100 ? rules.upkeep_paid_regen_x100 : 0);
    const auto morale = std::clamp(unit.morale_x100 + delta, 0, kMaxMoraleX100);
    entry.morale_delta = morale - unit.morale_x100;
    if (unpaid && entry.arrears >= rules.upkeep_unreliable_months && !(unit.flags & kArmyUnreliable))
        entry.flags_set = kArmyUnreliable;
    if (!unpaid && morale >= rules.upkeep_reliable_morale_x100 && (unit.flags & kArmyUnreliable))
        entry.flags_clear = kArmyUnreliable;

    const auto shortfall = std::max(0, rules.upkeep_desert_morale_x100 - morale);
    const auto rate = std::clamp(step.desert + shortfall * rules.upkeep_desert_morale_factor / 100, 0, 1000);
    if (rate > 0) {
        const auto count = unit.size() * static_cast<std::uint64_t>(rate) / kPermille;
        entry.loss = distribute_losses(rules, unit.comp, static_cast<std::uint32_t>(count));
    }
    return entry;
}

std::shared_ptr<const economy::ExpenseSource>
make_army_expense_source(std::shared_ptr<const ArmyRules> rules) {
    return std::make_shared<const ArmyExpenses>(std::move(rules));
}

void install_army_ledger_systems(Simulation& simulation) {
    simulation.add_system(std::make_unique<UpkeepSystem>());
}

}  // namespace pat::sim::army
