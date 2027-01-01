"""Build committed benchmark inputs and compare both sequentially on one Windows runner.

The stored reference supplies a source revision, never timings from another machine.
Only a regression verdict triggers a second paired measurement.
"""
import argparse
import html
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

import bench_capture
import bench_compare
import bench_parts
from bench_parts import file_sha256


ROOT = Path(__file__).resolve().parents[1]
_PRESETS = json.loads((ROOT / "CMakePresets.json").read_text(encoding="utf-8"))
BASE = next(p for p in _PRESETS["configurePresets"] if p["name"] == "base")
ROLES = ("baseline", "candidate")
LOCAL_BUILD_TIMEOUT = 1800

# Both checkouts use the same recipe, including older references without these defaults.
BENCH_OPTIONS = {
    "PATRIARCH_BENCH_GATE_PCH": "ON", "VCPKG_MANIFEST_NO_DEFAULT_FEATURES": "ON",
    "PATRIARCH_BUILD_ENGINE": "OFF", "PATRIARCH_BUILD_TESTS": "OFF",
    "PATRIARCH_BUILD_TOOLS": "OFF", "PATRIARCH_BUILD_BENCHMARKS": "ON",
    "PATRIARCH_SANITIZE_ADDRESS": "OFF", "PATRIARCH_ENABLE_TRACY": "OFF",
}
NINJA_SETTINGS = {"CMAKE_GENERATOR": "Ninja", "CMAKE_BUILD_TYPE": "Release",
                  **BASE["cacheVariables"], **BENCH_OPTIONS}
FLAG_KEYS = ("CMAKE_CXX_FLAGS", "CMAKE_CXX_FLAGS_RELEASE",
             "CMAKE_EXE_LINKER_FLAGS", "CMAKE_EXE_LINKER_FLAGS_RELEASE")


def git(repo, *args):
    return subprocess.check_output(["git", "-C", str(repo), *args], text=True).strip()


def exact_revision(repo, value):
    if not re.fullmatch(r"[0-9a-fA-F]{40}", value):
        raise ValueError("A full 40-character commit SHA is required")
    resolved = git(repo, "rev-parse", "--verify", value + "^{commit}")
    if resolved.lower() != value.lower():
        raise ValueError("Commit could not be resolved exactly")
    return resolved


def source_worktree(repo, destination, revision):
    if destination.exists():
        if Path(git(destination, "rev-parse", "--show-toplevel")).resolve() != destination.resolve():
            raise ValueError("Expected the exact worktree root, not a subdirectory of another checkout")
        if git(destination, "rev-parse", "HEAD") != revision:
            raise ValueError("Work directory contains another revision; choose a fresh --work-dir")
        if git(destination, "status", "--porcelain", "--untracked-files=no"):
            raise ValueError("Source worktree has tracked modifications")
    else:
        subprocess.run(["git", "-C", str(repo), "worktree", "add", "--detach", str(destination), revision],
                       check=True)
    return destination


def windows_generator(ninja):
    if ninja is None:
        return ["--preset", "win-msvc"]
    # The VS preset also sets -A x64, which Ninja cannot accept. Use the same
    # toolchain and cache defaults for both commits in an x64 developer shell.
    toolchain = BASE["toolchainFile"].replace("$env{VCPKG_ROOT}", Path(os.environ["VCPKG_ROOT"]).as_posix())
    return ["-G", "Ninja", "-DCMAKE_MAKE_PROGRAM:FILEPATH=" + ninja.as_posix(),
            "-DCMAKE_CXX_COMPILER=cl.exe", "-DCMAKE_BUILD_TYPE=Release",
            "-DCMAKE_TOOLCHAIN_FILE:FILEPATH=" + toolchain,
            *[f"-D{key}={value}" for key, value in BASE["cacheVariables"].items()]]


def configure_command(source, build_dir, installed_dir, ninja):
    # Both builds use the gate's recipe. The headers and generated PCH files stay
    # local to the corresponding revision and never enter the other build.
    hook = ROOT / "cmake" / "SimulationPch.cmake"
    return ["cmake", *windows_generator(ninja), "-S", str(source), "-B", str(build_dir),
                 "-DCMAKE_PROJECT_patriarch_INCLUDE:FILEPATH=" + hook.as_posix(),
                 *[f"-D{key}={value}" for key, value in BENCH_OPTIONS.items()],
            "-DVCPKG_INSTALLED_DIR=" + str(installed_dir)]


