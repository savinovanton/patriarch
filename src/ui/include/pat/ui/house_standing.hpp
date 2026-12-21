#pragma once

#include "pat/core/fixed.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace pat::ui {

struct HouseStandingChange {
    std::string date;  ///< Localized Julian date.
    core::Fixed32 delta;
    std::uint16_t code = 0;
    std::string reason;
};

struct HouseStanding {
    std::int32_t honor = 0;
    core::Fixed32 unity;
    std::string honor_rank;
    std::vector<HouseStandingChange> honor_changes;  ///< Newest first.
    std::vector<HouseStandingChange> unity_changes;  ///< Newest first.
};

}  // namespace pat::ui
