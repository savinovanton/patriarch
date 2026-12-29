set(succession_peace_source "${PROJECT_SOURCE_DIR}/data/events/quarrel/peace.pd")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${succession_peace_source}")
file(READ "${succession_peace_source}" succession_peace_pd)
configure_file(succession_peace_pd.hpp.in succession_peace_pd.hpp @ONLY)

add_library(patriarch_content STATIC
    include/pat/content/city_landmark_content.hpp
    include/pat/content/campaign.hpp
    campaign.cpp
    campaign_founder.cpp
    campaign_events.hpp
    campaign_events.cpp
    campaign_rules.hpp
    campaign_rules.cpp
    campaign_army.cpp
    include/pat/content/ai_content.hpp
    include/pat/content/army_content.hpp
    include/pat/content/diplomacy_content.hpp
    include/pat/content/religion_content.hpp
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
    include/pat/content/portfolio_content.hpp
    history_map.cpp
    settlement_sites.cpp
    road_network.cpp
    dynasty_scenario.cpp
    game_goal_rules.hpp
    m1_hot_reload.cpp
    m1_scenario.cpp
    opening_court.cpp
    opening_crisis.cpp
    opening_economy.cpp
    scenario_command.hpp
    scenario_world.cpp
    succession_events.cpp
    province_bindings.cpp
    session_assembly.cpp)
add_library(patriarch::content ALIAS patriarch_content)

# Keep the loaders used for strict validation separate from live sessions, map
# rendering, hot reload and game setup. Executables use the same compiled readers.
add_library(patriarch_content_rules STATIC
    typed_accessors.hpp event_compiler.hpp scenario_people.hpp
    ai_content.cpp
    army_content.cpp
    city_landmark_content.cpp
    court_content.cpp
    credits_content.cpp
    crisis_content.cpp
    demography_content.cpp
    diplomacy_content.cpp
    economy_content.cpp
    event_compiler.cpp
    event_content.cpp
    game_goal_rules.cpp
    game_score_content.cpp
    graph_content.cpp
    history_content.cpp
    influence_content.cpp
    load_errors.cpp
    m1_content.cpp
    m1_economy_content.cpp
    marriage_content.cpp
    names_content.cpp
    opening_court.hpp opening_data.hpp opening_economy.hpp opening_records.cpp
    portfolio_content.cpp
    relations_content.cpp
    religion_content.cpp
    religion_setup.cpp
    scenario_content.cpp
    scenario_opening.hpp scenario_opening.cpp
    scenario_people.cpp
    seat_points.cpp
    succession_content.cpp
    traits_content.cpp)
add_library(patriarch::content_rules ALIAS patriarch_content_rules)

foreach(target IN ITEMS patriarch_content_rules patriarch_content)
    target_include_directories(${target} PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
    patriarch_set_target_options(${target})
    set_target_properties(${target} PROPERTIES FOLDER "src")
endforeach()

# Keep both layers above data, sim and mapdata. None of those layers depends on a loader.
target_link_libraries(patriarch_content_rules PUBLIC
    patriarch::data patriarch::sim_model patriarch::core patriarch::map_types patriarch::loc)
target_link_libraries(patriarch_content PUBLIC patriarch::content_rules patriarch::sim patriarch::mapdata)
