# Shared optimized logic inputs retain the ordinary target graph and flags.
# Consumers build only patriarch_tests with BuildProjectReferences=false.
function(patriarch_logic_visit target)
    get_target_property(alias "${target}" ALIASED_TARGET)
    if(alias)
        set(target "${alias}")
    endif()
    get_property(visited GLOBAL PROPERTY PATRIARCH_LOGIC_INPUT_TARGETS)
    if(target IN_LIST visited)
        return()
    endif()
    set_property(GLOBAL APPEND PROPERTY PATRIARCH_LOGIC_INPUT_TARGETS "${target}")
    foreach(property IN ITEMS LINK_LIBRARIES INTERFACE_LINK_LIBRARIES)
        get_target_property(dependencies "${target}" "${property}")
        foreach(dependency IN LISTS dependencies)
            if(dependency MATCHES "^\\$<(LINK_ONLY|TARGET_OBJECTS):([^>]+)>$")
                set(dependency "${CMAKE_MATCH_2}")
            endif()
            if(TARGET "${dependency}")
                patriarch_logic_visit("${dependency}")
            elseif(dependency MATCHES "TARGET_OBJECTS:")
                message(FATAL_ERROR "Unsupported logic input dependency: ${dependency}")
            endif()
        endforeach()
    endforeach()
endfunction()

