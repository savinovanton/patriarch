#pragma once

#include "pat/sim/court/tables.hpp"
#include "pat/sim/court_rules.hpp"

#include <cstdint>
#include <optional>
#include <vector>

namespace pat::sim {
class World;
class EmperorSource;

namespace court {
struct OfficeEffects {
    std::int32_t crown_income_permille = 0;
    std::int32_t crown_expense_permille = 0;
    std::int32_t court_cohesion_x100 = 0;
    std::int32_t council_vote_weight = 0;
    [[nodiscard]] bool operator==(const OfficeEffects&) const = default;
};

/// Eligibility for a continuing effect, independent of the requirements for a new appointment.
[[nodiscard]] bool active_office(const World& world, const OfficeDef& definition, const Office& office);

/// Uses the occupied-seat index maintained by the office commands. Compute once per economic batch.
[[nodiscard]] OfficeEffects office_effects(const World& world, const CourtRules& rules);

/// Occupied guard seats in (office type, locus) order. E12 owns the actual control calculation.
[[nodiscard]] std::vector<CharacterId> guard_commanders(const World& world, const CourtRules& rules);
/// One seat's house opinion of the emperor in whole points (-100..100). E12 applies the vacancy
/// penalty to each empty colonel seat and must not substitute a general or a neutral opinion.
[[nodiscard]] std::optional<std::int32_t> guard_commander_loyalty(const World& world,
                                                                  const CourtRules& rules,
                                                                  OfficeTypeId type,
                                                                  std::uint32_t locus,
                                                                  const EmperorSource* emperor = nullptr);
}  // namespace court
}  // namespace pat::sim
