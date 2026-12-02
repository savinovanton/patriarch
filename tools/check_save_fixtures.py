#!/usr/bin/env python3
"""Require new predecessor save fixtures in PRs that bump World::kStateSchema."""

from __future__ import annotations

import argparse
import os
from pathlib import Path
import re
import subprocess


WORLD_HEADER = "src/sim/include/pat/sim/world.hpp"
FIXTURES_DIR = "tests/data/saves"
STATE_SCHEMA = re.compile(rb"\bstatic\s+constexpr\s+std::uint32_t\s+kStateSchema\s*=\s*([1-9][0-9]*)\s*;")
FIXTURE_PATH = re.compile(rf"{FIXTURES_DIR}/([1-9][0-9]*)/[^/]+\.psv")


def git(root: Path, *args: str) -> bytes:
    return subprocess.check_output(["git", *args], cwd=root)


def state_schema(root: Path, commit: str) -> int:
    header = git(root, "show", f"{commit}:{WORLD_HEADER}")
    matches = STATE_SCHEMA.findall(header)
    if len(matches) != 1:
        raise ValueError(f"cannot find a unique kStateSchema in {commit}:{WORLD_HEADER}")
    return int(matches[0])


def check(root: Path, base: str, head: str) -> list[int]:
    base = git(root, "rev-parse", "--verify", "--end-of-options", f"{base}^{{commit}}").decode().strip()
    head = git(root, "rev-parse", "--verify", "--end-of-options", f"{head}^{{commit}}").decode().strip()
    old_schema = state_schema(root, base)
    new_schema = state_schema(root, head)
    if new_schema <= old_schema:
        return []

    additions = git(root, "diff", "--name-only", "--diff-filter=A", "--find-renames=100%", "-z",
                    base, head, "--", FIXTURES_DIR)
    added_schemas = set()
    for path in os.fsdecode(additions).split("\0"):
        match = FIXTURE_PATH.fullmatch(path)
        if match:
            added_schemas.add(int(match[1]))
    return [schema for schema in range(old_schema, new_schema) if schema not in added_schemas]


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--base", default="origin/main", help="PR base commit (default: origin/main)")
    parser.add_argument("--head", default="HEAD", help="commit under test (default: HEAD)")
    args = parser.parse_args()
    root = Path(__file__).resolve().parent.parent
    try:
        missing = check(root, args.base, args.head)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"check_save_fixtures: {error}\n")

    for schema in missing:
        print(f"World::kStateSchema increased without a new fixture in {FIXTURES_DIR}/{schema}/. "
              "Build the predecessor and run tools/make_save_fixture (docs/dev/save-format.md §7.4).")
    return 1 if missing else 0


if __name__ == "__main__":
    raise SystemExit(main())
