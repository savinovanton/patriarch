# The deterministic short corpus must never stall ordinary CTest runs.
foreach(test IN LISTS patriarch_tests_TESTS)
    if(test MATCHES "^save corruption:")
        set_tests_properties("${test}" PROPERTIES TIMEOUT 20)
    endif()
endforeach()
