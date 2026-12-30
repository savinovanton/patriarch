add_executable(simcli simcli/main.cpp simcli/dynasty_statistics.cpp simcli/event_statistics.cpp
    simcli/campaign_statistics.cpp simcli/ai_report.cpp simcli/ai_only.cpp simcli/ai_statistics.cpp)
target_link_libraries(simcli PRIVATE patriarch::sim patriarch::content patriarch_stress)
target_compile_definitions(simcli PRIVATE PATRIARCH_M1_DATA_DIR="${PROJECT_SOURCE_DIR}/data")
target_include_directories(simcli PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/common)
patriarch_set_target_options(simcli)
patriarch_copy_asan_runtime(simcli)
set_target_properties(simcli PROPERTIES FOLDER "tools")

if(PATRIARCH_BUILD_TESTS)
    # End-to-end determinism check through the command line tool: two direct runs, a threaded run
    # and a replay must all agree. Fails the test run on any mismatch.
    add_test(NAME simcli_determinism COMMAND simcli --verify-determinism --days 800 --seed 7)
    add_test(NAME simcli_dynasty_determinism COMMAND simcli --verify-determinism --scenario dynasty
        --days 1826 --seed 42)
    set_tests_properties(simcli_determinism PROPERTIES TIMEOUT 120)
    set_tests_properties(simcli_dynasty_determinism PROPERTIES TIMEOUT 120)
    foreach(scenario IN ITEMS demo dynasty m1)
        add_test(NAME save_resume_matrix_${scenario} COMMAND simcli
            --verify-save-resume --scenario ${scenario} --seed 7 --days 400
            --save-day 1 --save-day 15 --save-day 30 --save-day 365)
        set_tests_properties(save_resume_matrix_${scenario} PROPERTIES LABELS save_resume_matrix TIMEOUT 120)
    endforeach()
endif()

add_executable(mapgen mapgen/main.cpp)
target_link_libraries(mapgen PRIVATE patriarch::mapdata)
target_include_directories(mapgen PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/common)
patriarch_set_target_options(mapgen)
patriarch_copy_asan_runtime(mapgen)
set_target_properties(mapgen PROPERTIES FOLDER "tools")

if(PATRIARCH_BUILD_TESTS)
    # End to end: generate a mid-size map, write it, reload it and validate it (nonzero exit on any failure).
    add_test(NAME mapgen_roundtrip
        COMMAND ${CMAKE_COMMAND}
            -DMAPGEN=$<TARGET_FILE:mapgen>
            -DOUT=${CMAKE_CURRENT_BINARY_DIR}/mapgen_roundtrip.pmd
            -P ${CMAKE_CURRENT_SOURCE_DIR}/mapgen/roundtrip.cmake)
    set_tests_properties(mapgen_roundtrip PROPERTIES TIMEOUT 300)
    # PMD1 -> PMD2 on the committed fixture: --migrate writes the set and verifies the round trip,
    # --info then reads and validates the set through load_map.
    add_test(NAME mapgen_migrate
        COMMAND ${CMAKE_COMMAND}
            -DMAPGEN=$<TARGET_FILE:mapgen>
            -DIN=${PROJECT_SOURCE_DIR}/tests/data/maps/v1_tiny.pmd
            -DOUT=${CMAKE_CURRENT_BINARY_DIR}/mapgen_migrate
            -P ${CMAKE_CURRENT_SOURCE_DIR}/mapgen/migrate.cmake)
    set_tests_properties(mapgen_migrate PROPERTIES TIMEOUT 120)
    # Corrections container (kind 3) and provenance JSON end to end, offline (Geo-16): pack, import with the
    # JSON and the container, write the PROV of every file and check it with tools/geo/provenance.py.
    find_package(Python3 3.8 REQUIRED COMPONENTS Interpreter)
    add_test(NAME mapgen_provenance COMMAND Python3::Interpreter
        "${PROJECT_SOURCE_DIR}/tests/tools/provenance_cli_test.py" "$<TARGET_FILE:mapgen>")
    set_tests_properties(mapgen_provenance PROPERTIES TIMEOUT 120)
