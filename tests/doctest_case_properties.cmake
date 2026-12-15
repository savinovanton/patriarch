foreach(test IN LISTS patriarch_tests_TESTS)
    if(test MATCHES "^MenuMusic: dummy device")
        set_tests_properties("${test}" PROPERTIES ENVIRONMENT "SDL_AUDIO_DRIVER=dummy" TIMEOUT 10)
    elseif(test MATCHES "^save corruption:")
        # The deterministic short corpus must never stall ordinary CTest runs.
        set_tests_properties("${test}" PROPERTIES TIMEOUT 20)
    elseif(test MATCHES "^army graph: graph[.]pd equals the export of the real 1703 map")
        # No production map is bundled in CI. A supplied but unreadable map still fails.
        set_tests_properties("${test}" PROPERTIES
            SKIP_REGULAR_EXPRESSION "PAT_M1_MAP is not set: graph[.]pd is not compared with the map")
    elseif(test MATCHES "^(demography|economy) content extended:")
        # Select the full deterministic mutation corpus explicitly when investigating slow runs.
        set_tests_properties("${test}" PROPERTIES LABELS extended_content)
    endif()
endforeach()
