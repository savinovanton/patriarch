#pragma once

#include "pat/sim/command.hpp"

#include <memory>
#include <optional>

namespace pat::sim {
class System;
class World;

namespace court {

/// Choose a single legal bid from the visible court, without advancing the calendar or spending.
[[nodiscard]] std::optional<cmd::PetitionForOffice>
plan_office_petition(const World& world, DynastyId house, const CommandContent& content);

/// Daily adapter for the monthly house slot. The owning scenario opts into this planner.
[[nodiscard]] std::unique_ptr<System> make_petition_ai_system();

}  // namespace court
}  // namespace pat::sim
