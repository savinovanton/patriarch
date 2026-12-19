find_package(SDL3 CONFIG REQUIRED)

add_executable(patriarch_spike main.cpp live_event_demo.cpp live_event_demo.hpp
    pause_session.cpp pause_session.hpp pause_smoke.hpp teaser_scene.cpp teaser_scene.hpp)
target_link_libraries(patriarch_spike PRIVATE patriarch::engine patriarch::ui patriarch::game
    patriarch::content SDL3::SDL3)
# Development builds load shaders from the source tree so they can be hot-reloaded (F5 or on save).
target_compile_definitions(patriarch_spike PRIVATE
    PATRIARCH_M1_DATA_DIR="${PROJECT_SOURCE_DIR}/data"
    PATRIARCH_SPIKE_SHADER_DIR="${PATRIARCH_ENGINE_SHADER_DIR}"
    PATRIARCH_SPIKE_EVENT_DEMO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/event-demo-data"
    PATRIARCH_SPIKE_TEASER_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/teaser-data"
    PATRIARCH_SPIKE_UI_DIR="${CMAKE_CURRENT_SOURCE_DIR}/ui"
    PATRIARCH_SPIKE_OLIVE_DIR="${CMAKE_SOURCE_DIR}/assets/ui/olive"
    PATRIARCH_SPIKE_ICONS_DIR="${CMAKE_SOURCE_DIR}/assets/ui/patriarch/icons"
    PATRIARCH_SPIKE_MUSIC_DIR="${CMAKE_SOURCE_DIR}/assets/audio/music"
    PATRIARCH_SPIKE_FONT_DIR="${CMAKE_SOURCE_DIR}/assets/fonts")
patriarch_set_target_options(patriarch_spike)
patriarch_copy_asan_runtime(patriarch_spike)
set_target_properties(patriarch_spike PROPERTIES FOLDER "apps")
target_sources(patriarch_spike PRIVATE succession_cards.cpp succession_cards.hpp)

if(PATRIARCH_BUILD_TESTS)
    # Headless smoke run: opens a hidden window on SDL's dummy video driver, pumps 30 frames, exits 0.
    add_test(NAME spike_smoke COMMAND patriarch_spike --hidden --frames 30)
    add_test(NAME spike_m1_smoke COMMAND patriarch_spike --scenario m1 --hidden --frames 4)
    set(spike_smoke_tests spike_smoke spike_m1_smoke)
    if(WIN32)
        if(PATRIARCH_BUILD_TOOLS)
            find_package(Python3 3.8 REQUIRED COMPONENTS Interpreter)
            add_test(NAME spike_menu_restore COMMAND Python3::Interpreter
                "${PROJECT_SOURCE_DIR}/tests/tools/menu_restore_cli_test.py"
                "$<TARGET_FILE:simcli>" "$<TARGET_FILE:patriarch_spike>")
            add_test(NAME spike_pause_save COMMAND Python3::Interpreter
                "${PROJECT_SOURCE_DIR}/tests/tools/menu_restore_cli_test.py"
                "$<TARGET_FILE:simcli>" "$<TARGET_FILE:patriarch_spike>" --pause-save)
            list(APPEND spike_smoke_tests spike_menu_restore spike_pause_save)
        endif()
        foreach(speed 0 1)
            add_test(NAME spike_live_event_speed_${speed}
                COMMAND patriarch_spike --event-live-smoke --sim-speed ${speed} --hidden --gen 256x128)
            list(APPEND spike_smoke_tests spike_live_event_speed_${speed})
        endforeach()
    endif()
    set_tests_properties(${spike_smoke_tests} PROPERTIES TIMEOUT 60 ENVIRONMENT "SDL_VIDEODRIVER=dummy")
    if(MSVC AND PATRIARCH_SANITIZE_ADDRESS)
        # Instrumented startup competes for CPU and memory with other CTest processes.
        set_tests_properties(${spike_smoke_tests} PROPERTIES TIMEOUT 120 RUN_SERIAL TRUE)
    endif()
endif()
