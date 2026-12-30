#pragma once

#include "pat/sim/world.hpp"

#include <cstdint>

namespace pat::test::family_fixture {

sim::Date fixture_date();
sim::CharacterId person(sim::World& world,
                        sim::DynastyId house,
                        sim::Sex sex = sim::Sex::Male,
                        int year = 1670,
                        sim::CharacterId father = {},
                        sim::CharacterId mother = {});
sim::family::Negotiation proposal(sim::World& world, std::uint32_t house = 0);
sim::World make_family_save_world();

}  // namespace pat::test::family_fixture
