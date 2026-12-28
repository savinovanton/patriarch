#pragma once

#include "pat/sim/court/appointment.hpp"
#include "pat/sim/court/eligibility.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace pat::sim::court {

/// The leading contender's term minus ours. Positive values are disadvantages.
struct PetitionDifference {
    std::size_t term = 0;
    std::int32_t gap = 0;
};

struct PetitionPreview {
    OfficeDenials eligibility;
    economy::Breakdown utility;
    std::vector<Contender> rank_among;
    std::size_t rank = 0;  ///< 1-based position today, zero for an inadmissible petition.
    std::int32_t points_needed = 0;
    /// Additional kopecks to lead, null if even the largest allowed gift would not suffice.
    std::optional<economy::Kopecks> additional_gift_kop;
    std::array<PetitionDifference, kDecisionTerms> shortfall{};
};

/// Uses the emperor's current shortlist, including petitions and self-nominations.
[[nodiscard]] PetitionPreview petition_preview(const World& world,
                                               DynastyId actor,
                                               const cmd::PetitionForOffice& command,
                                               const CommandContent& content);

/// Insertion limits are shared by World and the command preview.
[[nodiscard]] CourtDenial petition_capacity(
    const World& world, DynastyId actor, VacancyId vacancy, CharacterId candidate, std::size_t house_limit);

/// Resolve submission terms without changing the table, treasury, influence or party cooldown.
[[nodiscard]] OfficeDenials petition_denials(const World& world,
                                             DynastyId actor,
                                             const cmd::PetitionForOffice& command,
                                             const CommandContent& content);
[[nodiscard]] Petition proposed_petition(const World& world,
                                         DynastyId actor,
                                         const cmd::PetitionForOffice& command,
                                         const CommandContent& content);

}  // namespace pat::sim::court
