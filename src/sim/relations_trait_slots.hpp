#pragma once

#include <cstdint>

namespace pat::sim::relations {

// Stable slots declared by the shipped trait catalogue (data/traits/m1.pd).
enum TraitSlot : std::uint16_t {
    Ambitious = 1,
    Cautious = 2,
    Cruel = 3,
    Merciful = 4,
    Generous = 5,
    Greedy = 6,
    Devout = 7,
    Freethinker = 8,
    Proud = 9,
    Lazy = 10,
    Scholar = 11,
    Warrior = 12,
    Steward = 13,
    Courtier = 14,
    Diplomat = 15,
};

}  // namespace pat::sim::relations
