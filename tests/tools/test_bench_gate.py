"""Build selection and retry policy of the performance gate (no timings, no builds)."""

import importlib.util
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
SPEC = importlib.util.spec_from_file_location("bench_gate", ROOT / "tools" / "bench_gate.py")
gate = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(gate)


def runner(*candidate_samples):
    calls = []
    suite = {"schema": 1, "benchmarks": ["core.work"], "threshold": 0.1,
             "max_rsd": 0.05, "min_samples": 3}

    def measurement(samples):
        return {"schema": 1, "source_sha": "a" * 40, "profile": {"configuration": "Release"},
                "benchmarks": [{"name": "core.work", "time_unit": "ns", "samples": samples}]}

    def measure(attempt):
        calls.append(attempt)
        return gate.bench_compare.compare_measurements(
            measurement([100] * 3), measurement(candidate_samples[len(calls) - 1]), suite)

    return measure, calls


class BenchmarkBuildTests(unittest.TestCase):
    def test_both_revisions_build_only_release_bench_without_engine_dependencies(self):
        with tempfile.TemporaryDirectory() as directory, patch.object(gate.subprocess, "run") as run:
            work = Path(directory)
            for label in ("baseline", "candidate"):
                source = work / (label + "-source")
                build_dir = work / (label + "-build")
                gate.build(source, build_dir, work / "vcpkg_installed", work / (label + ".log"))
                self.assertEqual(run.call_count, 2)
                configure, compile_command = run.call_args_list
                self.assertEqual(configure.kwargs["cwd"], source)
                self.assertIn("-DVCPKG_MANIFEST_NO_DEFAULT_FEATURES=ON", configure.args[0])
                self.assertIn("-DPATRIARCH_BUILD_ENGINE=OFF", configure.args[0])
                self.assertIn("-DPATRIARCH_BUILD_BENCHMARKS=ON", configure.args[0])
                self.assertIn("-DPATRIARCH_BENCH_GATE_PCH=ON", configure.args[0])
                self.assertIn(
                    "-DCMAKE_PROJECT_patriarch_INCLUDE:FILEPATH="
                    + (ROOT / "cmake" / "SimulationPch.cmake").as_posix(), configure.args[0])
                self.assertEqual(configure.args[0][configure.args[0].index("-S") + 1], str(source))
                self.assertEqual(configure.args[0][configure.args[0].index("-B") + 1], str(build_dir))
                build = compile_command.args[0]
                self.assertEqual(build[build.index("--build") + 1], str(build_dir))
                self.assertEqual(build[build.index("--config") + 1], "Release")
                self.assertEqual(build[build.index("--target") + 1], "bench")
                self.assertEqual(build[build.index("--parallel") + 1], "2")
                self.assertIn("/nr:false", build)
                run.reset_mock()

    def test_ninja_builds_both_revisions_with_the_same_msvc_release_toolchain(self):
        with tempfile.TemporaryDirectory() as directory, patch.object(gate.subprocess, "run") as run:
            work = Path(directory)
            ninja = work / "Visual Studio" / "Ninja" / "ninja.exe"
            vcpkg = work / "vcpkg"
            # Restoring the process environment on Windows can drop empty Git config values.
            with patch.object(os, "environ", {**os.environ, "VCPKG_ROOT": str(vcpkg)}):
                for label in ("baseline", "candidate"):
                    source = work / (label + "-source")
                    build_dir = work / (label + "-build")
                    gate.build(source, build_dir, work / "installed", work / (label + ".log"), ninja=ninja)
                    configure, compile_command = (call.args[0] for call in run.call_args_list)
                    self.assertEqual(configure[1:3], ["-G", "Ninja"])
                    self.assertNotIn("--preset", configure)
                    self.assertNotIn("-A", configure)
                    self.assertIn("-DCMAKE_MAKE_PROGRAM:FILEPATH=" + ninja.as_posix(), configure)
                    self.assertIn("-DCMAKE_CXX_COMPILER=cl.exe", configure)
                    self.assertIn("-DCMAKE_BUILD_TYPE=Release", configure)
                    self.assertIn("-DCMAKE_TOOLCHAIN_FILE:FILEPATH=" +
                                  (vcpkg / "scripts/buildsystems/vcpkg.cmake").as_posix(), configure)
                    for key in ("VCPKG_TARGET_TRIPLET", "VCPKG_HOST_TRIPLET"):
                        self.assertIn(f"-D{key}=x64-windows-static-md", configure)
                    self.assertIn("-DPATRIARCH_WARNINGS_AS_ERRORS=ON", configure)
                    self.assertIn("-DPATRIARCH_BENCH_GATE_PCH=ON", configure)
                    self.assertEqual(compile_command, ["cmake", "--build", str(build_dir),
                                                       "--config", "Release", "--target", "bench"])
                    run.reset_mock()

    @unittest.skipUnless(shutil.which("cmake") and shutil.which("ninja"),
                         "CMake and Ninja are required for the configure-only fixture")
    def test_pch_hook_preserves_headers_and_isolates_both_source_trees(self):
        hook = (ROOT / "cmake" / "SimulationPch.cmake").as_posix()
        compile_options = (ROOT / "cmake" / "PatriarchCompileOptions.cmake").as_posix()
        standard_headers = ["<algorithm>", "<array>", "<cstddef>", "<cstdint>", "<format>",
                            "<limits>", "<string>", "<string_view>", "<utility>", "<vector>"]
        fixtures = (
            ("patriarch_sim_model", "date",
             ("date", "dynasty_standing", "names", "succession", "succession_commands", "traits")),
            ("patriarch_sim_model", "conception",
             ("conception", "court_portfolio_rules", "game_query", "influence_rules", "marriage_rules", "opinion")),
            ("patriarch_sim_model", "court_rules",
             ("court_servants", "events/catalog_ai", "court_rules")),
            ("${ai_owner}", "ai_commands", ("ai/commands", "ai/text", "ai/invariants")),
            ("${ai_owner}", "ai_command_io", ("ai/command_io", "ai/framework", "ai/view")),
            ("${ai_owner}", "ai_utility", ("ai/budget", "ai/event_chooser", "ai/utility")),
            ("${ai_owner}", "ai_court", ("ai/court_view", "ai/planners/court")),
            ("${ai_owner}", "ai_family", ("ai/family_view", "ai/planners/dynasty")),
            ("${ai_owner}", "ai_political", ("ai/political_view", "ai/planners/political")),
            ("${ai_owner}", "ai_economy",
             ("ai/economy_view", "ai/estate_policy", "ai/estate_administration", "ai/planners/economy")),
            ("${army_owner}", "army_commands", ("army/commands", "army/invariants", "army/path_finder")),
            ("patriarch_sim_decisions", "court_commands", ("court_commands", "crisis_stability")),
            ("patriarch_sim_decisions", "crisis_plot", ("crisis_plot", "court_ai", "court_petition")),
            ("patriarch_sim_decisions", "crisis_consequences",
             ("crisis_consequences", "crisis_denunciation", "crisis_coup")),
            ("patriarch_sim", "world_io", ("world_io", "relations_systems")),
            ("patriarch_sim", "world_court_io", ("world_court_io", "world_crisis")),
            ("patriarch_sim", "world_crisis_io", ("world_crisis_io", "succession_disputes")),
            ("patriarch_sim", "world_family_io", ("world_family_io", "succession_regency")),
            ("patriarch_sim", "world_game_io", ("world_game_io", "relations_commands")),
            ("patriarch_sim", "world_ai_io", ("world_ai_io", "marriage_tonsure")),
            ("patriarch_sim", "world_diplomacy_io", ("world_diplomacy_io", "marriage_negotiations")),
            ("patriarch_sim", "world_army_io", ("world_army_io", "world_economy_io")),
            ("patriarch_sim", "world_events_io", ("world_events_io", "world_feud_io")),
            ("patriarch_sim_model", None, ("kinship", "world_pregnancy", "foreign")),
            ("${ai_owner}", None, ("ai/schedule", "ai/dynasty_agent")),
        )
        names = [name for _, _, files in fixtures for name in files]
        batches = {name: group for _, group, files in fixtures if group for name in files}
        fixture_sources = "\n".join(
            f"target_sources({target} PRIVATE {' '.join(name + '.cpp' for name in files)})"
            for target, _, files in fixtures)
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            properties = {}
            for label, compiler_id, with_bench, require_bench in (
                    ("baseline", "MSVC", True, True), ("candidate", "MSVC", True, True),
                    ("windows", "MSVC", False, False),
                    ("windows-logic-1", "MSVC", False, False),
                    ("windows-logic-2", "MSVC", False, False),
                    ("windows-logic-3", "MSVC", False, False),
                    ("windows-logic-1-asan", "MSVC", False, False),
                    ("windows-logic-2-asan", "MSVC", False, False),
                    ("windows-ui-optimized", "MSVC", False, False),
                    ("windows-ui-optimized-bench", "MSVC", True, False),
                    ("windows-ui-debug", "MSVC", False, False),
                    ("windows-ui-asan", "MSVC", False, False),
                    ("clang-cl-ui-optimized", "Clang", False, False),
                    ("clang-cl-logic-1", "Clang", False, False),
                    ("clang-cl", "Clang", False, False),
                    ("clang-cl-debug", "Clang", False, False),
                    ("clang-cl-bench", "Clang", True, False),
                    ("clang-cl-asan", "Clang", False, False),
                    ("linux-clang", "Clang", False, False),
                    ("linux-clang-bench", "Clang", True, False),
                    ("linux-gcc-tracy", "GNU", False, False),
                    ("linux-gcc-tracy-bench", "GNU", True, False),
                    ("linux-gcc", "GNU", False, False),
                    ("gate-without-bench", "MSVC", False, True),
                    ("clang-cl-gate", "Clang", True, True)):
                logic_shard = label.partition("-logic-")[2].partition("-")[0]
                sanitize_address = label.endswith("-asan")
                logic_pch = compiler_id == "MSVC" and bool(logic_shard) and not sanitize_address
                linux_clang = label.startswith("linux-clang")
                separate_logic = "-ui-" in label
                ui_flag = separate_logic and not label.endswith("-debug")
                clang_cl = label in ("clang-cl", "clang-cl-debug", "clang-cl-bench")
                ui_pch = clang_cl or (compiler_id == "MSVC" and ui_flag and separate_logic and not sanitize_address)
                source = work / (label + "-source")
                build_dir = work / (label + "-build")
                sim = source / "src" / "sim"
                include = sim / "include" / "pat" / "sim"
                include.mkdir(parents=True)
                for header in ("world.hpp", "command.hpp", "simulation.hpp", "save.hpp", "replay.hpp"):
                    (include / header).write_text("// " + label + "\n", encoding="utf-8")
                content_loader = source / "src" / "data" / "include" / "pat" / "data" / "content_loader.hpp"
                content_loader.parent.mkdir(parents=True)
                schema = content_loader.with_name("schema.hpp")
                for header in (content_loader, schema):
                    header.write_text("// " + label + "\n", encoding="utf-8")
                game_headers = [source / "src" / "game" / "include" / "pat" / "game" / name
                                for name in ("world_view.hpp", "tooltip_view.hpp")]
                ui_headers = [source / "src" / "engine" / "include" / "pat" / "engine" / "ui.hpp",
                              source / "src" / "ui" / "include" / "pat" / "ui" / "text.hpp"]
                for header in (*game_headers, *ui_headers):
                    header.parent.mkdir(parents=True, exist_ok=True)
                    header.write_text("// " + label + "\n", encoding="utf-8")
                (source / "dummy.cpp").write_text("// No compilation is performed.\n", encoding="utf-8")
                for name in names:
                    path = sim / (name + ".cpp")
                    path.parent.mkdir(parents=True, exist_ok=True)
                    path.write_text("// " + label + "\n", encoding="utf-8")
                (source / "CMakeLists.txt").write_text('''cmake_minimum_required(VERSION 3.25)
set(CMAKE_CXX_COMPILER_ID "${FIXTURE_COMPILER_ID}")
set(MSVC TRUE)
project(patriarch LANGUAGES NONE)
include("@COMPILE_OPTIONS@")
if(FIXTURE_LINUX)
    set(CMAKE_SYSTEM_NAME Linux)
    set(MSVC FALSE)
endif()
# Supply an unused archive rule so static targets also configure without a compiler.
set(CMAKE_CXX_CREATE_STATIC_LIBRARY "${CMAKE_COMMAND} -E touch <TARGET>")
foreach(target IN ITEMS simcli patriarch_stress patriarch_data patriarch_save_fixtures
                        patriarch_content_rules patriarch_content patriarch_game
                        patriarch_game_domains patriarch_spike patriarch_ui)
    add_library(${target} OBJECT dummy.cpp)
endforeach()
if(PATRIARCH_BUILD_BENCHMARKS)
    add_library(bench OBJECT dummy.cpp)
    target_precompile_headers(bench PRIVATE <array>)
else()
    foreach(target IN ITEMS patriarch_tests patriarch_ui_tests)
        add_library(${target} OBJECT dummy.cpp)
        if(NOT FIXTURE_LINUX)
            target_precompile_headers(${target} PRIVATE <doctest/doctest.h>)
        endif()
    endforeach()
endif()
add_subdirectory(src/sim)
function(record_properties)
    get_property(targets DIRECTORY src/sim PROPERTY BUILDSYSTEM_TARGETS)
    foreach(target IN ITEMS ${targets} simcli patriarch_stress bench patriarch_tests patriarch_ui_tests
                            patriarch_data patriarch_save_fixtures patriarch_content_rules patriarch_content
                            patriarch_game patriarch_game_domains patriarch_spike patriarch_ui)
        if(NOT TARGET ${target})
            continue()
        endif()
        set_target_properties(${target} PROPERTIES LINKER_LANGUAGE CXX)
        get_target_property(headers ${target} PRECOMPILE_HEADERS)
        get_target_property(interface_headers ${target} INTERFACE_PRECOMPILE_HEADERS)
        if(interface_headers)
            file(APPEND "${CMAKE_BINARY_DIR}/pch.txt" "interface-${target}|${interface_headers}\\n")
        endif()
        get_target_property(owner ${target} PRECOMPILE_HEADERS_REUSE_FROM)
        if(owner)
            file(APPEND "${CMAKE_BINARY_DIR}/pch.txt" "reuse-${target}|${owner}\\n")
        endif()
        get_target_property(grouped ${target} UNITY_BUILD)
        get_target_property(mode ${target} UNITY_BUILD_MODE)
        if(grouped)
            file(APPEND "${CMAKE_BINARY_DIR}/pch.txt" "grouped-${target}|${mode}\\n")
        endif()
        file(APPEND "${CMAKE_BINARY_DIR}/pch.txt" "${target}|${headers}\\n")
    endforeach()
    foreach(name IN ITEMS @FIXTURE_NAMES@)
        get_source_file_property(batch "${CMAKE_SOURCE_DIR}/src/sim/${name}.cpp"
                                 TARGET_DIRECTORY patriarch_sim_model UNITY_GROUP)
        if(batch)
            file(APPEND "${CMAKE_BINARY_DIR}/pch.txt" "batch-${name}|${batch}\\n")
        endif()
    endforeach()
endfunction()
cmake_language(DEFER CALL record_properties)
'''.replace("@FIXTURE_NAMES@", " ".join(names)).replace(
                    "@COMPILE_OPTIONS@", compile_options), encoding="utf-8")
                (sim / "CMakeLists.txt").write_text('''add_library(core OBJECT ../../dummy.cpp)
target_precompile_headers(core PRIVATE <string>)
foreach(target IN ITEMS patriarch_sim patriarch_sim_model)
    add_library(${target} STATIC ../../dummy.cpp)
    target_precompile_headers(${target} PRIVATE <vector>)
endforeach()
foreach(target IN ITEMS patriarch_sim_runtime patriarch_sim_decisions patriarch_sim_events)
    add_library(${target} OBJECT ../../dummy.cpp)
    if(NOT (FIXTURE_LINUX AND FIXTURE_COMPILER_ID STREQUAL "GNU"))
        target_precompile_headers(${target} PRIVATE <vector>)
    endif()
endforeach()
# Same headers, different compilation environment: this target must retain its PCH.
target_compile_definitions(patriarch_sim_events PRIVATE SPECIAL_EVENT_FLAGS)
set(ai_owner patriarch_sim_decisions)
set(army_owner patriarch_sim)
if(SPLIT_MODULES)
    set(ai_owner patriarch_sim_ai)
    set(army_owner patriarch_sim_army)
    add_library(${ai_owner} OBJECT ../../dummy.cpp)
    add_library(${army_owner} OBJECT ../../dummy.cpp)
    if(NOT (FIXTURE_LINUX AND FIXTURE_COMPILER_ID STREQUAL "GNU"))
        target_precompile_headers(${ai_owner} PRIVATE <vector>)
        target_precompile_headers(${army_owner} PRIVATE <vector>)
    endif()
endif()
# Complete groups, an incomplete older group, and sources that must remain separate.
@FIXTURE_SOURCES@
'''.replace("@FIXTURE_SOURCES@", fixture_sources), encoding="utf-8")
                result = subprocess.run(
                    [shutil.which("cmake"), "-G", "Ninja", "-S", str(source), "-B", str(build_dir),
                     "-DCMAKE_BUILD_TYPE=" + ("Debug" if sanitize_address or label.endswith("-debug") else
                                             "RelWithDebInfo" if logic_shard or separate_logic or clang_cl else "Release"),
                     "-DFIXTURE_COMPILER_ID=" + compiler_id,
                     "-DPATRIARCH_CI_LOGIC_SHARD=" + logic_shard,
                     "-DPATRIARCH_CI_SEPARATE_LOGIC=" + ("ON" if separate_logic else "OFF"),
                     "-DPATRIARCH_CI_UI_PCH=" + ("ON" if ui_flag else "OFF"),
                     "-DPATRIARCH_SANITIZE_ADDRESS=" + ("ON" if sanitize_address else "OFF"),
                     "-DFIXTURE_LINUX=" + ("ON" if label.startswith("linux-") else "OFF"),
                     "-DPATRIARCH_ENABLE_TRACY=" + ("ON" if label.startswith("linux-gcc-tracy") else "OFF"),
                     "-DSPLIT_MODULES=" + ("OFF" if label == "baseline" else "ON"),
                     "-DCMAKE_PROJECT_patriarch_INCLUDE:FILEPATH=" + hook,
                     "-DPATRIARCH_BUILD_BENCHMARKS=" + ("ON" if with_bench else "OFF"),
                     "-DPATRIARCH_BENCH_GATE_PCH=" + ("ON" if require_bench else "OFF")],
                    stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=30)
                if label == "linux-gcc":
                    self.assertNotEqual(result.returncode, 0)
                    self.assertIn("Simulation PCH requires", result.stdout)
                    continue
                if require_bench and (not with_bench or compiler_id != "MSVC"):
                    self.assertNotEqual(result.returncode, 0)
                    continue
                self.assertEqual(result.returncode, 0, result.stdout)
                properties[label] = dict(line.split("|", 1) for line in
                                         (build_dir / "pch.txt").read_text(encoding="utf-8").splitlines())
                world = (include / "world.hpp").as_posix()
                command = (include / "command.hpp").as_posix()
                logic_headers = [(include / "simulation.hpp").as_posix()]
                if not clang_cl:
                    logic_headers.append((include / "save.hpp").as_posix())
                for target in ("patriarch_sim", "patriarch_sim_model"):
                    expected = ["<vector>", world]
                    if target != "patriarch_sim_model":
                        expected.append(command)
                        if linux_clang:
                            expected.extend(logic_headers)
                    self.assertEqual(properties[label][target].split(";"), expected)
                reused = {k.removeprefix("reuse-"): v for k, v in properties[label].items()
                          if k.startswith("reuse-")}
                compatible = []
                if label != "baseline":
                    compatible.extend(["patriarch_sim_decisions", "patriarch_sim_army"])
                self.assertEqual(reused, {t: "patriarch_sim_runtime" for t in compatible}
                                 if require_bench else {})
                modules = ["patriarch_sim_runtime", "patriarch_sim_decisions", "patriarch_sim_events"]
                if label != "baseline":
                    modules.extend(["patriarch_sim_ai", "patriarch_sim_army"])
                for target in modules:
                    if label.startswith("linux-gcc-tracy"):
                        self.assertEqual(properties[label][target], "headers-NOTFOUND")
                    elif target not in reused:
                        expected = ["<vector>", world, command]
                        if (logic_pch or ui_pch) and target == "patriarch_sim_runtime":
                            expected.extend(logic_headers)
                        self.assertEqual(properties[label][target].split(";"), expected)
                self.assertFalse(any(k.startswith("interface-") for k in properties[label]))
                for target in ("simcli", "patriarch_stress"):
                    self.assertEqual(properties[label][target].split(";"),
                                     [world, command] if linux_clang or clang_cl
                                     else ["headers-NOTFOUND"])
                self.assertEqual(properties[label]["core"], "<string>")
                for target in ("patriarch_tests", "patriarch_ui_tests"):
                    if with_bench:
                        self.assertNotIn(target, properties[label])
                    else:
                        expected = ["<doctest/doctest.h>", world, command]
                        if logic_pch and target == "patriarch_tests":
                            expected.extend(logic_headers)
                        if (linux_clang or clang_cl) and target == "patriarch_tests":
                            expected.extend([*logic_headers, (include / "replay.hpp").as_posix(),
                                             content_loader.as_posix()])
                        if ui_pch and target == "patriarch_ui_tests":
                            expected.extend(header.as_posix() for header in game_headers)
                        self.assertEqual(properties[label][target].split(";"), expected)
                fixtures_pch = ["headers-NOTFOUND"]
                content_pch = ["headers-NOTFOUND"]
                if linux_clang or clang_cl:
                    fixtures_pch = ["<doctest/doctest.h>", world] if linux_clang else [world]
                    content_pch = [content_loader.as_posix()]
                elif logic_pch or ui_pch:
                    content_pch = [*standard_headers, content_loader.as_posix()]
                    if logic_pch:
                        fixtures_pch = [world]
                self.assertEqual(properties[label]["patriarch_save_fixtures"].split(";"), fixtures_pch)
                self.assertEqual(properties[label]["patriarch_data"],
                                 schema.as_posix() if linux_clang or clang_cl else "headers-NOTFOUND")
                for target in ("patriarch_content_rules", "patriarch_content"):
                    self.assertEqual(properties[label][target].split(";"), content_pch)
                for target in ("patriarch_game", "patriarch_game_domains", "patriarch_spike"):
                    self.assertEqual(properties[label][target].split(";"),
                                     [*standard_headers, *(header.as_posix() for header in game_headers)]
                                     if ui_pch else ["headers-NOTFOUND"])
                self.assertEqual(properties[label]["patriarch_ui"].split(";"),
                                 [*standard_headers, *(header.as_posix() for header in ui_headers),
                                  "<RmlUi/Core.h>"] if ui_pch else ["headers-NOTFOUND"])
                grouped = {k: v for k, v in properties[label].items() if k.startswith("grouped-")}
                members = {k[len("batch-"):]: v for k, v in properties[label].items() if k.startswith("batch-")}
                if require_bench:
                    owners = ("patriarch_sim_decisions", "patriarch_sim") if label == "baseline" else (
                        "patriarch_sim_ai", "patriarch_sim_army")
                    self.assertEqual(grouped, {"grouped-" + t: "GROUP" for t in (
                        "patriarch_sim_model", "patriarch_sim", "patriarch_sim_decisions", *owners)})
                    self.assertEqual(members, batches)
                else:
                    self.assertFalse(grouped)
                    self.assertFalse(members)
                for name in ("ai/schedule", "ai/dynasty_agent"):
                    self.assertNotIn(name, members)
                if with_bench:
                    expected = ["<array>"]
                    if require_bench or ui_pch:
                        expected.extend([world, command, logic_headers[0], "<benchmark/benchmark.h>"])
                    elif label == "linux-clang-bench":
                        expected.extend([world, command, "<benchmark/benchmark.h>"])
                    self.assertEqual(properties[label]["bench"].split(";"), expected)
                else:
                    self.assertNotIn("bench", properties[label])
            self.assertNotEqual(properties["baseline"]["patriarch_sim"],
                                properties["candidate"]["patriarch_sim"])


