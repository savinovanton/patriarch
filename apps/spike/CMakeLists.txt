find_package(SDL3 CONFIG REQUIRED)

add_executable(patriarch_spike main.cpp launch_sequence.cpp launch_sequence.hpp live_event_demo.cpp live_event_demo.hpp
    pause_session.cpp pause_session.hpp pause_smoke.hpp teaser_scene.cpp teaser_scene.hpp)
target_link_libraries(patriarch_spike PRIVATE patriarch::engine patriarch::ui patriarch::game
    patriarch::content SDL3::SDL3)
option(PATRIARCH_PORTABLE "Load spike resources from a staged portable Windows package" OFF)
if(PATRIARCH_PORTABLE)
    if(NOT WIN32 OR NOT MSVC OR NOT VCPKG_TARGET_TRIPLET STREQUAL "x64-windows-static-md")
        message(FATAL_ERROR "PATRIARCH_PORTABLE requires the Windows MSVC x64-windows-static-md build")
    endif()
    set(spike_app_prefix "")
    set(spike_assets_dir "assets")
    set(spike_data_dir "data")
    set(spike_shader_dir "shaders")
    target_compile_definitions(patriarch_spike PRIVATE PATRIARCH_PORTABLE=1)

    # The vcpkg dependencies are static, but the MSVC runtime is linked dynamically.
    # Record the app-local redistributables and notice directory for tools/package_alpha.py.
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS_SKIP TRUE)
    include(InstallRequiredSystemLibraries)
    if(NOT CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS)
        message(FATAL_ERROR "PATRIARCH_PORTABLE requires the MSVC C++ redistributable files")
    endif()
    set(spike_package_manifest "${CMAKE_CURRENT_BINARY_DIR}/portable-$<CONFIG>.txt")
    file(GENERATE OUTPUT "${spike_package_manifest}" CONTENT
        "$<CONFIG>\n${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share\n$<JOIN:${CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS},\n>\n")
    add_custom_command(TARGET patriarch_spike POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${spike_package_manifest}" "$<TARGET_FILE_DIR:patriarch_spike>/patriarch-portable-runtime.txt"
        VERBATIM)
else()
    # Development builds load shaders from the source tree so they can be hot-reloaded (F5 or on save).
    set(spike_app_prefix "${CMAKE_CURRENT_SOURCE_DIR}/")
    set(spike_assets_dir "${CMAKE_SOURCE_DIR}/assets")
    set(spike_data_dir "${PROJECT_SOURCE_DIR}/data")
    set(spike_shader_dir "${PATRIARCH_ENGINE_SHADER_DIR}")
endif()

target_compile_definitions(patriarch_spike PRIVATE
    PATRIARCH_M1_DATA_DIR="${spike_data_dir}"
    PATRIARCH_SPIKE_SHADER_DIR="${spike_shader_dir}"
    PATRIARCH_SPIKE_EVENT_DEMO_DIR="${spike_app_prefix}event-demo-data"
    PATRIARCH_SPIKE_TEASER_DATA_DIR="${spike_app_prefix}teaser-data"
    PATRIARCH_SPIKE_UI_DIR="${spike_app_prefix}ui"
    PATRIARCH_SPIKE_OLIVE_DIR="${spike_assets_dir}/ui/olive"
    PATRIARCH_SPIKE_ICONS_DIR="${spike_assets_dir}/ui/patriarch/icons"
    PATRIARCH_SPIKE_MUSIC_DIR="${spike_assets_dir}/audio/music"
    PATRIARCH_SPIKE_ART_DIR="${spike_assets_dir}/ui/patriarch/art"
    PATRIARCH_SPIKE_FONT_DIR="${spike_assets_dir}/fonts")
if(WIN32)
    target_link_libraries(patriarch_spike PRIVATE gdi32 msimg32)
endif()
patriarch_set_target_options(patriarch_spike)
patriarch_copy_asan_runtime(patriarch_spike)
set_target_properties(patriarch_spike PROPERTIES FOLDER "apps")
target_sources(patriarch_spike PRIVATE succession_cards.cpp succession_cards.hpp
    army_windows.cpp army_windows.hpp army_orders_review.cpp
    treasury_windows.cpp treasury_windows.hpp
    crisis_windows.cpp crisis_windows.hpp
    marriage_windows.cpp marriage_windows.hpp decision_submit.hpp
    decision_review.cpp decision_review.hpp
    council_dialog.cpp council_dialog.hpp
    relation_dialog.cpp relation_dialog.hpp
    journal_session.cpp journal_session.hpp
    feud_toasts.cpp feud_toasts.hpp)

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
