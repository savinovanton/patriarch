# Only the standalone MSVC Release benchmark uses this hook. Reuse an object
# module's PCH within this checkout, never one from the other revision. The
# final static library depends on the modules and cannot serve as their donor.
function(patriarch_benchmark_can_reuse_pch target owner result)
    set(${result} FALSE PARENT_SCOPE)
    if(NOT TARGET "${owner}" OR NOT TARGET "${target}")
        return()
    endif()
    foreach(key IN ITEMS TYPE PRECOMPILE_HEADERS COMPILE_OPTIONS COMPILE_DEFINITIONS
                         COMPILE_DEFINITIONS_RELEASE COMPILE_FLAGS CXX_STANDARD CXX_EXTENSIONS
                         COMPILE_FEATURES INCLUDE_DIRECTORIES LINK_LIBRARIES MSVC_RUNTIME_LIBRARY
                         POSITION_INDEPENDENT_CODE DISABLE_PRECOMPILE_HEADERS)
        get_property(expected TARGET "${owner}" PROPERTY "${key}")
        get_property(actual TARGET "${target}" PROPERTY "${key}")
        if(NOT "${expected}" STREQUAL "${actual}")
            return()
        endif()
    endforeach()
    set(${result} TRUE PARENT_SCOPE)
endfunction()

function(patriarch_benchmark_source_count target result)
    get_target_property(sources "${target}" SOURCES)
    list(FILTER sources INCLUDE REGEX "[.](c|cc|cpp|cxx)$")
    list(LENGTH sources count)
    set(${result} "${count}" PARENT_SCOPE)
endfunction()

function(patriarch_benchmark_balance_pch)
    if(NOT CMAKE_GENERATOR STREQUAL "Ninja" OR NOT CMAKE_BUILD_TYPE STREQUAL "Release"
       OR NOT TARGET patriarch_sim_runtime)
        return()
    endif()
    set(first patriarch_sim_runtime)
    set(pending)
    set(second)
    set(second_count -1)
    foreach(module IN ITEMS events ai decisions army)
        set(target "patriarch_sim_${module}")
        patriarch_benchmark_can_reuse_pch("${target}" "${first}" compatible)
        if(compatible)
            list(APPEND pending "${target}")
            patriarch_benchmark_source_count("${target}" count)
            if(count GREATER second_count)
                set(second "${target}")
                set(second_count "${count}")
            endif()
        endif()
    endforeach()
    if(NOT second)
        return()
    endif()
    # Two independent creators keep the heavy sources distributable. Count the
    # original sources, including every member of a generated unity source.
    list(REMOVE_ITEM pending "${second}")
    patriarch_benchmark_source_count("${first}" first_count)
    while(pending)
        set(largest_count -1)
        foreach(target IN LISTS pending)
            patriarch_benchmark_source_count("${target}" count)
            if(count GREATER largest_count)
                set(largest "${target}")
                set(largest_count "${count}")
            endif()
        endforeach()
        if(first_count LESS_EQUAL second_count)
            set(owner "${first}")
            math(EXPR first_count "${first_count} + ${largest_count}")
        else()
            set(owner "${second}")
            math(EXPR second_count "${second_count} + ${largest_count}")
        endif()
        set_property(TARGET "${largest}" PROPERTY PRECOMPILE_HEADERS)
        target_precompile_headers("${largest}" REUSE_FROM "${owner}")
        list(REMOVE_ITEM pending "${largest}")
    endwhile()
endfunction()

# Keep the normal game, all test jobs and the tick/command dispatcher in their
# original translation units. Only bench_gate.py requests these MSVC groups.
# An older reference may lack a source or even its entire target. In that case
# leave the whole affected group alone and let CMake build the available files.
function(patriarch_benchmark_group target name)
    if(NOT TARGET "${target}")
        return()
    endif()
    get_target_property(sources "${target}" SOURCES)
    get_target_property(directory "${target}" SOURCE_DIR)
    set(files)
    foreach(stem IN LISTS ARGN)
        if(NOT "${stem}.cpp" IN_LIST sources)
            return()
        endif()
        set(path "${directory}/${stem}.cpp")
        get_source_file_property(existing "${path}" TARGET_DIRECTORY "${target}" UNITY_GROUP)
        if(existing)
            message(FATAL_ERROR "Benchmark source ${stem} already belongs to group ${existing}")
        endif()
        list(APPEND files "${path}")
    endforeach()
    set_target_properties("${target}" PROPERTIES UNITY_BUILD ON UNITY_BUILD_MODE GROUP)
    set_source_files_properties(${files} TARGET_DIRECTORY "${target}" PROPERTIES UNITY_GROUP "${name}")
endfunction()

patriarch_benchmark_group(patriarch_sim_model world
    world ai/rules events/catalog)