class BenchmarkPackageTests(unittest.TestCase):
    revisions = {"baseline": "a" * 40, "candidate": "b" * 40}
    compiler = {"id": "MSVC", "version": "19.44.35229", "architecture_id": "x64"}

    def packages(self, work):
        root = work / "packages"
        cache = {**gate.NINJA_SETTINGS,
                 "CMAKE_CXX_FLAGS": "/DWIN32 /D_WINDOWS /EHsc",
                 "CMAKE_CXX_FLAGS_RELEASE": "/O2 /Ob2 /DNDEBUG",
                 "CMAKE_EXE_LINKER_FLAGS": "/machine:x64",
                 "CMAKE_EXE_LINKER_FLAGS_RELEASE": "/INCREMENTAL:NO"}
        for role, sha in self.revisions.items():
            source = work / (role + "-source")
            source.mkdir()
            executable = source / "bench.exe"
            executable.write_bytes(b"MZ fixture " + role.encode("ascii"))
            gate.package_build(root / role, role, self.revisions,
                               (executable, sha, dict(self.compiler), dict(cache)))
        return root

    def test_packages_roundtrip_copies_executables_and_reads_json_through_shared_reader(self):
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            root = self.packages(work)
            with patch.object(gate.bench_compare, "read_json", wraps=gate.bench_compare.read_json) as read:
                packages = gate.read_packages(root, self.revisions)
            self.assertEqual(set(packages), set(self.revisions))
            for role, sha in self.revisions.items():
                executable = root / role / "bench.exe"
                self.assertEqual(packages[role], (executable, sha, self.compiler))
                self.assertEqual(executable.read_bytes(), (work / (role + "-source") / "bench.exe").read_bytes())
                read.assert_any_call(root / role / "build.json")

    def test_invalid_packages_are_rejected_before_measurement(self):
        mutations = {
            "digest": lambda data: data.update(sha256="0" * 64),
            "role": lambda data: data.update(role="baseline"),
            "revision_pair": lambda data: data["revisions"].update(baseline="c" * 40),
            "source_sha": lambda data: data.update(source_sha="a" * 40),
            "compiler_profile": lambda data: data["compiler"].update(architecture_id="ARM64"),
            "compiler_version_mismatch": lambda data: data["compiler"].update(version="19.45.35229"),
            "flags_mismatch": lambda data: data["settings"].update(CMAKE_CXX_FLAGS_RELEASE="/O2 /Ob1 /DNDEBUG"),
        }
        for name, mutate in mutations.items():
            with self.subTest(name=name), tempfile.TemporaryDirectory() as directory:
                root = self.packages(Path(directory))
                manifest = root / "candidate" / "build.json"
                data = gate.bench_compare.read_json(manifest)
                mutate(data)
                manifest.write_text(json.dumps(data), encoding="utf-8")
                with self.assertRaises(ValueError):
                    gate.read_packages(root, self.revisions)
        for name in ("missing_candidate", "unexpected_dll"):
            with self.subTest(name=name), tempfile.TemporaryDirectory() as directory:
                root = self.packages(Path(directory))
                if name == "missing_candidate":
                    shutil.rmtree(root / "candidate")
                else:
                    (root / "candidate" / "unexpected.dll").write_bytes(b"fixture")
                with self.assertRaises(ValueError):
                    gate.read_packages(root, self.revisions)

    def arguments(self, work, *mode):
        return ["bench_gate.py", "--repo", str(work), "--suite", str(work / "suite.json"),
                "--work-dir", str(work / "run"), "--baseline-sha", self.revisions["baseline"],
                "--candidate-sha", self.revisions["candidate"], *map(str, mode)]

    def test_build_only_builds_and_packages_just_the_selected_role_without_measuring(self):
        for role in self.revisions:
            with self.subTest(role=role), tempfile.TemporaryDirectory() as directory:
                work = Path(directory)
                ninja = work / "ninja.exe"
                description = (work / "bench.exe", self.revisions[role], self.compiler, {})
                with patch.object(sys, "argv", self.arguments(work, "--build-only", role, "--ninja", ninja)), \
                        patch.object(sys, "platform", "win32"), \
                        patch.object(gate.bench_compare, "read_json", return_value={}), \
                        patch.object(gate.bench_compare, "validate_suite", return_value={}), \
                        patch.object(gate, "exact_revision", side_effect=lambda repo, sha: sha), \
                        patch.object(gate.subprocess, "run"), \
                        patch.object(gate, "source_worktree", side_effect=lambda repo, path, sha: path) as source, \
                        patch.object(gate, "build") as build, \
                        patch.object(gate.bench_capture, "describe_build", return_value=description) as describe, \
                        patch.object(gate, "package_build") as package, \
                        patch.object(gate.bench_capture, "capture_prepared") as measure, \
                        patch.object(gate.bench_capture, "capture") as local_measure:
                    self.assertEqual(gate.main(), 0)
                self.assertEqual(source.call_count, 1)
                self.assertEqual(source.call_args.args[2], self.revisions[role])
                build.assert_called_once()
                self.assertEqual(build.call_args.kwargs["ninja"], ninja)
                self.assertIsNone(build.call_args.kwargs["timeout"])
                describe.assert_called_once_with(*build.call_args.args[:2])
                package.assert_called_once()
                self.assertEqual(package.call_args.args[1:], (role, self.revisions, description))
                measure.assert_not_called()
                local_measure.assert_not_called()

    def test_compare_packages_validates_both_before_sequential_measurement_without_builds(self):
        for invalid_candidate in (False, True):
            with self.subTest(invalid_candidate=invalid_candidate), tempfile.TemporaryDirectory() as directory:
                work = Path(directory)
                root = self.packages(work)
                (work / "suite.json").write_text("{}", encoding="utf-8")
                if invalid_candidate:
                    (root / "candidate" / "bench.exe").write_bytes(b"tampered")
                events = []
                read_packages = gate.read_packages

                def validate(*args):
                    result = read_packages(*args)
                    events.append("validated")
                    return result

                def capture(executable, sha, compiler, suite, destination):
                    events.append(executable.parent.name)
                    destination.write_text("{}", encoding="utf-8")
                    return {}

                report = {"schema": 1, "status": "pass", "exit_code": 0, "profile": {}, "benchmarks": []}
                with patch.object(sys, "argv", self.arguments(work, "--compare-packages", root)), \
                        patch.object(sys, "platform", "win32"), \
                        patch.object(gate.bench_compare, "validate_suite", return_value={}), \
                        patch.object(gate, "exact_revision", side_effect=lambda repo, sha: sha), \
                        patch.object(gate.subprocess, "run"), \
                        patch.object(gate, "source_worktree") as source, \
                        patch.object(gate, "build") as build, \
                        patch.object(gate, "read_packages", side_effect=validate), \
                        patch.object(gate.bench_capture, "capture_prepared", side_effect=capture) as measure, \
                        patch.object(gate.bench_capture, "capture") as local_measure, \
                        patch.object(gate.bench_compare, "compare_measurements", return_value=report), \
                        patch.object(gate.bench_compare, "render_html", return_value="report"), \
                        patch.object(gate, "record_summary"):
                    self.assertEqual(gate.main(), 2 if invalid_candidate else 0)
                self.assertEqual(events, [] if invalid_candidate else ["validated", "baseline", "candidate"])
                self.assertEqual(measure.call_count, 0 if invalid_candidate else 2)
                if not invalid_candidate:
                    for call, role in zip(measure.call_args_list, self.revisions):
                        self.assertEqual(call.args[:3], (root / role / "bench.exe", self.revisions[role], self.compiler))
                source.assert_not_called()
                build.assert_not_called()
                local_measure.assert_not_called()


