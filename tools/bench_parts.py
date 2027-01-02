"""Transfer complementary MSVC objects; link only through a fresh local Ninja graph."""
import hashlib
import json
import ntpath
import os
from pathlib import Path
import re
import shutil
import subprocess

import bench_compare


PARTS = (1, 2)
LINK_RULE = re.compile(r"CXX_(?:STATIC_LIBRARY|EXECUTABLE)_LINKER__[A-Za-z0-9_]+")


def canonical_path(value):
    # CMake uses backslashes and a literal "." component for TARGET_OBJECTS
    # on Windows, while Ninja's compilation database may use forward slashes.
    return ntpath.normpath(value).replace("\\", "/")


def file_sha256(path):
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def normalized(text, roots):
    """Normalize only the documented source/build/installed/gate/vcpkg working roots."""
    replacements = {}
    for name, path in roots.items():
        path = str(path.resolve())
        for value in (path, path.replace("\\", "/"), path.replace("/", "\\")):
            replacements[value] = "<" + name + ">"
            # CMake escapes drive colons and spaces in Ninja paths.
            replacements[value.replace("$", "$$").replace(":", "$:").replace(" ", "$ ")] = "<" + name + ">"
            # compdb is JSON and therefore doubles Windows path separators.
            replacements[value.replace("\\", "\\\\")] = "<" + name + ">"
    for value in sorted(replacements, key=len, reverse=True):
        text = text.replace(value, replacements[value])
    return text


def logical_lines(text):
    pending = ""
    for line in text.splitlines():
        line = pending + (line.lstrip() if pending else line)
        trailing = len(line) - len(line.rstrip("$"))
        if trailing % 2:
            pending = line[:-1]
        else:
            yield line
            pending = ""
    if pending:
        raise ValueError("Unterminated Ninja continuation")


def tokens(text):
    """Read literal CMake-generated Ninja paths, rejecting variable path expansion."""
    result, current = [], ""
    index = 0
    while index < len(text):
        char = text[index]
        if char == "$":
            index += 1
            if index == len(text) or text[index] not in "$: ":
                raise ValueError("Unsupported variable in a benchmark link path")
            current += text[index]
        elif char.isspace() or char in ":|":
            if current:
                result.append(current)
                current = ""
            if char in ":|":
                result.append(char)
        else:
            current += char
        index += 1
    if current:
        result.append(current)
    return result


def edges(text):
    result = []
    active = None
    for line in logical_lines(text):
        if line.startswith("build "):
            active = None
            # MSVC Ninja may describe a .pch as an alias of its /Yc object.
            # Ignore all other phony aliases, including regeneration targets.
            match = re.search(r"(?:\.pch: phony|: (?:CXX|RC)_[A-Za-z0-9_]+)(?: |$)", line)
            if not match:
                continue
            fields = tokens(line[6:])
            colon = fields.index(":")
            outputs = [canonical_path(value) for value in fields[:colon] if value != "|"]
            rule = fields[colon + 1]
            dependencies = fields[colon + 2:]
            # Order-only target aliases do not carry linker inputs.
            order = next((i for i in range(len(dependencies) - 1)
                          if dependencies[i:i + 2] == ["|", "|"]), len(dependencies))
            dependencies = dependencies[:order]
            active = {"outputs": outputs, "rule": rule,
                      "inputs": [canonical_path(value) for value in dependencies if value != "|"],
                      "line": line.split(" || ", 1)[0], "variables": []}
            result.append(active)
        elif line.startswith("  ") and active is not None:
            active["variables"].append(line)
        elif line and not line.startswith("#"):
            active = None
    return result


def relative_input(value):
    if ".." in value.replace("\\", "/").split("/"):
        raise ValueError("Expected a relative benchmark object path")
    path = Path(canonical_path(value))
    if path.is_absolute() or path.drive or ntpath.isabs(value) or ntpath.splitdrive(value)[0] or not path.parts:
        raise ValueError("Expected a relative benchmark object path")
    if path.suffix.lower() not in (".obj", ".res"):
        raise ValueError("Unsupported benchmark object format")
    return path.as_posix()


