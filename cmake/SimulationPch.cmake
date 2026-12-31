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

    # Only the two optimized MSVC logic jobs use these additional headers.
    # ASan shares the shard selection but must keep its own memory footprint.
    if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC" AND PATRIARCH_CI_LOGIC_SHARD AND
       NOT PATRIARCH_SANITIZE_ADDRESS)
        foreach(target IN ITEMS patriarch_sim_runtime patriarch_tests)
            if(TARGET "${target}")
                target_precompile_headers("${target}" PRIVATE
                    "${sim_dir}/include/pat/sim/simulation.hpp"
                    "${sim_dir}/include/pat/sim/save.hpp")
            endif()
        endforeach()
        if(TARGET patriarch_save_fixtures)
            target_precompile_headers(patriarch_save_fixtures PRIVATE "${world_header}")
        endif()
        foreach(target IN ITEMS patriarch_content_rules patriarch_content)
            if(TARGET "${target}")
                patriarch_precompile_msvc_headers("${target}"
                    "${CMAKE_SOURCE_DIR}/src/data/include/pat/data/content_loader.hpp")
            endif()
        endforeach()
    endif()

    # Each tool has its own include paths and definitions. Keep these PCH
    # local to the Linux Clang job, including when tools or benchmarks are off.
    if(linux_pch AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        foreach(target IN ITEMS simcli patriarch_stress bench)
            if(TARGET "${target}")
                target_precompile_headers("${target}" PRIVATE "${world_header}" "${command_header}")
            endif()
        endforeach()
        if(TARGET bench)
            target_precompile_headers(bench PRIVATE <benchmark/benchmark.h>)
        endif()
    endif()

    if(PATRIARCH_BENCH_GATE_PCH)
        include("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/BenchmarkGroups.cmake")
    endif()
endfunction()

if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
    cmake_language(DEFER CALL patriarch_simulation_precompile_model)
endif()