class CompareWithRetryTests(unittest.TestCase):
    def test_pass_is_measured_once(self):
        measure, calls = runner([100] * 3)
        self.assertEqual(gate.compare_with_retry(measure)["status"], "pass")
        self.assertEqual(calls, [0])

    def test_regression_then_pass_passes_with_warning(self):
        measure, calls = runner([120] * 3, [100] * 3)
        report = gate.compare_with_retry(measure)
        self.assertEqual(report["status"], "pass")
        self.assertEqual(report["exit_code"], 0)
        self.assertEqual(calls, [0, 1])
        self.assertTrue(report["warnings"])

    def test_regression_then_inconclusive_preserves_exit_code_and_warning(self):
        measure, calls = runner([120] * 3, [50, 100, 150])
        report = gate.compare_with_retry(measure)
        self.assertEqual(report["status"], "inconclusive")
        self.assertEqual(report["exit_code"], 3)
        self.assertEqual(calls, [0, 1])
        self.assertTrue(report["warnings"])

    def test_summary_displays_retry_warning_and_escapes_warning_text(self):
        measure, _ = runner([120] * 3, [100] * 3)
        report = gate.compare_with_retry(measure)
        report["warnings"].append("Result <changed> & [details](https://example.test)\n\n## Heading")
        with tempfile.TemporaryDirectory() as directory:
            summary = Path(directory) / "summary.md"
            with patch.object(os, "environ", {**os.environ, "GITHUB_STEP_SUMMARY": str(summary)}):
                gate.record_summary(report)
            output = summary.read_text(encoding="utf-8")
        self.assertIn("## Performance: pass", output)
        self.assertIn("<li>" + report["warnings"][0] + "</li>", output)
        self.assertIn(
            "<li>Result &lt;changed&gt; &amp; [details](https://example.test)  ## Heading</li>", output)

    def test_regression_twice_fails(self):
        measure, calls = runner([120] * 3, [120] * 3)
        report = gate.compare_with_retry(measure)
        self.assertEqual(report["status"], "regression")
        self.assertEqual(report["exit_code"], 1)
        self.assertEqual(calls, [0, 1])

    def test_inconclusive_is_not_retried(self):
        measure, calls = runner([50, 100, 150])
        report = gate.compare_with_retry(measure)
        self.assertEqual(report["status"], "inconclusive")
        self.assertEqual(report["exit_code"], 3)
        self.assertEqual(calls, [0])


if __name__ == "__main__":
    unittest.main()
