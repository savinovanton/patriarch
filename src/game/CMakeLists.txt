add_library(patriarch_game STATIC
    include/pat/game/action_view.hpp
    include/pat/game/autosave.hpp
    include/pat/game/start_game.hpp
    include/pat/game/menu_campaign.hpp
    include/pat/game/capture_path.hpp
    include/pat/game/character_education.hpp
    include/pat/game/court_spending_view.hpp
    include/pat/game/credits_view.hpp
    include/pat/game/economy_view.hpp
    include/pat/game/event_log_view.hpp
    include/pat/game/event_text.hpp
    include/pat/game/event_option_view.hpp
    include/pat/game/event_view.hpp
    include/pat/game/family_tree.hpp
    include/pat/game/final_summary.hpp
    include/pat/game/house_council.hpp
    include/pat/game/council_review.hpp
    include/pat/game/house_standing.hpp
    include/pat/game/house_succession.hpp
    include/pat/game/hud_view.hpp
    include/pat/game/map_overview.hpp
    include/pat/game/marriage_dialog.hpp
    include/pat/game/marriage_flow.hpp
    include/pat/game/marriage_inbox_dialog.hpp
    include/pat/game/marriage_search.hpp
    include/pat/game/marriage_view.hpp
    include/pat/game/negotiation_view.hpp
    include/pat/game/menu_restore.hpp
    include/pat/game/menu_save.hpp
    include/pat/game/menu_save_view.hpp
    include/pat/game/province_view.hpp
    include/pat/game/regency_view.hpp
    include/pat/game/feud_notices.hpp
    include/pat/game/relation_review.hpp
    include/pat/game/relations_view.hpp
    include/pat/game/save_catalog.hpp
    include/pat/game/save_loader.hpp
    include/pat/game/save_service.hpp
    include/pat/game/season.hpp
    include/pat/game/succession_view.hpp
    include/pat/game/tooltip_view.hpp
    include/pat/game/world_view.hpp
    action_view.cpp
    autosave.cpp
    start_game.cpp
    menu_campaign.cpp
    capture_path.cpp
    character_education.cpp
    court_spending_view.cpp
    credits_view.cpp
    economy_number.cpp
    event_log_view.cpp
    event_text.cpp
    event_option_view.cpp
    event_view.cpp
    family_tree.cpp
    final_summary.cpp
    house_council.cpp
    council_review.cpp
    house_standing.cpp
    house_succession.cpp
    hud_view.cpp
    map_overview.cpp
    marriage_dialog.cpp
    marriage_flow.cpp
    marriage_inbox_dialog.cpp
    marriage_search.cpp
    marriage_view.cpp
    negotiation_view.cpp
    menu_restore.cpp
    menu_save.cpp
    menu_save_view.cpp
    province_economy_view.cpp
    province_view.cpp
    regency_view.cpp
    feud_notices.cpp
    relation_review.cpp
    relations_view.cpp
    save_catalog.cpp
    save_loader.cpp
    save_service.cpp
    season.cpp
    succession_view.cpp
    treasury_view.cpp
    tooltip_view.cpp
    world_view.cpp)
add_library(patriarch::game ALIAS patriarch_game)

target_include_directories(patriarch_game PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
# The bridge from simulation snapshots to UI data: reads immutable worlds, never changes them.
target_link_libraries(patriarch_game PUBLIC
    patriarch::sim patriarch::ui patriarch::content patriarch::mapdata patriarch::core)

patriarch_set_target_options(patriarch_game)
set_target_properties(patriarch_game PROPERTIES FOLDER "src")
