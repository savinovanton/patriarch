#pragma once

#include "pat/loc/localizer.hpp"
#include "pat/sim/succession_commands.hpp"
#include "pat/ui/succession_snapshot.hpp"

#include <string_view>

namespace pat::content {
struct ScenarioDefinition;
}

namespace pat::game {

/// Shared wording for the character card and the house council.
[[nodiscard]] std::string_view succession_law_key(sim::SuccessionLaw law);
[[nodiscard]] const char* succession_note_key(sim::SuccessionLaw law);
[[nodiscard]] std::string_view succession_reason_key(sim::HeirReason reason);
[[nodiscard]] ui::Explanation succession_explanation(const loc::Localizer& loc,
                                                     const sim::economy::Breakdown& breakdown,
                                                     bool signed_total = false);

struct SuccessionSelection {
    sim::CharacterId heir;
    sim::CharacterId guardian;
    const sim::MarriageRules* marriage = nullptr;
    const core::StringInterner* names = nullptr;
    const content::ScenarioDefinition* campaign = nullptr;
};

/// The dynasty is the acting house. Project commands for the selected member without mutating the
/// world. A missing selection leaves the exact "heir required" denial on the corresponding actions.
[[nodiscard]] ui::SuccessionView succession_view(const loc::Localizer& loc,
                                                 const sim::World& world,
                                                 const sim::SuccessionRules& rules,
                                                 sim::DynastyId dynasty,
                                                 const SuccessionSelection& selection = {});

}  // namespace pat::game
