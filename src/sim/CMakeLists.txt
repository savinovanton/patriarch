set(sim_sources
    world_checks.cpp
    ai/budget.cpp
    ai/commands.cpp
    ai/command_io.cpp
    ai/framework.cpp
    ai/schedule.cpp
    ai/event_chooser.cpp
    ai/dynasty_agent.cpp
    ai/court_view.cpp
    ai/economy_view.cpp
    ai/estate_administration.cpp
    ai/estate_policy.cpp
    ai/political_view.cpp
    ai/family_view.cpp
    ai/planners/court.cpp
    ai/planners/economy.cpp
    ai/planners/political.cpp
    ai/planners/dynasty.cpp
    ai/utility.cpp
    ai/view.cpp
    include/pat/sim/ai/rules.hpp
    include/pat/sim/ai/text.hpp
    ai/text.cpp
    include/pat/sim/army/text.hpp
    include/pat/sim/army/rules.hpp
    include/pat/sim/army/command_types.hpp
    include/pat/sim/army/commands.hpp
    army/commands.cpp
    include/pat/sim/house_ai_mode.hpp
    include/pat/sim/ai/tables.hpp
    include/pat/sim/ai/invariants.hpp
    ai/invariants.cpp
    include/pat/sim/army/invariants.hpp
    include/pat/sim/army/tables.hpp
    army/invariants.cpp
    include/pat/sim/army/path_finder.hpp
    include/pat/sim/army/province_graph.hpp
    army/path_finder.cpp
    include/pat/sim/diplomacy/rules.hpp
    include/pat/sim/diplomacy/text.hpp
    include/pat/sim/diplomacy/tables.hpp
    include/pat/sim/diplomacy/opinion.hpp
    include/pat/sim/diplomacy/relations.hpp
    diplomacy/opinion.cpp
    diplomacy/relations.cpp
    include/pat/sim/religion/rules.hpp
    include/pat/sim/religion/text.hpp
    include/pat/sim/text_key.hpp
    include/pat/sim/religion/commands.hpp
    include/pat/sim/religion/shares.hpp
    include/pat/sim/religion/economy.hpp
    include/pat/sim/religion/systems.hpp
    include/pat/sim/religion/church.hpp
    religion/church.cpp
    include/pat/sim/religion/council.hpp
    religion/council.cpp
    include/pat/sim/religion/faith_policy.hpp
    include/pat/sim/religion/favor.hpp
    religion/favor.cpp
    include/pat/sim/religion/stance.hpp
    religion/stance.cpp
    religion/commands.cpp
    religion/economy.cpp
    religion/systems.cpp
    include/pat/sim/religion/tables.hpp
    world_religion_io.cpp
    include/pat/sim/calendar.hpp
    include/pat/sim/command.hpp
    include/pat/sim/command_changes.hpp
    include/pat/sim/command_log.hpp
    include/pat/sim/date.hpp
    include/pat/sim/demography.hpp
    include/pat/sim/demo_scenario.hpp
    include/pat/sim/dynasty_standing.hpp
    include/pat/sim/economy/administrator.hpp
    include/pat/sim/economy/breakdown.hpp
    include/pat/sim/economy/hooks.hpp
    include/pat/sim/economy/construction.hpp
    include/pat/sim/economy/forecast.hpp
    include/pat/sim/economy/invariants.hpp
    include/pat/sim/economy/ledger.hpp
    include/pat/sim/economy/loans.hpp
    include/pat/sim/economy/modifiers.hpp
    include/pat/sim/economy/money.hpp
    include/pat/sim/economy/mood.hpp
    include/pat/sim/economy/policy.hpp
    include/pat/sim/economy/population.hpp
    include/pat/sim/economy/production.hpp
    include/pat/sim/economy/recruits.hpp
    include/pat/sim/economy/rules.hpp
    include/pat/sim/economy/settlement.hpp
    include/pat/sim/economy/systems.hpp
    include/pat/sim/economy/tables.hpp
    include/pat/sim/economy/taxes.hpp
    include/pat/sim/economy/types.hpp
    include/pat/sim/economy/unrest.hpp
    include/pat/sim/entity_ids.hpp
    include/pat/sim/events/catalog.hpp
    include/pat/sim/events/catalog_doc.hpp
    include/pat/sim/events/character_effects.hpp
    include/pat/sim/events/character_triggers.hpp
    include/pat/sim/events/dispatch.hpp
    include/pat/sim/events/option_preview.hpp
    include/pat/sim/events/effects.hpp
    include/pat/sim/events/event_set.hpp
    include/pat/sim/events/event_systems.hpp
    include/pat/sim/events/program.hpp
    include/pat/sim/events/realm_effects.hpp
    include/pat/sim/events/realm_triggers.hpp
    include/pat/sim/events/reconcile.hpp
    include/pat/sim/events/state.hpp
    include/pat/sim/events/state_effects.hpp
    include/pat/sim/events/vm.hpp
    include/pat/sim/events/world_host.hpp
    include/pat/sim/entity_table.hpp
    include/pat/sim/family/tables.hpp
    include/pat/sim/family_systems.hpp
    include/pat/sim/kinship.hpp
    include/pat/sim/conception.hpp
    include/pat/sim/education.hpp
    include/pat/sim/health.hpp
    include/pat/sim/court_rules.hpp
    include/pat/sim/court/appointment.hpp
    include/pat/sim/court/petition.hpp
    include/pat/sim/court/eligibility.hpp
    include/pat/sim/court/invariants.hpp
    include/pat/sim/court/servant_market.hpp
    include/pat/sim/court/payroll.hpp
    include/pat/sim/court/portfolio.hpp
    include/pat/sim/court/tables.hpp
    include/pat/sim/crisis/invariants.hpp
    include/pat/sim/crisis/tables.hpp
    include/pat/sim/game/query.hpp
    include/pat/sim/game/goal_commands.hpp
    include/pat/sim/game/goal_progress.hpp
    include/pat/sim/game/goal_rules.hpp
    include/pat/sim/game/goal_system.hpp
    include/pat/sim/game/key_decisions.hpp
    include/pat/sim/game/score.hpp
    include/pat/sim/game/score_system.hpp
    include/pat/sim/game/tables.hpp
    include/pat/sim/influence.hpp
    include/pat/sim/influence_rules.hpp
    include/pat/sim/influence_systems.hpp
    include/pat/sim/relations_causes.hpp
    include/pat/sim/relations_rules.hpp
    include/pat/sim/relations_commands.hpp
    include/pat/sim/relations_systems.hpp
    include/pat/sim/court_text.hpp
    include/pat/sim/crisis_rules.hpp
    include/pat/sim/crisis_text.hpp
    include/pat/sim/rules_check.hpp
    include/pat/sim/marriage_rules.hpp
    include/pat/sim/marriage_text.hpp
    include/pat/sim/marriage_check.hpp
    include/pat/sim/marriage_envoy.hpp
    include/pat/sim/marriage_weddings.hpp
    include/pat/sim/marriage_godparents.hpp
    include/pat/sim/marriage_dowry.hpp
    include/pat/sim/marriage_tonsure.hpp
    include/pat/sim/marriage_negotiations.hpp
    include/pat/sim/marriage_candidates.hpp
    include/pat/sim/marriage_matchmaker.hpp
    include/pat/sim/dynasty_relation.hpp
    include/pat/sim/marriage_score.hpp
    include/pat/sim/mortality.hpp
    include/pat/sim/opinion.hpp
    include/pat/sim/names.hpp
    include/pat/sim/replay.hpp
    include/pat/sim/runner.hpp
    include/pat/sim/save.hpp
    include/pat/sim/scheduled_queue.hpp
    include/pat/sim/sim.hpp
    include/pat/sim/simulation.hpp
    include/pat/sim/succession_commands.hpp
    include/pat/sim/succession.hpp
    include/pat/sim/succession_rules.hpp
    include/pat/sim/system.hpp
    include/pat/sim/task_executor.hpp
    include/pat/sim/traits.hpp
    include/pat/sim/work_budget.hpp
    include/pat/sim/world.hpp
    command.cpp
    command_log.cpp
    demo_scenario.cpp
    family_systems.cpp
    economy/administrator.cpp
    economy/hooks.cpp
    economy/construction.cpp
    economy/forecast.cpp
    economy/invariants.cpp
    economy/loans.cpp
    economy/modifiers.cpp
    economy/mood.cpp
    economy/policy.cpp
    economy/population.cpp
    economy/production.cpp
    economy/recruits.cpp
    economy/quotas.cpp
    economy/settlement.cpp
    economy/systems.cpp
    economy/taxes.cpp
    economy/unrest.cpp
    education.cpp
    events/catalog_doc.cpp
    events/character_effects.cpp
    events/character_triggers.cpp
    events/disasm.cpp
    events/ai.cpp
    events/crisis.cpp
    events/dispatch.cpp
    events/dev_console.cpp
    events/option_preview.cpp
    events/effects.cpp
    events/event_systems.cpp
    events/player_queue.cpp
    events/realm_effects.cpp
    events/realm_triggers.cpp
    events/reconcile.cpp
    events/state_effects.cpp
    events/world_host.cpp
    health.cpp
    court_portfolio_pressure.cpp
    include/pat/sim/court/portfolio_pressure.hpp
    include/pat/sim/court/portfolio_rules.hpp
    influence_systems.cpp
    relations_causes.cpp
    relations_commands.cpp
    relations_trait_slots.hpp
    relations_systems.cpp
    court_text.cpp
    include/pat/sim/crisis/emperor.hpp
    crisis_emperor.cpp
    include/pat/sim/crisis/stability.hpp
    crisis_agenda.cpp
    crisis_agenda_economy.cpp
    crisis_agenda_math.cpp
    crisis_consequences.cpp
    include/pat/sim/crisis/consequences.hpp
    crisis_denunciation.cpp
    crisis_denunciation_math.cpp
    crisis_suspicion.cpp
    include/pat/sim/crisis/denunciation.hpp
    include/pat/sim/crisis/denunciation_math.hpp
    include/pat/sim/crisis/suspicion.hpp
    crisis_claim_actions.cpp
    crisis_claims.cpp
    crisis_throne.cpp
    crisis_guard.cpp
    crisis_coup.cpp
    crisis_coup_math.cpp
    crisis_phase.cpp
    crisis_plot.cpp
    crisis_plot_ai.cpp
    crisis_plot_math.cpp
    crisis_plot_system.cpp
    crisis_stance.cpp
    crisis_stability.cpp
    crisis_text.cpp
    marriage_envoy.cpp
    marriage_weddings.cpp
    marriage_godparents.cpp
    marriage_dowry.cpp
    marriage_tonsure.cpp
    marriage_negotiations.cpp
    marriage_candidates.cpp
    marriage_matchmaker.cpp
    dynasty_relation.cpp
    marriage_score.cpp
    mortality.cpp
    replay.cpp
    runner.cpp
    save.cpp
    sim.cpp
    simulation.cpp
    succession_disputes.cpp
    include/pat/sim/succession_disputes.hpp
    succession_regency.cpp
    include/pat/sim/succession_regency.hpp
    world_events_io.cpp
    court_contender_io.hpp
    world_court_io.cpp
    court_invariants.cpp
    world_crisis.cpp
    world_crisis_io.cpp
    world_game_io.cpp
    world_army.cpp
    world_army_io.cpp
    world_ai_io.cpp
    world_diplomacy_io.cpp
    game_founding.cpp
    game_found_family.cpp
    game_goal_commands.cpp
    game_goal_progress.cpp
    game_goal_system.cpp
    game_key_decisions.cpp
    game_score.cpp
    game_score_system.cpp
    crisis_invariants.cpp
    court_eligibility.cpp
    include/pat/sim/court/commands.hpp
    court_ai.cpp
    include/pat/sim/court/ai.hpp
    court_appointment.cpp
    court_petition.cpp
    court_commands.cpp
    court_vacancy.cpp
    court_office_effects.cpp
    court_office_honor.cpp
    court_payroll.cpp
    court_favor.cpp
    court_parties.cpp
    servant_market.cpp
    world_family_io.cpp
    world_economy_io.cpp
    world_feud_io.cpp
    world_io.cpp)
