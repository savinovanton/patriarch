#pragma once

#include "pat/sim/court/tables.hpp"
#include "pat/sim/court_rules.hpp"
#include "pat/sim/court_text.hpp"
#include "pat/sim/date.hpp"
#include "pat/sim/entity_ids.hpp"

#include <cstdint>
#include <vector>

// Eligibility of a candidate for an office seat (E10-T05, docs/dev/court-model.md sections 7.3 and 8.1,
// decision D9). One pure function returns EVERY reason a candidate cannot take a seat; the candidate
// search, `validate` of the commands, the systems, the AI and the "Court" window all call it, so the
// window shows the same reasons the command refuses with. No random draws, no mutation, no floating
// point.

namespace pat::sim {

class World;
class FaithPolicy;
struct TraitCatalog;

namespace religion {

/// Whether current Church policy bars the house from new faith-restricted office appointments.
[[nodiscard]] bool house_barred_from_office(const World& world, DynastyId house);

}  // namespace religion

/// One reason with the two numbers of its text (section 7.3): e.g. SkillTooLow {Skill, level}.
struct OfficeDenial {
    CourtDenial code = CourtDenial::None;
    std::int32_t a = 0;
    std::int32_t b = 0;

    [[nodiscard]] bool operator==(const OfficeDenial&) const = default;
};

/// All reasons, ascending by (code, a); empty = eligible. Not truncated.
using OfficeDenials = std::vector<OfficeDenial>;

/// Who asks and when (section 8.1). The defaults are "the system, today".
struct OfficeEligibilityContext {
    /// The day of the check; kNoDate = World::today().
    Date on = kNoDate;
    /// A petitioning dynasty: the candidate must be its member (NotInHouse). Invalid = no petition.
    DynastyId petitioner;
    /// An office being rechecked (its holder, the system court.holders, invariant C-3): the office is
    /// ignored by SeatOccupied and AlreadyHoldsOffice. Faith restrictions and feud refusal apply to new
    /// appointments. 0 = none.
    court::OfficeId recheck_office = 0;
    /// An additional faith check when both fields are supplied: faith->allows(candidate, faith_reference).
    /// The reference is the appointer, normally the emperor.
    const FaithPolicy* faith = nullptr;
    CharacterId faith_reference;
};

/// Selection and the final assignment must agree about the trait attached to a seat.
[[nodiscard]] bool office_trait_available(const World& world,
                                          const OfficeDef& definition,
                                          CharacterId candidate,
                                          const TraitCatalog* traits);

/// Soft reasons (RankTooLow, SkillTooLow) are waived "in exceptional order"; every other reason is
/// hard (section 8.1).
[[nodiscard]] bool is_soft_office_denial(CourtDenial code) noexcept;

/// True when the denials forbid the appointment: any hard reason, or a soft one without `exceptional`.
/// A petition never passes `exceptional` (section 7.4); only the system or the emperor may.
[[nodiscard]] bool office_denials_block(const OfficeDenials& denials, bool exceptional) noexcept;

/// The seat exists for the current region, owner and date, regardless of occupancy.
[[nodiscard]] bool court_seat_open(const World& world, const OfficeDef& definition, std::uint32_t locus);

/// Date-window denial for the given day, or None when the type is open.
[[nodiscard]] OfficeDenial office_date_denial(const OfficeDef& definition, Date on) noexcept;

/// The reasons `candidate` cannot hold seat (`type`, `locus`), all of them, ascending by (code, a):
///   * person (1...14): NotAlive; TooYoung {age, min_age}; SexNotAllowed; RankTooLow {honor, min_honor};
///     SkillTooLow {Skill, level} per skill; ForbiddenTrait {trait} per trait; Tonsured; Disowned;
///     Disgraced {days left}; FaithMismatch; AlreadyHoldsOffice {type held}; NotInHouse (with a
///     petitioner); ChildHead (head of his dynasty under kComingOfAgeYears); FeudRefusal;
///   * seat (20...26): NoSuchOfficeType (then nothing else); NoSuchSeat; SeatOccupied;
///     DateWindowClosed {days until the window opens, 0 = closed for good}.
/// An unknown or dead candidate gives NotAlive and the seat reasons only (his columns are not current).
/// `max_offices_per_person` does not count the favourite, who may hold one other office.
[[nodiscard]] OfficeDenials check_office_eligibility(const World& world,
                                                     const CourtRules& rules,
                                                     court::OfficeTypeId type,
                                                     std::uint32_t locus,
                                                     CharacterId candidate,
                                                     const OfficeEligibilityContext& context = {});

}  // namespace pat::sim
