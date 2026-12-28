#include "pat/core/assert.hpp"
#include "pat/core/fixed.hpp"
#include "pat/sim/court/office_effects.hpp"
#include "pat/sim/court/payroll.hpp"
#include "pat/sim/court/servant_market.hpp"
#include "pat/sim/court_rules.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace pat::sim::court {
namespace {
using economy::AccountKind;
using economy::AccountRef;
using economy::Kopecks;
using economy::LedgerCode;

int clamped_loyalty_delta(const Servant& servant, int delta) {
    return std::clamp<int>(servant.loyalty + delta, 0, kMaxServantLoyalty) - servant.loyalty;
}

bool wage_due(const Servant& servant, Date service_month) {
    // The hiring fee already covers the month of hire.
    return servant.wage_kop > 0 && servant.hired_month < court_month(service_month);
}
}  // namespace

MonthlyPayroll::MonthlyPayroll(const World& world, const CourtRules* rules, Date service_month)
    : month_(service_month) {
    if (!rules || !world.economy_present() || !world.dynasty_mode())
        return;

    const auto& servants = world.court().servants;
    if (world.court().offices.empty() && servants.size() == 0)
        return;

    houses_.resize(world.dynasties().size());
    const auto crown = world.resolve_account(AccountRef::crown());
    for (const Office& office : world.court().offices) {
        const auto* def = rules->find_office(office.type);
        if (!def || def->appointer != OfficeAppointer::Emperor || def->salary_kop <= 0 ||
            !active_office(world, *def, office))
            continue;
        const auto house = world.characters().dynasty[office.holder.index()];
        if (!world.exists(house) || world.resolve_account(AccountRef::of(house)) == crown)
            continue;
        // At most kMaxOffices salaries of 100,000,000 kopecks, below a single posting limit.
        houses_[house.index()].salaries += def->salary_kop;
        total_ += def->salary_kop;
    }
    for (std::size_t i = 0; i < servants.size(); ++i) {
        const auto servant = servants.row(i);
        if (wage_due(servant, service_month))
            houses_[servant.dynasty.index()].wages += servant.wage_kop;
    }
}

Kopecks MonthlyPayroll::salaries_in(DynastyId dynasty) const {
    return dynasty.valid() && dynasty.index() < houses_.size() ? houses_[dynasty.index()].salaries : 0;
}

Kopecks MonthlyPayroll::wages(DynastyId dynasty) const {
    return dynasty.valid() && dynasty.index() < houses_.size() ? houses_[dynasty.index()].wages : 0;
}

Kopecks MonthlyPayroll::pay_salaries(World& world) const {
    Kopecks refused = 0;
    for (std::size_t i = 0; i < houses_.size(); ++i) {
        const auto amount = houses_[i].salaries;
        if (amount > 0) {
            const auto paid = world.transfer(AccountRef::crown(),
                                             AccountRef::of(DynastyId(static_cast<std::uint32_t>(i))),
                                             LedgerCode::SalariesOut,
                                             LedgerCode::SalariesIn,
                                             amount);
            refused += amount - paid;
        }
    }
    return refused;
}

void MonthlyPayroll::collect(const World&,
                             AccountRef account,
                             Date month_start,
                             std::vector<economy::ExpenseLine>& out) const {
    if (month_start != month_ || account.kind != AccountKind::Dynasty)
        return;
    if (const auto amount = wages(account.dynasty); amount > 0)
        out.push_back({LedgerCode::CourtUpkeep, amount});
}

CourtMonthlyForecast court_monthly_forecast(const World& world, const CourtRules& rules, DynastyId dynasty) {
    const MonthlyPayroll payroll(world, &rules, world.today().first_of_next_month());
    CourtMonthlyForecast forecast;
    forecast.salaries_in_kop = payroll.salaries_in(dynasty);
    forecast.servant_wages_kop = payroll.wages(dynasty);
    forecast.breakdown.begin(
        14600, economy::Unit::Kopecks, forecast.salaries_in_kop - forecast.servant_wages_kop);
    forecast.breakdown.add_term(economy::kRootNode, 14601, forecast.salaries_in_kop);
    forecast.breakdown.add_term(economy::kRootNode, 14602, -forecast.servant_wages_kop);
    return forecast;
}

economy::Breakdown servant_loyalty_change(const CourtRules& rules, const Servant& servant, bool late) {
    const auto& balance = rules.balance;
    // Divide the signed difference once: C++ integer division rounds the pull toward zero.
    const int pull = (balance.loyalty_base - servant.loyalty) * balance.loyalty_pull_permille / 1000;
    const int payment = late ? -balance.arrears_loss : balance.paid_bonus;
    const auto delta = clamped_loyalty_delta(servant, pull + payment);
    const auto points = core::Fixed32::from_int(delta).raw();
    economy::Breakdown breakdown;
    breakdown.begin(14400, economy::Unit::Points, points);
    breakdown.add_term(economy::kRootNode, 14401, core::Fixed32::from_int(pull).raw());
    breakdown.add_term(economy::kRootNode, late ? 14403 : 14402, core::Fixed32::from_int(payment).raw());
    breakdown.add_remainder(economy::kRootNode, 14405);
    return breakdown;
}

economy::Breakdown servant_loyalty_adjustment(const Servant& servant, std::int16_t delta) {
    economy::Breakdown breakdown;
    breakdown.begin(
        14400, economy::Unit::Points, core::Fixed32::from_int(clamped_loyalty_delta(servant, delta)).raw());
    // Keep the full signed event amount in the explanation before applying the loyalty limit.
    breakdown.add_term(economy::kRootNode, 14404, std::int64_t{delta} * core::Fixed32::one_raw);
    breakdown.add_remainder(economy::kRootNode, 14405);
    return breakdown;
}

void settle_servant_pay(World& world, const CourtRules& rules, Date service_month) {
    const auto& servants = world.court().servants;
    for (std::size_t i = 0; i < servants.size(); ++i) {
        auto servant = servants.row(i);
        if (!wage_due(servant, service_month))
            continue;
        const bool late = world.treasury(AccountRef::of(servant.dynasty)) < 0;
        servant.arrears = late ? static_cast<std::uint8_t>(std::min<int>(
                                     std::numeric_limits<std::uint8_t>::max(), servant.arrears + 1))
                               : 0;
        const auto change = servant_loyalty_change(rules, servant, late);
        servant.loyalty =
            static_cast<std::uint8_t>(servant.loyalty + change.total() / core::Fixed32::one_raw);
        PAT_VERIFY(world.update_court_servant(servant));
    }
}

}  // namespace pat::sim::court
