#pragma once

#include "pat/core/fixed.hpp"
#include "pat/ui/explanation.hpp"
#include "pat/ui/family_id.hpp"
#include "pat/ui/family_reason.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace pat::ui {

enum class RegencyKind : std::uint8_t { None, Mother, Guardian, Uncle, Council, Imperial };

struct RegencyMemberView {
    FamilyId id;
    std::string name;
    int age = 0;
};

struct RegencyView {
    bool active = false;
    RegencyKind kind = RegencyKind::None;
    std::string kind_label;
    RegencyMemberView ward;
    RegencyMemberView regent;  ///< Imperial regencies have no regent character.
    std::string started;       ///< Localized Julian date.
    std::string ends;          ///< Scheduled end at the ward's majority.
    int years_left = 0;        ///< Whole Julian years until the scheduled end.
    std::uint8_t checks_done = 0;
    std::uint16_t risk_permille = 0;       ///< Current forecast.
    std::uint16_t last_risk_permille = 0;  ///< Risk recorded by the last annual check.
    Explanation risk;
    std::optional<core::Fixed32> loyalty;  ///< The regent's loyalty to this ward.
    bool can_dismiss = false;
    std::vector<FamilyReason> dismiss_denials;
    Explanation support;
    std::int64_t support_points_raw = 0;         ///< Q16.16 points, widened for the sum over the house.
    std::int32_t dismiss_support_threshold = 0;  ///< Whole points.
    std::uint16_t dismiss_risk_threshold_permille = 0;
    bool meets_risk_threshold = false;  ///< Uses the last annual check, as the command does.
};

}  // namespace pat::ui
