set(succession_peace_source "${PROJECT_SOURCE_DIR}/data/events/quarrel/peace.pd")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${succession_peace_source}")
file(READ "${succession_peace_source}" succession_peace_pd)
configure_file(succession_peace_pd.hpp.in succession_peace_pd.hpp @ONLY)

add_library(patriarch_content STATIC
    city_landmark_content.cpp
    include/pat/content/city_landmark_content.hpp
    include/pat/content/ai_content.hpp
    ai_content.cpp
    include/pat/content/army_content.hpp
    army_content.cpp
    include/pat/content/diplomacy_content.hpp
    diplomacy_content.cpp
    include/pat/content/religion_content.hpp
    religion_content.cpp
    religion_setup.cpp
    religion_seed.cpp
    include/pat/content/capture_content.hpp
    include/pat/content/capture_ui_script.hpp
    capture_ui_script.cpp
    include/pat/content/court_content.hpp
    include/pat/content/credits_content.hpp
    include/pat/content/history_content.hpp
    include/pat/content/history_map.hpp
    include/pat/content/crisis_content.hpp
    include/pat/content/demography_content.hpp
    include/pat/content/dynasty_scenario.hpp
    include/pat/content/influence_content.hpp
    include/pat/content/game_score_content.hpp
    include/pat/content/relations_content.hpp
    include/pat/content/economy_content.hpp
    include/pat/content/event_content.hpp
    include/pat/content/graph_content.hpp
    include/pat/content/load_errors.hpp
    include/pat/content/m1_content.hpp
    include/pat/content/m1_economy_content.hpp
    include/pat/content/m1_hot_reload.hpp
    include/pat/content/m1_scenario.hpp
    include/pat/content/scenario_content.hpp
    include/pat/content/marriage_content.hpp
    include/pat/content/succession_content.hpp
    include/pat/content/succession_events.hpp
    include/pat/content/names_content.hpp
    include/pat/content/province_bindings.hpp
    include/pat/content/session_assembly.hpp
    include/pat/content/settlement_sites.hpp
    include/pat/content/road_network.hpp
    include/pat/content/traits_content.hpp
    capture_content.cpp
    court_content.cpp
    portfolio_content.cpp
    include/pat/content/portfolio_content.hpp
    crisis_content.cpp
    credits_content.cpp
    history_content.cpp
    history_map.cpp
    settlement_sites.cpp
    road_network.cpp
    demography_content.cpp
    dynasty_scenario.cpp
    influence_content.cpp
    game_goal_rules.hpp
    game_goal_rules.cpp
    game_score_content.cpp
    relations_content.cpp
    economy_content.cpp
    event_compiler.cpp
    event_content.cpp
    graph_content.cpp
    load_errors.cpp
    m1_content.cpp
    m1_economy_content.cpp
    m1_hot_reload.cpp
    m1_scenario.cpp
    scenario_content.cpp
    scenario_people.cpp
    marriage_content.cpp
    succession_content.cpp
    succession_events.cpp
    names_content.cpp
    province_bindings.cpp
    session_assembly.cpp
    traits_content.cpp)
target_sources(patriarch_content PRIVATE typed_accessors.hpp event_compiler.hpp scenario_people.hpp)
add_library(patriarch::content ALIAS patriarch_content)

target_include_directories(patriarch_content PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
# Glue between loaded definitions, simulation rules and map keys. Keeping it above data/sim/mapdata
# preserves their boundaries: data and mapdata depend only on core, sim never depends on mapdata or
# the data loader. Headless tools and tests use this module without the engine.
target_link_libraries(patriarch_content PUBLIC
    patriarch::data patriarch::sim patriarch::core patriarch::mapdata patriarch::loc)

patriarch_set_target_options(patriarch_content)
set_target_properties(patriarch_content PROPERTIES FOLDER "src")
