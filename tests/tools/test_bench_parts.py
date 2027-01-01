"""Complementary benchmark parts, trusted link graphs and artifact validation."""
import copy
import io
import json
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import bench_gate as gate
import bench_parts as parts


class BenchmarkGraphTests(unittest.TestCase):
    def fixture(self, work, extra_module=False):
        build = work / "build"
        (build / "CMakeFiles").mkdir(parents=True)
        library = work / "installed" / "benchmark.lib"
        library.parent.mkdir()
        library.write_bytes(b"library")
        ninja = work / "ninja.exe"
        ninja.write_bytes(b"ninja")
        compiler = work / "tool.exe"
        compiler.write_bytes(b"tool")
        recipe = work / "gate"
        for name in ("tools/bench_gate.py", "tools/bench_parts.py", "CMakePresets.json",
                     "cmake/SimulationPch.cmake", "cmake/BenchmarkGroups.cmake"):
            path = recipe / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text("recipe", encoding="utf-8")
        escaped = str(library).replace("\\", "/").replace(":", "$:").replace(" ", "$ ")
        graph = f'''ninja_required_version = 1.10
include CMakeFiles/rules.ninja
build sim/pch.pch | sim/pch.obj: CXX_COMPILER__sim_Release ../source/pch.cxx
  FLAGS = /O2 /Yc
build sim/a.obj: CXX_COMPILER__sim_Release ../source/a.cpp | sim/pch.pch
  FLAGS = /O2 /Yu
build sim/b.obj: CXX_COMPILER__sim_Release ../source/b.cpp | sim/pch.pch
  FLAGS = /O2 /Yu
build bench/main.obj: CXX_COMPILER__bench_Release ../source/main.cpp
  FLAGS = /O2
build sim/sim.lib: CXX_STATIC_LIBRARY_LINKER__sim_Release sim/a.obj sim/b.obj sim/pch.obj || sim_objects
  TARGET_FILE = sim/sim.lib
build ignored: CUSTOM_COMMAND
  COMMAND = must_not_enter_link_edge
build bench/bench.exe: CXX_EXECUTABLE_LINKER__bench_Release bench/main.obj | sim/sim.lib {escaped} || sim_objects
  LINK_LIBRARIES = sim/sim.lib "{library.as_posix()}"
  TARGET_FILE = bench/bench.exe
build bench: phony bench/bench.exe
'''
        if extra_module:
            graph = graph.replace("build bench/main.obj:", "build ai/new.obj: CXX_COMPILER__ai_Release ../source/new.cpp\n"
                                  "build bench/main.obj:")
            graph = graph.replace("sim/a.obj sim/b.obj sim/pch.obj", "sim/a.obj sim/b.obj sim/pch.obj ai/new.obj")
        (build / "build.ninja").write_text(graph, encoding="utf-8")
        rules = "rule CXX_STATIC_LIBRARY_LINKER__sim_Release\n  command = lib $in /out:$TARGET_FILE\n"
        rules += "rule CXX_EXECUTABLE_LINKER__bench_Release\n  command = link $in /out:$TARGET_FILE\n"
        (build / "CMakeFiles/rules.ninja").write_text(rules, encoding="utf-8")
        commands = [{"output": name, "command": "cl /O2 " + name} for name in (
            "sim/pch.pch", "sim/a.obj", "sim/b.obj", "bench/main.obj", "ai/new.obj")]
        roots = {"source": work / "source", "build": build, "installed": library.parent,
                 "gate": recipe, "vcpkg": work / "vcpkg"}
        return build, ninja, compiler, roots, commands

    def plan(self, fixture):
        build, ninja, compiler, roots, commands = fixture
        with patch.object(parts.subprocess, "check_output", return_value=json.dumps(commands)) as native, \
                patch.object(parts.shutil, "which", return_value=str(compiler)):
            result = parts.make_plan(build, ninja, roots)
        self.assertEqual(native.call_args.args[0][-3:], ["-t", "compdb", "-x"])
        return result

    def test_graph_uses_complete_link_closure_on_old_and_new_target_layouts(self):
        for extra in (False, True):
            with self.subTest(extra_module=extra), tempfile.TemporaryDirectory() as directory:
                fixture = self.fixture(Path(directory), extra)
                plan, selected, _ = self.plan(fixture)
                expected = {"sim/a.obj", "sim/b.obj", "sim/pch.obj", "bench/main.obj"}
                if extra:
                    expected.add("ai/new.obj")
                self.assertEqual(set(plan["objects"]), expected)
                first, second = (set(parts.assigned(plan, part)) for part in parts.PARTS)
                self.assertFalse(first & second)
                self.assertEqual(first | second, expected)
                self.assertEqual(first, {"sim/a.obj", "sim/b.obj", "sim/pch.obj"})
                self.assertEqual([edge["outputs"] for edge in selected], [["sim/sim.lib"], ["bench/bench.exe"]])
                self.assertNotIn("must_not_enter_link_edge", str(selected))
                self.assertEqual(len(plan["libraries"]), 1)

    def test_working_paths_normalize_but_flags_and_external_libraries_remain_bound(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            plans = []
            for name in ("first", "second"):
                fixture = self.fixture(root / name)
                plans.append(self.plan(fixture)[0])
            self.assertEqual(plans[0], plans[1])
            fixture = self.fixture(root / "changed")
            path = fixture[0] / "build.ninja"
            path.write_text(path.read_text(encoding="utf-8").replace("/O2", "/Od"), encoding="utf-8")
            changed = self.plan(fixture)[0]
            self.assertNotEqual(plans[0]["graph_sha256"], changed["graph_sha256"])
            self.assertEqual(plans[0]["objects"], changed["objects"])
            (fixture[3]["installed"] / "benchmark.lib").write_bytes(b"different library")
            self.assertNotEqual(changed["libraries"], self.plan(fixture)[0]["libraries"])

    def test_unsupported_generated_input_and_missing_native_command_fail_closed(self):
        for mutation in ("input", "command", "rule"):
            with self.subTest(mutation=mutation), tempfile.TemporaryDirectory() as directory:
                fixture = self.fixture(Path(directory))
                path = fixture[0] / "build.ninja"
                if mutation == "command":
                    fixture[-1].clear()
                else:
                    text = path.read_text(encoding="utf-8")
                    text = text.replace("bench/main.obj |", "bench/main.obj missing.def |") if mutation == "input" else \
                        text.replace("CXX_STATIC_LIBRARY_LINKER__sim_Release", "CXX_CUSTOM__sim_Release")
                    path.write_text(text, encoding="utf-8")
                with self.assertRaises(ValueError):
                    self.plan(fixture)

    def test_link_restores_only_objects_and_executes_only_local_archive_link_edges(self):
        with tempfile.TemporaryDirectory() as directory:
            fixture = self.fixture(Path(directory))
            plan, selected, rules = self.plan(fixture)
            inputs = {}
            for index, name in enumerate(plan["objects"]):
                source = Path(directory) / (str(index) + ".obj")
                source.write_bytes(name.encode())
                inputs[name] = source
            with patch.object(parts.subprocess, "run") as run:
                parts.link(fixture[0], fixture[1], plan, selected, rules, inputs, io.StringIO())
            script = (fixture[0] / "benchmark-link.ninja").read_text(encoding="utf-8")
            self.assertNotIn("CXX_COMPILER", script)
            self.assertNotIn("sim_objects", script)
            self.assertNotIn("CUSTOM_COMMAND", script)
            self.assertIn("CXX_EXECUTABLE_LINKER", script)
            self.assertIn("benchmark-link.ninja", run.call_args.args[0])
            for name in plan["objects"]:
                self.assertEqual((fixture[0] / name).read_bytes(), name.encode())

    def test_ninja_paths_handle_spaces_colons_continuations_and_pch_outputs(self):
        graph = "build CMakeFiles/a$ b.dir/pch.pch | CMakeFiles/a$ b.dir/pch.obj: CXX_COMPILER__a_Release $\n  D$:/source$ dir/pch.cxx\n  FLAGS = /O2\n"
        edge, = parts.edges(graph)
        self.assertEqual(edge["outputs"], ["CMakeFiles/a b.dir/pch.pch", "CMakeFiles/a b.dir/pch.obj"])
        self.assertEqual(edge["inputs"], ["D:/source dir/pch.cxx"])
        with self.assertRaises(ValueError):
            parts.tokens("$untrusted/path.obj")
        with self.assertRaises(ValueError):
            parts.relative_input("../outside.obj")

    def test_windows_link_graph_matches_mixed_native_paths_and_implicit_object_modules(self):
        with tempfile.TemporaryDirectory() as directory:
            fixture = self.fixture(Path(directory))
            path = fixture[0] / "build.ninja"
            text = path.read_text(encoding="utf-8")
            # Match CMake's Windows TARGET_OBJECTS representation: module
            # objects are implicit dependencies and explicit LINK_LIBRARIES.
            text = text.replace("bench/main.obj | sim/sim.lib", "bench/main.obj | sim/./a.obj sim/sim.lib")
            text = text.replace("LINK_LIBRARIES = sim/sim.lib", "LINK_LIBRARIES = sim/./a.obj sim/sim.lib")
            text = text.replace("sim/pch.pch | sim/pch.obj", "sim/pch.obj")
            text += "build sim/.//pch.pch: phony sim/pch.obj\n"
            text = text.replace("/", "\\")
            path.write_text(text, encoding="utf-8")
            commands = fixture[-1]
            commands[0]["output"] = "sim\\.\\pch.obj"
            commands[1]["output"] = "sim/./a.obj"
            commands[2]["output"] = "sim\\b.obj"
            plan, selected, _ = self.plan(fixture)
            self.assertIn("sim/a.obj", plan["objects"])
            self.assertIn("sim/pch.obj", plan["objects"])
            self.assertEqual(len(plan["objects"]), 4)
            self.assertEqual(parts.assigned(plan, 1), ["sim/a.obj", "sim/b.obj", "sim/pch.obj"])
            self.assertEqual(selected[-1]["outputs"], ["bench/bench.exe"])


    def test_pch_is_local_to_its_users_across_targets_and_paths(self):
        with tempfile.TemporaryDirectory() as directory:
            fixture = self.fixture(Path(directory), extra_module=True)
            path = fixture[0] / "build.ninja"
            graph = path.read_text().replace("../source/new.cpp", "../source/new.cpp | sim/./pch.pch")
            path.write_text(graph)
            plan = self.plan(fixture)[0]
            self.assertEqual(parts.assigned(plan, 1),
                             ["ai/new.obj", "sim/a.obj", "sim/b.obj", "sim/pch.obj"])
            self.assertEqual(parts.assigned(plan, 2), ["bench/main.obj"])

    def test_unknown_or_ambiguous_pch_producer_stops_before_building(self):
        for alias in ("", "build sim/pch.pch: phony sim/pch.obj sim/b.obj",
                      "build sim/pch.pch: phony sim/a.obj"):
            with self.subTest(alias=alias), tempfile.TemporaryDirectory() as directory:
                fixture = self.fixture(Path(directory))
                path = fixture[0] / "build.ninja"
                graph = path.read_text().replace("sim/pch.pch | sim/pch.obj", "sim/pch.obj")
                path.write_text(graph + alias + "\n")
                fixture[-1][0]["output"] = "sim/pch.obj"
                with self.assertRaisesRegex(ValueError, "PCH"):
                    self.plan(fixture)

    def test_whole_pch_groups_are_balanced_across_both_parts(self):
        producers = {}
        for label, count in (("runtime", 51), ("model", 23), ("sim", 31), ("bench", 13)):
            owner = label + ".obj"
            header = label + ".pch"
            producers[header] = {"rule": "phony", "inputs": [owner]}
            producers[owner] = {"rule": "CXX_COMPILER__" + label, "inputs": []}
            for i in range(1, count):
                producers[f"{label}/{i}.obj"] = {"inputs": [header]}
        for i in range(10):
            producers[f"core/{i}.obj"] = {"inputs": []}
        objects = {name for name in producers if name.endswith(".obj")}
        first, second = parts.partition_objects(objects, producers)
        self.assertEqual((len(first), len(second)), (64, 64))
        self.assertEqual(set(first) | set(second), objects)
        self.assertFalse(set(first) & set(second))
        for label in ("runtime", "model", "sim", "bench"):
            self.assertIn(label + "/1.obj", first if label + ".obj" in first else second)

    def test_plan_counts_original_sources_in_generated_unity_files(self):
        with tempfile.TemporaryDirectory() as directory:
            fixture = self.fixture(Path(directory))
            unity = fixture[0] / "sim/Unity/unity_heavy_cxx.cxx"
            unity.parent.mkdir(parents=True)
            unity.write_text('// Generated by CMake\n' + ''.join(
                f'#include "source_{i}.cpp"\n' for i in range(7)), encoding="utf-8")
            graph = fixture[0] / "build.ninja"
            graph.write_text(graph.read_text().replace("../source/a.cpp", "sim/Unity/unity_heavy_cxx.cxx"))
            plan = self.plan(fixture)[0]
            self.assertEqual(plan["source_counts"]["sim/a.obj"], 7)
            self.assertEqual(plan["source_counts"]["sim/b.obj"], 1)
            unity.write_text('// No source inclusions\n', encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "unity source"):
                self.plan(fixture)

    def test_heavy_pch_groups_are_opposite_and_source_weight_balances_remaining_work(self):
        producers, weights = {}, {}
        for label, weight in (("runtime", 7), ("decisions", 7), ("model", 11), ("other", 3)):
            stem = f"src/sim/CMakeFiles/patriarch_sim_{label}.dir/"
            owner, user, header = stem + "pch.obj", stem + "unity.obj", stem + "pch.pch"
            producers[header] = {"rule": "phony", "inputs": [owner]}
            producers[owner] = {"rule": "CXX_COMPILER__" + label, "inputs": []}
            producers[user] = {"inputs": [header]}
            weights.update({owner: 1, user: weight})
        first, second = parts.partition_objects(set(weights), producers, weights)
        self.assertEqual(sum(weights[name] for name in first), 20)
        self.assertEqual(sum(weights[name] for name in second), 12)
        self.assertTrue(any("_decisions.dir/" in name for name in first))
        self.assertTrue(any("_runtime.dir/" in name for name in second))
        self.assertEqual(set(first) | set(second), set(weights))
        self.assertFalse(set(first) & set(second))


class BenchmarkPartPackageTests(unittest.TestCase):
    revisions = {"baseline": "a" * 40, "candidate": "b" * 40}

    def packages(self, work):
        build = work / "build"
        build.mkdir()
        plan = {"objects": ["a.obj", "b.obj", "c.obj"], "graph_sha256": "graph",
                "partitions": [["a.obj", "c.obj"], ["b.obj"]],
                "commands_sha256": "commands", "libraries": {}, "tools": {}, "recipe": {}, "sdk": {}}
        expected = parts.identity("candidate", self.revisions, {"version": "19.44"}, {"flags": "/O2"}, {"suite": "suite"})
        for name in plan["objects"]:
            (build / name).write_bytes(name.encode())
        root = work / "candidate"
        for part in parts.PARTS:
            parts.package_part(root / ("part-" + str(part)), build, plan, part, expected)
        return root, plan, expected

    def test_roundtrip_accepts_same_run_with_different_retry_attempts(self):
        with tempfile.TemporaryDirectory() as directory:
            root, plan, expected = self.packages(Path(directory))
            manifest = root / "part-2/part.json"
            data = json.loads(manifest.read_text(encoding="utf-8"))
            data["attempt"] = "2"
            manifest.write_text(json.dumps(data), encoding="utf-8")
            result = parts.read_parts(root, plan, expected)
            self.assertEqual(set(result), set(plan["objects"]))
            self.assertEqual(len(list(root.rglob("*.obj"))), len(plan["objects"]))
            self.assertFalse(list(root.rglob("*.pch")))

    def test_identity_plan_coverage_and_digest_mutations_are_rejected(self):
        mutations = {
            "role": lambda value: value["identity"].update(role="baseline"),
            "revision": lambda value: value["identity"]["revisions"].update(candidate="c" * 40),
            "compiler": lambda value: value["identity"]["compiler"].update(version="19.45"),
            "flags": lambda value: value["identity"]["settings"].update(flags="/Od"),
            "suite": lambda value: value["identity"]["inputs"].update(suite="other"),
            "run": lambda value: value["identity"].update(run_id="different"),
            "part": lambda value: value.update(part=1),
            "graph": lambda value: value["plan"].update(graph_sha256="other"),
            "split": lambda value: value["plan"]["partitions"].reverse(),
            "coverage": lambda value: value["plan"]["objects"].append("extra.obj"),
            "duplicate": lambda value: value["sha256"].update({"a.obj": "0" * 64}),
            "digest": lambda value: value["sha256"].update({"b.obj": "0" * 64}),
        }
        for name, mutate in mutations.items():
            with self.subTest(name=name), tempfile.TemporaryDirectory() as directory:
                root, plan, expected = self.packages(Path(directory))
                path = root / "part-2/part.json"
                data = json.loads(path.read_text(encoding="utf-8"))
                mutate(data)
                path.write_text(json.dumps(data), encoding="utf-8")
                with self.assertRaises(ValueError):
                    parts.read_parts(root, plan, expected)

    def test_missing_part_tampered_object_and_extra_file_are_rejected(self):
        for mutation in ("missing", "object", "extra"):
            with self.subTest(mutation=mutation), tempfile.TemporaryDirectory() as directory:
                root, plan, expected = self.packages(Path(directory))
                if mutation == "missing":
                    (root / "part-2/part.json").unlink()
                elif mutation == "object":
                    (root / "part-2/objects/b.obj").write_bytes(b"tampered")
                else:
                    (root / "part-2/commands.cmd").write_text("untrusted", encoding="utf-8")
                with self.assertRaises((ValueError, OSError)):
                    parts.read_parts(root, plan, expected)


class BenchmarkPartGateTests(unittest.TestCase):
    revisions = {"baseline": "a" * 40, "candidate": "b" * 40}

    def test_build_part_compiles_only_assigned_objects_and_packages_without_measurement(self):
        with tempfile.TemporaryDirectory() as directory:
            work = Path(directory)
            reports = work / "reports"
            reports.mkdir()
            plan = {"objects": ["a.obj", "b.obj", "c.obj"],
                    "partitions": [["a.obj", "c.obj"], ["b.obj"]]}
            with patch.object(gate, "source_worktree", side_effect=lambda repo, path, sha: path), \
                    patch.object(gate, "configure_part", return_value=({}, {}, plan, [], "")), \
                    patch.object(gate.subprocess, "run") as run, \
                    patch.object(parts, "package_part") as package:
                gate.build_part(work, work, reports, "baseline", 2, self.revisions, work / "ninja.exe", {})
            self.assertEqual(run.call_args.args[0][-1:], ["b.obj"])
            self.assertNotIn("timeout", run.call_args.kwargs)
            self.assertEqual(package.call_args.args[3], 2)

    def test_all_four_parts_are_validated_before_any_link(self):
        for invalid in (False, True):
            with self.subTest(invalid=invalid), tempfile.TemporaryDirectory() as directory:
                work = Path(directory)
                reports = work / "reports"
                reports.mkdir()
                events = []

                def validate(path, plan, expected):
                    role = path.name
                    events.append("validate-" + role)
                    if invalid and role == "candidate":
                        raise ValueError("bad candidate")
                    return {}

                def link(build, *args):
                    events.append("link-" + build.name)

                description = (work / "bench.exe", self.revisions["candidate"], {}, {})
                with patch.object(gate, "source_worktree", side_effect=lambda repo, path, sha: path), \
                        patch.object(gate, "configure_part", return_value=({}, {}, {}, [], "")), \
                        patch.object(parts, "read_parts", side_effect=validate), \
                        patch.object(parts, "link", side_effect=link), \
                        patch.object(gate.bench_capture, "describe_build", return_value=description), \
                        patch.object(gate, "package_build"):
                    if invalid:
                        with self.assertRaises(ValueError):
                            gate.link_parts(work, work, reports, work / "inputs", self.revisions, work / "ninja.exe", {})
                    else:
                        gate.link_parts(work, work, reports, work / "inputs", self.revisions, work / "ninja.exe", {})
                expected = ["validate-baseline", "validate-candidate"]
                if not invalid:
                    expected += ["link-baseline-build", "link-candidate-build"]
                self.assertEqual(events, expected)


if __name__ == "__main__":
    unittest.main()
