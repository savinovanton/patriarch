#!/usr/bin/env python3
"""Provenance of a map against the data-source manifest (Geo-16, ADR-0007 sections 3.6 and 6).

`mapgen --info FILE.pmd --provenance-json OUT.json` writes the PROV chunk of a map file (or the corrections
container of kind 3) as JSON (src/mapdata/provenance_json.hpp). This tool checks that JSON offline, without
a network or GDAL:

    check PROVENANCE.json [--manifest M] [--recipe R] [--ready]
    check MAP.pmd --mapgen PATH/TO/mapgen [...]        (runs mapgen first)

What is checked:
    * every source id of PROV (and of every correction of a corrections container) is in the manifest, and is
      neither `rejected` nor `blocked-on-owner`; the version equals the manifest's version or version_date;
      every file is one the manifest lists for that source, and its SHA-256 equals the manifest's when both are
      known;
    * every correction id (PROV `corrections`, fixes of a corrections container) is a fix of the recipe
      data/history/1703/physical_fixes.json, the catalog of the corrections; reference keys of a fix are keys
      of the container's references;
    * with --ready (a map that ships): there must be a PROV; every source must be `ready`, with a version and
      with a SHA-256 for every file, in the map and in the manifest. Without it a source that is only
      `unverified` is a warning (a trial run, as `--allow-unverified` of stage 1).
Exit codes: 0 fine (warnings are printed), 1 problems, 2 the input cannot be read.
"""

from __future__ import annotations

import argparse
import json
import subprocess
import sys
from pathlib import Path
from typing import Mapping

_HERE = Path(__file__).resolve().parent
if str(_HERE) not in sys.path:
    sys.path.insert(0, str(_HERE))

import geo_manifest  # noqa: E402
import history  # noqa: E402

REPO_ROOT = geo_manifest.REPO_ROOT
RECIPE_PATH = REPO_ROOT / "data" / "history" / "1703" / "physical_fixes.json"
FORMAT = "patriarch-map-provenance"
FORBIDDEN_STATUSES = {"rejected", "blocked-on-owner"}


class ProvenanceError(Exception):
    pass


def _index(manifest: object) -> dict[str, dict]:
    entries = manifest.get("sources", []) if isinstance(manifest, dict) else []
    return {e["id"]: e for e in entries if isinstance(e, dict) and isinstance(e.get("id"), str)}


def _check_source_use(source_id: str, where: str, index: Mapping[str, dict], ready: bool, errors: list[str], warnings: list[str]) -> dict | None:
    entry = index.get(source_id)
    if entry is None:
        errors.append(f"{where}: source '{source_id}' is not in the manifest")
        return None
    status = entry.get("status")
    if status in FORBIDDEN_STATUSES:
        errors.append(f"{where}: source '{source_id}' is {status}: it may not be used")
    elif status != "ready":
        (errors if ready else warnings).append(f"{where}: source '{source_id}' is {status}, not ready")
    return entry


def _check_prov_source(src: dict, index: Mapping[str, dict], ready: bool, errors: list[str], warnings: list[str]) -> None:
    sid = src.get("id")
    where = f"provenance source '{sid}'"
    entry = _check_source_use(str(sid), where, index, ready, errors, warnings)
    if entry is None:
        return
    expected = entry.get("version") or entry.get("version_date")
    version = src.get("version") or ""
    if expected and version and version != expected:
        errors.append(f"{where}: version '{version}' differs from the manifest's '{expected}'")
    if ready and not version:
        errors.append(f"{where}: no version recorded")
    listed = {f.get("path"): f for f in entry.get("files") or [] if isinstance(f, dict)}
    for f in src.get("files", []):
        path = f.get("path")
        manifest_file = listed.get(path)
        if manifest_file is None:
            errors.append(f"{where}: file '{path}' is not listed in the manifest")
            continue
        sha, manifest_sha = f.get("sha256"), manifest_file.get("sha256")
        if sha is None and ready:
            errors.append(f"{where}: file '{path}' has no SHA-256")
        if manifest_sha is None and ready:
            errors.append(f"{where}: file '{path}' has no SHA-256 in the manifest")
        if sha is not None and manifest_sha is not None and sha.lower() != manifest_sha.lower():
            errors.append(f"{where}: file '{path}' has another SHA-256 than the manifest")


def recipe_fix_ids(recipe: object) -> set[str]:
    fixes = recipe.get("fixes", []) if isinstance(recipe, dict) else []
    return {f["id"] for f in fixes if isinstance(f, dict) and isinstance(f.get("id"), str)}