patriarch_benchmark_group(patriarch_sim_model events_catalog_army
    events/catalog_army_effects events/catalog_army_triggers)
patriarch_benchmark_group(patriarch_sim_model world_ai
    world_ai army/province_graph events/catalog_character)
patriarch_benchmark_group(patriarch_sim_model world_court
    world_court army/rules events/catalog_character_effects)
patriarch_benchmark_group(patriarch_sim_model world_diplomacy
    world_diplomacy diplomacy/rules events/catalog_realm)
patriarch_benchmark_group(patriarch_sim_model world_economy
    world_economy economy/breakdown events/catalog_realm_effects)
patriarch_benchmark_group(patriarch_sim_model world_events
    world_events economy/model events/catalog_state_effects)
patriarch_benchmark_group(patriarch_sim_model world_family
    world_family economy/rules events/catalog_crisis)
patriarch_benchmark_group(patriarch_sim_model world_feud
    world_feud religion/faith_policy events/catalog_standard)
patriarch_benchmark_group(patriarch_sim_model world_game
    world_game religion/rules events/court)
patriarch_benchmark_group(patriarch_sim_model world_opinion
    world_opinion religion/shares events/event_set)
patriarch_benchmark_group(patriarch_sim_model world_pregnancy
    world_pregnancy kinship events/program)
patriarch_benchmark_group(patriarch_sim_model world_religion
    world_religion relations_model marriage_check roster_commands)
patriarch_benchmark_group(patriarch_sim_model conception
    conception court_portfolio_rules game_query influence_rules marriage_rules opinion)
patriarch_benchmark_group(patriarch_sim_model crisis_rules
    crisis_rules demography marriage_text)
patriarch_benchmark_group(patriarch_sim_model date
    date dynasty_standing names succession succession_commands traits)
patriarch_benchmark_group(patriarch_sim_model court_rules
    court_servants events/catalog_ai court_rules)

# Older revisions keep the AI and army sources in the original libraries.
# Only the target that owns the complete group can opt its sources into unity.
foreach(ai_target IN ITEMS patriarch_sim_ai patriarch_sim_decisions)
    patriarch_benchmark_group(${ai_target} ai_commands
        ai/commands ai/text ai/invariants)
    patriarch_benchmark_group(${ai_target} ai_command_io
        ai/command_io ai/framework ai/view)
    patriarch_benchmark_group(${ai_target} ai_army
        ai/army_view ai/planners/army)
    patriarch_benchmark_group(${ai_target} ai_utility
        ai/budget ai/event_chooser ai/utility)
    patriarch_benchmark_group(${ai_target} ai_court
        ai/court_view ai/planners/court)
    patriarch_benchmark_group(${ai_target} ai_family
        ai/family_view ai/planners/dynasty)
    patriarch_benchmark_group(${ai_target} ai_political
        ai/political_view ai/planners/political)
    patriarch_benchmark_group(${ai_target} ai_economy
        ai/economy_view ai/estate_policy ai/estate_administration ai/planners/economy)
endforeach()
patriarch_benchmark_group(patriarch_sim_decisions court_text
    court_text court_invariants crisis_invariants)
patriarch_benchmark_group(patriarch_sim_decisions court_portfolio_pressure
    court_portfolio_pressure court_parties)
patriarch_benchmark_group(patriarch_sim_decisions court_office_effects
    court_office_effects court_office_honor court_payroll)
patriarch_benchmark_group(patriarch_sim_decisions court_appointment
    court_appointment court_vacancy)
patriarch_benchmark_group(patriarch_sim_decisions court_eligibility
    court_eligibility court_favor crisis_denunciation_math)
patriarch_benchmark_group(patriarch_sim_decisions crisis_agenda_math
    crisis_agenda_math crisis_emperor crisis_plot_system)
patriarch_benchmark_group(patriarch_sim_decisions crisis_agenda
    crisis_agenda crisis_agenda_economy crisis_guard)
patriarch_benchmark_group(patriarch_sim_decisions crisis_claims
    crisis_claims crisis_coup_math crisis_text)
patriarch_benchmark_group(patriarch_sim_decisions crisis_plot_math
    crisis_plot_math crisis_plot_ai crisis_phase)
patriarch_benchmark_group(patriarch_sim_decisions crisis_claim_actions
    crisis_claim_actions crisis_throne crisis_stance crisis_suspicion)
patriarch_benchmark_group(patriarch_sim_decisions court_commands
    court_commands crisis_stability)
patriarch_benchmark_group(patriarch_sim_decisions crisis_plot
    crisis_plot court_ai court_petition)
patriarch_benchmark_group(patriarch_sim_decisions crisis_consequences
    crisis_consequences crisis_denunciation crisis_coup)

