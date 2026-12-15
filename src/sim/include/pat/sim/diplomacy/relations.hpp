#pragma once

#include "pat/sim/command.hpp"
#include "pat/sim/system.hpp"

#include <memory>

namespace pat::sim::diplomacy {

struct DiplomacyRules;

inline constexpr std::string_view kDecaySystemName = "diplomacy.decay";

[[nodiscard]] core::Result<void, CommandError>
validate_adjust_relation(const World& world,
                         const DiplomacyRules& rules,
                         DynastyId actor,
                         const cmd::AdjustRelation& adjustment,
                         CommandSource source = CommandSource::Internal);

/// The command boundary records failed internal reactions, even when it rejects them before applying.
void record_adjust_relation_rejection(World& world,
                                      const cmd::AdjustRelation& adjustment,
                                      const CommandError& error);
void apply_adjust_relation(World& world,
                           const DiplomacyRules& rules,
                           DynastyId actor,
                           const cmd::AdjustRelation& adjustment);

/// Runs daily so each house can be processed on its monthly calendar slot.
[[nodiscard]] std::unique_ptr<System> make_decay_system(const DiplomacyRules& rules);

}  // namespace pat::sim::diplomacy
