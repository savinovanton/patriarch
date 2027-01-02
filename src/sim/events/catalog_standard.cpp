#include "pat/sim/events/ai.hpp"
#include "pat/sim/events/army_effects.hpp"
#include "pat/sim/events/army_triggers.hpp"
#include "pat/sim/events/catalog.hpp"
#include "pat/sim/events/character_effects.hpp"
#include "pat/sim/events/character_triggers.hpp"
#include "pat/sim/events/court.hpp"
#include "pat/sim/events/crisis.hpp"
#include "pat/sim/events/effects.hpp"
#include "pat/sim/events/realm_effects.hpp"
#include "pat/sim/events/realm_triggers.hpp"
#include "pat/sim/events/religion_effects.hpp"
#include "pat/sim/events/religion_triggers.hpp"
#include "pat/sim/events/state_effects.hpp"

// The one place that lists the registration functions of the catalog blocks; E11-T08 .. T11 add their
// block here (one line each).

namespace pat::sim::events {

Catalog Catalog::standard() {
    Catalog c = engine();
    register_character_triggers(c);
    register_feud_triggers(c);
    register_realm_triggers(c);
    register_character_effects(c);
    register_feud_effects(c);
    register_realm_effects(c);
    register_state_effects(c);
    register_court_entries(c);
    register_crisis_entries(c);
    register_army_triggers(c);
    register_army_effects(c);
    register_religion_triggers(c);
    register_religion_effects(c);
    register_ai_entries(c);
    add_effect(c,
               kEffRecordKeyDecision,
               "record_key_decision",
               0,
               "record_key_decision = { weight = 5 }",
               {arg_number("weight")});
    return c;
}

}  // namespace pat::sim::events