def check_provenance(
    doc: object, manifest: object, recipe: object | None = None, ready: bool = False
) -> tuple[list[str], list[str]]:
    """(errors, warnings) of one provenance document against the manifest and the recipe catalog."""
    if not isinstance(doc, dict) or doc.get("format") != FORMAT or doc.get("format_version") != 1:
        return [f"not a {FORMAT} document (version 1)"], []
    errors: list[str] = []
    warnings: list[str] = []
    index = _index(manifest)
    catalog = recipe_fix_ids(recipe) if recipe is not None else None
    prov = doc.get("provenance")
    if prov is None:
        if ready:
            errors.append("a map from real data needs a PROV chunk, this one has none")
    elif isinstance(prov, dict):
        seen: set[str] = set()
        for src in prov.get("sources", []):
            if src.get("id") in seen:
                errors.append(f"provenance source '{src.get('id')}' is listed twice")
            seen.add(src.get("id"))
            _check_prov_source(src, index, ready, errors, warnings)
        ids: set[str] = set()
        for c in prov.get("corrections", []):
            cid = c.get("id")
            if cid in ids:
                errors.append(f"correction '{cid}' is recorded twice")
            ids.add(cid)
            if catalog is not None and cid not in catalog:
                errors.append(f"correction '{cid}' is not a fix of the recipe catalog")
    else:
        errors.append("provenance must be an object or null")
    block = doc.get("corrections")
    if isinstance(block, dict):
        refs = {r.get("key") for r in block.get("references", [])}
        fix_ids: set[str] = set()
        for fix in block.get("fixes", []):
            fid = fix.get("id")
            where = f"correction '{fid}'"
            if fid in fix_ids:
                errors.append(f"{where} is listed twice")
            fix_ids.add(fid)
            if catalog is not None and fid not in catalog:
                errors.append(f"{where} is not a fix of the recipe catalog")
            if fix.get("confidence") not in history.CONFIDENCE:
                errors.append(f"{where}: confidence '{fix.get('confidence')}' is not one of {', '.join(history.CONFIDENCE)}")
            for ref in fix.get("refs", []):
                if ref not in refs:
                    errors.append(f"{where}: reference '{ref}' is not in the container")
            if not fix.get("note"):
                errors.append(f"{where}: no justification (note)")
            for sid in fix.get("sources", []):
                _check_source_use(sid, where, index, ready, errors, warnings)
    return errors, warnings


def load_document(path: Path, mapgen: Path | None) -> object:
    try:
        if path.suffix.lower() == ".pmd":
            if mapgen is None:
                raise ProvenanceError("a .pmd file needs --mapgen PATH")
            run = subprocess.run([str(mapgen), "--info", str(path), "--provenance-json", "-"], capture_output=True, text=True, encoding="utf-8")
            if run.returncode != 0:
                raise ProvenanceError(f"mapgen failed ({run.returncode}): {run.stderr.strip()}")
            return json.loads(run.stdout)
        return json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError) as exc:
        raise ProvenanceError(f"cannot read {path}: {exc}") from exc


def cmd_check(args: argparse.Namespace) -> int:
    try:
        doc = load_document(Path(args.input), Path(args.mapgen) if args.mapgen else None)
    except ProvenanceError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2
    manifest, load_errors = geo_manifest.load_manifest(Path(args.manifest))
    recipe: object | None = None
    if not args.no_recipe:
        try:
            recipe = json.loads(Path(args.recipe).read_text(encoding="utf-8"))
        except (OSError, ValueError) as exc:
            load_errors.append(f"cannot read the recipe {args.recipe}: {exc}")
    if load_errors:
        for e in load_errors:
            print(f"error: {e}", file=sys.stderr)
        return 2
    errors, warnings = check_provenance(doc, manifest, recipe, args.ready)
    for w in warnings:
        print("warning: " + w)
    for e in errors:
        print("error: " + e)
    if not errors:
        print(f"{Path(args.input).name}: provenance OK" + (" (ready)" if args.ready else ""))
    return 1 if errors else 0


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)
    c = sub.add_parser("check", help="check a provenance JSON (or a .pmd through --mapgen)")
    c.add_argument("input")
    c.add_argument("--manifest", default=str(geo_manifest.DEFAULT_MANIFEST))
    c.add_argument("--recipe", default=str(RECIPE_PATH))
    c.add_argument("--no-recipe", action="store_true", help="do not check correction ids against the recipe")
    c.add_argument("--ready", action="store_true", help="the map ships: every source must be ready and hashed")
    c.add_argument("--mapgen", default=None, help="mapgen executable, to read a .pmd directly")
    return parser


def main(argv: list[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    return cmd_check(args)


if __name__ == "__main__":
    sys.exit(main())
