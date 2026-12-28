#pragma once

#include "pat/sim/command.hpp"
#include "pat/sim/court/eligibility.hpp"
#include "pat/sim/court/tables.hpp"
#include "pat/sim/economy/breakdown.hpp"

#include <optional>

namespace pat::sim {

class World;
struct CourtRules;
struct OfficeDef;

namespace court {

enum class AppointmentEligibility { Regular, Exceptional, Ineligible };

/// The same hard requirements and bounded exceptions apply to all contenders for this seat.
[[nodiscard]] AppointmentEligibility appointment_eligibility(const World& world,
                                                             const CourtRules& rules,
                                                             const OfficeDef& office,
                                                             std::uint32_t locus,
                                                             CharacterId candidate,
                                                             bool allow_exception,
                                                             const TraitCatalog* traits,
                                                             DynastyId petitioner = {},
                                                             OfficeDenials* explanation = nullptr);

/// The eight terms of the emperor's utility (§8.2). An absent petition supplies no backing.
/// This scores a living candidate. Eligibility is checked separately.
[[nodiscard]] Contender office_score(const World& world,
                                     const CourtRules& rules,
                                     const OfficeDef& office,
                                     CharacterId candidate,
                                     CharacterId emperor,
                                     bool exceptional = false,
                                     const Petition* petition = nullptr);

struct PartyStandings;

/// Batch comparisons share a single party snapshot taken before the grant.
[[nodiscard]] Contender office_score(const World& world,
                                     const CourtRules& rules,
                                     const OfficeDef& office,
                                     CharacterId candidate,
                                     CharacterId emperor,
                                     const PartyStandings& parties,
                                     bool exceptional,
                                     const Petition* petition);

/// Explain the same terms regardless of whether they are freshly computed or stored in a decision.
[[nodiscard]] economy::Breakdown office_score_breakdown(const Contender& contender);

/// Convert a validated appointment into the ordinary office command before the petitions disappear.
[[nodiscard]] cmd::AssignOffice
decided_assignment(const World& world, const Vacancy& vacancy, const cmd::DecideAppointment& command);

/// Rank the present candidates for an existing emperor-appointed vacancy. The caller checks whether
/// the decision is due. The first contender is the highest-ranked candidate.
[[nodiscard]] std::optional<cmd::DecideAppointment>
appointment_decision(const World& world,
                     const CourtRules& rules,
                     const Vacancy& vacancy,
                     CharacterId emperor,
                     const TraitCatalog* traits = nullptr);

}  // namespace court
}  // namespace pat::sim