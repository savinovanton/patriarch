#pragma once

#include "pat/core/fixed.hpp"
#include "pat/sim/system.hpp"

#include <memory>
#include <string_view>

namespace pat::sim {

inline constexpr std::string_view kDynastyStandingSystemName = "dynasty.standing";

[[nodiscard]] core::Fixed32 monthly_unity_drift(core::Fixed32 unity) noexcept;

[[nodiscard]] std::unique_ptr<System> make_dynasty_standing_system();

}  // namespace pat::sim
