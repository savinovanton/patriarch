"""Build selection and retry policy of the performance gate (no timings, no builds)."""

import importlib.util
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
            with patch.dict(os.environ, {"VCPKG_ROOT": str(vcpkg)}):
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
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            properties = {}
            for label, compiler_id, with_bench, require_bench in (
                    ("baseline", "MSVC", True, True), ("candidate", "MSVC", True, True),
                    ("windows", "MSVC", False, False),
                    ("clang-cl", "Clang", False, False),
                    ("linux-clang", "Clang", False, False),
                    ("gate-without-bench", "MSVC", False, True),
                    ("clang-cl-gate", "Clang", True, True)):
                source = work / (label + "-source")
                build_dir = work / (label + "-build")
                sim = source / "src" / "sim"
                include = sim / "include" / "pat" / "sim"
                include.mkdir(parents=True)
                for header in ("world.hpp", "command.hpp"):
                    (include / header).write_text("// " + label + "\n", encoding="utf-8")
                (source / "dummy.cpp").write_text("// No compilation is performed.\n", encoding="utf-8")
                groups = {
                    "date": ("date", "dynasty_standing", "names"),
                    "ai_commands": ("ai/commands", "ai/text", "ai/invariants"),
                    "ai_command_io": ("ai/command_io", "ai/framework", "ai/view"),
                    "army_commands": ("army/commands", "army/invariants", "army/path_finder"),
                }
                batches = {name: group for group, names in groups.items() for name in names}
                for name in (*batches, "kinship", "world_pregnancy", "foreign"):
                    path = sim / (name + ".cpp")
                    path.parent.mkdir(parents=True, exist_ok=True)
                    path.write_text("// " + label + "\n", encoding="utf-8")
                (source / "CMakeLists.txt").write_text('''cmake_minimum_required(VERSION 3.25)
set(CMAKE_CXX_COMPILER_ID "${FIXTURE_COMPILER_ID}")
set(MSVC TRUE)
project(patriarch LANGUAGES NONE)
if(FIXTURE_LINUX_CLANG)
    set(CMAKE_SYSTEM_NAME Linux)
    set(MSVC FALSE)
endif()
# Object-only fixtures let CMake generate the target graph without a compiler or linker.
if(PATRIARCH_BUILD_BENCHMARKS)
    add_library(bench OBJECT dummy.cpp)
    target_precompile_headers(bench PRIVATE <array>)
else()
    foreach(target IN ITEMS patriarch_tests patriarch_ui_tests)
        add_library(${target} OBJECT dummy.cpp)
        if(NOT FIXTURE_LINUX_CLANG)
            target_precompile_headers(${target} PRIVATE <doctest/doctest.h>)
        endif()
    endforeach()
endif()
add_subdirectory(src/sim)
function(record_properties)
    get_property(targets DIRECTORY src/sim PROPERTY BUILDSYSTEM_TARGETS)
    foreach(target IN ITEMS ${targets} bench patriarch_tests patriarch_ui_tests)
        if(NOT TARGET ${target})
            continue()
        endif()
        set_target_properties(${target} PROPERTIES LINKER_LANGUAGE CXX)
        get_target_property(headers ${target} PRECOMPILE_HEADERS)
        get_target_property(grouped ${target} UNITY_BUILD)
        get_target_property(mode ${target} UNITY_BUILD_MODE)
        if(grouped)
            file(APPEND "${CMAKE_BINARY_DIR}/pch.txt" "grouped-${target}|${mode}\\n")
        endif()
        file(APPEND "${CMAKE_BINARY_DIR}/pch.txt" "${target}|${headers}\\n")
    endforeach()
    foreach(name IN ITEMS date dynasty_standing names kinship world_pregnancy foreign
                          ai/commands ai/text ai/invariants ai/command_io ai/framework ai/view
                          army/commands army/invariants army/path_finder)
        get_source_file_property(batch "${CMAKE_SOURCE_DIR}/src/sim/${name}.cpp"
                                 TARGET_DIRECTORY patriarch_sim_model UNITY_GROUP)
        if(batch)
            file(APPEND "${CMAKE_BINARY_DIR}/pch.txt" "batch-${name}|${batch}\\n")
        endif()
    endforeach()
endfunction()
cmake_language(DEFER CALL record_properties)
''', encoding="utf-8")
                (sim / "CMakeLists.txt").write_text('''add_library(core OBJECT ../../dummy.cpp)
target_precompile_headers(core PRIVATE <string>)
foreach(target IN ITEMS patriarch_sim patriarch_sim_model patriarch_sim_runtime)
    add_library(${target} OBJECT ../../dummy.cpp)
    target_precompile_headers(${target} PRIVATE <vector>)
endforeach()
# One complete group, an incomplete one from an older revision, and a new file.
target_sources(patriarch_sim_model PRIVATE date.cpp dynasty_standing.cpp names.cpp
                                            kinship.cpp world_pregnancy.cpp foreign.cpp)
add_library(patriarch_sim_decisions OBJECT ../../dummy.cpp)
set(ai_owner patriarch_sim_decisions)
set(army_owner patriarch_sim)
if(SPLIT_MODULES)
    set(ai_owner patriarch_sim_ai)
    set(army_owner patriarch_sim_army)
    add_library(${ai_owner} OBJECT ../../dummy.cpp)
    add_library(${army_owner} OBJECT ../../dummy.cpp)
endif()
target_sources(${ai_owner} PRIVATE ai/commands.cpp ai/text.cpp ai/invariants.cpp
                                  ai/command_io.cpp ai/framework.cpp ai/view.cpp)
target_sources(${army_owner} PRIVATE army/commands.cpp army/invariants.cpp army/path_finder.cpp)
''', encoding="utf-8")
                result = subprocess.run(
                    [shutil.which("cmake"), "-G", "Ninja", "-S", str(source), "-B", str(build_dir),
                     "-DFIXTURE_COMPILER_ID=" + compiler_id,
                     "-DFIXTURE_LINUX_CLANG=" + ("ON" if label == "linux-clang" else "OFF"),
                     "-DSPLIT_MODULES=" + ("OFF" if label == "baseline" else "ON"),
                     "-DCMAKE_PROJECT_patriarch_INCLUDE:FILEPATH=" + hook,
                     "-DPATRIARCH_BUILD_BENCHMARKS=" + ("ON" if with_bench else "OFF"),
                     "-DPATRIARCH_BENCH_GATE_PCH=" + ("ON" if require_bench else "OFF")],
                    stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=30)
                if require_bench and (not with_bench or compiler_id != "MSVC"):
                    self.assertNotEqual(result.returncode, 0)
                    continue
                self.assertEqual(result.returncode, 0, result.stdout)
                properties[label] = dict(line.split("|", 1) for line in
                                         (build_dir / "pch.txt").read_text(encoding="utf-8").splitlines())
                for target in ("patriarch_sim", "patriarch_sim_model", "patriarch_sim_runtime"):
                    expected = ["<vector>", (include / "world.hpp").as_posix()]
                    if target != "patriarch_sim_model":
                        expected.append((include / "command.hpp").as_posix())
                    self.assertEqual(properties[label][target].split(";"), expected)
                self.assertEqual(properties[label]["core"], "<string>")
                for target in ("patriarch_tests", "patriarch_ui_tests"):
                    if with_bench:
                        self.assertNotIn(target, properties[label])
                    else:
                        self.assertEqual(properties[label][target].split(";"), [
                            "<doctest/doctest.h>", (include / "world.hpp").as_posix(),
                            (include / "command.hpp").as_posix()])
                grouped = {k: v for k, v in properties[label].items() if k.startswith("grouped-")}
                members = {k[len("batch-"):]: v for k, v in properties[label].items() if k.startswith("batch-")}
                if require_bench:
                    owners = ("patriarch_sim_decisions", "patriarch_sim") if label == "baseline" else (
                        "patriarch_sim_ai", "patriarch_sim_army")
                    self.assertEqual(grouped, {"grouped-" + t: "GROUP" for t in ("patriarch_sim_model", *owners)})
                    self.assertEqual(members, batches)
                else:
                    self.assertFalse(grouped)
                    self.assertFalse(members)
                if with_bench:
                    self.assertEqual(properties[label]["bench"], "<array>")
                else:
                    self.assertNotIn("bench", properties[label])
            self.assertNotEqual(properties["baseline"]["patriarch_sim"],
                                properties["candidate"]["patriarch_sim"])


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
            with patch.dict(os.environ, {"GITHUB_STEP_SUMMARY": str(summary)}):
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
