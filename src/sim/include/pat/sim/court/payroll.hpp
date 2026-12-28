#pragma once

#include "pat/sim/economy/breakdown.hpp"
#include "pat/sim/economy/settlement.hpp"

#include <cstdint>
#include <vector>

namespace pat::sim {
struct CourtRules;

namespace court {
struct Servant;

/// A single month's rates, computed once in stable dynasty order for settlement or forecasting.
/// Salaries are paired transfers. Only servant upkeep is a flat expense.
class MonthlyPayroll final : public economy::ExpenseSource {
public:
    MonthlyPayroll(const World& world, const CourtRules* rules, Date service_month);

    [[nodiscard]] economy::Kopecks salaries_in(DynastyId dynasty) const;
    [[nodiscard]] economy::Kopecks salaries_out() const noexcept { return total_; }
    [[nodiscard]] economy::Kopecks wages(DynastyId dynasty) const;

    /// Posts agreed salaries before closing the ledger. Returns the sum refused at account limits.
    [[nodiscard]] economy::Kopecks pay_salaries(World& world) const;
    void collect(const World& world,
                 economy::AccountRef account,
                 Date month_start,
                 std::vector<economy::ExpenseLine>& out) const override;

private:
    struct House {
        economy::Kopecks salaries = 0;
        economy::Kopecks wages = 0;
    };
    Date month_;
    std::vector<House> houses_;
    economy::Kopecks total_ = 0;
};

struct CourtMonthlyForecast {
    economy::Kopecks salaries_in_kop = 0;
    economy::Kopecks servant_wages_kop = 0;
    economy::Breakdown breakdown;
};

/// The rates of one household, excluding the state's own disbursements even under one treasury.
[[nodiscard]] CourtMonthlyForecast
court_monthly_forecast(const World& world, const CourtRules& rules, DynastyId dynasty);

/// Monthly pull toward the configured baseline, then paid/late adjustment and the 0..100 clamp.
/// Shared by the preview and settlement; the caller checks whether wages are due (not the hire month).
[[nodiscard]] economy::Breakdown
servant_loyalty_change(const CourtRules& rules, const Servant& servant, bool late);

/// One event's signed adjustment, explained as events (14404) and the shared loyalty limit (14405).
[[nodiscard]] economy::Breakdown servant_loyalty_adjustment(const Servant& servant, std::int16_t delta);

/// Called exactly once after rotating the books. Reads the closing balance before any new slot.
void settle_servant_pay(World& world, const CourtRules& rules, Date service_month);

}  // namespace court
}  // namespace pat::sim