# The public target and include surface stay the same for all consumers (ADR-0001).
function(patriarch_configure_sim_target target)
    target_include_directories(${target} PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
    target_link_libraries(${target} PUBLIC patriarch::core)
    patriarch_set_target_options(${target})
    patriarch_precompile_msvc_headers(${target})
    set_target_properties(${target} PROPERTIES FOLDER "src")
endfunction()

# Scenario lint builds a temporary roster, including marriages and the lawful heir. Share
# the domain model, rule validators and event compiler inputs with the runtime. Neither
# the scheduler nor the dispatcher for all gameplay commands is a dependency here.
add_library(patriarch_sim_model STATIC
    include/pat/sim/roster_commands.hpp
    ai/rules.cpp
    army/province_graph.cpp
    army/rules.cpp
    conception.cpp
    court_portfolio_rules.cpp
    court_rules.cpp
    include/pat/sim/court/servants.hpp
    court_servants.cpp
    crisis_rules.cpp
    date.cpp
    demography.cpp
    diplomacy/rules.cpp
    dynasty_standing.cpp
    economy/breakdown.cpp
    economy/model.cpp
    economy/rules.cpp
    events/catalog.cpp
    events/catalog_ai.cpp
    events/catalog_character.cpp
    events/catalog_character_effects.cpp
    events/catalog_crisis.cpp
    events/catalog_realm.cpp
    events/catalog_realm_effects.cpp
    events/catalog_standard.cpp
    events/catalog_state_effects.cpp
    events/court.cpp
    events/event_set.cpp
    events/program.cpp
    events/vm.cpp
    game_query.cpp
    influence_rules.cpp
    kinship.cpp
    marriage_check.cpp
    marriage_rules.cpp
    marriage_text.cpp
    names.cpp
    opinion.cpp
    relations_model.cpp
    relations_rules.cpp
    religion/faith_policy.cpp
    religion/rules.cpp
    religion/shares.cpp
    roster_commands.cpp
    succession.cpp
    succession_commands.cpp
    traits.cpp
    world.cpp
    world_ai.cpp
    world_court.cpp
    world_diplomacy.cpp
    world_economy.cpp
    world_events.cpp
    world_family.cpp
    world_feud.cpp
    world_game.cpp
    world_opinion.cpp
    world_pregnancy.cpp
    world_religion.cpp)
add_library(patriarch::sim_model ALIAS patriarch_sim_model)
patriarch_configure_sim_target(patriarch_sim_model)

if(MSVC)
    # A single Debug COFF archive no longer fits lib.exe's 32-bit file offsets (LNK1248).
    # Partition the source list once. Keep non-Windows archive extraction unchanged.
    set(sim_runtime ${sim_sources})
    list(FILTER sim_runtime INCLUDE REGEX "^(command|command_log|replay|save|simulation)[.]cpp$")
    set(sim_events ${sim_sources})
    list(FILTER sim_events INCLUDE REGEX "^events/.*[.]cpp$")
    # Visual Studio also materializes the object targets as temporary COFF archives.
    # House planners and court/crisis decisions together exceed 4 GiB in Debug.
    set(sim_ai ${sim_sources})
    list(FILTER sim_ai INCLUDE REGEX "^ai/.*[.]cpp$")
    set(sim_decisions ${sim_sources})
    list(FILTER sim_decisions INCLUDE REGEX "^(court_|crisis_).*[.]cpp$")

    # The full M1 army also pushes the remaining Debug archive over the COFF limit.
    set(sim_army ${sim_sources})
    list(FILTER sim_army INCLUDE REGEX "^army/.*[.]cpp$")

    set(sim_object_modules runtime events ai decisions army)
    foreach(module IN LISTS sim_object_modules)
        list(REMOVE_ITEM sim_sources ${sim_${module}})
        add_library(patriarch_sim_${module} OBJECT ${sim_${module}})
        patriarch_configure_sim_target(patriarch_sim_${module})
    endforeach()
endif()

add_library(patriarch_sim STATIC ${sim_sources})
add_library(patriarch::sim ALIAS patriarch_sim)
patriarch_configure_sim_target(patriarch_sim)
target_link_libraries(patriarch_sim PUBLIC patriarch::sim_model)

if(MSVC)
    # Only final link steps consume these objects. Adding them to the static library's own
    # sources or implementation dependencies would put them back into the oversized archive.
    foreach(module IN LISTS sim_object_modules)
        add_dependencies(patriarch_sim patriarch_sim_${module})
        target_link_libraries(patriarch_sim INTERFACE "$<TARGET_OBJECTS:patriarch_sim_${module}>")
    endforeach()
endif()
