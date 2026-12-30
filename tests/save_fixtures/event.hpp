#pragma once

#include "pat/sim/events/state.hpp"
#include "pat/sim/world.hpp"

#include <array>
#include <cstdint>

namespace pat::test::event_fixture {

sim::Date today();

inline constexpr sim::events::EventKey kA = 0x1111;
inline constexpr sim::events::EventKey kB = 0x2222;
inline constexpr sim::events::EventKey kC = 0x3333;
inline constexpr sim::events::EventKey kGroup = sim::events::kCooldownGroupBit | 0x77;

struct Fixture {
    sim::World world;
    std::array<sim::CharacterId, 3> people;
};

sim::events::Scope character(sim::CharacterId id);
sim::events::Scope dynasty(std::uint32_t id);
sim::events::Scope province(std::uint32_t id);
sim::events::Scope realm();
sim::World make_plain_world();
Fixture make_event_world();

}  // namespace pat::test::event_fixture
