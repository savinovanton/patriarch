#pragma once

#include "pat/loc/localizer.hpp"
#include "pat/sim/marriage_candidates.hpp"
#include "pat/ui/marriage_snapshot.hpp"

namespace pat::content {
struct ScenarioDefinition;
}

namespace pat::game {

/// Display names bound to the immutable world being projected. Do not retain across snapshots.
class MarriageDisplayNames final : public sim::CandidateDisplayNames {
public:
    MarriageDisplayNames(const loc::Localizer& loc,
                         const sim::World& world,
                         const core::StringInterner* names = nullptr,
                         const content::ScenarioDefinition* campaign = nullptr);

    [[nodiscard]] std::string person_name(sim::CharacterId person) const override;
    [[nodiscard]] std::string house_name(sim::DynastyId house) const override;

private:
    const loc::Localizer& loc_;
    const sim::World& world_;
    const core::StringInterner* names_;
    const content::ScenarioDefinition* campaign_;
};

[[nodiscard]] std::vector<ui::MarriageReason> marriage_denials(const loc::Localizer& loc,
                                                               const sim::MarriageDenials& denials);

/// Boards 04 and 05. Only the snapshot and the query are read, never the live command queue.
[[nodiscard]] ui::CandidateListView candidate_list_view(const loc::Localizer& loc,
                                                        const sim::World& world,
                                                        const sim::MarriageRules& rules,
                                                        const sim::CandidateQuery& query);

/// The proposing house is explicit for the same ownership check as SendMarriageEnvoy.
/// Participant order follows the simulation, including a bride proposing to a groom.
[[nodiscard]] ui::MarriageProposalView
marriage_proposal_view(const loc::Localizer& loc,
                       const sim::World& world,
                       const sim::MarriageRules& rules,
                       sim::DynastyId actor,
                       sim::CharacterId first,
                       sim::CharacterId second,
                       bool dispensation = false,
                       const sim::FaithPolicy* faith = nullptr,
                       const core::StringInterner* names = nullptr,
                       const sim::CandidateDisplayNames* display_names = nullptr);

}  // namespace pat::game
