set(game_sources
    include/pat/game/action_view.hpp
    include/pat/game/autosave.hpp
    include/pat/game/start_game.hpp
    include/pat/game/menu_campaign.hpp
    include/pat/game/campaign_labels.hpp
    include/pat/game/campaign_menu.hpp
    include/pat/game/army_context.hpp
    include/pat/game/army_map_view.hpp
    include/pat/game/army_muster_view.hpp
    include/pat/game/army_notices.hpp
    include/pat/game/army_roster.hpp
    include/pat/game/army_reports.hpp
    include/pat/game/army_view.hpp
    include/pat/game/campaign_views.hpp
    include/pat/game/crisis_actions.hpp
    include/pat/game/crisis_plots.hpp
    include/pat/game/crisis_throne.hpp
    include/pat/game/crisis_view.hpp
    include/pat/game/capture_path.hpp
    include/pat/game/character_portraits.hpp
    include/pat/game/character_education.hpp
    include/pat/game/court_spending_view.hpp
    include/pat/game/court_context.hpp
    include/pat/game/court_gift.hpp
    include/pat/game/ai_view.hpp
    include/pat/game/court_view.hpp
    include/pat/game/court_favor_view.hpp
    include/pat/game/servants_view.hpp
    include/pat/game/credits_view.hpp
    include/pat/game/economy_view.hpp
    include/pat/game/treasury_orders.hpp
    include/pat/game/event_log_view.hpp
    include/pat/game/event_text.hpp
    include/pat/game/event_option_view.hpp
    include/pat/game/event_view.hpp
    include/pat/game/journal_view.hpp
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
    campaign_menu.cpp
    army_context.cpp
    army_commander_view.cpp
    army_map_view.cpp
    army_muster_view.cpp
    army_notices.cpp
    army_roster.cpp
    army_move_view.cpp
    army_orders.cpp
    army_orders.hpp
    army_reports.cpp
    army_siege_view.cpp
    army_view.cpp
    campaign_views.cpp
    crisis_actions.cpp
    crisis_plots.cpp
    crisis_throne.cpp
    crisis_view.cpp
    capture_path.cpp
    character_portraits.cpp
    character_education.cpp
    court_spending_view.cpp
    court_context.cpp
    court_gift.cpp
    court_detail.hpp
    ai_view.cpp
    court_view.cpp
    court_candidates.cpp
    court_favor_view.cpp
    servants_view.cpp
    credits_view.cpp
    economy_number.cpp
    event_log_view.cpp
    event_text.cpp
    event_option_view.cpp
    event_view.cpp
    journal_view.cpp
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
    treasury_orders.cpp
    treasury_view.cpp
    tooltip_view.cpp
    world_view.cpp)

function(patriarch_configure_game_target target)
    target_include_directories(${target} PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
    # The bridge from simulation snapshots to UI data reads immutable worlds.
    target_link_libraries(${target} PUBLIC
        patriarch::sim patriarch::ui patriarch::content patriarch::mapdata patriarch::core)
    patriarch_set_target_options(${target})
    set_target_properties(${target} PROPERTIES FOLDER "src")
endfunction()

if(MSVC)
    # Debug with AddressSanitizer exceeds lib.exe's 32-bit COFF archive limit (LNK1248).
    # Partition the existing source list so each translation unit is compiled exactly once.
    set(game_domains ${game_sources})
    list(FILTER game_domains INCLUDE REGEX "^(army|court|crisis|diplomacy|house|marriage|religion|treasury)_.*[.]cpp$")
    list(REMOVE_ITEM game_sources ${game_domains})
    add_library(patriarch_game_domains OBJECT ${game_domains})
    patriarch_configure_game_target(patriarch_game_domains)
endif()

add_library(patriarch_game STATIC ${game_sources})
add_library(patriarch::game ALIAS patriarch_game)
patriarch_configure_game_target(patriarch_game)

if(MSVC)
    # As in patriarch_sim, pass these objects directly to consumers at the final link step.
    # Archiving them inside patriarch_game would recreate the oversized library.
    add_dependencies(patriarch_game patriarch_game_domains)
    target_link_libraries(patriarch_game INTERFACE "$<TARGET_OBJECTS:patriarch_game_domains>")
endif()
