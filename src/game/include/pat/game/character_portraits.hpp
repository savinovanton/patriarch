#pragma once

#include "pat/sim/demography.hpp"
#include "pat/sim/entity_ids.hpp"

#include <string>
#include <vector>

namespace pat::content {
struct ScenarioDefinition;
}
namespace pat::sim {
class World;
}

namespace pat::game {

/// UI-only portrait selection for one immutable world snapshot. Build once for a list of people:
/// construction is O(N), lookup O(1). No RNG or simulation state is changed.
/// Each destination stage reserves blocks by starting life stage: its original cohort first,
/// then younger cohorts down to children, with CharacterId order inside each block. Counts
/// include deceased identities and people without portraits. Only the final child cohort can
/// grow through later births, so births, deaths and other people's ageing cannot renumber an
/// existing block. Opening assignments are unchanged; younger cohorts avoid the destination's
/// reserved portraits until the finite artwork pool wraps deterministically. Uniqueness is
/// guaranteed for the opening M1 roster, not after a stage's historical reservations exhaust it.
class CharacterPortraitIndex {
public:
    explicit CharacterPortraitIndex(const sim::World& world,
                                    const content::ScenarioDefinition* campaign = nullptr,
                                    const sim::DemographyRules& demography = sim::kDefaultDemography);

    /// Trusted filename relative to art/, or empty for a person without a simulation portrait.
    [[nodiscard]] const std::string& file(sim::CharacterId person) const noexcept;

private:
    std::vector<std::string> files_;
};

}  // namespace pat::game
