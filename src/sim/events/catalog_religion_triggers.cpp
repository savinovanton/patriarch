#include "pat/sim/events/religion_triggers.hpp"
#include "pat/sim/religion/rules.hpp"

namespace pat::sim::events {

ArgSpec event_faith_argument() {
    return arg_enum("faith", {kEventFaithKeys.begin(), kEventFaithKeys.end()});
}

ArgSpec event_church_form_argument() {
    return arg_enum("form", {religion::kHeadNames.begin(), religion::kHeadNames.end()});
}

void register_religion_triggers(Catalog& c) {
    constexpr auto kD = scope_bit(ScopeKind::Dynasty);
    constexpr auto kC = scope_bit(ScopeKind::Character);
    constexpr auto kP = scope_bit(ScopeKind::Province);
    constexpr auto kR = scope_bit(ScopeKind::Realm);
    add_value(c, kValFaithStance, "faith_stance", kD, "faith_stance = 1");
    add_predicate(c, kTrigHasFaith, "has_faith", kD | kC, "has_faith = orthodox", {event_faith_argument()});
    add_value(c, kValChurchFavor, "church_favor", kD, "church_favor >= 50");
    add_predicate(c, kTrigInFaithTransition, "in_faith_transition", kD, "in_faith_transition = yes");
    add_value(c, kValFaithCooldownMonths, "faith_cooldown_months", kD, "faith_cooldown_months <= 12");
    add_value(c,
              kValFaithShare,
              "faith_share",
              kP,
              "faith_share = { faith = old_believers value >= 500 }",
              {event_faith_argument()});
    add_predicate(
        c, kTrigDominantFaith, "dominant_faith", kP, "dominant_faith = orthodox", {event_faith_argument()});
    add_value(c, kValPersecutedShare, "persecuted_share", kP, "persecuted_share >= 100");
    add_value(c,
              kValReligiousConflict,
              "religious_conflict",
              kP,
              "religious_conflict = { group = peasants value >= 10 }",
              {arg_enum("group", {economy::kGroupNames.begin(), economy::kGroupNames.end()})});
    add_value(c, kValChurchAuthority, "church_authority", kR, "church_authority >= 50");
    add_value(c, kValChurchUnity, "church_unity", kR, "church_unity >= 50");
    add_value(c, kValChurchDependence, "church_dependence", kR, "church_dependence <= 50");
    add_value(c, kValChurchPolicy, "church_policy", kR, "church_policy = 1");
    add_value(c, kValChurchAgenda, "church_agenda", kR, "church_agenda = 1");
    add_value(c, kValChurchHeadForm, "church_head_form", kR, "church_head_form = 1");
    add_value(c, kValChurchCouncilStage, "church_council_stage", kR, "church_council_stage = 0");
    add_value(c, kValChurchBlessing, "church_blessing", kC, "church_blessing >= 20");
    add_value(c, kValChurchConflict, "church_conflict", kR, "church_conflict >= 10");
    add_value(c,
              kValEmperorChurchConsent,
              "emperor_church_consent",
              kR,
              "emperor_church_consent = { form = patriarch value >= 500 }",
              {event_church_form_argument()});
    add_predicate(c, kTrigIsOldBeliever, "is_old_believer", kC | kD, "is_old_believer = yes");
}

}  // namespace pat::sim::events
