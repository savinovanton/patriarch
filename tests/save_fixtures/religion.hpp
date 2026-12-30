#pragma once

#include "pat/sim/world.hpp"

#include <cstdint>

namespace pat::test::religion_fixture {

inline constexpr sim::Date kToday = sim::Date::from_ymd(1703, 4, 1);
inline constexpr sim::Date kTransitionStart = sim::Date::from_ymd(1703, 1, 1);
inline constexpr sim::Date kTransitionDue = sim::Date::from_ymd(1703, 7, 1);
inline constexpr sim::Date kEarlierDue = sim::Date::from_ymd(1703, 6, 1);

sim::World plain_world(std::uint32_t houses, std::uint32_t provinces);
sim::World populated_world(std::uint32_t houses = 4, std::uint32_t provinces = 20);

}  // namespace pat::test::religion_fixture
