#pragma once

#include "pat/sim/court/tables.hpp"
#include "pat/sim/world.hpp"

#include <array>
#include <cstdint>

namespace pat::test::court_fixture {

struct Fixture {
    sim::World world;
    std::array<sim::CharacterId, 4> people;
};

sim::Date today();
sim::World make_plain_world();
sim::CharacterId person(sim::World& world, std::uint32_t house);
sim::court::Office office(sim::CharacterId holder, sim::court::OfficeTypeId type, std::uint32_t locus);
Fixture make_court_world();

}  // namespace pat::test::court_fixture
