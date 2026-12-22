#pragma once

#include "pat/sim/entity_ids.hpp"
#include "pat/ui/house_council_snapshot.hpp"

namespace pat::core {
class StringInterner;
}

namespace pat::loc {
class Localizer;
}

namespace pat::sim {
class World;
struct MarriageRules;
struct SuccessionRules;
}  // namespace pat::sim

namespace pat::game {

/// Projects the selected house from an immutable snapshot. Unknown houses have no members or history.
[[nodiscard]] ui::HouseCouncilSnapshot house_council_snapshot(const loc::Localizer& loc,
                                                              const sim::World& world,
                                                              sim::DynastyId dynasty,
                                                              const sim::SuccessionRules& succession,
                                                              const sim::MarriageRules* marriage = nullptr,
                                                              const core::StringInterner* names = nullptr);

}  // namespace pat::game