def input_path(build, value):
    path = Path(canonical_path(value))
    return path if path.is_absolute() else build / path


def source_count(build, edge):
    """Count original translation units, rather than generated unity objects."""
    sources = [path for path in edge["inputs"]
               if Path(path).suffix.lower() in (".c", ".cc", ".cpp", ".cxx")]
    if len(sources) != 1:
        return 1
    source = input_path(build, sources[0])
    if source.parent.name != "Unity" or not source.name.startswith("unity_"):
        return 1
    count = len(re.findall(r'^#include "[^"\r\n]+"', source.read_text(encoding="utf-8-sig"), re.MULTILINE))
    if not count:
        raise ValueError("A benchmark unity source must include its original sources")
    return count


def partition_objects(objects, producers, source_counts=None):
    """Keep /Yc and all its /Yu users on one runner, even across CMake targets."""
    groups = {}
    pch_owners = set()
    for name in sorted(objects):
        headers = [path for path in producers[name]["inputs"] if path.lower().endswith(".pch")]
        owner = name
        if headers:
            if len(headers) != 1 or headers[0] not in producers:
                raise ValueError("Missing or ambiguous benchmark PCH producer")
            edge = producers[headers[0]]
            # CMake emits either a phony alias or an implicit second output.
            candidates = edge["inputs"] if edge["rule"] == "phony" else edge["outputs"]
            anchors = [path for path in candidates if path in objects and path.lower().endswith(".obj")]
            if len(anchors) != 1 or not producers[anchors[0]]["rule"].startswith("CXX_COMPILER__"):
                raise ValueError("Expected one linked compiler object for the benchmark PCH")
            owner = anchors[0]
            pch_owners.add(owner)
            if any(path.lower().endswith(".pch") for path in producers[owner]["inputs"]):
                raise ValueError("A benchmark PCH creator cannot consume another PCH")
        groups.setdefault(owner, []).append(name)

    source_counts = source_counts or {name: 1 for name in objects}
    weight = lambda items: sum(source_counts[name] for name in items)
    ordered = sorted(groups.values(), key=lambda items: (-weight(items), items[0]))
    # Seed opposite runners with the two largest heavy PCH groups before
    # placing model, main-library and benchmark work around them.
    heavy = [group for group in ordered if any(name in pch_owners and re.search(
        r"(?:^|/)CMakeFiles/patriarch_sim_(?:runtime|events|ai|decisions|army)\.dir/", name)
        for name in group)]
    shards = [[] for _ in PARTS]
    for shard, group in zip(shards, heavy[:2]):
        shard.extend(group)
    for group in ordered:
        if group not in heavy[:2]:
            min(shards, key=weight).extend(group)
    if not all(shards):
        raise ValueError("The benchmark requires independent compilation groups")
    return [sorted(shard) for shard in shards]