def build(source, build_dir, installed_dir, log, *, ninja=None, timeout=LOCAL_BUILD_TIMEOUT):
    configure = configure_command(source, build_dir, installed_dir, ninja)
    # Ninja schedules individual translation units across targets. MSBuild's
    # project limit and node-reuse switch apply only to the preset generator.
    compile_command = ["cmake", "--build", str(build_dir), "--config", "Release", "--target", "bench"]
    if ninja is None:
        compile_command.extend(["--parallel", "2", "--", "/nr:false"])
    with log.open("w", encoding="utf-8") as output:
        subprocess.run(configure, cwd=source, stdout=output, stderr=subprocess.STDOUT,
                       check=True, timeout=timeout)
        subprocess.run(compile_command, cwd=source, stdout=output, stderr=subprocess.STDOUT,
                       check=True, timeout=timeout)


def validate_profile(compiler, settings):
    if (not isinstance(compiler, dict) or compiler.get("id") != "MSVC"
            or compiler.get("architecture_id") != "x64"
            or not isinstance(compiler.get("version"), str)
            or not re.fullmatch(r"[0-9]+(?:\.[0-9]+)+", compiler["version"])):
        raise ValueError("Expected an MSVC x64 compiler with a version")
    if (not isinstance(settings, dict)
            or any(settings.get(k) != v for k, v in NINJA_SETTINGS.items())
            or any(not isinstance(settings.get(k), str) for k in FLAG_KEYS)):
        raise ValueError("Unexpected benchmark build settings")
    flags = settings["CMAKE_CXX_FLAGS_RELEASE"].split()
    if not {"/O2", "/DNDEBUG"}.issubset(flags) or any("sanitize" in settings[k].lower() for k in FLAG_KEYS):
        raise ValueError("Expected an optimized Release benchmark without sanitizers")


def configure_part(source, build_dir, installed, ninja, log):
    subprocess.run(configure_command(source, build_dir, installed, ninja), cwd=source,
                   stdout=log, stderr=subprocess.STDOUT, check=True)
    cache = bench_capture.read_cache(build_dir)
    compiler = bench_capture.compiler_profile(build_dir, cache)
    settings = {key: cache.get(key) for key in (*NINJA_SETTINGS, *FLAG_KEYS)}
    validate_profile(compiler, settings)
    roots = {"source": source, "build": build_dir, "installed": installed,
             "gate": ROOT, "vcpkg": Path(os.environ["VCPKG_ROOT"])}
    plan, edges, rules = bench_parts.make_plan(build_dir, ninja, roots)
    return compiler, settings, plan, edges, rules


def build_part(repo, work, reports, role, part, revisions, ninja, inputs):
    source = source_worktree(repo, work / (role + "-source"), revisions[role])
    build_dir = work / (role + "-build")
    with (reports / (role + "-part-" + str(part) + ".log")).open("w", encoding="utf-8") as log:
        compiler, settings, plan, _, _ = configure_part(
            source, build_dir, work / "vcpkg_installed", ninja, log)
        targets = bench_parts.assigned(plan, part)
        # Ninja follows each selected object's own PCH dependency. PCH files
        # remain local and are deliberately absent from the transferred parts.
        subprocess.run(["cmake", "--build", str(build_dir), "--target", *targets], cwd=source,
                       stdout=log, stderr=subprocess.STDOUT, check=True)
    bench_parts.package_part(work / "package", build_dir, plan, part,
                             bench_parts.identity(role, revisions, compiler, settings, inputs))


def link_parts(repo, work, reports, directory, revisions, ninja, inputs):
    validated = {}
    profile = None
    # Validate all four parts before importing objects or executing any link.
    for role in ROLES:
        source = source_worktree(repo, work / (role + "-source"), revisions[role])
        build_dir = work / (role + "-build")
        with (reports / (role + "-link.log")).open("w", encoding="utf-8") as log:
            compiler, settings, plan, edges, rules = configure_part(
                source, build_dir, work / "vcpkg_installed", ninja, log)
        if profile is not None and profile != (compiler, settings):
            raise ValueError("Compiler versions or build settings differ between benchmarks")
        profile = compiler, settings
        objects = bench_parts.read_parts(directory / role, plan,
                                         bench_parts.identity(role, revisions, compiler, settings, inputs))
        validated[role] = source, build_dir, plan, edges, rules, objects
    prepared = {}
    for role, (source, build_dir, plan, edges, rules, objects) in validated.items():
        with (reports / (role + "-link.log")).open("a", encoding="utf-8") as log:
            bench_parts.link(build_dir, ninja, plan, edges, rules, objects, log)
        description = bench_capture.describe_build(source, build_dir)
        package_build(work / "linked" / role, role, revisions, description)
        prepared[role] = description[:3]
    return prepared


