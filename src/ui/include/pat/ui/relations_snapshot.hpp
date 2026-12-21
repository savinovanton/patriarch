#pragma once

#include "pat/core/fixed.hpp"
#include "pat/ui/explanation.hpp"
#include "pat/ui/family_id.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace pat::ui {

using RelationsHouseId = core::StrongId<struct RelationsHouseIdTag>;

enum class RelationLevel : std::uint8_t { None, Cooling, Rivalry, Feud };
enum class RelationPayment : std::uint8_t { Money, Influence };
enum class RelationApproach : std::uint8_t { Time, Soften, Reconcile, Gift, Marriage, Events };

struct RelationDate {
    std::optional<std::int32_t> days;  ///< Julian days since 1700-01-01.
    std::string label;
};

struct RelationSourceView {
    std::uint16_t reason = 0;
    std::string key;
    core::Fixed32 value;
    std::string label;
};

struct RelationDenialView {
    std::uint8_t code = 0;
    std::string key;
    std::string label;
};

struct RelationRowView {
    FamilyId target;
    std::string name;
    core::Fixed32 opinion;
    RelationLevel level = RelationLevel::None;
    core::Fixed32 reverse_opinion;
    RelationLevel reverse_level = RelationLevel::None;
    core::Fixed32 effective_opinion;  ///< The lower of the two directed opinions.
    RelationLevel effective_level = RelationLevel::None;
    std::vector<RelationSourceView> sources;  ///< Up to three named contributions, strongest first.
    core::Fixed32 other;
    RelationDate since;
    RelationDate truce_until;
    RelationDate mediation_ready;
    bool can_mediate = false;
    std::vector<RelationDenialView> denials;
};

struct MediationPreview {
    bool allowed = false;
    std::vector<RelationDenialView> denials;
    FamilyId head;
    RelationPayment pay = RelationPayment::Money;
    std::int64_t cost_kop = 0;
    std::int32_t cost_influence_x100 = 0;
    std::int64_t money_shortfall = 0;
    std::int32_t influence_shortfall_x100 = 0;
    core::Fixed32 power;
    Explanation explanation;
    core::Fixed32 delta_ab;
    core::Fixed32 delta_ba;
    RelationLevel level_ab = RelationLevel::None;
    RelationLevel level_ba = RelationLevel::None;
    RelationDate cooldown_until;
    RelationDate truce_until;
    core::Fixed32 unity_delta;
};

struct GiftPreview {
    bool allowed = false;
    std::vector<RelationDenialView> denials;
    FamilyId recipient;
    FamilyId head;
    FamilyId enemy;
    RelationPayment pay = RelationPayment::Money;
    std::int64_t amount = 0;  ///< Kopecks or hundredths of influence, according to pay.
    std::int64_t cost_kop = 0;
    std::int32_t cost_influence_x100 = 0;
    std::int64_t money_shortfall = 0;
    std::int32_t influence_shortfall_x100 = 0;
    core::Fixed32 delta_head;
    core::Fixed32 delta_enemy;
};

struct RelationApproachView {
    RelationApproach approach = RelationApproach::Time;
    std::string label;
    /// Two payment options for the mediation actions in Money, Influence order.
    std::optional<std::array<MediationPreview, 2>> mediation;
};

struct RelationTooltipView {
    FamilyId holder;
    RelationRowView row;
    std::optional<core::Fixed32> current_threshold;
    std::optional<RelationLevel> next_level;
    std::optional<core::Fixed32> threshold;  ///< Entry threshold of the next escalation.
    std::optional<core::Fixed32> points_to_threshold;
    Explanation explanation;
    std::vector<RelationApproachView> approaches;
};

struct PairConflictView {
    FamilyId a;
    FamilyId b;
    std::string name_a;
    std::string name_b;
    core::Fixed32 opinion_ab;
    core::Fixed32 opinion_ba;
    RelationLevel level_ab = RelationLevel::None;
    RelationLevel level_ba = RelationLevel::None;
    core::Fixed32 effective_opinion;  ///< The lower of the two directed opinions.
    RelationLevel effective_level = RelationLevel::None;
    RelationLevel peak = RelationLevel::None;
    RelationDate since;
    RelationDate truce_until;
    RelationDate mediation_ready;
    std::vector<RelationSourceView> sources_ab;
    std::vector<RelationSourceView> sources_ba;
    core::Fixed32 other_ab;
    core::Fixed32 other_ba;
};

struct HouseConflictsView {
    RelationsHouseId dynasty;
    core::Fixed32 unity;
    Explanation unity_breakdown;
    std::array<std::uint32_t, 4> counts{};  ///< Indexed by effective RelationLevel.
    std::vector<PairConflictView> pairs;
};

}  // namespace pat::ui