def make_plan(build, ninja, roots):
    """Use CMake link edges and Ninja's expanded commands as independent evidence."""
    graph_text = (build / "build.ninja").read_text(encoding="utf-8-sig")
    rules_text = (build / "CMakeFiles/rules.ninja").read_text(encoding="utf-8-sig")
    graph = edges(graph_text)
    producers = {}
    for edge in graph:
        for output in edge["outputs"]:
            if output in producers:
                raise ValueError("Duplicate generated Ninja output")
            producers[output] = edge
    executable = "bench/bench.exe"
    if executable not in producers:
        raise ValueError("Expected the MSVC Ninja benchmark executable")
    selected, objects, imported = [], set(), set()
    visiting = set()

    def visit(output):
        if output in visiting:
            raise ValueError("Cyclic benchmark link graph")
        edge = producers[output]
        if edge in selected:
            return
        if not LINK_RULE.fullmatch(edge["rule"]) or len(edge["outputs"]) != 1:
            raise ValueError("Unsupported benchmark archive/link rule")
        visiting.add(output)
        for value in edge["inputs"]:
            suffix = Path(value).suffix.lower()
            if suffix in (".obj", ".res"):
                name = relative_input(value)
                if name not in producers or not producers[name]["rule"].startswith(("CXX_COMPILER__", "RC_COMPILER__")):
                    raise ValueError("Benchmark object has no supported compiler edge")
                objects.add(name)
            elif value in producers:
                visit(value)
            elif suffix == ".lib" and input_path(build, value).is_file():
                imported.add(value)
            else:
                raise ValueError("Unsupported or missing benchmark linker input")
        visiting.remove(output)
        selected.append(edge)

    visit(executable)
    if len(objects) < 2:
        raise ValueError("The benchmark must have two nonempty complementary parts")
    commands = json.loads(subprocess.check_output(
        [str(ninja), "-C", str(build), "-t", "compdb", "-x"], text=True, encoding="utf-8"))
    native = {canonical_path(item["output"]): item["command"] for item in commands}
    compile_commands = {}
    for name in sorted(objects):
        # A PCH creation edge may list its .obj as an implicit second output.
        output = producers[name]["outputs"][0]
        if output not in native or not native[output]:
            raise ValueError("Ninja did not confirm the benchmark compiler command")
        compile_commands[name] = native[output]
    # Hash file-backed imported libraries, including SDK libraries resolved via
    # LIB. Their names appear in LINK_LIBRARIES, outside Ninja's explicit inputs.
    libraries = {normalized(str(input_path(build, value).resolve()), roots):
                 file_sha256(input_path(build, value)) for value in imported}
    for edge in selected:
        for line in edge["variables"]:
            if not line.startswith("  LINK_LIBRARIES = "):
                continue
            for value in re.findall(r'"([^"\r\n]+\.lib)"|([^\s"]+\.lib)', line):
                name = canonical_path(next(item for item in value if item))
                if name in producers or name in imported:
                    continue
                path = input_path(build, name)
                if not path.is_file() and Path(name).name == name:
                    path = next((Path(directory) / name for directory in os.environ.get("LIB", "").split(os.pathsep)
                                 if directory and (Path(directory) / name).is_file()), path)
                if not path.is_file():
                    raise ValueError("Cannot identify a benchmark linker library")
                libraries[normalized(str(path.resolve()), roots)] = file_sha256(path)
    tools = {}
    for name in ("cl.exe", "link.exe", "lib.exe", "rc.exe", "mt.exe"):
        path = shutil.which(name)
        if path is None:
            raise ValueError("Missing MSVC/SDK tool: " + name)
        tools[name] = file_sha256(Path(path))
    tools["ninja.exe"] = file_sha256(ninja)
    recipe = {name: file_sha256(roots["gate"] / name) for name in (
        "tools/bench_gate.py", "tools/bench_parts.py", "CMakePresets.json",
        "cmake/SimulationPch.cmake", "cmake/BenchmarkGroups.cmake")}
    source_counts = {name: source_count(build, producers[name]) for name in sorted(objects)}
    public = {
        "objects": sorted(objects), "partitions": partition_objects(objects, producers, source_counts),
        "source_counts": source_counts,
        "graph_sha256": hashlib.sha256(normalized(graph_text + "\n" + rules_text, roots).encode()).hexdigest(),
        "commands_sha256": hashlib.sha256(normalized(json.dumps(compile_commands, sort_keys=True), roots).encode()).hexdigest(),
        "libraries": libraries, "tools": tools, "recipe": recipe,
        "sdk": {key: os.environ.get(key, "") for key in ("VCToolsVersion", "WindowsSDKVersion")},
    }
    return public, selected, rules_text