def package_build(directory, role, revisions, description):
    """Export only the executable and path-independent metadata from a clean build."""
    executable, source_sha, compiler, cache = description
    if role not in ROLES or source_sha != revisions[role]:
        raise ValueError("Build source does not match the requested revision")
    settings = {key: cache.get(key) for key in (*NINJA_SETTINGS, *FLAG_KEYS)}
    validate_profile(compiler, settings)
    directory.mkdir(parents=True, exist_ok=False)
    output = directory / "bench.exe"
    shutil.copyfile(executable, output)
    bench_compare.write_json_atomic(directory / "build.json", {
        "schema": 1, "role": role, "revisions": revisions, "source_sha": source_sha,
        "compiler": compiler, "settings": settings, "sha256": file_sha256(output),
    })


def read_packages(root, revisions):
    """Validate both artifacts against the checked-out event before starting either binary."""
    prepared = {}
    profile = None
    for role in ROLES:
        directory = root / role
        if (not directory.is_dir() or directory.is_symlink()
                or {p.name for p in directory.iterdir()} != {"build.json", "bench.exe"}
                or any(p.is_symlink() or not p.is_file() for p in directory.iterdir())):
            raise ValueError("Expected only a build manifest and executable for " + role)
        manifest = bench_compare.read_json(directory / "build.json")
        executable = directory / "bench.exe"
        if (not isinstance(manifest, dict) or manifest.get("schema") != 1
                or manifest.get("role") != role or manifest.get("revisions") != revisions
                or manifest.get("source_sha") != revisions[role]
                or manifest.get("sha256") != file_sha256(executable)):
            raise ValueError("Incorrect revision, role or executable digest for " + role)
        compiler, settings = manifest.get("compiler"), manifest.get("settings")
        validate_profile(compiler, settings)
        if profile is not None and profile != (compiler, settings):
            raise ValueError("Compiler versions or build settings differ between benchmarks")
        profile = compiler, settings
        prepared[role] = executable, revisions[role], compiler
    return prepared


def compare_with_retry(measure_and_compare):
    """Run the paired measurement; on a regression verdict re-measure both sides once.

    The gate fails only if the regression repeats (owner decision on #618, option 2b): a noisy first
    sample on a shared runner no longer fails the job. The 10 % threshold is unchanged. The second
    report replaces the first, so the artifact reflects the verdict that decided the outcome."""
    report = measure_and_compare(0)
    if report["status"] == "regression":
        print("Regression on the first measurement; re-measuring both sides once.", flush=True)
        retry = measure_and_compare(1)
        if retry["status"] != "regression":
            retry.setdefault("warnings", []).append(
                "The first measurement showed a regression that did not repeat; the retry result is reported.")
        report = retry
    return report


