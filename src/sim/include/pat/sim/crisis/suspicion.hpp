#pragma once

#include "pat/sim/command.hpp"
#include "pat/sim/economy/breakdown.hpp"

#include <cstdint>
#include <memory>

namespace pat::sim {
struct PortfolioRules;
class System;

namespace crisis {
enum class SuspicionReason : std::uint16_t {
    Monthly = 1,
    Organizer,
    Member,
    Accused,
    Informer,
    FalseReport,
    Claim,
    Quota,
    Event,
    Purge,
    Front
};

struct SuspicionStep {
    Suspicion row;
    std::int8_t crossed = 0;
    std::int32_t threshold = 0;
};

[[nodiscard]] SuspicionStep
suspicion_after(const World& world, DynastyId house, std::int32_t delta_x100, const CrisisBalance& balance);
[[nodiscard]] std::int32_t monthly_suspicion(const World& world,
                                             DynastyId house,
                                             const CrisisRules& rules,
                                             const CourtRules* court,
                                             const PortfolioRules& portfolios,
                                             economy::Breakdown* details = nullptr);
[[nodiscard]] std::unique_ptr<System> make_suspicion_system(std::shared_ptr<const PortfolioRules> portfolios);
[[nodiscard]] core::Result<void, CommandError> validate_suspicion(const World& world,
                                                                  DynastyId actor,
                                                                  const cmd::AdjustSuspicion& command,
                                                                  const CommandContent& content);
[[nodiscard]] Command change_suspicion(DynastyId house, std::int32_t delta_x100, SuspicionReason reason);
}  // namespace crisis
}  // namespace pat::sim
