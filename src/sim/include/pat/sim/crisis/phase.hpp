#pragma once

#include "pat/sim/command.hpp"
#include "pat/sim/crisis_rules.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace pat::sim::crisis {

enum class PhaseReason : std::uint16_t { Stability = 1, Plot, Suspicion, Illness, Vacancy, Accession, Event };

/// Quantities sampled by the monthly pass. A court input is the unweighted r_i,
/// before the stability glide. A single organizer prevents cooling, but cannot open phase two alone.
struct PhaseSignals {
    std::int32_t court_input_x100 = 0;
    std::int32_t opposition_share_pm = 0;
    std::int32_t max_suspicion_x100 = 0;
    std::size_t largest_plot = 0;
};

/// Conditions that may open a coup window. The current window can stay open under hysteresis.
struct WindowConditions {
    bool stability;
    bool illness;
    bool vacancy;
    bool away;
    bool division;
};

[[nodiscard]] WindowConditions
window_conditions(const Realm& realm, std::int32_t court_input_x100, const CrisisBalance& balance);

[[nodiscard]] std::optional<cmd::SetCrisisPhase>
next_phase(const Realm& realm, const PhaseSignals& signals, const CrisisBalance& balance, bool allow_cooling);

/// Called on the settled state of an accepted order, never on a projected or rejected value.
[[nodiscard]] std::optional<cmd::SetCrisisPhase>
phase_response(const World& world, const Command& order, const CommandContent& content);

[[nodiscard]] core::Result<void, CommandError> validate_phase(const World& world,
                                                              DynastyId actor,
                                                              const cmd::SetCrisisPhase& order,
                                                              const CommandContent& content);

void apply_phase(World& world, const cmd::SetCrisisPhase& order);

/// A vacant throne and its phase are one invariant in the world and in saves.
void set_phase(Realm& realm, std::uint8_t phase, Date today);
void record_phase_change(World& world, std::uint8_t previous);

/// Shared by the chronicle and the journal. Receipts store the numeric phase, never translated text.
inline constexpr std::int32_t kPhaseNoteBase = 4600;
[[nodiscard]] std::string_view phase_text_key(std::uint8_t phase);

}  // namespace pat::sim::crisis
