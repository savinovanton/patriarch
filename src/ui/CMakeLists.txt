add_library(patriarch_ui STATIC
    include/pat/ui/action_feedback.hpp
    include/pat/ui/agenda_panel.hpp
    include/pat/ui/army_window.hpp
    include/pat/ui/character_snapshot.hpp
    include/pat/ui/economy_snapshot.hpp
    include/pat/ui/character_window.hpp
    include/pat/ui/family_id.hpp
    include/pat/ui/family_reason.hpp
    include/pat/ui/house_standing.hpp
    include/pat/ui/family_tree_snapshot.hpp
    include/pat/ui/family_tree_layout.hpp
    include/pat/ui/family_tree_window.hpp
    include/pat/ui/goal_window.hpp
    include/pat/ui/house_council_snapshot.hpp
    include/pat/ui/house_council_window.hpp
    include/pat/ui/council_review.hpp
    include/pat/ui/council_review_window.hpp
    include/pat/ui/relation_review.hpp
    include/pat/ui/relation_review_window.hpp
    include/pat/ui/marriage_search.hpp
    include/pat/ui/marriage_snapshot.hpp
    include/pat/ui/negotiation_snapshot.hpp
    include/pat/ui/component_gallery.hpp
    include/pat/ui/diplomacy_window.hpp
    include/pat/ui/court_dialogs.hpp
    include/pat/ui/credits_window.hpp
    include/pat/ui/department_window.hpp
    include/pat/ui/event_window.hpp
    include/pat/ui/feud_window.hpp
    include/pat/ui/explanation.hpp
    include/pat/ui/focus_visibility.hpp
    include/pat/ui/hud_snapshot.hpp
    include/pat/ui/hud_window.hpp
    include/pat/ui/map_overlays.hpp
    include/pat/ui/menu.hpp
    include/pat/ui/campaign_views.hpp
    include/pat/ui/pause_menu.hpp
    include/pat/ui/province_snapshot.hpp
    include/pat/ui/province_window.hpp
    include/pat/ui/regency_snapshot.hpp
    include/pat/ui/relations_snapshot.hpp
    include/pat/ui/succession_snapshot.hpp
    include/pat/ui/settings_file.hpp
    include/pat/ui/text.hpp
    include/pat/ui/summary_window.hpp
    include/pat/ui/theme.hpp
    include/pat/ui/tooltip_manager.hpp
    include/pat/ui/time_bar.hpp
    include/pat/ui/tooltip_state.hpp
    action_feedback.cpp
    agenda_panel.cpp
    art_paths.hpp
    army_window.cpp
    character_snapshot.cpp
    character_window.cpp
    family_tree_layout.cpp
    family_tree_window.cpp
    goal_window.cpp
    house_council_window.cpp
    council_review_window.cpp
    relation_review_window.cpp
    component_gallery.cpp
    diplomacy_window.cpp
    court_dialogs.cpp
    credits_window.cpp
    department_window.cpp
    event_window.cpp
    feud_window.cpp
    explanation.cpp
    focus_visibility.cpp
    hud_window.cpp
    map_overlays.cpp
    marriage_search.cpp
    menu.cpp
    pause_menu.cpp
    province_window.cpp
    review_sheet.hpp
    settings_file.cpp
    text.cpp
    theme.cpp
    summary_window.cpp
    time_bar.cpp
    tooltip_manager.cpp
    tooltip_state.cpp)
add_library(patriarch::ui ALIAS patriarch_ui)

target_include_directories(patriarch_ui PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
# Game UI windows: they read snapshots (plain data) and never depend on sim (ADR-0001). Every visible
# string comes from the string tables through patriarch::loc (docs/dev/localization.md).
target_link_libraries(patriarch_ui PUBLIC patriarch::engine patriarch::loc patriarch::data patriarch::core)

patriarch_set_target_options(patriarch_ui)
set_target_properties(patriarch_ui PROPERTIES FOLDER "src")
