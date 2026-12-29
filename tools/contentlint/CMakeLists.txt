# contentlint (E4-T08): checks content roots and localisation tables. The library part is separate so
# that tests/contentlint_test.cpp can drive it with in-memory corpora. No engine dependency.
add_library(patriarch_contentlint STATIC lint.hpp lint.cpp cli.cpp event_lint.hpp event_lint.cpp)
add_library(patriarch::contentlint ALIAS patriarch_contentlint)
target_include_directories(patriarch_contentlint PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(patriarch_contentlint PUBLIC patriarch::data patriarch::loc patriarch::content_rules patriarch::core)
patriarch_set_target_options(patriarch_contentlint)
set_target_properties(patriarch_contentlint PROPERTIES FOLDER "tools")

add_executable(contentlint main.cpp)
target_link_libraries(contentlint PRIVATE patriarch::contentlint)
patriarch_set_target_options(contentlint)
patriarch_copy_asan_runtime(contentlint)
set_target_properties(contentlint PROPERTIES FOLDER "tools")

if(PATRIARCH_BUILD_TESTS)
    set(CL_CORPUS "${PROJECT_SOURCE_DIR}/tests/data/contentlint")

    # The real game content is clean, including unused keys: the UI reads every ui.* key.
    add_test(NAME contentlint_data_clean
        COMMAND contentlint --root "${PROJECT_SOURCE_DIR}/data" --strict)
    # A small complete corpus (content, two languages, every key referenced) passes with --strict.
    add_test(NAME contentlint_good_corpus
        COMMAND contentlint --root "${CL_CORPUS}/good" --no-rules --strict)
    set_tests_properties(contentlint_data_clean contentlint_good_corpus PROPERTIES TIMEOUT 60)
    if(PATRIARCH_SANITIZE_ADDRESS)
        # Loading the complete catalog under ASan competes with the campaign archive readers.
        # Reserve the runner for this one strict validation. Keep its ordinary 60-second timeout.
        set_tests_properties(contentlint_data_clean PROPERTIES RUN_SERIAL TRUE)
    endif()

    # Match the CLI contract (lint errors = 1, setup/argument errors = 2).
    # The doctest corpus also verifies the diagnostics themselves.
    foreach(bad IN ITEMS schema reference loc_duplicate loc_plural events_unreachable events_cycle
                         events_options events_refs events_version events_draft)
        add_test(NAME contentlint_detects_${bad}
            COMMAND "${CMAKE_COMMAND}"
                "-DCONTENTLINT=$<TARGET_FILE:contentlint>"
                "-DCORPUS=${CL_CORPUS}/bad/${bad}"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/expect_lint_error.cmake")
        set_tests_properties(contentlint_detects_${bad} PROPERTIES TIMEOUT 60)
    endforeach()
endif()
