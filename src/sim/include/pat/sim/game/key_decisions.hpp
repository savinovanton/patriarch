#pragma once

#include "pat/sim/command.hpp"
#include "pat/sim/game/tables.hpp"

#include <cstddef>

namespace pat::sim {
namespace events {
class Dispatcher;
}

namespace game {

/// Compute the player's score and the supporting figures from one read of the house.
[[nodiscard]] DecisionSnapshot decision_snapshot(const World& world,
                                                 const GameRules& rules,
                                                 DynastyId house,
                                                 const SuccessionRules& succession);

/// Only a validated external order can supply the before image and the target before it disappears.
void capture_player_decision(const World& world,
                             const Command& order,
                             const CommandContent& content,
                             CommandChanges& changes,
                             std::size_t log_index);

[[nodiscard]] cmd::RecordKeyDecision decision_receipt(const KeyDecision& row) noexcept;

/// Daily, after all systems. Match transient data to the accepted journal entries and successful
/// event resolutions. Complete only snapshots whose observation period has actually elapsed.
void finish_key_decisions(World& world,
                          const CommandContent& content,
                          CommandChanges& changes,
                          const events::Dispatcher* events,
                          CommandLog& log,
                          ApplyStats& internal);

}  // namespace game
}  // namespace pat::sim
