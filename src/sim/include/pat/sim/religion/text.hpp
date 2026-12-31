#pragma once

#include "pat/sim/text_key.hpp"

#include <array>
#include <string_view>

// Localization keys of religion (E31-T04): stable codes of religion-model.md §§3, 4.4, 14.3 and 15. Faith
// names come from data: `rel.faith.<key>` for every faith of data/religion/faiths.pd. Russian texts are in
// data/loc/ru/religion.pd; the tone follows event-engine.md §17.1 (authorial voice says "old believers").

namespace pat::sim::religion {

using sim::text_key;
using sim::TextKey;

inline constexpr std::string_view kFaithKeyPrefix = "rel.faith.";

inline constexpr std::array<TextKey, 4> kStanceTexts{{
    {1, "rel.stance.support"},
    {2, "rel.stance.schism"},
    {3, "rel.stance.convert"},
    {4, "rel.stance.found"},
}};

inline constexpr std::array<TextKey, 4> kStatusTexts{{
    {1, "rel.status.official"},
    {2, "rel.status.tolerated"},
    {3, "rel.status.persecuted"},
    {4, "rel.status.forbidden"},
}};

inline constexpr std::array<TextKey, 3> kHeadTexts{{
    {1, "rel.head.locum"},
    {2, "rel.head.patriarch"},
    {3, "rel.head.synod"},
}};

inline constexpr std::array<TextKey, 3> kAgendaTexts{{
    {1, "rel.agenda.restore_patriarchate"},
    {2, "rel.agenda.resist_control"},
    {3, "rel.agenda.suppress_schism"},
}};

// ChurchPolicy is 0...2; the table stores level + 1.
inline constexpr std::array<TextKey, 3> kPolicyTexts{{
    {1, "rel.policy.tolerance"},
    {2, "rel.policy.normal"},
    {3, "rel.policy.persecution"},
}};

inline constexpr std::array<TextKey, 5> kCouncilOutcomeTexts{{
    {1, "rel.council.elected"},
    {2, "rel.council.synod_established"},
    {3, "rel.council.vetoed"},
    {4, "rel.council.lapsed"},
    {5, "rel.council.event_set"},
}};

// DonationPurpose is 0...1; the table stores purpose + 1.
inline constexpr std::array<TextKey, 2> kDonationPurposeTexts{{
    {1, "rel.donation.general"},
    {2, "rel.donation.council"},
}};

inline constexpr std::array<TextKey, 8> kReasonTexts{{
    {1, "rel.reason.drift"},
    {2, "rel.reason.donation"},
    {3, "rel.reason.stance_start"},
    {4, "rel.reason.stance_applied"},
    {5, "rel.reason.mixed_marriage"},
    {6, "rel.reason.council"},
    {7, "rel.reason.veto"},
    {8, "rel.reason.scenario"},
}};

inline constexpr std::array<TextKey, 13> kLogTexts{{
    {1, "rel.log.stance_started"},
    {2, "rel.log.stance_cancelled"},
    {3, "rel.log.stance_applied"},
    {4, "rel.log.donation"},
    {5, "rel.log.policy_changed"},
    {6, "rel.log.agenda_changed"},
    {7, "rel.log.head_changed"},
    {8, "rel.log.council_convened"},
    {9, "rel.log.council_resolved"},
    {10, "rel.log.share_band"},
    {11, "rel.log.favor_band"},
    {12, "rel.log.metric"},
    {13, "rel.log.ai_stance"},
}};

inline constexpr std::array<TextKey, 15> kDenialTexts{{
    {1, "rel.denial.disabled"},
    {2, "rel.denial.no_house"},
    {3, "rel.denial.not_authorized"},
    {4, "rel.denial.same_stance"},
    {5, "rel.denial.transition_pending"},
    {6, "rel.denial.cooldown"},
    {7, "rel.denial.stance_reserved"},
    {8, "rel.denial.no_money"},
    {9, "rel.denial.donation_cooldown"},
    {10, "rel.denial.donation_too_small"},
    {11, "rel.denial.no_council"},
    {12, "rel.denial.locked"},
    {13, "rel.denial.unknown_faith"},
    {14, "rel.denial.bad_value"},
    {15, "rel.denial.internal_only"},
}};

inline constexpr std::array<TextKey, 66> kBreakdownTexts{{
    {21000, "rel.term.favor"},
    {21001, "rel.term.favor_baseline"},
    {21002, "rel.term.favor_piety"},
    {21003, "rel.term.favor_donations"},
    {21004, "rel.term.favor_events"},
    {21005, "rel.term.favor_cap"},
    {21100, "rel.term.shares"},
    {21101, "rel.term.shares_owner"},
    {21102, "rel.term.shares_diffusion"},
    {21103, "rel.term.shares_persecution"},
    {21104, "rel.term.shares_floor"},
    {21105, "rel.term.shares_dominance"},
    {21106, "rel.term.shares_normalization"},
    {21200, "rel.term.conflict_group"},
    {21201, "rel.term.conflict_mismatch"},
    {21202, "rel.term.conflict_cohesion"},
    {21203, "rel.term.conflict_persecution"},
    {21204, "rel.term.conflict_group_clamp"},
    {21300, "rel.term.tax_faith"},
    {21301, "rel.term.tax_persecuted_share"},
    {21302, "rel.term.tax_factor"},
    {21303, "rel.term.tax_other_share"},
    {21400, "rel.term.church_targets"},
    {21401, "rel.term.target_authority"},
    {21402, "rel.term.target_unity"},
    {21403, "rel.term.target_dependence"},
    {21410, "rel.term.agenda"},
    {21411, "rel.term.agenda_restore"},
    {21412, "rel.term.agenda_resist"},
    {21413, "rel.term.agenda_suppress"},
    {21420, "rel.term.policy"},
    {21500, "rel.term.council_pressure"},
    {21501, "rel.term.pressure_patriarch"},
    {21502, "rel.term.pressure_synod"},
    {21550, "rel.term.consent"},
    {21551, "rel.term.consent_base"},
    {21552, "rel.term.consent_emperor_authority"},
    {21553, "rel.term.consent_piety"},
    {21554, "rel.term.consent_crisis"},
    {21555, "rel.term.consent_church_authority"},
    {21556, "rel.term.consent_support"},
    {21557, "rel.term.consent_clamp"},
    {21600, "rel.term.blessing"},
    {21601, "rel.term.blessing_favor"},
    {21602, "rel.term.blessing_authority"},
    {21603, "rel.term.blessing_head"},
    {21604, "rel.term.blessing_stance"},
    {21700, "rel.term.ai_stance"},
    {21701, "rel.term.ai_zeal"},
    {21702, "rel.term.ai_grievance"},
    {21703, "rel.term.ai_estates"},
    {21704, "rel.term.ai_pressure"},
    {21705, "rel.term.ai_cost"},
    {21706, "rel.term.ai_threshold"},
    {21800, "rel.term.stance_preview"},
    {21801, "rel.term.preview_favor"},
    {21802, "rel.term.preview_emperor_favor"},
    {21803, "rel.term.preview_honor"},
    {21804, "rel.term.preview_unity"},
    {21805, "rel.term.preview_cooldown"},
    {21900, "rel.term.church_conflict"},
    {21901, "rel.term.conflict_dependence"},
    {21902, "rel.term.conflict_policy"},
    {21903, "rel.term.conflict_old_believers"},
    {21904, "rel.term.conflict_veto_heat"},
    {21905, "rel.term.conflict_clamp"},
}};

inline constexpr std::array<std::string_view, 18> kUiKeys{
    "ui.rel.title",
    "ui.rel.church",
    "ui.rel.faith",
    "ui.rel.stance",
    "ui.rel.favor",
    "ui.rel.authority",
    "ui.rel.unity",
    "ui.rel.dependence",
    "ui.rel.agenda",
    "ui.rel.policy",
    "ui.rel.conflict",
    "ui.rel.council",
    "ui.rel.consent_chance",
    "ui.rel.donate",
    "ui.rel.donate_council",
    "ui.rel.transition",
    "ui.rel.cooldown",
    "ui.rel.map_mode",
};

}  // namespace pat::sim::religion
