#pragma once

#include "pat/ui/court_denial.hpp"
#include "pat/ui/explanation.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace pat::ui {

enum class ServantRoleState { Free, Hired };
enum class ServantLoyaltyBand { Reliable, Unreliable };
using ServantDenial = CourtDenialView;
struct ServantCardView {
    std::uint32_t id = 0;
    std::string name;
    int age = 0;
    std::uint8_t skill = 0;
    std::uint8_t loyalty = 0;
    ServantLoyaltyBand loyalty_band = ServantLoyaltyBand::Reliable;
    std::int64_t wage_kop = 0;
    std::uint8_t arrears = 0;
    Explanation loyalty_breakdown;  ///< Conditional next wage paid on time, not historical pay.
    Explanation loyalty_if_late;    ///< Conditional next wage unpaid.
    std::string since;
};
struct ServantRoleView {
    std::uint8_t role = 0;
    std::string name_key;
    std::string effect_key;
    std::string name;
    std::string effect;
    ServantRoleState state = ServantRoleState::Free;
    std::optional<ServantCardView> servant;
    bool can_hire = false;
    std::vector<ServantDenial> hire_denials;
    std::string hire_refusal;
    bool can_fire = false;
};
struct ServantsView {
    bool available = false;
    std::uint32_t dynasty = 0;
    std::string dynasty_name;
    std::vector<ServantRoleView> roles;
    std::size_t filled = 0;
    std::size_t total = 0;
    std::int64_t monthly_wage_kop = 0;
    std::string loyalty_note_key;
    std::string loyalty_note;
};
struct ServantCandidateView {
    std::uint8_t index = 0;
    std::string name;
    int age = 0;
    std::uint8_t skill = 0;
    std::uint8_t loyalty = 0;
    std::int64_t wage_kop = 0;
    std::int64_t fee_kop = 0;
    bool can_hire = false;
    std::vector<ServantDenial> denials;
};
struct HireView {
    bool available = false;
    std::uint8_t role = 0;
    std::vector<ServantCandidateView> candidates;
    std::uint8_t selected = 0;
    std::int64_t wage_kop = 0;
    std::int64_t fee_kop = 0;
    std::int64_t treasury_kop = 0;
    std::int64_t remaining_kop = 0;
    std::string effect_key;
    std::string effect;
    bool can_hire = false;
    std::vector<ServantDenial> denials;
    std::string refusal;
    Explanation shortage;
    Explanation breakdown;
};
struct FireView {
    bool available = false;
    std::optional<ServantCardView> servant;
    std::uint8_t role = 0;
    std::int64_t wage_now_kop = 0;
    std::int64_t wage_after_kop = 0;
    std::string consequence_key;
    std::string consequence;
    bool can_fire = false;
    std::string refusal;
};
}  // namespace pat::ui
