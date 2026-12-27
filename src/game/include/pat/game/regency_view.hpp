#pragma once

#include "pat/sim/entity_ids.hpp"
#include "pat/ui/regency_snapshot.hpp"

namespace pat::content {
struct ScenarioDefinition;
}

namespace pat::core {
class StringInterner;
}

namespace pat::loc {
class Localizer;
}

namespace pat::sim {
class World;
struct SuccessionRules;
struct TraitCatalog;
}  // namespace pat::sim

namespace pat::game {

/// Read-only projection of an active regency and its dismissal verdict from a World snapshot.
[[nodiscard]] ui::RegencyView regency_view(const loc::Localizer& loc,
                                           const sim::World& world,
                                           const sim::SuccessionRules& rules,
                                           sim::DynastyId dynasty,
                                           const sim::TraitCatalog* traits = nullptr,
                                           const core::StringInterner* names = nullptr,
                                           const content::ScenarioDefinition* campaign = nullptr);

}  // namespace pat::game