endif()

add_subdirectory(contentlint)
add_subdirectory(schemadoc)
add_subdirectory(stressgen)
if(PATRIARCH_BUILD_ENGINE)
    add_subdirectory(save_spike)
endif()
add_subdirectory(tick_spike)
add_subdirectory(trigger_spike)
add_subdirectory(snapshot_spike)

if(PATRIARCH_BUILD_TESTS)
    find_package(Python3 3.8 REQUIRED COMPONENTS Interpreter)
    add_test(NAME simcli_telemetry COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/tests/tools/telemetry_cli_test.py" "$<TARGET_FILE:simcli>")
    set_tests_properties(simcli_telemetry PROPERTIES LABELS telemetry TIMEOUT 60)
    add_test(NAME simcli_ai_report COMMAND Python3::Interpreter
        "${PROJECT_SOURCE_DIR}/tests/tools/ai_report_cli_test.py" "$<TARGET_FILE:simcli>")
    set_tests_properties(simcli_ai_report PROPERTIES TIMEOUT 90)

    add_test(NAME simcli_ai_only COMMAND Python3::Interpreter
        "${PROJECT_SOURCE_DIR}/tests/tools/test_simcli_ai_only.py" "$<TARGET_FILE:simcli>" "${PROJECT_SOURCE_DIR}/data")
    set_tests_properties(simcli_ai_only PROPERTIES TIMEOUT 180 LABELS "ai_only")
    option(PATRIARCH_AI_ONLY_NIGHTLY "Enable the full eight-world AI calibration checks" OFF)
    if(PATRIARCH_AI_ONLY_NIGHTLY)
        add_test(NAME simcli_ai_only_nightly COMMAND simcli --ai-only --scenario m1 --seeds 8 --years 20
            --difficulty 2 --archetypes rotate --house-autopilot --check-limits)
        set_tests_properties(simcli_ai_only_nightly PROPERTIES TIMEOUT 600 LABELS "ai_only;nightly")
    endif()
    add_test(NAME simcli_event_statistics COMMAND Python3::Interpreter
        "${PROJECT_SOURCE_DIR}/tests/tools/event_statistics_cli_test.py"
        "$<TARGET_FILE:simcli>" "${PROJECT_SOURCE_DIR}/data")
    set_tests_properties(simcli_event_statistics PROPERTIES TIMEOUT 240)
    # Each group has its own temporary directory. No test depends on a previous run or its files.
    function(patriarch_m1_check name group)
        add_test(NAME "${name}" COMMAND Python3::Interpreter
            "${PROJECT_SOURCE_DIR}/tests/tools/m1_scenario_cli_test.py"
            "$<TARGET_FILE:simcli>" "$<TARGET_FILE:mapgen>" "${PROJECT_SOURCE_DIR}/data"
            "${PROJECT_SOURCE_DIR}/tests/data/crisis_m1_golden.txt" "${group}")
        set_tests_properties("${name}" PROPERTIES TIMEOUT 480)
    endfunction()
    patriarch_m1_check(simcli_m1 maps)
    patriarch_m1_check(simcli_m1_campaign campaign)
    patriarch_m1_check(simcli_m1_archives_demo archive_demo)
    patriarch_m1_check(simcli_m1_archives_civilian archive_civilian)
    patriarch_m1_check(simcli_m1_archives_regional archive_regional)
    patriarch_m1_check(simcli_m1_archives_original archive_original)
    patriarch_m1_check(simcli_m1_content content)
    if(PATRIARCH_SANITIZE_ADDRESS)
        # Avoid concurrent M1 checks competing for memory under ASan.
        set_tests_properties(simcli_m1 simcli_m1_campaign simcli_m1_content PROPERTIES RUN_SERIAL TRUE)
    endif()
endif()
