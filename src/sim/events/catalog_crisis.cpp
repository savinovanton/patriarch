#include "pat/sim/events/crisis.hpp"

namespace pat::sim::events {

void register_crisis_entries(Catalog& c) {
    constexpr ScopeMask kR = scope_bit(ScopeKind::Realm);
    constexpr ScopeMask kC = scope_bit(ScopeKind::Character);
    constexpr ScopeMask kD = scope_bit(ScopeKind::Dynasty);
    add_value(c, kValStability, "stability", kR, "stability < 55");
    add_value(c,
              kValStabilityComponent,
              "stability_component",
              kR,
              "stability_component.court <= -2",
              {},
              {"fiscal", "war", "recruit", "mood", "court", "church", "clarity", "authority"});
    add_value(c, kValCrisisPhase, "crisis_phase", kR, "crisis_phase >= 2");
    add_value(c, kValEmperorHealthStage, "emperor_health_stage", kR, "emperor_health_stage = 2");
    add_predicate(c, kTrigThroneVacant, "throne_vacant", kR, "throne_vacant = yes");
    add_predicate(c, kTrigIsEmperor, "is_emperor", kC, "is_emperor = yes");
    add_predicate(c, kTrigHoldsThrone, "holds_throne", kD, "holds_throne = yes");
    add_value(c, kValClaimStrength, "claim_strength", kC, "claim_strength >= 35");
    add_predicate(c, kTrigHasClaim, "has_claim", kC, "has_claim = yes");
    add_value(c, kValSuspicion, "suspicion", kD, "suspicion >= 60");
    add_predicate(c, kTrigInPlot, "in_plot", kD | kC, "in_plot = yes");
    add_value(c, kValPlotStrength, "plot_strength", kD, "plot_strength >= 50");
    add_predicate(c, kTrigPlotKnown, "plot_known", kD, "plot_known = yes");
    add_value(c, kValGuardControl, "guard_control", kR, "guard_control >= 50");
    add_value(c, kValEmperorAuthority, "emperor_authority", kR, "emperor_authority < 40");
    add_value(c, kValStance, "stance", kD, "stance = 3");
    add_value(c, kValInterregnumDaysLeft, "interregnum_days_left", kR, "interregnum_days_left <= 10");
    add_effect(c,
               kEffAdjustSuspicion,
               "adjust_suspicion",
               kD,
               "adjust_suspicion = { delta = -5 }",
               {arg_number("delta"), arg_number("reason", false)});
    add_effect(c,
               kEffAdjustRealm,
               "adjust_realm",
               kR,
               "adjust_realm = { input = war_fatigue  delta = 2 }",
               {arg_enum("input", {"war_fatigue", "church_conflict", "external_pressure", "authority"}),
                arg_number("delta")});
    add_effect(c,
               kEffSetRealmFlag,
               "set_realm_flag",
               kR,
               "set_realm_flag = { flag = emperor_away  value = yes }",
               {arg_enum("flag", {"emperor_away", "war_active"}), arg_bool("value", true)});
    add_effect(c,
               kEffAdjustGuardControl,
               "adjust_guard_control",
               kR,
               "adjust_guard_control = 5",
               {arg_number("shift")});
    add_effect(c,
               kEffStartPlot,
               "start_plot",
               kD,
               "start_plot = { candidate = scope:candidate }",
               {arg_scope("candidate", ScopeKind::Character),
                arg_scope("organizer_char", ScopeKind::Character, false)});
    add_effect(c,
               kEffJoinPlot,
               "join_plot",
               kD,
               "join_plot = { plot = 1  character = scope:member }",
               {arg_number("plot"), arg_scope("character", ScopeKind::Character)});
    add_effect(c,
               kEffPressClaim,
               "press_claim",
               kC,
               "press_claim = blood",
               {arg_enum("basis", {"blood", "appointed", "marriage", "force"})});
    add_effect(c,
               kEffTransferThrone,
               "transfer_throne",
               kC,
               "transfer_throne = scope:candidate",
               {arg_scope("to", ScopeKind::Character)});
    add_effect(c,
               kEffDesignateHeir,
               "designate_heir",
               kD,
               "designate_heir = scope:son",
               {arg_scope("heir", ScopeKind::Character)});
}

}  // namespace pat::sim::events
