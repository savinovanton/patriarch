# Windows CI, Linux Clang CI and the benchmark runner use target-local PCH.
# The project() hook runs before src/sim creates its libraries, so append the
# revision's own headers only once the top-level CMakeLists.txt is complete.
function(patriarch_simulation_precompile_model)
    set(linux_clang FALSE)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang" AND NOT MSVC)
        set(linux_clang TRUE)
    endif()
    if(NOT (CMAKE_CXX_COMPILER_ID STREQUAL "MSVC" OR linux_clang OR
            (MSVC AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang"))
       OR NOT TARGET patriarch_sim OR CMAKE_DISABLE_PRECOMPILE_HEADERS)
        message(FATAL_ERROR "Simulation PCH requires MSVC, clang-cl or Linux Clang and targets with PCH enabled")
    endif()
    if(PATRIARCH_BENCH_GATE_PCH AND
       (NOT CMAKE_CXX_COMPILER_ID STREQUAL "MSVC" OR NOT PATRIARCH_BUILD_BENCHMARKS OR NOT TARGET bench))
        message(FATAL_ERROR "The paired benchmark requires MSVC and the simulation benchmark targets")
    endif()

    set(sim_dir "${CMAKE_SOURCE_DIR}/src/sim")
    get_property(sim_targets DIRECTORY "${sim_dir}" PROPERTY BUILDSYSTEM_TARGETS)
    foreach(target IN LISTS sim_targets)
        if(NOT target MATCHES "^patriarch_sim(_[a-zA-Z0-9_]+)?$")
            continue()
        endif()
        get_target_property(kind "${target}" TYPE)
        if(NOT kind MATCHES "^(STATIC|OBJECT)_LIBRARY$")
            continue()
        endif()

        # Keep each target's flags, macros and PCH output separate. The model
        # library also serves content validation and does not need the dispatcher.
        target_precompile_headers("${target}" PRIVATE "${sim_dir}/include/pat/sim/world.hpp")
        if(NOT target STREQUAL "patriarch_sim_model")
            target_precompile_headers("${target}" PRIVATE "${sim_dir}/include/pat/sim/command.hpp")
        endif()
    endforeach()

    # Preserve the tests' standard and doctest headers. Each test target
    # owns its PCH and individual files can still opt out of using it.
    foreach(target IN ITEMS patriarch_tests patriarch_ui_tests)
        if(TARGET "${target}")
            if(linux_clang)
                # The Windows helper already supplies doctest. main.cpp opts out.
                target_precompile_headers("${target}" PRIVATE <doctest/doctest.h>)
            endif()
            target_precompile_headers("${target}" PRIVATE
                "${sim_dir}/include/pat/sim/world.hpp"
                "${sim_dir}/include/pat/sim/command.hpp")
        endif()
    endforeach()

    if(PATRIARCH_BENCH_GATE_PCH)
        include("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/BenchmarkGroups.cmake")
    endif()
endfunction()

if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
    cmake_language(DEFER CALL patriarch_simulation_precompile_model)
endif()
