#pragma once

#include "pat/sim/court/eligibility.hpp"
#include "pat/sim/economy/breakdown.hpp"
#include "pat/sim/names.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace pat::sim {

inline constexpr std::string_view kServantMarketStream = "court.market";
inline constexpr std::uint8_t kServantMarketCandidates = 3;
inline constexpr int kCourtMonthEpochYear = 1600;

/// Calendar encoding shared by the servant market, hires and monthly court accounts.
[[nodiscard]] constexpr std::int32_t court_month(Date date) noexcept {
    const auto parts = date.ymd();
    return (parts.year - kCourtMonthEpochYear) * 12 + parts.month - 1;
}

/// E7 name pools with given-name ids interned by intern_given_names, in pool order.
struct ServantNames {
    std::shared_ptr<const NamePools> pools;
    std::vector<core::StringId> ids;
};

struct MarketCandidate {
    core::StringId name;
    Sex sex = Sex::Male;
    std::uint16_t birth_year = 0;
    std::uint8_t skill = 0;
    std::uint8_t loyalty = 0;
    std::uint16_t wage_kop = 0;
    economy::Kopecks fee_kop = 0;
    std::uint8_t portrait = 0;

    [[nodiscard]] bool operator==(const MarketCandidate&) const = default;
};

/// Pure preview, stable within the same market month. The market month determines the birth year,
/// even on the first day of a new month while the refresh command is still queued.
[[nodiscard]] std::optional<MarketCandidate> market_candidate(const court::Meta& market,
                                                              DynastyId dynasty,
                                                              const ServantRoleDef& role,
                                                              std::uint8_t index,
                                                              const ServantNames& names);

/// Amount posted on signing. The regular monthly wage is first due after the month of hire.
[[nodiscard]] economy::Breakdown hire_cost(const MarketCandidate& candidate);

struct HireCheck {
    /// Absent before the first market refresh or when its name content is unavailable.
    std::optional<MarketCandidate> candidate;
    OfficeDenials denials;
};

/// Shared preview and validation of market role, capacity and payment for an existing living house.
[[nodiscard]] HireCheck check_hire(const World& world,
                                   const CourtRules& rules,
                                   const ServantNames* names,
                                   DynastyId dynasty,
                                   court::ServantRole role,
                                   std::uint8_t index);

/// Preview a hire after releasing an existing servant of this house in the same role. Ordinary
/// command validation always uses check_hire and cannot use this capacity allowance.
[[nodiscard]] HireCheck check_servant_replacement(const World& world,
                                                  const CourtRules& rules,
                                                  const ServantNames* names,
                                                  DynastyId dynasty,
                                                  court::ServantId servant,
                                                  std::uint8_t index);

}  // namespace pat::sim