def assigned(plan, part):
    if type(part) is not int or part not in PARTS:
        raise ValueError("Expected benchmark part 1 or 2")
    return plan["partitions"][part - 1]


def identity(role, revisions, compiler, settings, inputs):
    return {"role": role, "revisions": revisions, "source_sha": revisions[role],
            "compiler": compiler, "settings": settings, "inputs": inputs,
            "run_id": os.environ.get("GITHUB_RUN_ID", "local")}


def package_part(directory, build, plan, part, expected):
    directory.mkdir(parents=True, exist_ok=False)
    digests = {}
    for name in assigned(plan, part):
        source = build / name
        if not source.is_file() or source.is_symlink():
            raise ValueError("Missing benchmark object for the selected part")
        output = directory / "objects" / name
        output.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, output)
        digests[name] = file_sha256(output)
    bench_compare.write_json_atomic(directory / "part.json", {
        "schema": 1, "part": part, "parts": len(PARTS), "identity": expected,
        "attempt": os.environ.get("GITHUB_RUN_ATTEMPT", "local"),
        "plan": plan, "sha256": digests,
    })


def read_parts(directory, plan, expected):
    """Validate complete, disjoint coverage and all bytes before restoring any object."""
    result = {}
    if (not directory.is_dir() or directory.is_symlink()
            or {item.name for item in directory.iterdir()} != {"part-1", "part-2"}):
        raise ValueError("Expected exactly the two complementary benchmark parts")
    for part in PARTS:
        root = directory / ("part-" + str(part))
        if not root.is_dir() or root.is_symlink():
            raise ValueError("Missing benchmark part")
        entries = list(root.rglob("*"))
        names = assigned(plan, part)
        expected_files = {"part.json", *("objects/" + name for name in names)}
        if (any(item.is_symlink() for item in entries)
                or {item.relative_to(root).as_posix() for item in entries if item.is_file()} != expected_files):
            raise ValueError("Unexpected benchmark part contents")
        manifest = bench_compare.read_json(root / "part.json")
        if (not isinstance(manifest, dict) or manifest.get("schema") != 1
                or type(manifest.get("part")) is not int or manifest["part"] != part
                or manifest.get("parts") != len(PARTS) or manifest.get("identity") != expected
                or manifest.get("plan") != plan or not isinstance(manifest.get("sha256"), dict)
                or set(manifest["sha256"]) != set(names)):
            raise ValueError("Benchmark part identity, compiler, inputs or coverage differ")
        for name in names:
            path = root / "objects" / name
            if manifest["sha256"][name] != file_sha256(path):
                raise ValueError("Benchmark object digest differs")
            result[name] = path
    if set(result) != set(plan["objects"]):
        raise ValueError("Benchmark parts do not cover the link graph")
    return result


def link(build, ninja, plan, selected, rules_text, objects, log):
    if set(objects) != set(plan["objects"]):
        raise ValueError("Incomplete benchmark object coverage")
    for name, source in objects.items():
        output = build / relative_input(name)
        output.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, output)
    # Commands come exclusively from this runner's fresh CMake configuration.
    # No compiler edges, artifact commands, PCH files or regeneration rules are
    # present; only the authoritative archive/link dependency closure can run.
    rules = build / "benchmark-link-rules.ninja"
    rules.write_text(rules_text, encoding="utf-8")
    script = ["ninja_required_version = 1.10", "include benchmark-link-rules.ninja", ""]
    for edge in selected:
        if not LINK_RULE.fullmatch(edge["rule"]):
            raise ValueError("The final benchmark phase accepts only archive/link rules")
        script.extend([edge["line"], *edge["variables"], ""])
    script.append("default bench/bench.exe")
    (build / "benchmark-link.ninja").write_text("\n".join(script) + "\n", encoding="utf-8")
    subprocess.run([str(ninja), "-C", str(build), "-f", "benchmark-link.ninja", "bench/bench.exe"],
                   stdout=log, stderr=subprocess.STDOUT, check=True)
