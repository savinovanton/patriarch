#pragma once

#include "pat/sim/world.hpp"

namespace pat::test {

// Reuse the established, nonempty save fixtures across the section regression corpus.
sim::World family_save_world();
sim::World economy_save_world();
sim::World event_save_world();
sim::World court_save_world();
sim::World religion_save_world();

}  // namespace pat::test
