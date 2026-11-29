#pragma once

#include "pat/sim/court_rules.hpp"
#include "pat/sim/world.hpp"

#include <cstdint>
#include <string>
#include <vector>

// The court invariants that need the rules (docs/dev/court-model.md section 12), next to the structural
// ones World::check_invariants() checks without them. E10-T02 covers the parts of C-2, C-4...C-7 and
// C-13 that depend on CourtRules: known office types, servant roles and parties; seats valid for the seat
// rule of their type (fixed seat numbers, crown provinces of the listed kinds); seats of a type within
// its bound; offices per person, postponements, petitions per dynasty, servants per role and services
// within the limits of the balance. E10-T05 adds C-3: a holder without the "exceptional" or "by the
// system" flag meets the hard requirements of his type (check_office_eligibility). C-8 (the trait
// `disgraced`) and the date windows of the seats are checked by the tasks that write them.

namespace pat::sim {

/// Why a seat (type, locus) cannot exist under the rules (a fixed seat number out of range, an unknown
/// province, a province not the crown's or not of a kind of the office), or nullptr. `province_seat` is
/// the flag of an office row; vacancies, portfolios and eligibility pass nullptr (the seat rule decides).
[[nodiscard]] const char*
court_seat_problem(const World& world, const OfficeDef& def, std::uint32_t locus, const bool* province_seat);

/// Empty when every rule-dependent court invariant holds; otherwise human-readable violations.
[[nodiscard]] std::vector<std::string> check_court_invariants(const World& world, const CourtRules& rules);

}  // namespace pat::sim
