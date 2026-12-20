#include "pat/game/house_standing.hpp"

#include "pat/game/world_view.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/sim/court/office_honor.hpp"
#include "pat/sim/events/character_effects.hpp"
#include "pat/sim/marriage_negotiations.hpp"
#include "pat/sim/marriage_score.hpp"
#include "pat/sim/marriage_tonsure.hpp"
#include "pat/sim/marriage_weddings.hpp"
#include "pat/sim/succession_commands.hpp"
#include "pat/sim/succession_disputes.hpp"
#include "pat/sim/succession_regency.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <ranges>

namespace pat::game {
namespace {

struct StandingReasonText {
    sim::StandingReason code;
    std::string_view key;
};

constexpr std::array kStandingReasons{
    StandingReasonText{sim::kStandingReasonMonthlyDrift, "house.standing.reason.monthly_drift"},
    StandingReasonText{sim::kStandingReasonLoanOverdue, "house.standing.reason.loan_overdue"},
    StandingReasonText{sim::kStandingReasonBankruptcy, "house.standing.reason.bankruptcy"},
    StandingReasonText{sim::kStandingReasonQuotaShort, "house.standing.reason.quota_short"},
    StandingReasonText{sim::kStandingReasonHouseConflict, "house.standing.reason.house_conflict"},
    StandingReasonText{sim::kStandingReasonReconciliation, "house.standing.reason.reconciliation"},
    StandingReasonText{sim::kStandingReasonEnvoyDispensation, "house.standing.reason.dispensation"},
    StandingReasonText{sim::kStandingReasonThirdMarriage, "house.standing.reason.third_marriage"},
    StandingReasonText{sim::kStandingReasonBetrothalBroken, "house.standing.reason.betrothal_broken"},
    StandingReasonText{sim::kStandingReasonTonsure, "house.standing.reason.tonsure"},
    StandingReasonText{sim::kStandingReasonWeddingRank, "house.standing.reason.wedding_rank"},
    StandingReasonText{sim::kStandingReasonLawReform, "house.standing.reason.law_reform"},
    StandingReasonText{sim::kStandingReasonDisown, "house.standing.reason.disown"},
    StandingReasonText{sim::kStandingReasonDisputeMonthly, "house.standing.reason.dispute_monthly"},
    StandingReasonText{sim::kStandingReasonDisputeResolved, "house.standing.reason.dispute_resolved"},
    StandingReasonText{sim::kStandingReasonRegentDismissed, "house.standing.reason.regent_dismissed"},
    StandingReasonText{sim::kStandingReasonUsurpation, "house.standing.reason.usurpation"},
    StandingReasonText{sim::kStandingReasonAppointmentSkip, "house.standing.reason.appointment_skip"},
    StandingReasonText{sim::kStandingReasonFemaleHead, "house.standing.reason.female_head"},
    StandingReasonText{sim::kStandingReasonUnequalPartition, "house.standing.reason.unequal_partition"},
    StandingReasonText{sim::court::kOfficeAssignedHonorReason, "house.standing.reason.office_assigned"},
    StandingReasonText{sim::court::kOfficeDismissedHonorReason, "house.standing.reason.office_dismissed"},
    StandingReasonText{sim::court::kOfficeMonthlyHonorReason, "house.standing.reason.office_monthly"},
    StandingReasonText{sim::events::kStandingReasonEvent, "house.standing.reason.event"},
};

std::string_view standing_reason_key(sim::StandingReason code) {
    const auto found = std::ranges::find(kStandingReasons, code, &StandingReasonText::code);
    return found == kStandingReasons.end() ? "house.standing.reason.unspecified" : found->key;
}

}  // namespace

std::string_view honor_rank_key(const sim::MarriageRules& marriage, std::int32_t honor) noexcept {
    static constexpr std::array ranks{"honor_rank.impoverished.name",
                                      "honor_rank.service.name",
                                      "honor_rank.noble.name",
                                      "honor_rank.great.name",
                                      "honor_rank.foremost.name"};
    static_assert(ranks.size() == sim::kMarriageRankCount);
    return ranks[static_cast<std::size_t>(sim::honor_rank(marriage, honor))];
}

ui::HouseStanding house_standing(const loc::Localizer& loc,
                                 const sim::World& world,
                                 sim::DynastyId dynasty,
                                 const sim::MarriageRules* marriage) {
    if (!world.dynasty_mode() || !world.exists(dynasty)) {
        return {};
    }

    static const auto defaults = sim::MarriageRules::defaults();
    const auto& houses = world.dynasties();
    ui::HouseStanding view;
    view.honor = houses.honor[dynasty.index()];
    view.unity = houses.unity[dynasty.index()];
    view.honor_rank = loc.format(honor_rank_key(marriage ? *marriage : defaults, view.honor));
    for (const auto& change : world.standing_changes(dynasty) | std::views::reverse) {
        if (change.metric != sim::StandingMetric::Honor && change.metric != sim::StandingMetric::Unity) {
            continue;
        }
        auto& history = change.metric == sim::StandingMetric::Honor ? view.honor_changes : view.unity_changes;
        history.push_back({format_date(loc, change.date),
                           change.delta,
                           change.reason,
                           loc.format(standing_reason_key(change.reason))});
    }
    return view;
}

}  // namespace pat::game
