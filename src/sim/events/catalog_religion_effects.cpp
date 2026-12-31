#include "pat/sim/events/religion_effects.hpp"
#include "pat/sim/events/religion_triggers.hpp"

namespace pat::sim::events {
void register_religion_effects(Catalog& c) {
    constexpr auto dynasty = scope_bit(ScopeKind::Dynasty);
    constexpr auto province = scope_bit(ScopeKind::Province);
    constexpr auto realm = scope_bit(ScopeKind::Realm);
    add_effect(c,
               kEffSetFaithStance,
               "set_faith_stance",
               dynasty,
               "set_faith_stance = schism",
               {arg_enum("stance", {"support", "schism"})});
    add_effect(
        c, kEffAddChurchFavor, "add_church_favor", dynasty, "add_church_favor = 5", {arg_number("delta")});
    add_effect(c,
               kEffAdjustChurchState,
               "adjust_church_state",
               realm,
               "adjust_church_state = { field = authority delta = 3 }",
               {arg_enum("field", {"authority", "unity", "dependence", "veto_heat"}), arg_number("delta")});
    add_effect(c,
               kEffSetChurchPolicy,
               "set_church_policy",
               realm,
               "set_church_policy = { level = tolerance lock_months = 24 }",
               {arg_enum("level", {"tolerance", "normal", "persecution"}), arg_number("lock_months")});
    add_effect(c,
               kEffAddFaithShare,
               "add_faith_share",
               province,
               "add_faith_share = { faith = old_believers delta_pm = 50 }",
               {event_faith_argument(), arg_number("delta_pm")});
    add_effect(c,
               kEffSetChurchHead,
               "set_church_head",
               realm,
               "set_church_head = patriarch",
               {event_church_form_argument()});
    add_effect(c,
               kEffOpenChurchCouncil,
               "open_church_council",
               realm,
               "open_church_council = patriarch",
               {event_church_form_argument()});
    add_effect(c,
               kEffAddCouncilSupport,
               "add_council_support",
               realm,
               "add_council_support = 5",
               {arg_number("delta")});
}
}  // namespace pat::sim::events
