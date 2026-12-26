#pragma once

#include "pat/ui/relations_snapshot.hpp"

#include <cstdint>
#include <optional>
#include <string>

namespace pat::ui {

enum class RelationAction { Soften, Reconcile, Gift };

struct RelationChoice {
    RelationAction action = RelationAction::Soften;
    RelationPayment pay = RelationPayment::Money;
    std::int64_t amount = 0;
    bool operator==(const RelationChoice&) const = default;
};

/// A selection changes the requested preview. Only the host can supply an actionable snapshot.
struct RelationReview {
    RelationChoice choice;
    std::string name_a;
    std::string name_b;
    std::string head_name;
    std::string enemy_name;
    RelationRowView row;
    MediationPreview mediation;
    GiftPreview gift;
    std::optional<GiftPreview> alternate_gift;  ///< Corresponding amount in the unselected currency.
    std::int64_t treasury_kop = 0;
    std::int64_t min_gift = 0;  ///< In the current payment's units, like RelationChoice::amount.
    std::int32_t influence_x100 = 0;
    bool ready = false;
    bool busy = false;
    bool committed = false;
    bool payment_choice = false;
    bool treasury_available = false;
    std::string result;
};

}  // namespace pat::ui