patriarch_benchmark_group(patriarch_sim_events events_catalog_doc
    events/catalog_doc events/disasm events/dev_console)
patriarch_benchmark_group(patriarch_sim_events events_character_effects
    events/character_effects events/player_queue events/event_systems)
patriarch_benchmark_group(patriarch_sim_events events_character_triggers
    events/character_triggers events/realm_effects events/reconcile)
patriarch_benchmark_group(patriarch_sim_events events_realm_triggers
    events/realm_triggers events/option_preview events/world_host)
patriarch_benchmark_group(patriarch_sim_events events_crisis
    events/crisis events/state_effects events/effects)
patriarch_benchmark_group(patriarch_sim_events events_army
    events/army_effects events/army_front_effects events/army_triggers)

foreach(army_target IN ITEMS patriarch_sim_army patriarch_sim)
    patriarch_benchmark_group(${army_target} army_commands
        army/commands army/invariants army/path_finder)
    # Keep army/systems separate and the local scale helpers in distinct groups.
    patriarch_benchmark_group(${army_target} army_advisor
        army/advisor army/advisor_muster army/advisor_snapshot army/advisor_system)
    patriarch_benchmark_group(${army_target} army_battle
        army/battle_math army/battle army/battle_system army/assault)
    patriarch_benchmark_group(${army_target} army_siege
        army/siege_math army/assault_force army/siege_orders army/siege)
    patriarch_benchmark_group(${army_target} army_supply
        army/attrition army/payroll_rows army/supply_math army/supply)
    patriarch_benchmark_group(${army_target} army_front
        army/front_math army/front army/guard_source army/crown_commanders)
    patriarch_benchmark_group(${army_target} army_rebels
        army/rebel_math army/rebel_orders army/rebels)
    patriarch_benchmark_group(${army_target} army_movement
        army/movement army/march_time army/routes)
    patriarch_benchmark_group(${army_target} army_upkeep
        army/losses army/upkeep_cost army/upkeep)
endforeach()
patriarch_benchmark_group(patriarch_sim world_army_io
    world_army_io world_economy_io)
patriarch_benchmark_group(patriarch_sim world_events_io
    world_events_io world_feud_io)
patriarch_benchmark_group(patriarch_sim diplomacy_opinion
    diplomacy/opinion diplomacy/relations relations_causes)
patriarch_benchmark_group(patriarch_sim religion_church
    religion/church religion/economy religion/systems)
patriarch_benchmark_group(patriarch_sim religion_council
    religion/council education health mortality)
patriarch_benchmark_group(patriarch_sim religion_favor
    religion/favor religion/commands influence_systems)
patriarch_benchmark_group(patriarch_sim religion_stance
    religion/stance game_founding game_found_family)
patriarch_benchmark_group(patriarch_sim game_goal_commands
    game_goal_commands game_goal_progress game_goal_system)
patriarch_benchmark_group(patriarch_sim game_score
    game_score game_score_system game_key_decisions)
patriarch_benchmark_group(patriarch_sim economy_administrator
    economy/administrator economy/construction economy/forecast economy/hooks economy/invariants)
patriarch_benchmark_group(patriarch_sim economy_modifiers
    economy/modifiers economy/loans economy/policy economy/population economy/recruits economy/systems)
patriarch_benchmark_group(patriarch_sim economy_mood
    economy/mood economy/settlement economy/quotas)
patriarch_benchmark_group(patriarch_sim economy_production
    economy/production family_systems dynasty_relation)
patriarch_benchmark_group(patriarch_sim economy_taxes
    economy/taxes servant_market runner)
patriarch_benchmark_group(patriarch_sim economy_unrest
    economy/unrest marriage_dowry world_checks)
patriarch_benchmark_group(patriarch_sim marriage_envoy
    marriage_envoy marriage_godparents marriage_candidates marriage_matchmaker)
patriarch_benchmark_group(patriarch_sim marriage_score
    marriage_score marriage_weddings)

# Each serializer has its own anonymous row/section helpers. Pair it with a
# different domain rather than merging serializers with conflicting helpers.
patriarch_benchmark_group(patriarch_sim world_io
    world_io relations_systems)
patriarch_benchmark_group(patriarch_sim world_court_io
    world_court_io world_crisis)
patriarch_benchmark_group(patriarch_sim world_crisis_io
    world_crisis_io succession_disputes)
patriarch_benchmark_group(patriarch_sim world_family_io
    world_family_io succession_regency)
patriarch_benchmark_group(patriarch_sim world_game_io
    world_game_io relations_commands)
patriarch_benchmark_group(patriarch_sim world_ai_io
    world_ai_io marriage_tonsure)
patriarch_benchmark_group(patriarch_sim world_diplomacy_io
    world_diplomacy_io marriage_negotiations)

patriarch_benchmark_balance_pch()
