#pragma once

#include "pat/sim/command.hpp"
#include "pat/sim/crisis/denunciation_math.hpp"

#include <cstdint>
#include <vector>

namespace pat::sim::crisis {

/// Persisted in the reporting house's chronicle. The low digit is the resolution code.
inline constexpr std::int32_t kReportNoteBase = 4400;

[[nodiscard]] core::Result<void, CommandError>
validate_report(const World&, DynastyId, const cmd::Denounce&, const CommandContent&);
[[nodiscard]] core::Result<void, CommandError>
validate_report(const World&, DynastyId, const cmd::ResolveDenunciation&, const CommandContent&);

/// Expired houses close the case without penalties. Exactly one draw is supplied by the opening phase.
[[nodiscard]] bool investigation_due(const World&, const Denunciation&);
[[nodiscard]] cmd::ResolveDenunciation
resolve_report(const World&, const Denunciation&, const CommandContent&, std::uint16_t roll);
void file_report(World&, DynastyId, const cmd::Denounce&, const CrisisBalance&);
void close_report(World&, const cmd::ResolveDenunciation&);

/// For a confirmed report these two houses receive their own effects instead of ordinary exposure.
struct Disclosure {
    PlotId plot = 0;
    DynastyId accused{};
    DynastyId informer{};
};
[[nodiscard]] Disclosure investigation_effects(const World&,
                                               const Command&,
                                               const CommandContent&,
                                               const Disclosure& parent,
                                               std::vector<Command>& effects);

/// The two-month delay follows the first public rumour, not the creation date of a secret plot.
[[nodiscard]] bool
can_publish_rumour(const World&, const Plot&, std::int32_t exposure_x100, const CrisisBalance&);
void update_rumour(World&, const Plot& previous, const Plot& next, const CrisisBalance&);
void clear_rumour(World&, PlotId plot);
[[nodiscard]] bool rumour_due(const World&, const Plot&);
}  // namespace pat::sim::crisis
