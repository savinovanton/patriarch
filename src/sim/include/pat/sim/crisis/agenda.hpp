#pragma once

#include "pat/sim/command.hpp"
#include "pat/sim/crisis/agenda_math.hpp"

#include <memory>
#include <optional>

namespace pat::sim {
class System;
namespace crisis {

struct AgendaStatus {
    std::int8_t level = 0;
    std::int32_t months = 0;
};

/// The active slot, including its start date. Unassigned projects have no slot.
[[nodiscard]] const AgendaItem* agenda_item(const World& world, ProjectKind project) noexcept;

/// The agenda is recurring. Report the level and the elapsed calendar months, not a completion rate.
[[nodiscard]] std::optional<AgendaStatus> agenda_status(const World& world, ProjectKind project) noexcept;

[[nodiscard]] std::unique_ptr<System> make_agenda_system(std::shared_ptr<const CrisisRules> rules);

[[nodiscard]] core::Result<void, CommandError> validate_realm_command(const World& world,
                                                                      DynastyId actor,
                                                                      const cmd::SetEmperorAgenda& command,
                                                                      const CrisisRules* rules);

void apply_realm_command(World& world, const cmd::SetEmperorAgenda& command, const CrisisRules& rules);

}  // namespace crisis
}  // namespace pat::sim
