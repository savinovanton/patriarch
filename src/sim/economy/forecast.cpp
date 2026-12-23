#include "pat/sim/economy/forecast.hpp"

#include "pat/sim/court/office_effects.hpp"
#include "pat/sim/court/payroll.hpp"
#include "pat/sim/economy/crown_budget.hpp"
#include "pat/sim/economy/loans.hpp"
#include "pat/sim/economy/taxes.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace pat::sim::economy {

namespace {

void add_line(TreasuryForecast& forecast, LedgerCode code, Kopecks amount) noexcept {
    const auto index = ledger_index(code);
    if (index && amount != 0) {
        forecast.monthly_lines[*index] = saturating_add(forecast.monthly_lines[*index], amount);
    }
}

}  // namespace

TreasuryForecast forecast_treasury(const World& world,
                                   const EconomyRules& rules,
                                   const PriceSource& prices,
                                   const ExpenseSources& sources,
                                   AccountRef account,
                                   const CourtRules* court_rules) {
    TreasuryForecast out;
    const auto row = world.resolve_account(account);
    if (!row) {
        return out;
    }
    out.treasury = world.economy().accounts.treasury(*row);
    const court::OfficeEffects effects =
        court_rules != nullptr ? court::office_effects(world, *court_rules) : court::OfficeEffects{};

    // Income: the same split as post_province_income, province by province. A province matters to this
    // account when it is the one that gets its income, or, for the crown, when it is a city of a dynasty
    // (the crown's share of the taxes of the townsfolk).
    const bool is_crown_row = world.resolve_account(AccountRef::crown()) == row;
    const ProvinceEconomy& pe = world.economy().provinces;
    const auto count = static_cast<std::uint32_t>(world.provinces().size());
    for (std::uint32_t index = 0; index < count; ++index) {
        const ProvinceId province(index);
        const auto payee = income_recipient(world, province);
        const bool is_owner = payee && world.resolve_account(*payee) == row;
        const bool gives_crown_share = is_crown_row &&
                                       static_cast<ProvinceKind>(pe.kind[index]) == ProvinceKind::City &&
                                       static_cast<OwnerKind>(pe.owner_kind[index]) == OwnerKind::Dynasty;
        if (!is_owner && !gives_crown_share) {
            continue;
        }
        const ProvinceModifiers modifiers = province_modifiers(world, rules, nullptr, province);
        const ProvinceProduction production =
            compute_province_production(rules, production_input(world, prices, province, &modifiers));
        const ProvinceIncome income = compute_province_income(rules,
                                                              tax_input(world, rules, province),
                                                              production.holding_income_kop,
                                                              effects.crown_income_permille);
        for (std::size_t g = 0; g < kGroupCount; ++g) {
            const GroupTax& tax = income.group[g];
            const LedgerCode code = tax_code(static_cast<Group>(g));
            if (is_owner) {
                add_line(out, code, tax.gross - tax.crown);
                add_line(out, LedgerCode::Embezzlement, -tax.leak);
            }
            if (is_crown_row && tax.crown > 0) {
                add_line(out, code, tax.crown);
            }
        }
        if (is_owner) {
            add_line(out, LedgerCode::HoldingIncome, income.holding);
        }
    }

    // Expenses: what the settlement would post for the next month.
    const std::vector<Kopecks> upkeep =
        building_upkeep_by_account(world, rules.buildings, effects.crown_expense_permille);
    add_line(out, LedgerCode::BuildingUpkeep, -upkeep[*row]);
    const Date next_month = world.today().first_of_next_month();
    const court::MonthlyPayroll payroll(world, court_rules, next_month);
    if (is_crown_row)
        add_line(out, LedgerCode::SalariesOut, -payroll.salaries_out());
    std::vector<ExpenseLine> lines;
    const auto ask = [&](AccountRef who) {
        lines.clear();
        if (who.kind == AccountKind::Dynasty)
            add_line(out, LedgerCode::SalariesIn, payroll.salaries_in(who.dynasty));
        payroll.collect(world, who, next_month, lines);
        for (const auto& source : sources) {
            if (source) {
                source->collect(world, who, next_month, lines);
            }
        }
        for (const ExpenseLine& line : lines) {
            if (line.amount_kop > 0 && is_expense_source_code(line.code)) {
                add_line(
                    out,
                    line.code,
                    -crown_expense_amount(who, line.code, line.amount_kop, effects.crown_expense_permille));
            }
        }
    };
    // In the "one treasury" mode row 0 is dead and the holder's row also carries the crown's expenses.
    const DynastyId holder = world.economy().meta.crown_dynasty;
    if (*row == 0) {
        ask(AccountRef::crown());
    } else {
        ask(AccountRef::of(DynastyId(static_cast<std::uint32_t>(*row - 1))));
        if (holder.valid() && *row == 1 + holder.index()) {
            ask(AccountRef::crown());
        }
    }

    // Outstanding principal stays unchanged in the forecast; carry still advances exactly, so a
    // kopeck due in a later month appears in that month's balance rather than being rounded away.
    std::array<Kopecks, kForecastMonths> interest_net{};
    const LoanTable& loans = world.economy().loans;
    for (std::size_t loan = 0; loan < loans.size(); ++loan) {
        const auto borrower_row = world.resolve_account(AccountRef::of(loans.borrower[loan]));
        const bool pays_interest = borrower_row == row;
        if ((!is_crown_row && !pays_interest) || (is_crown_row && pays_interest)) {
            continue;
        }
        std::int32_t carry = loans.interest_carry[loan];
        for (std::size_t month = 0; month < kForecastMonths; ++month) {
            const LoanInterest interest =
                compute_loan_interest(loans.principal[loan], loans.rate_ppm_year[loan], carry);
            carry = interest.carry;
            const Kopecks delta = is_crown_row ? interest.amount_kop : -interest.amount_kop;
            interest_net[month] = saturating_add(interest_net[month], delta);
            if (month == 0) {
                add_line(out, is_crown_row ? LedgerCode::InterestCollected : LedgerCode::Interest, delta);
            }
        }
    }

    for (const Kopecks line : out.monthly_lines) {
        out.monthly_net = saturating_add(out.monthly_net, line);
    }
    Kopecks balance = out.treasury;
    for (std::size_t month = 0; month < kForecastMonths; ++month) {
        const Kopecks net =
            saturating_add(saturating_sub(out.monthly_net, interest_net[0]), interest_net[month]);
        balance = std::clamp(saturating_add(balance, net), -kMaxTreasuryKop, kMaxTreasuryKop);
        out.balance[month] = balance;
    }
    return out;
}

}  // namespace pat::sim::economy
