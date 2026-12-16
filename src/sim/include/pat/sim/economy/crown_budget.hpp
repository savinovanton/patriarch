#pragma once

#include "pat/sim/economy/ledger.hpp"
#include "pat/sim/economy/money.hpp"
#include "pat/sim/economy/tables.hpp"

#include <algorithm>
#include <cstdint>

namespace pat::sim::economy {

/// Court shifts are additive per-mille, bounded to -1000..1000. Reuse the exact money arithmetic.
[[nodiscard]] inline Kopecks crown_budget_amount(Kopecks amount, std::int32_t shift) noexcept {
    return mul_permille(amount, kPermilleOne + std::clamp(shift, -kPermilleOne, kPermilleOne));
}

/// Transfers and salaries retain their promised amounts; only the crown's own upkeep changes.
[[nodiscard]] inline Kopecks
crown_expense_amount(AccountRef payer, LedgerCode code, Kopecks amount, std::int32_t shift) noexcept {
    if (payer.kind == AccountKind::Crown &&
        (code == LedgerCode::BuildingUpkeep || code == LedgerCode::CourtUpkeep ||
         code == LedgerCode::ArmyUpkeep)) {
        return crown_budget_amount(amount, shift);
    }
    return amount;
}

}  // namespace pat::sim::economy
