#pragma once

#include "pat/sim/command.hpp"
#include "pat/sim/crisis_rules.hpp"

#include <memory>
#include <vector>

namespace pat::sim {
class System;
}

namespace pat::sim::crisis {

inline constexpr std::int32_t kNotePlotExposed = 4202;
inline constexpr std::int32_t kNotePlotClosed = 4203;
inline constexpr std::int32_t kNoteCoupSucceeded = 4204;
inline constexpr std::int32_t kNoteCoupPartial = 4205;
inline constexpr std::int32_t kNoteCoupFailed = 4206;

[[nodiscard]] core::Result<void, CommandError>
validate_plot_source(const World& world, const Command& command, CommandSource source);

[[nodiscard]] core::Result<void, CommandError> validate_plot_command(const World& world,
                                                                     DynastyId actor,
                                                                     const cmd::StartPlot& command,
                                                                     const CommandContent& content);
void apply_plot_command(World& world,
                        DynastyId actor,
                        const cmd::StartPlot& command,
                        const CommandContent& content);

[[nodiscard]] core::Result<void, CommandError> validate_plot_command(const World& world,
                                                                     DynastyId actor,
                                                                     const cmd::JoinPlot& command,
                                                                     const CommandContent& content);
void apply_plot_command(World& world,
                        DynastyId actor,
                        const cmd::JoinPlot& command,
                        const CommandContent& content);

[[nodiscard]] core::Result<void, CommandError> validate_plot_command(const World& world,
                                                                     DynastyId actor,
                                                                     const cmd::LeavePlot& command,
                                                                     const CommandContent& content);
void apply_plot_command(World& world,
                        DynastyId actor,
                        const cmd::LeavePlot& command,
                        const CommandContent& content);

[[nodiscard]] core::Result<void, CommandError> validate_plot_command(const World& world,
                                                                     DynastyId actor,
                                                                     const cmd::ContributeToPlot& command,
                                                                     const CommandContent& content);
void apply_plot_command(World& world,
                        DynastyId actor,
                        const cmd::ContributeToPlot& command,
                        const CommandContent& content);

[[nodiscard]] core::Result<void, CommandError> validate_plot_command(const World& world,
                                                                     DynastyId actor,
                                                                     const cmd::AdvancePlot& command,
                                                                     const CommandContent& content);
void apply_plot_command(World& world,
                        DynastyId actor,
                        const cmd::AdvancePlot& command,
                        const CommandContent& content);

[[nodiscard]] core::Result<void, CommandError> validate_plot_command(const World& world,
                                                                     DynastyId actor,
                                                                     const cmd::ExecuteCoup& command,
                                                                     const CommandContent& content);
void apply_plot_command(World& world,
                        DynastyId actor,
                        const cmd::ExecuteCoup& command,
                        const CommandContent& content);

[[nodiscard]] core::Result<void, CommandError> validate_plot_command(const World& world,
                                                                     DynastyId actor,
                                                                     const cmd::ResolveCoup& command,
                                                                     const CommandContent& content);
void apply_plot_command(World& world,
                        DynastyId actor,
                        const cmd::ResolveCoup& command,
                        const CommandContent& content);

/// Close invalid plots and remove ineligible members in the tick of the change, before weekly systems.
[[nodiscard]] std::vector<Command> due_plot_departures(const World& world, const CommandContent& content);

[[nodiscard]] std::unique_ptr<System> make_plot_system(std::shared_ptr<const CrisisRules> rules);

}  // namespace pat::sim::crisis
