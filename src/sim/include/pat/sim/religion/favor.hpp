#pragma once

#include "pat/sim/command.hpp"
#include "pat/sim/economy/breakdown.hpp"

#include <cstdint>
#include <optional>
#include <vector>

namespace pat::sim::religion {

/// Applies the stance ceiling and records newly crossed favour bands. The caller stores the row.
void change_favor(World& world, DynastyFaithRow& row, std::int64_t delta_x100, const ReligionRules& rules);

/// Explains monthly donation gains and the projected monthly drift and event adjustment.
[[nodiscard]] economy::Breakdown favor_breakdown(const World& world,
                                                 const ReligionRules& rules,
                                                 DynastyId house,
                                                 std::int32_t event_delta_x100 = 0);

inline constexpr std::uint16_t kBlessing = 21600;

/// Whole blessing points granted to a claimant's house. The optional explanation uses Q16.16 points.
[[nodiscard]] std::int32_t church_blessing(const World& world,
                                           const ReligionRules& rules,
                                           DynastyId claimant_house,
                                           economy::Breakdown* explain = nullptr);

/// Imperial favour cost for a patriarchal Council donation when court rules are installed.
[[nodiscard]] std::optional<cmd::AdjustFavor>
donation_favor_cost(const World& world, const cmd::DonateToChurch& command, const CommandContent& content);

/// Runs one daily slice of the monthly favour drift.
void tick_favor(World& world, const ReligionRules& rules, std::vector<LogEntry>* events = nullptr);

}  // namespace pat::sim::religion
