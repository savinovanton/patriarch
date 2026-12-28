#pragma once

#include "pat/sim/command.hpp"

#include <memory>
#include <optional>

namespace pat::sim {
class System;
class World;
struct CourtRules;

namespace court {

/// Only the actor's proposal and the publicly quoted gap are visible outside the court.
struct PetitionPlan {
    cmd::PetitionForOffice order;
    std::int32_t score = 0;
    std::int32_t gap = 0;
    std::int32_t remaining = 0;
};

/// The court caps and the outstanding debt check apply both to patronage and to bid backing.
[[nodiscard]] economy::Kopecks
gift_amount(const World& world, DynastyId house, const CourtRules& rules, std::int32_t share_pm);

/// E17 can quote one open seat at a time. E10 uses the same eligibility, ranking and backing helpers.
[[nodiscard]] std::optional<PetitionPlan> suggest_petition(const World& world,
                                                           DynastyId house,
                                                           const CommandContent& content,
                                                           VacancyId vacancy,
                                                           std::int32_t share_pm);

/// Choose a single legal bid from the visible court, without advancing the calendar or spending.
[[nodiscard]] std::optional<cmd::PetitionForOffice>
plan_office_petition(const World& world, DynastyId house, const CommandContent& content);

/// Daily adapter for the monthly house slot. The owning scenario opts into this planner.
[[nodiscard]] std::unique_ptr<System> make_petition_ai_system();

}  // namespace court
}  // namespace pat::sim