function(patriarch_configure_logic_inputs)
    if(NOT PATRIARCH_CI_LOGIC_SHARD OR PATRIARCH_SANITIZE_ADDRESS OR PATRIARCH_BUILD_ENGINE)
        if(PATRIARCH_CI_LOGIC_INPUTS_CONSUMER)
            message(FATAL_ERROR "Shared logic inputs require optimized standalone MSVC shards")
        endif()
        return()
    endif()
    if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "MSVC" OR
       NOT CMAKE_GENERATOR STREQUAL "Visual Studio 17 2022" OR
       NOT CMAKE_GENERATOR_PLATFORM STREQUAL "x64" OR
       PATRIARCH_ENABLE_TRACY)
        message(FATAL_ERROR "Shared logic inputs require the ordinary MSVC 2022 x64 configuration")
    endif()

    patriarch_logic_visit(patriarch_tests)
    get_property(targets GLOBAL PROPERTY PATRIARCH_LOGIC_INPUT_TARGETS)
    if(PATRIARCH_CI_LOGIC_INPUTS_CONSUMER)
        # GetProjectInfoForReference also runs PrepareForBuild when reading
        # metadata. Reject only attempts to compile or archive shared inputs.
        file(WRITE "${CMAKE_BINARY_DIR}/logic-inputs-no-rebuild.targets"
            "<Project xmlns=\"http://schemas.microsoft.com/developer/msbuild/2003\"><Target Name=\"PatriarchRejectCommonRebuild\" BeforeTargets=\"ClCompile;Lib\"><Error Text=\"Shared logic input targets cannot rebuild. Build patriarch_tests with /p:BuildProjectReferences=false.\" /></Target></Project>\n")
    endif()
    set(manifest "schema=1\nconfiguration=$<CONFIG>\nsource_dir=${CMAKE_SOURCE_DIR}\nbuild_dir=${CMAKE_BINARY_DIR}\npackage_dir=${VCPKG_INSTALLED_DIR}\ncompiler_path=${CMAKE_CXX_COMPILER}\n")
    foreach(variable IN ITEMS CMAKE_CXX_COMPILER_ID CMAKE_CXX_COMPILER_VERSION
            CMAKE_CXX_COMPILER_ARCHITECTURE_ID MSVC_VERSION MSVC_TOOLSET_VERSION
            CMAKE_VS_PLATFORM_TOOLSET CMAKE_VS_PLATFORM_TOOLSET_VERSION
            CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION CMAKE_GENERATOR
            CMAKE_GENERATOR_PLATFORM CMAKE_CXX_STANDARD CMAKE_CXX_EXTENSIONS
            CMAKE_CXX_FLAGS CMAKE_CXX_FLAGS_RELWITHDEBINFO
            CMAKE_EXE_LINKER_FLAGS CMAKE_EXE_LINKER_FLAGS_RELWITHDEBINFO
            CMAKE_STATIC_LINKER_FLAGS CMAKE_STATIC_LINKER_FLAGS_RELWITHDEBINFO
            CMAKE_MSVC_DEBUG_INFORMATION_FORMAT CMAKE_MSVC_RUNTIME_LIBRARY
            VCPKG_TARGET_TRIPLET VCPKG_HOST_TRIPLET PATRIARCH_WARNINGS_AS_ERRORS)
        string(APPEND manifest "setting=${variable}|${${variable}}\n")
    endforeach()
    set(common_targets "")
    foreach(target IN LISTS targets)
        get_target_property(kind "${target}" TYPE)
        get_target_property(imported "${target}" IMPORTED)
        if(NOT imported AND (kind MATCHES "^(STATIC|OBJECT)_LIBRARY$" OR target STREQUAL "patriarch_tests"))
            get_target_property(debug_format "${target}" MSVC_DEBUG_INFORMATION_FORMAT)
            if(NOT debug_format)
                set(debug_format "$<$<CONFIG:Debug,RelWithDebInfo>:ProgramDatabase>")
            endif()
            set_property(TARGET "${target}" PROPERTY MSVC_DEBUG_INFORMATION_FORMAT
                "$<IF:$<CONFIG:RelWithDebInfo>,ProgramDatabase,${debug_format}>")
        endif()
        if(NOT imported AND kind MATCHES "^(STATIC|OBJECT)_LIBRARY$")
            list(APPEND common_targets "${target}")
            # /Zi needs each original compiler PDB alongside the reused inputs.
            set_target_properties("${target}" PROPERTIES
                COMPILE_PDB_NAME_RELWITHDEBINFO "${target}"
                COMPILE_PDB_OUTPUT_DIRECTORY_RELWITHDEBINFO
                    "${CMAKE_BINARY_DIR}/logic-input-pdb/RelWithDebInfo")
            set(pdb "${CMAKE_BINARY_DIR}/logic-input-pdb/RelWithDebInfo/${target}.pdb")
            string(APPEND manifest "file=pdb|${target}|${pdb}\n")
            if(kind STREQUAL "OBJECT_LIBRARY")
                string(APPEND manifest
                    "file=object|${target}|$<JOIN:$<TARGET_OBJECTS:${target}>,\nfile=object|${target}|>\n")
            endif()
            if(PATRIARCH_CI_LOGIC_INPUTS_CONSUMER)
                set_property(TARGET patriarch_tests APPEND PROPERTY PATRIARCH_LOGIC_PDB_FILES "${pdb}")
                set_property(TARGET "${target}" APPEND PROPERTY VS_PROJECT_IMPORT
                    "${CMAKE_BINARY_DIR}/logic-inputs-no-rebuild.targets")
            endif()
        endif()
        if(kind STREQUAL "STATIC_LIBRARY" OR (imported AND kind STREQUAL "UNKNOWN_LIBRARY"))
            string(APPEND manifest "file=library|${target}|$<TARGET_LINKER_FILE:${target}>\n")
        elseif(imported AND kind MATCHES "^(SHARED|MODULE)_LIBRARY$")
            message(FATAL_ERROR "Shared logic inputs require static dependencies: ${target}")
        endif()
        foreach(property IN ITEMS TYPE COMPILE_OPTIONS COMPILE_DEFINITIONS INCLUDE_DIRECTORIES
                COMPILE_FEATURES INTERFACE_COMPILE_OPTIONS INTERFACE_COMPILE_DEFINITIONS
                INTERFACE_INCLUDE_DIRECTORIES INTERFACE_COMPILE_FEATURES LINK_LIBRARIES
                INTERFACE_LINK_LIBRARIES LINK_OPTIONS MSVC_RUNTIME_LIBRARY
                PRECOMPILE_HEADERS CXX_STANDARD MSVC_DEBUG_INFORMATION_FORMAT)
            string(APPEND manifest
                "setting=${target}.${property}|$<TARGET_GENEX_EVAL:${target},$<TARGET_PROPERTY:${target},${property}>>\n")
        endforeach()
    endforeach()
    file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/logic-inputs-$<CONFIG>.txt" CONTENT "${manifest}")
    add_custom_target(patriarch_logic_inputs)
    add_dependencies(patriarch_logic_inputs ${common_targets})
endfunction()

if(PATRIARCH_CI_LOGIC_INPUTS_CONSUMER)
    # When the producer's absolute /Fd path is unavailable, LINK searches
    # beside the output executable. Stage only the PDBs verified above.
    add_custom_command(TARGET patriarch_tests PRE_BUILD
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/logic_inputs.py"
            verify --build-dir "${CMAKE_BINARY_DIR}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:patriarch_tests>"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_PROPERTY:patriarch_tests,PATRIARCH_LOGIC_PDB_FILES>"
            "$<TARGET_FILE_DIR:patriarch_tests>"
        COMMAND_EXPAND_LISTS VERBATIM)
endif()

cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}" CALL patriarch_configure_logic_inputs)