def record_summary(report):
    destination = os.environ.get("GITHUB_STEP_SUMMARY")
    if not destination:
        return
    lines = ["## Performance: " + report["status"], "",
             "Baseline: `" + str(report.get("baseline_sha", "unknown")) + "`  ",
             "Candidate: `" + str(report.get("candidate_sha", "unknown")) + "`", "",
             "| Benchmark | Change | Status |", "|---|---:|---|"]
    for row in report.get("benchmarks", []):
        change = row.get("change_fraction")
        value = "—" if change is None else "{:+.2f}%".format(change * 100)
        # Names are controlled suite values; remove Markdown table separators before presentation.
        name = str(row["name"]).replace("|", "\\|").replace("\n", " ")
        lines.append("| " + name + " | " + value + " | " + row["status"] + " |")
    for error in report.get("errors", []):
        lines.extend(["", str(error)])
    warnings = report.get("warnings", [])
    if warnings:
        # Keep warning text literal inside the Markdown summary.
        lines.extend(["", "### Warnings", "", "<ul>"])
        for warning in warnings:
            message = html.escape(" ".join(warning.splitlines()))
            lines.append("<li>" + message + "</li>")
        lines.append("</ul>")
    lines.extend(["", "Полный HTML/SVG и исходные JSON доступны в артефакте performance-report."])
    with open(destination, "a", encoding="utf-8") as output:
        output.write("\n".join(lines) + "\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--repo", type=Path, default=Path(__file__).resolve().parents[1])
    parser.add_argument("--ninja", type=Path, help="Ninja executable for an MSVC x64 developer shell")
    phase = parser.add_mutually_exclusive_group()
    phase.add_argument("--build-only", choices=ROLES, help="Build one input for the paired CI comparison")
    phase.add_argument("--compare-packages", type=Path, help="Directory holding the two CI build artifacts")
    phase.add_argument("--build-part", choices=ROLES, help="Build one complementary half of a benchmark")
    phase.add_argument("--compare-parts", type=Path, help="Validate and link both halves of both revisions")
    parser.add_argument("--part", type=int, choices=bench_parts.PARTS)
    parser.add_argument("--suite", type=Path, required=True)
    parser.add_argument("--reference", type=Path)
    parser.add_argument("--baseline-sha")
    parser.add_argument("--candidate-sha")
    parser.add_argument("--work-dir", type=Path, required=True)
    args = parser.parse_args()
    repo, work = args.repo.resolve(), args.work_dir.resolve()
    reports = work / "reports"
    reports.mkdir(parents=True, exist_ok=True)
    report = None
    try:
        if sys.platform != "win32":
            raise ValueError("The paired build runner uses the project's Windows/MSVC preset")
        suite_path = args.suite.resolve()
        suite = bench_compare.validate_suite(bench_compare.read_json(suite_path))
        candidate = exact_revision(repo, args.candidate_sha or git(repo, "rev-parse", "HEAD"))
        reference_sha = None
        if args.reference:
            frozen = bench_compare.freeze_measurement(bench_compare.read_json(args.reference.resolve()), suite)
            reference_sha = exact_revision(repo, frozen["source_sha"])
            # Check this even on PR runs, so an invalid reference update cannot pass then break nightly.
            subprocess.run(["git", "-C", str(repo), "merge-base", "--is-ancestor", reference_sha, "origin/main"],
                           check=True)
        if args.baseline_sha:
            baseline = exact_revision(repo, args.baseline_sha)
        else:
            if reference_sha is None:
                raise ValueError("Provide --baseline-sha or the reviewed --reference file")
            baseline = reference_sha
        subprocess.run(["git", "-C", str(repo), "merge-base", "--is-ancestor", baseline, candidate], check=True)
        revisions = {"baseline": baseline, "candidate": candidate}
        if (args.build_part or args.compare_parts) and args.ninja is None:
            raise ValueError("The split benchmark requires the MSVC Ninja toolchain")
        if bool(args.build_part) != (args.part is not None):
            raise ValueError("Use --part only together with --build-part")
        inputs = {"suite": file_sha256(suite_path)} if args.build_part or args.compare_parts else {}
        if inputs and args.reference:
            inputs["reference"] = file_sha256(args.reference.resolve())
        if args.build_part:
            build_part(repo, work, reports, args.build_part, args.part, revisions, args.ninja.resolve(), inputs)
            return 0
        if args.compare_parts:
            prepared = link_parts(repo, work, reports, args.compare_parts.resolve(), revisions,
                                  args.ninja.resolve(), inputs)
        elif args.compare_packages:
            prepared = read_packages(args.compare_packages.resolve(), revisions)
        else:
            if args.build_only and args.ninja is None:
                raise ValueError("--build-only requires the MSVC Ninja toolchain")
            prepared = {}
            for label in ((args.build_only,) if args.build_only else ROLES):
                revision = revisions[label]
                source = source_worktree(repo, work / (label + "-source"), revision)
                build_dir = work / (label + "-build")
                print("Building", label, revision, flush=True)
                # Split workers use their job's 55 minute deadline, including setup and upload.
                build(source, build_dir, work / "vcpkg_installed", reports / (label + "-build.log"),
                      ninja=args.ninja, timeout=None if args.build_only else LOCAL_BUILD_TIMEOUT)
                description = bench_capture.describe_build(source, build_dir)
                if args.build_only:
                    package_build(work / "package", label, revisions, description)
                    return 0
                prepared[label] = description[:3]

        def measure_and_compare(attempt):
            suffix = "" if attempt == 0 else ".retry"
            for label in ROLES:
                print("Measuring", label + (" (retry)" if attempt else ""), flush=True)
                bench_capture.capture_prepared(*prepared[label], suite_path, reports / (label + suffix + ".json"))
            return bench_compare.compare_measurements(
                bench_compare.read_json(reports / ("baseline" + suffix + ".json")),
                bench_compare.read_json(reports / ("candidate" + suffix + ".json")), suite)
        report = compare_with_retry(measure_and_compare)
    except (ValueError, KeyError, OSError, subprocess.SubprocessError) as error:
        # Do not put local command lines/user paths in a public report. Logs remain separate.
        print("bench_gate:", error, file=sys.stderr)
        report = {"schema": 1, "status": "invalid", "exit_code": 2,
                  "benchmarks": [], "warnings": [],
                  "errors": ["Build/capture/input validation failed; see the build/capture log."]}
    bench_compare.write_json_atomic(reports / "report.json", report)
    if "profile" in report:
        (reports / "report.html").write_text(bench_compare.render_html(report), encoding="utf-8")
    else:
        (reports / "report.html").write_text("<!doctype html><meta charset=utf-8><title>Performance invalid</title>"
            "<h1>Недостаточно данных для сравнения</h1><p>" +
            html.escape(report["errors"][0]) + "</p>", encoding="utf-8")
    record_summary(report)
    print("Performance:", report["status"], flush=True)
    return report["exit_code"]


if __name__ == "__main__":
    sys.exit(main())
