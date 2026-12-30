#pragma once

#include "pat/sim/economy/tables.hpp"
#include "pat/sim/world.hpp"

#include <cstdint>

namespace pat::test::economy_fixture {

inline constexpr std::uint32_t kDynasties = 4;
inline constexpr std::uint32_t kProvinces = 9;

sim::economy::EconomyState& state(sim::World& world);
sim::World rich_world(bool one_treasury = false, int closed = 3);

}  // namespace pat::test::economy_fixture
