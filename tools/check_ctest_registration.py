#!/usr/bin/env python3
"""Fail if CTest's per-case doctest registration drops or misfilters tests."""

from __future__ import annotations

import argparse
from collections import Counter, defaultdict
import json
from pathlib import Path
import subprocess
import sys
import xml.etree.ElementTree as ET


def expected_cases(listing: bytes) -> Counter[tuple[str, tuple[str, ...]]]:
    root = ET.fromstring(listing)
    cases = Counter()
    for case in root.findall("TestCase"):
        if case.get("skipped") != "true":
            name = case.attrib["name"]
            cases[(name, ("--test-case=" + name.replace(",", r"\,"),))] += 1
    if root.tag != "doctest" or not cases:
        raise ValueError("doctest did not list any runnable cases")
    return cases


def registered_cases(listing: bytes, executable: Path) -> Counter[tuple[str, tuple[str, ...]]]:
    cases = Counter()
    other_executables = defaultdict(set)
    for test in json.loads(listing)["tests"]:
        command = test.get("command", [])
        if not command:
            continue
        filters = tuple(arg for arg in command[1:] if arg.startswith("--test-case="))
        if not filters:  # an aggregate/manual invocation is not a discovered case
            continue
        if any(prop["name"] == "DISABLED" and prop["value"] for prop in test.get("properties", [])):
            continue
        name = test["name"]
        test_executable = Path(command[0]).resolve()
        if test_executable == executable:
            cases[(name, filters)] += 1
        else:
            other_executables[name].add(test_executable)

    collisions = {name for name, _ in cases}.intersection(other_executables)
    if collisions:
        name = min(collisions)
        others = ", ".join(str(path) for path in sorted(other_executables[name]))
        raise ValueError(f"{name!r} is discovered by both {executable} and {others}")
    return cases


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ctest", type=Path, required=True)
    parser.add_argument("--build-dir", type=Path, required=True)
    parser.add_argument("--config", default="")
    parser.add_argument("--executable", type=Path, required=True)
    args = parser.parse_args()
    exe = args.executable.resolve()
    ctest = [args.ctest, "--test-dir", args.build_dir, "--show-only=json-v1"]
    if args.config:
        ctest.extend(("-C", args.config))

    try:
        # XML keeps literal punctuation and lists only runnable cases (same defaults as discovery).
        expected = expected_cases(subprocess.check_output([exe, "--list-test-cases", "--reporters=xml"]))
        actual = registered_cases(subprocess.check_output(ctest), exe)
    except (OSError, subprocess.CalledProcessError, ValueError, KeyError, ET.ParseError) as error:
        print(f"Could not verify CTest discovery: {error}", file=sys.stderr)
        return 1

    if actual != expected:
        # Report the full names and filters, not only the counts: a split can increase CTest's total.
        for label, delta in (("Missing", expected - actual), ("Unexpected", actual - expected)):
            for (name, filters), count in sorted(delta.items()):
                print(f"{label} ({count}): {name!r} with {filters!r}", file=sys.stderr)
        print("CTest registration does not match doctest. Check test-name punctuation.", file=sys.stderr)
        return 1

    print(f"CTest matches all {sum(expected.values())} runnable doctest cases.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
