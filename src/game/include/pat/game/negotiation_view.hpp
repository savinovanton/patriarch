#pragma once

#include "pat/loc/localizer.hpp"
#include "pat/sim/marriage_negotiations.hpp"
#include "pat/ui/diplomacy_window.hpp"
#include "pat/ui/negotiation_snapshot.hpp"

#include <optional>

namespace pat::sim {
class CandidateDisplayNames;
}

namespace pat::game {

[[nodiscard]] ui::NegotiationStateView
negotiation_state_view(const loc::Localizer& loc,
                       const sim::World& world,
                       const sim::MarriageRules& rules,
                       sim::DynastyId house,
                       const sim::FaithPolicy* faith = nullptr,
                       const sim::CandidateDisplayNames* display_names = nullptr);

/// Refreshes marriage entries for the active player house while preserving other incoming offers.
/// A negotiation id limits the marriage entries to the selected family member's proposal and
/// presents the detailed terms for the focused response. The caller owns the snapshot revision.
bool refresh_marriage_inbox(ui::DiplomacySnapshot& snapshot,
                            const loc::Localizer& loc,
                            const sim::World& world,
                            const sim::MarriageRules& rules,
                            sim::DynastyId active_house,
                            const sim::FaithPolicy* faith = nullptr,
                            std::optional<sim::family::NegotiationId> selected = std::nullopt,
                            const sim::CandidateDisplayNames* display_names = nullptr);

/// Translates an answer to the exact marriage offer shown in this snapshot. The application
/// submits it as active_house through the ordinary command queue.
[[nodiscard]] std::optional<sim::cmd::RespondMarriage>
marriage_inbox_response(const sim::World& world,
                        const sim::MarriageRules& rules,
                        sim::DynastyId active_house,
                        const ui::DiplomacySnapshot& shown,
                        const ui::DiplomacyRequest& request,
                        const sim::FaithPolicy* faith = nullptr);

}  // namespace pat::game
