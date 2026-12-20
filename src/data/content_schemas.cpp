#include "pat/data/content_schemas.hpp"

#include "pat/data/ai_schemas.hpp"
#include "pat/data/army_schemas.hpp"
#include "pat/data/capture_schemas.hpp"
#include "pat/data/court_schemas.hpp"
#include "pat/data/credits_schemas.hpp"
#include "pat/data/crisis_schemas.hpp"
#include "pat/data/demography_schemas.hpp"
#include "pat/data/diplomacy_schemas.hpp"
#include "pat/data/economy_schemas.hpp"
#include "pat/data/event_schemas.hpp"
#include "pat/data/game_score_schemas.hpp"
#include "pat/data/graph_schemas.hpp"
#include "pat/data/history_schemas.hpp"
#include "pat/data/influence_schemas.hpp"
#include "pat/data/m1_schemas.hpp"
#include "pat/data/marriage_schemas.hpp"
#include "pat/data/names_schemas.hpp"
#include "pat/data/relations_schemas.hpp"
#include "pat/data/religion_schemas.hpp"
#include "pat/data/scenario_schemas.hpp"
#include "pat/data/succession_schemas.hpp"

namespace pat::data {

SchemaSet content_schemas() {
    SchemaSet set;
    // E4-T05: the definition kinds (provinces, dynasties, traits and skills).
    add_m1_schemas(set);
    // E9-T18: the economy kinds (data/economy/).
    add_economy_schemas(set);
    // E7-T07: the demography balance (data/balance/).
    add_demography_schemas(set);
    // E8-T07: the marriage balance (data/balance/).
    add_marriage_schemas(set);
    add_succession_schemas(set);
    // E10-T04: the court kinds (data/court/ and data/balance/court.pd).
    add_court_schemas(set);
    // E12-T04: the crisis kinds (data/balance/crisis.pd and data/crisis/).
    add_crisis_schemas(set);
    // E16-T05: opt-in army rules and synthetic military setup.
    add_army_schemas(set);
    // E15-T04: diplomacy is installed later with its own rules hash.
    add_diplomacy_schemas(set);
    // E31-T04: religion is installed later with its own rules hash (E31-T17).
    add_religion_schemas(set);
    // E11-T06: the event kinds (data/events/, data/balance/events.pd); outside the simulation hash.
    add_event_schemas(set);
    // E16-T04: the province graph (data/scenarios/<id>/graph.pd); outside the M1 hash until E16-T20.
    add_graph_schemas(set);
    // E7-T09: name and portrait pools (data/names/).
    add_names_schemas(set);
    // UI-213: the credits screen entries (data/credits/).
    add_credits_schemas(set);
    // E5-A14: camera poses and flights of the capture mode (data/capture/); outside the simulation hash.
    add_capture_schemas(set);
    // E17-T06: opt-in AI data; AiRules owns its compatibility hash (T19).
    add_ai_schemas(set);
    // E30-T04: the scenario loader selects manifest files explicitly.
    add_scenario_schemas(set);
    // E7-T27: relation thresholds, pressure and mediation balance (data/balance/relations.pd).
    add_relations_schemas(set);
    // E7-T40: influence balance; simulation installation follows in E7-T45.
    add_influence_schemas(set);
    add_game_score_schemas(set);
    // Geo-7: historical metadata of the start date (data/history/); outside the simulation hash.
    add_history_schemas(set);
    return set;
}

}  // namespace pat::data
