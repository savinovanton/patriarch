# CI keeps target-local PCH. The benchmark can reuse matching PCH within one build.
# The project() hook runs before src/sim creates its libraries, so append the
# revision's own headers only once the top-level CMakeLists.txt is complete.
function(patriarch_simulation_precompile_model)
    set(linux_pch FALSE)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT MSVC AND
       (CMAKE_CXX_COMPILER_ID STREQUAL "Clang" OR
        (CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND PATRIARCH_ENABLE_TRACY)))
        set(linux_pch TRUE)
    endif()
    if(NOT (CMAKE_CXX_COMPILER_ID STREQUAL "MSVC" OR linux_pch OR
            (MSVC AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang"))
       OR NOT TARGET patriarch_sim OR CMAKE_DISABLE_PRECOMPILE_HEADERS)
        message(FATAL_ERROR "Simulation PCH requires MSVC, clang-cl, Linux Clang or Linux GCC with Tracy and targets with PCH enabled")
    endif()
    if(PATRIARCH_BENCH_GATE_PCH AND
       (NOT CMAKE_CXX_COMPILER_ID STREQUAL "MSVC" OR NOT PATRIARCH_BUILD_BENCHMARKS OR NOT TARGET bench))
        message(FATAL_ERROR "The paired benchmark requires MSVC and the simulation benchmark targets")
    endif()

    set(sim_dir "${CMAKE_SOURCE_DIR}/src/sim")
    set(world_header "${sim_dir}/include/pat/sim/world.hpp")
    set(command_header "${sim_dir}/include/pat/sim/command.hpp")
    get_property(sim_targets DIRECTORY "${sim_dir}" PROPERTY BUILDSYSTEM_TARGETS)
    foreach(target IN LISTS sim_targets)
        if(NOT target MATCHES "^patriarch_sim(_[a-zA-Z0-9_]+)?$")
            continue()
        endif()
        get_target_property(kind "${target}" TYPE)
        if(NOT kind MATCHES "^(STATIC|OBJECT)_LIBRARY$")
            continue()
        endif()

        # GCC includes its .gch in TARGET_OBJECTS. These modules go straight
        # to the final link, where LLD would treat the header as a linker script.
        if(linux_pch AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND kind STREQUAL "OBJECT_LIBRARY")
            continue()
        endif()

        # The model also serves content validation and does not need the dispatcher.
        target_precompile_headers("${target}" PRIVATE "${world_header}")
        if(NOT target STREQUAL "patriarch_sim_model")
            target_precompile_headers("${target}" PRIVATE "${command_header}")
        endif()
    endforeach()

    # Preserve the tests' standard and doctest headers. Each test target
    # owns its PCH and individual files can still opt out of using it.
    foreach(target IN ITEMS patriarch_tests patriarch_ui_tests)
        if(TARGET "${target}")
            if(linux_pch)
                # The Windows helper already supplies doctest. main.cpp opts out.
                target_precompile_headers("${target}" PRIVATE <doctest/doctest.h>)
            endif()
            target_precompile_headers("${target}" PRIVATE "${world_header}" "${command_header}")
        endif()
    endforeach()

    # The two clang-cl jobs build both test suites. Keep their wider headers
    # out of split configurations and sanitizer builds.
    set(clang_cl_pch FALSE)
    if(MSVC AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang" AND NOT PATRIARCH_SANITIZE_ADDRESS
       AND NOT PATRIARCH_CI_SEPARATE_LOGIC AND NOT PATRIARCH_CI_LOGIC_SHARD)
        set(clang_cl_pch TRUE)
    endif()
    set(ui_pch ${clang_cl_pch})
    set(simulation_header "${sim_dir}/include/pat/sim/simulation.hpp")
    set(runtime_headers "${simulation_header}")
    # save.hpp includes <future>. With clang-cl 19, precompiling it can corrupt the
    # heap when a refused order leaves a promise unfulfilled. Include it normally.
    if(NOT clang_cl_pch)
        list(APPEND runtime_headers "${sim_dir}/include/pat/sim/save.hpp")
    endif()
    set(data_dir "${CMAKE_SOURCE_DIR}/src/data/include/pat/data")
    set(content_loader "${data_dir}/content_loader.hpp")
    set(test_headers ${runtime_headers} "${sim_dir}/include/pat/sim/replay.hpp" "${content_loader}")
    if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC" AND NOT PATRIARCH_SANITIZE_ADDRESS)
        if(PATRIARCH_CI_UI_PCH AND PATRIARCH_CI_SEPARATE_LOGIC)
            set(ui_pch TRUE)
        endif()
        if(PATRIARCH_CI_LOGIC_SHARD OR ui_pch)
            if(TARGET patriarch_sim_runtime)
                target_precompile_headers(patriarch_sim_runtime PRIVATE ${runtime_headers})
            endif()
            if(PATRIARCH_CI_LOGIC_SHARD AND TARGET patriarch_tests)
                target_precompile_headers(patriarch_tests PRIVATE ${runtime_headers})
            endif()
            if(PATRIARCH_CI_LOGIC_SHARD AND TARGET patriarch_save_fixtures)
                target_precompile_headers(patriarch_save_fixtures PRIVATE "${world_header}")
            endif()
            foreach(target IN ITEMS patriarch_content_rules patriarch_content)
                if(TARGET "${target}")
                    patriarch_precompile_msvc_headers("${target}" "${content_loader}")
                endif()
            endforeach()
        endif()
    endif()

    if(ui_pch)
        set(game_headers
            "${CMAKE_SOURCE_DIR}/src/game/include/pat/game/world_view.hpp"
            "${CMAKE_SOURCE_DIR}/src/game/include/pat/game/tooltip_view.hpp")
        foreach(target IN ITEMS patriarch_game_domains patriarch_game patriarch_spike)
            if(TARGET "${target}")
                patriarch_precompile_msvc_headers("${target}" ${game_headers})
            endif()
        endforeach()
        if(TARGET patriarch_ui_tests)
            target_precompile_headers(patriarch_ui_tests PRIVATE ${game_headers})
        endif()
        # The UI library itself only depends on the renderer and view data.
        if(TARGET patriarch_ui)
            patriarch_precompile_msvc_headers(patriarch_ui
                "${CMAKE_SOURCE_DIR}/src/engine/include/pat/engine/ui.hpp"
                "${CMAKE_SOURCE_DIR}/src/ui/include/pat/ui/text.hpp" <RmlUi/Core.h>)
        endif()
    endif()

    # Each benchmark executable builds this header from its own source tree.
    if((PATRIARCH_BENCH_GATE_PCH OR ui_pch) AND TARGET bench)
        target_precompile_headers(bench PRIVATE "${world_header}" "${command_header}"
                                  "${simulation_header}" <benchmark/benchmark.h>)
    endif()

    if(linux_pch OR clang_cl_pch)
        # Keep the wider headers local to static libraries and executables on
        # Linux. The split GCC object modules above must stay free of .gch files.
        # Only clang-cl precompiles the runtime headers on the object module.
        if(clang_cl_pch)
            target_precompile_headers(patriarch_sim_runtime PRIVATE ${runtime_headers})
        else()
            target_precompile_headers(patriarch_sim PRIVATE ${runtime_headers})
        endif()
        if(TARGET patriarch_data)
            target_precompile_headers(patriarch_data PRIVATE "${data_dir}/schema.hpp")
        endif()
        foreach(target IN ITEMS patriarch_content_rules patriarch_content)
            if(TARGET "${target}")
                target_precompile_headers("${target}" PRIVATE "${content_loader}")
            endif()
        endforeach()
        if(TARGET patriarch_save_fixtures)
            if(linux_pch)
                target_precompile_headers(patriarch_save_fixtures PRIVATE <doctest/doctest.h>)
            endif()
            target_precompile_headers(patriarch_save_fixtures PRIVATE "${world_header}")
        endif()
        if(TARGET patriarch_tests)
            target_precompile_headers(patriarch_tests PRIVATE ${test_headers})
        endif()
        foreach(target IN ITEMS simcli patriarch_stress)
            if(TARGET "${target}")
                target_precompile_headers("${target}" PRIVATE "${world_header}" "${command_header}")
            endif()
        endforeach()
        if(linux_pch AND TARGET bench)
            target_precompile_headers(bench PRIVATE "${world_header}" "${command_header}" <benchmark/benchmark.h>)
        endif()
    endif()

    if(PATRIARCH_BENCH_GATE_PCH)
        include("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/BenchmarkGroups.cmake")
    endif()
endfunction()

if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
    cmake_language(DEFER CALL patriarch_simulation_precompile_model)
endif()
