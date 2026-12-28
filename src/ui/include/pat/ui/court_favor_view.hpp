#pragma once

#include "pat/ui/explanation.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace pat::ui {
enum class FavorBand { Low, Normal, High };
struct PartyView {
    std::uint8_t party = 0;
    std::string name_key;
    std::string agenda_key;
    std::string name;
    std::string agenda;
    std::int32_t share_percent = 0;
    bool my_membership = false;
    std::int32_t cohesion_pm = 0;
    std::int64_t strength = 0;
    std::uint32_t houses = 0;
    Explanation breakdown;
};
struct FavorView {
    bool available = false;
    std::uint32_t dynasty = 0;
    std::int32_t value_x100 = 0;
    std::int32_t max_x100 = 0;
    std::string value;
    std::string max;
    FavorBand band = FavorBand::Normal;
    std::string band_label;
    std::int32_t low_x100 = 0;
    std::int32_t high_x100 = 0;
    std::int32_t projected_change_x100 = 0;
    std::string projection_label;
    Explanation breakdown;  ///< Next monthly change at the snapshot's current inputs.
    std::uint8_t services = 0;
    std::int64_t gift_kop = 0;
    std::int64_t treasury_kop = 0;
    std::int64_t remaining_kop = 0;
    std::int32_t gift_change_x100 = 0;
    std::int32_t gift_month_cap_x100 = 0;
    std::int32_t gift_month_used_x100 = 0;
    std::int32_t gift_month_remaining_x100 = 0;
    Explanation gift_preview;
    bool can_gift = false;
    std::string gift_refusal;
    std::vector<PartyView> parties;
};
}  // namespace pat::ui
