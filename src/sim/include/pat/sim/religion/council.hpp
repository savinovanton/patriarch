#pragma once

#include "pat/core/result.hpp"
#include "pat/sim/religion/tables.hpp"

namespace pat::sim {
class World;
struct CommandError;
struct TickContext;

namespace cmd {
struct AdvanceChurchHead;
}

namespace economy {
class Breakdown;
}

namespace religion {

struct CouncilPressure {
    HeadForm form;
    std::int32_t pressure_x100;
};

/// One monthly pressure step. A convened Council or a permanent head keeps the current pressure.
[[nodiscard]] CouncilPressure council_pressure(const ChurchState& church,
                                               const ReligionRules& rules,
                                               std::int32_t emperor_authority_x100,
                                               economy::Breakdown* explanation = nullptr);

/// The approval probability for a form. Does not advance the random stream.
[[nodiscard]] std::uint16_t emperor_church_consent_pm(const World& world,
                                                      HeadForm form,
                                                      const ReligionRules& rules,
                                                      economy::Breakdown* explanation = nullptr);

/// Selects a new eligible agenda when a permanent head makes the restoration agenda unavailable.
[[nodiscard]] ChurchAgenda
agenda_after_council(const World& world, const ChurchState& church, const ReligionRules& rules);

void convene_council(const World& world,
                     TickContext& context,
                     const ReligionRules& rules,
                     CouncilPressure pressure);
void council_transitions(World& world, TickContext& context, const ReligionRules& rules);

[[nodiscard]] core::Result<void, CommandError>
validate_council(const World& world, const cmd::AdvanceChurchHead& command, const ReligionRules& rules);
void apply_council(World& world, const cmd::AdvanceChurchHead& command, const ReligionRules& rules);

}  // namespace religion
}  // namespace pat::sim
