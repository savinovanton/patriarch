function(patriarch_set_discovered_test_properties suite test_list)
    foreach(test IN LISTS ${test_list})
        set(labels "${suite}")
        if(test MATCHES "^MenuMusic: dummy device")
            set_tests_properties("${test}" PROPERTIES ENVIRONMENT "SDL_AUDIO_DRIVER=dummy" TIMEOUT 10)
        elseif("$ENV{PATRIARCH_ASAN_SERIAL_START}" STREQUAL "1" AND
               test STREQUAL "Campaign menu starts a founded house and publishes the queued game once")
            # Leave the startup deadline intact and avoid competing loads on the ASan runner.
            set_tests_properties("${test}" PROPERTIES RUN_SERIAL TRUE)
        elseif(test MATCHES "^save corruption:")
            # The deterministic short corpus must never stall ordinary CTest runs.
            set_tests_properties("${test}" PROPERTIES TIMEOUT 20)
        elseif(test MATCHES "^army graph: graph[.]pd equals the export of the real 1703 map")
            # No production map is bundled in CI. A supplied but unreadable map still fails.
            set_tests_properties("${test}" PROPERTIES
                SKIP_REGULAR_EXPRESSION "PAT_M1_MAP is not set: graph[.]pd is not compared with the map")
        elseif(test MATCHES "^(demography|economy) content extended:")
            # Select the full deterministic mutation corpus explicitly when investigating slow runs.
            list(APPEND labels extended_content)
        endif()
        set_tests_properties("${test}" PROPERTIES LABELS "${labels}")
    endforeach()
endfunction()

patriarch_set_discovered_test_properties(logic patriarch_tests_TESTS)
patriarch_set_discovered_test_properties(ui patriarch_ui_tests_TESTS)
