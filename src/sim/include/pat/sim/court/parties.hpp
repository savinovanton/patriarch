#pragma once

#include "pat/sim/court/tables.hpp"
#include "pat/sim/court_text.hpp"
#include "pat/sim/economy/breakdown.hpp"

#include <array>
#include <cstdint>

namespace pat::sim {
class World;
struct CourtRules;
namespace crisis {
struct CrisisBalance;
}

namespace court {

struct PartyStanding {
    std::int64_t strength = 0;
    std::uint32_t houses = 0;
    std::int32_t share_pm = 0;         ///< Political weight, truncated for simulation.
    std::int32_t share_percent = 0;    ///< UI, largest remainders with stable party order.
    std::int32_t office_share_pm = 0;  ///< Share of all active court seats, including independent seats.
    std::int32_t cohesion_pm = 500;
    std::int32_t heads = 0;
    std::int64_t opinion_sum_raw = 0;  ///< Opinions of living house heads toward the sovereign.

    [[nodiscard]] std::int32_t loyalty_term_x100(const crisis::CrisisBalance& balance) const;
};

struct PartyStandings {
    std::array<PartyStanding, kLastParty> rows{};
    [[nodiscard]] const PartyStanding* find(Party party) const;
    [[nodiscard]] std::int32_t opposition_share_pm(const crisis::CrisisBalance& balance) const;
};

/// One read of current membership for the whole monthly pass or a set of candidates.
[[nodiscard]] PartyStandings party_standing(const World&, const CourtRules&, CharacterId sovereign = {});
/// The published integer share includes the largest-remainder adjustment, unlike the sim share.
[[nodiscard]] economy::Breakdown party_standing_breakdown(const PartyStanding& row);
[[nodiscard]] std::int32_t party_support_days_left(const World&, const CourtRules&, DynastyId petitioner);
[[nodiscard]] Party party_of(const World&, DynastyId);
[[nodiscard]] CourtDenial party_support_denial(const World&, const CourtRules&, DynastyId petitioner);

/// The two party-dependent terms of appointment utility (14005 / 14008), in points.
/// No party flag means no petition backing. Favourite patronage remains independent.
[[nodiscard]] economy::Breakdown party_utility(const World&,
                                               const CourtRules&,
                                               const PartyStandings&,
                                               DynastyId candidate,
                                               DynastyId petitioner,
                                               std::uint8_t flags);
}  // namespace court
}  // namespace pat::sim
