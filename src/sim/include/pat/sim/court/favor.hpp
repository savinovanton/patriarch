#pragma once

#include "pat/sim/economy/breakdown.hpp"
#include "pat/sim/entity_ids.hpp"

#include <cstdint>
#include <memory>
#include <string_view>

namespace pat::sim {

class EmperorSource;
class Simulation;
class World;
struct CourtRules;

namespace court {

struct Household {
    std::int32_t offices = 0;
    std::int32_t disgraced = 0;
    bool active = false;
    bool arrears = false;
};

/// Current office, disgrace and service totals shared by favor and loyalty.
[[nodiscard]] Household household(const World& world, DynastyId dynasty);

inline constexpr std::string_view kFavorSystemName = "court.favor";

/// The real favor change from a gift, including the remaining monthly allowance.
[[nodiscard]] economy::Breakdown
gift_preview(const World& world, const CourtRules& rules, DynastyId dynasty, std::int64_t amount_kop);

/// Require room for both ledger lines before admitting a paid petition.
[[nodiscard]] bool can_pay_petition_gift(const World& world, DynastyId dynasty, std::int64_t amount_kop);
void pay_petition_gift(World& world, DynastyId dynasty, std::int64_t amount_kop);

/// Reverse a petition's gift on both ledger lines, returning the amount actually refunded.
[[nodiscard]] std::int64_t refund_petition_gift(World& world, DynastyId dynasty, std::int64_t amount_kop);

/// Transfers a fraction of a house's positive treasury to the crown, subject to posting limits.
[[nodiscard]] std::int64_t confiscate_to_crown(World& world, DynastyId dynasty, std::int32_t share_pm);
/// The seven monthly sources and any final clamping, in hundredths of a point.
[[nodiscard]] economy::Breakdown monthly_favor(const World& world,
                                               const CourtRules& rules,
                                               DynastyId dynasty,
                                               const EmperorSource* emperor = nullptr);

/// Petition patronage (term 14008). An invalid petitioner means the emperor's own nomination.
[[nodiscard]] std::int32_t
favourite_candidate_bonus(const World& world, const CourtRules& rules, DynastyId petitioner);

/// Candidate attitude (term 14002) before any personal-opinion contribution.
[[nodiscard]] economy::Breakdown
candidate_attitude(const World& world, const CourtRules& rules, DynastyId candidate_house);

[[nodiscard]] std::int8_t
favor_crossing(const World& world, const CourtRules& rules, DynastyId dynasty, std::int32_t delta_x100);

void install_favor_system(Simulation& simulation,
                          std::shared_ptr<const CourtRules> rules,
                          std::shared_ptr<const EmperorSource> emperor);

}  // namespace court
}  // namespace pat::sim
