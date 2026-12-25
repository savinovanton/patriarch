#pragma once

#include "pat/sim/system.hpp"

#include <memory>
#include <string_view>

namespace pat::sim {
struct CourtRules;

namespace court {
inline constexpr std::string_view kOfficeHonorSystemName = "court.office_honor";
inline constexpr StandingReason kOfficeAssignedHonorReason = 301;
inline constexpr StandingReason kOfficeDismissedHonorReason = 302;
inline constexpr StandingReason kOfficeMonthlyHonorReason = 303;

/// Awards each house the sum of its active offices once at the monthly boundary.
[[nodiscard]] std::unique_ptr<System> make_office_honor_system(std::shared_ptr<const CourtRules> rules);
}  // namespace court
}  // namespace pat::sim
