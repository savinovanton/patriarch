#include "pat/sim/army/upkeep.hpp"
#include "pat/sim/economy/settlement.hpp"
#include "pat/sim/simulation.hpp"

#include <benchmark/benchmark.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

namespace pat::bench {
namespace {
using namespace sim;
using namespace sim::army;
constexpr std::uint32_t kOwners = 60;
constexpr std::uint32_t kArmiesPerOwner = 5;
constexpr std::uint32_t kArmyCount = kOwners * kArmiesPerOwner;
constexpr auto kStart = Date::from_ymd(1703, 6, 30);
constexpr auto kMonth = Date::from_ymd(1703, 7, 1);

// Charge only the army expense source. The full economy settlement also processes buildings,
// loans and bankruptcy, which are outside the monthly army-upkeep workload being measured.
class ArmyPayroll final : public System {
public:
    explicit ArmyPayroll(std::shared_ptr<const economy::ExpenseSource> source) : source_(std::move(source)) {}

    std::string_view name() const override { return "bench.army_payroll"; }
    Cadence cadence() const override { return Cadence::Monthly; }

    void run(World& world, TickContext& tick) override {
        valid = true;
        charged_accounts = 0;
        const auto charge = [&](economy::AccountRef account) {
            lines_.clear();
            source_->collect(world, account, world.economy().meta.open_month_start, lines_);
            for (const auto& line : lines_) {
                if (line.code != economy::LedgerCode::ArmyUpkeep || line.amount_kop <= 0) {
                    valid = false;
                    continue;
                }
                valid &= world.post_money(account, line.code, -line.amount_kop) == -line.amount_kop;
                ++charged_accounts;
            }
        };
        charge(economy::AccountRef::crown());
        for (std::uint32_t d = 0; d < kOwners; ++d)
            charge(economy::AccountRef::of(DynastyId(d)));
        valid &= world.close_ledger_month(tick.date);
    }

    bool valid = false;
    std::uint32_t charged_accounts = 0;

private:
    std::shared_ptr<const economy::ExpenseSource> source_;
    std::vector<economy::ExpenseLine> lines_;
};

std::optional<Simulation> upkeep_campaign(std::shared_ptr<const ArmyRules> rules, ArmyPayroll*& payroll) {
    World world(kStart, 656);
    if (!world.enable_dynasty_mode())
        return std::nullopt;
    for (std::uint32_t d = 0; d < kOwners; ++d) {
        if (world.create_dynasty(core::StringId(10 + d)) != DynastyId(d) ||
            world.create_province(core::StringId(100 + d), DynastyId(d), core::Fixed32::from_int(100)) !=
                ProvinceId(d))
            return std::nullopt;
    }
    if (!world.enable_economy() || !world.enable_army(ProvinceId(0)))
        return std::nullopt;
    for (std::uint32_t d = 0; d < kOwners; ++d) {
        if (d % 2 == 0 && !world.set_initial_treasury(economy::AccountRef::of(DynastyId(d)), 10'000'000))
            return std::nullopt;
        for (std::uint32_t a = 0; a < kArmiesPerOwner; ++a) {
            Army unit;
            unit.tag = ArmyTag::Regular;
            unit.owner_kind = OwnerKind::Dynasty;
            unit.owner = DynastyId(d);
            unit.pos_kind = PosKind::InProvince;
            unit.province = unit.home = ProvinceId(d);
            unit.comp = {1800, 500, 200, 500};
            unit.quality = 55;
            unit.morale_x100 = 8000;
            unit.supply_x100 = 9000;
            unit.pay_arrears_months = 1;
            unit.raised_on = kStart;
            if (!world.create_army(unit))
                return std::nullopt;
        }
    }
    if (world.army().armies.size() != kArmyCount)
        return std::nullopt;
    SimulationConfig config;
    config.army_rules = rules;
    Simulation sim(std::move(world), std::move(config));
    auto system = std::make_unique<ArmyPayroll>(make_army_expense_source(std::move(rules)));
    payroll = system.get();
    sim.add_system(std::move(system));
    install_army_ledger_systems(sim);
    return sim;
}

bool complete_month(const Simulation& sim, const ArmyRules& rules, const ArmyPayroll& payroll) {
    const auto& units = sim.world().army().armies;
    if (!payroll.valid || payroll.charged_accounts != kOwners || units.size() != kArmyCount ||
        sim.world().army().meta.last_upkeep != kMonth)
        return false;
    std::array<bool, kArmyCount> seen{};
    std::uint32_t paid = 0, unpaid = 0;
    for (const auto& command : sim.pending_internal()) {
        const auto* batch = std::get_if<cmd::ApplyArmyAttrition>(&command.payload);
        if (!batch || batch->reason != cmd::AttritionReason::Pay)
            return false;
        for (const auto& entry : batch->entries) {
            const auto unit = std::ranges::lower_bound(units, entry.army, {}, &Army::id);
            if (unit == units.end() || unit->id != entry.army)
                return false;
            const auto index = static_cast<std::size_t>(unit - units.begin());
            if (seen[index] || batch->province != unit->province)
                return false;
            seen[index] = true;
            const bool is_unpaid = sim.world().treasury(*upkeep_account(*unit)) < 0;
            if (entry != pay_step(rules, *unit, is_unpaid))
                return false;
            is_unpaid ? ++unpaid : ++paid;
        }
    }
    return paid == kArmyCount / 2 && unpaid == kArmyCount / 2 &&
           std::ranges::all_of(seen, [](bool value) { return value; });
}

void army_upkeep_month(benchmark::State& state) {
    const auto rules = std::make_shared<const ArmyRules>(ArmyRules::defaults());
    ArmyPayroll* payroll = nullptr;
    auto fixture = upkeep_campaign(rules, payroll);
    if (!fixture) {
        state.SkipWithError("invalid monthly army upkeep fixture");
        return;
    }
    auto& sim = *fixture;
    const auto base = sim.world();
    for (auto _ : state) {
        state.PauseTiming();
        sim.restore_state(base, {});
        state.ResumeTiming();
        const auto& month = sim.tick();
        benchmark::DoNotOptimize(sim.pending_internal().data());
        state.PauseTiming();
        const bool ok = month.date == kMonth && month.internal_commands.rejected == 0 &&
                        complete_month(sim, *rules, *payroll);
        state.ResumeTiming();
        if (!ok) {
            state.SkipWithError("incomplete monthly army payroll processing");
            break;
        }
    }
    state.SetItemsProcessed(state.iterations() * kArmyCount);
    state.counters["armies"] = kArmyCount;
    state.counters["paid_armies"] = kArmyCount / 2;
    state.counters["unpaid_armies"] = kArmyCount / 2;
    state.SetLabel("300 armies, 60 owners, 150 paid / 150 unpaid; expense collection + payroll commands");
}

BENCHMARK(army_upkeep_month)->Name("sim.army_upkeep_month")->UseRealTime()->Unit(benchmark::kMillisecond);

}  // namespace
}  // namespace pat::bench
