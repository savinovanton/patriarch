#!/usr/bin/env python3
"""Physical geography of 1703 over the modern base (Geo-6, docs/dev/geodata-pipeline.md section 12).

Turns the recipe data/history/1703/physical_fixes.json into the corrections that
`mapgen --import STAGE1DIR OUT --physical-fixes physical_fixes.json` applies before it builds the
layers (src/mapdata/physical_fixes.hpp):

    data/history/1703/physical_fixes.json (recipe)  +  cache/natural-earth-10m-physical/ne_10m_lakes.zip
      [+  cache/hydrolakes/HydroLAKES_polys_v10_shp.zip]  +  <work>/<proj>/stage1.json, water.u8
      ->  physical_fixes.py build  ->  <work>/<proj>/physical_fixes.json + physical_fixes.u8
      ->  mapgen --pack-fixes physical_fixes.json corrections.pmd   (optional: the PMD2 container of kind 3,
                                                                     ADR-0007 section 6; --physical-fixes takes either)

Kinds of the recipe:
    drain       a reservoir of the 20th century: Natural Earth lake polygons (ne_lakes, by ne_id) and
                HydroLAKES polygons (hydrolakes, by Hylak_id: reservoirs and arms that Natural Earth
                1:10m lacks, Geo-22) get one raster code; the raster keeps the Natural Earth code on
                the lake pixels of water.u8 and the HydroLAKES code on its land pixels (natural lakes
                and the sea are never touched); stage 2 turns them into land and lowers the surface
                by lower_m
    flood       a sea or lake that stood higher in 1703: a point in it (lon, lat) and its level in metres
    drop_river  canals: the keys of the stage-1 river polylines to leave out

Commands:
    check                       validate the recipe and its links to the data-source manifest (no network,
                                no GDAL; CI runs it through the tests)
    build --work DIR            rasterize the drains, place the flood points (needs GDAL)
"""

from __future__ import annotations

import argparse
import array
import json
import re
import sys
from pathlib import Path
from typing import Mapping

_HERE = Path(__file__).resolve().parent
if str(_HERE) not in sys.path:
    sys.path.insert(0, str(_HERE))

import fetch  # noqa: E402
import geo_manifest  # noqa: E402
import history  # noqa: E402
import stage1  # noqa: E402

REPO_ROOT = geo_manifest.REPO_ROOT
RECIPE_PATH = REPO_ROOT / "data" / "history" / "1703" / "physical_fixes.json"
RECIPE_FORMAT = "patriarch-history-physical-recipe"
FIXES_FORMAT = "patriarch-geo-physical-fixes"  # read by pat::mapdata::read_physical_fixes
FORMAT_VERSION = 3  # 2: drained pixels may be land of stage 1 (Geo-22); 3: metadata, references, provenance (Geo-16)
FIXES_FILE = "physical_fixes.json"
RASTER_FILE = "physical_fixes.u8"
LAKES_STEM = "ne_10m_lakes"
HYDROLAKES_SOURCE = "hydrolakes"
HYDROLAKES_ZIP = "HydroLAKES_polys_v10_shp.zip"
HYDROLAKES_LAYER = "HydroLAKES_polys_v10"
HYDROLAKES_SHP = f"HydroLAKES_polys_v10_shp/{HYDROLAKES_LAYER}.shp"  # inside the zip

KINDS = ("drain", "flood", "drop_river")
FIX_ID = re.compile(r"^[a-z0-9-]{1,32}$")
RIVER_KEY = re.compile(r"^[a-z0-9-]{1,28}$")
MANIFEST_ID = re.compile(r"^[a-z0-9][a-z0-9-]*$")
MAX_DRAINS = 255  # u8 raster codes
LOWER_MAX_M = 500
LEVEL_RANGE_M = (stage1.HEIGHT_MIN_M, stage1.HEIGHT_MAX_M)


class FixesError(Exception):
    pass


def _int(value: object) -> bool:
    return isinstance(value, int) and not isinstance(value, bool)


def check_recipe(data: object) -> list[str]:
    """All problems of the recipe (empty list = fine)."""
    if not isinstance(data, dict) or data.get("format") != RECIPE_FORMAT or data.get("format_version") != 1:
        return [f"recipe: format must be {RECIPE_FORMAT} version 1"]
    errors: list[str] = []
    sources = data.get("sources")
    if not isinstance(sources, dict) or not sources or not all(isinstance(v, str) and v for v in sources.values()):
        errors.append("recipe: sources must map keys to non-empty descriptions")
        sources = {}
    links = data.get("manifest_sources", {})
    if not isinstance(links, dict) or not all(
        k in sources and isinstance(v, str) and MANIFEST_ID.match(v) for k, v in links.items()
    ):
        errors.append("recipe: manifest_sources must map keys of sources to ids of the data-source manifest")
    fixes = data.get("fixes")
    if not isinstance(fixes, list) or not fixes:
        return errors + ["recipe: fixes must be a non-empty list"]
    ids: set[str] = set()
    lakes: set[int] = set()
    hylakes: set[int] = set()
    drains = 0
    for i, f in enumerate(fixes):
        where = f"recipe: fixes[{i}]"
        if not isinstance(f, dict):
            errors.append(f"{where} must be an object")
            continue
        fid = f.get("id")
        if not isinstance(fid, str) or not FIX_ID.match(fid) or fid in ids:
            errors.append(f"{where}: id must be a unique [a-z0-9-]{{1,32}} key")
        else:
            ids.add(fid)
            where = f"recipe: fix '{fid}'"
        kind = f.get("kind")
        if kind not in KINDS:
            errors.append(f"{where}: kind must be one of {', '.join(KINDS)}")
        if not isinstance(f.get("name"), str) or not f["name"]:
            errors.append(f"{where}: name is required")
        if not _int(f.get("year")):
            errors.append(f"{where}: year (of the dam, the canal or the state described) is required")
        if f.get("confidence") not in history.CONFIDENCE:
            errors.append(f"{where}: confidence must be one of {', '.join(history.CONFIDENCE)}")
        refs = f.get("sources")
        if not isinstance(refs, list) or not refs or any(r not in sources for r in refs):
            errors.append(f"{where}: sources must list keys of the recipe sources")
        if not isinstance(f.get("note"), str) or not f["note"]:
            errors.append(f"{where}: note (the justification) is required")
        if kind == "drain":
            drains += 1
            if "ne_lakes" not in f and "hydrolakes" not in f:
                errors.append(f"{where}: a drain needs ne_lakes and/or hydrolakes")
            for field, what, seen in (
                ("ne_lakes", "Natural Earth ne_id", lakes),
                ("hydrolakes", "HydroLAKES Hylak_id", hylakes),
            ):
                if field not in f:
                    continue
                polys = f[field]
                if not isinstance(polys, list) or not polys or not all(_int(v) and v > 0 for v in polys):
                    errors.append(f"{where}: {field} must list {what} numbers")
                    continue
                for v in polys:
                    if v in seen:
                        errors.append(f"{where}: {what} {v} is drained twice")
                    seen.add(v)
            lower = f.get("lower_m")
            if not _int(lower) or not 0 <= lower <= LOWER_MAX_M:
                errors.append(f"{where}: lower_m must be an integer 0..{LOWER_MAX_M}")
        elif kind == "flood":
            at = f.get("at")
            if (
                not isinstance(at, list)
                or len(at) != 2
                or not all(isinstance(v, (int, float)) and not isinstance(v, bool) for v in at)
                or not -180 <= at[0] <= 360
                or not -90 <= at[1] <= 90
            ):
                errors.append(f"{where}: at must be [lon, lat] in degrees")
            level = f.get("level_m")
            if not _int(level) or not LEVEL_RANGE_M[0] <= level <= LEVEL_RANGE_M[1]:
                errors.append(f"{where}: level_m must be an integer {LEVEL_RANGE_M[0]}..{LEVEL_RANGE_M[1]}")
        elif kind == "drop_river":
            keys = f.get("river_keys")
            if not isinstance(keys, list) or not keys or not all(isinstance(k, str) and RIVER_KEY.match(k) for k in keys):
                errors.append(f"{where}: river_keys must list stage-1 river keys [a-z0-9-]{{1,28}}")
    if drains > MAX_DRAINS:
        errors.append(f"recipe: at most {MAX_DRAINS} drain fixes (one raster code each)")
    return errors


def check_manifest_links(recipe: Mapping, manifest: object) -> list[str]:
    """Problems of the links from the recipe to the data-source manifest (offline): every linked id is a
    source of the manifest that is not rejected."""
    entries = manifest.get("sources", []) if isinstance(manifest, dict) else []
    status = {e.get("id"): e.get("status") for e in entries if isinstance(e, dict)}
    errors = []
    for key, source_id in sorted(recipe.get("manifest_sources", {}).items()):
        if source_id not in status:
            errors.append(f"recipe: source '{key}' links to '{source_id}', which the manifest does not list")
        elif status[source_id] == "rejected":
            errors.append(f"recipe: source '{key}' links to '{source_id}', which the manifest rejects")
    return errors


def fix_manifest_sources(recipe: Mapping, fix: Mapping) -> list[str]:
    """Manifest ids of the data sets a fix is built from: its recipe sources through manifest_sources,
    without repeats, in order."""
    links = recipe.get("manifest_sources", {})
    out: list[str] = []
    for ref in fix["sources"]:
        if ref in links and links[ref] not in out:
            out.append(links[ref])
    return out


def load_recipe(path: Path = RECIPE_PATH) -> dict:
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError) as exc:
        raise FixesError(f"cannot read {path}: {exc}") from exc
    errors = check_recipe(data)
    if errors:
        raise FixesError("\n".join(errors))
    return data


def hydrolakes_dataset(source: stage1.SourceFiles) -> str:
    """GDAL path of the HydroLAKES shapefile inside the manifest zip."""
    for manifest_path, _, local in source.files:
        if manifest_path.rsplit("/", 1)[-1] == HYDROLAKES_ZIP:
            return f"/vsizip/{local.as_posix()}/{HYDROLAKES_SHP}"
    raise FixesError(f"source '{source.id}' has no file named {HYDROLAKES_ZIP} in the manifest")


def drain_codes(recipe: Mapping) -> dict[str, int]:
    """Raster code of every drain fix: 1, 2, ... in recipe order."""
    return {f["id"]: n for n, f in enumerate((f for f in recipe["fixes"] if f["kind"] == "drain"), start=1)}


def lakes_sql(recipe: Mapping) -> str | None:
    """The OGR SQL that selects the drained Natural Earth lakes with their raster code as `fix`."""
    codes = drain_codes(recipe)
    cases = []
    ids = []
    for f in recipe["fixes"]:
        if f["kind"] == "drain":
            for ne in f.get("ne_lakes", []):
                cases.append(f"WHEN {ne} THEN {codes[f['id']]}")
                ids.append(str(ne))
    if not ids:
        return None
    return (
        f"SELECT geometry, ne_id, CASE ne_id {' '.join(cases)} END AS fix "
        f"FROM {LAKES_STEM} WHERE ne_id IN ({', '.join(ids)})"
    )


def hydrolakes_codes(recipe: Mapping) -> dict[int, int]:
    """Raster code of every drained HydroLAKES polygon (Hylak_id -> code), recipe order."""
    codes = drain_codes(recipe)
    return {v: codes[f["id"]] for f in recipe["fixes"] if f["kind"] == "drain" for v in f.get("hydrolakes", [])}


def hydrolakes_where(recipe: Mapping) -> str | None:
    """Attribute filter of the drained HydroLAKES polygons (None: none). A plain filter, not the SQLite
    dialect: the shapefile has 1.4 million polygons and the dialect would copy them all first."""
    ids = hydrolakes_codes(recipe)
    return f"Hylak_id IN ({', '.join(str(v) for v in ids)})" if ids else None


def hydrolakes_raster_codes(id_raster: bytes, codes: Mapping[int, int]) -> bytes:
    """u8 drain codes from the little-endian int32 Hylak_id raster (0 = no polygon)."""
    ids = array.array("i")
    ids.frombytes(id_raster)
    if sys.byteorder != "little":
        ids.byteswap()
    return bytes(codes.get(v, 0) for v in ids)


def merge_codes(ne: bytes, hl: bytes, water: bytes) -> bytes:
    """Drain raster: the Natural Earth code on lake pixels of water.u8, else the HydroLAKES code on
    land pixels (reservoirs Natural Earth lacks are land at the level of their surface in stage 1);
    natural lakes, the sea and everything else stay 0."""
    lake, land = stage1.WATER_LAKE, stage1.WATER_LAND
    return bytes(
        a if a and w == lake else (b if b and w == land else 0) for a, b, w in zip(ne, hl, water)
    )


def descriptor(
    recipe: Mapping, spec_id: str, canvas: stage1.Canvas, raster_sha: str, pixels: Mapping[str, int], provenance: dict
) -> dict:
    codes = drain_codes(recipe)
    fixes = []
    for f in recipe["fixes"]:
        item: dict[str, object] = {
            "id": f["id"],
            "kind": f["kind"],
            "name": f["name"],
            "year": f["year"],
            "confidence": f["confidence"],
            "sources": fix_manifest_sources(recipe, f),
            "refs": list(f["sources"]),
            "note": f["note"],
        }
        if f["kind"] == "drain":
            item.update(code=codes[f["id"]], lower_m=f["lower_m"])
            for field in ("ne_lakes", "hydrolakes"):
                if field in f:
                    item[field] = f[field]
            item["pixels"] = pixels.get(f["id"], 0)
        elif f["kind"] == "flood":
            x, y = pixels[f["id"]]  # type: ignore[misc]
            item.update(level_m=f["level_m"], x=x, y=y, at=f["at"])
        else:
            item.update(river_keys=f["river_keys"])
        fixes.append(item)
    return {
        "format": FIXES_FORMAT,
        "format_version": FORMAT_VERSION,
        "width": canvas.width,
        "height": canvas.height,
        "projection_id": spec_id,
        "date": recipe.get("date"),
        "references": [{"key": k, "text": v} for k, v in recipe["sources"].items()],
        "raster": {"path": RASTER_FILE, "type": "uint8", "sha256": raster_sha},
        "fixes": fixes,
        "provenance": provenance,
    }


def build(args: argparse.Namespace) -> int:
    recipe = load_recipe(Path(args.recipe))
    out_dir = Path(args.work).resolve()
    meta = history.load_json(out_dir / stage1.METADATA_FILE)
    spec = stage1.PROJECTIONS[meta["projection_id"]]  # type: ignore[index]
    canvas = spec.canvas
    manifest = history.load_json(Path(args.manifest))
    ne = stage1.source_files(manifest, stage1.NE_SOURCE, fetch.resolve_cache(args.cache), args.allow_unverified)  # type: ignore[arg-type]
    dataset, _ = stage1.ne_dataset(ne, LAKES_STEM)
    hl_where = hydrolakes_where(recipe)
    hl = None
    if hl_where is not None:
        hl = stage1.source_files(manifest, HYDROLAKES_SOURCE, fetch.resolve_cache(args.cache), args.allow_unverified)  # type: ignore[arg-type]
    tools = stage1.find_tools(args.gdal_bin, args.allow_other_gdal)
    runner = stage1.Runner(tools, dry_run=False)
    tmp = out_dir / "tmp"
    tmp.mkdir(exist_ok=True)
    proj = stage1.proj_string(spec)
    xmin, ymin, xmax, ymax = (stage1.mm_text(v) for v in canvas.extent_mm())
    size = canvas.width * canvas.height

    def rasterize(select: list[str], source: str, name: str, attr: str, out_type: str) -> bytes:
        gpkg = tmp / f"{name}.gpkg"
        out = tmp / f"{name}.u8"
        for stale in (gpkg, out, out.with_suffix(".hdr")):
            if stale.exists():
                stale.unlink()
        runner.run(
            "ogr2ogr", "-f", "GPKG", "-nln", "drains", "-nlt", "MULTIPOLYGON", "-makevalid", "-t_srs", proj,
            *select, str(gpkg), source,
        )  # fmt: skip
        # Same canvas and the same rule (pixel centre inside the polygon) as the lakes of water.u8.
        runner.run(
            "gdal_rasterize", "-of", "ENVI", "-ot", out_type, "-init", "0", "-a", attr, "-l", "drains",
            "-a_srs", proj, "-te", xmin, ymin, xmax, ymax, "-ts", str(canvas.width), str(canvas.height),
            str(gpkg), str(out),
        )  # fmt: skip
        return out.read_bytes()

    ne_sql = lakes_sql(recipe)
    ne_codes = bytes(size)
    if ne_sql is not None:
        ne_codes = rasterize(["-dialect", "sqlite", "-sql", ne_sql], dataset, "physical_fixes_ne", "fix", "Byte")
    hl_codes = bytes(size)
    if hl is not None and hl_where is not None:
        ids = rasterize(["-where", hl_where], hydrolakes_dataset(hl), "physical_fixes_hl", "Hylak_id", "Int32")
        if len(ids) != 4 * size:
            raise FixesError("the HydroLAKES raster does not match the canvas")
        hl_codes = hydrolakes_raster_codes(ids, hydrolakes_codes(recipe))
    water = (out_dir / "water.u8").read_bytes()
    if len(ne_codes) != size or len(hl_codes) != size or len(water) != size:
        raise FixesError("the rasters or water.u8 do not match the canvas")
    codes = merge_codes(ne_codes, hl_codes, water)
    raster = out_dir / RASTER_FILE
    raster.write_bytes(codes)
    header = raster.with_suffix(".hdr")  # for GDAL viewers; stage 2 reads the raw bytes
    header.write_text(
        f"ENVI\nsamples = {canvas.width}\nlines = {canvas.height}\nbands = 1\nheader offset = 0\n"
        "file type = ENVI Standard\ndata type = 1\ninterleave = bsq\nbyte order = 0\n",
        encoding="ascii",
    )
    counts = [0] * 256
    for c in codes:
        counts[c] += 1
    pixels: dict[str, object] = {}
    for fid, code in drain_codes(recipe).items():
        pixels[fid] = counts[code]
    floods = [f for f in recipe["fixes"] if f["kind"] == "flood"]
    projected = stage1.transform_lonlat(tools, spec, [tuple(f["at"]) for f in floods]) if floods else []
    for f, (x_m, y_m) in zip(floods, projected):
        px = history.pixel_of(x_m, y_m, canvas)
        if px is None or water[px[1] * canvas.width + px[0]] == stage1.WATER_LAND:
            raise FixesError(f"flood '{f['id']}': {f['at']} is not on water of this projection")
        pixels[f["id"]] = px
    recipe_name = RECIPE_PATH.relative_to(REPO_ROOT).as_posix() if Path(args.recipe).resolve() == RECIPE_PATH else "custom"
    used = [
        (ne.id, ne.version, [(p, sha) for p, sha, _ in ne.files if p.rsplit("/", 1)[-1].startswith(LAKES_STEM)])
    ]
    if hl is not None:
        used.append((hl.id, hl.version, [(p, sha) for p, sha, _ in hl.files]))
    provenance = {
        "manifest_version": manifest.get("manifest_version"),
        "sources": [
            {"id": sid, "version": version, "files": [{"path": p, "sha256": sha} for p, sha in files]}
            for sid, version, files in used
        ],
        "steps": [
            {
                "id": "history:physical-recipe-v1",
                "params_hash": stage1.params_hash(
                    {"recipe": recipe_name, "recipe_sha256": fetch.sha256_file(Path(args.recipe))[0]}
                ),
            }
        ],
        "tools": tools.versions(),
    }
    desc = descriptor(recipe, spec.id, canvas, fetch.sha256_file(raster)[0], pixels, provenance)  # type: ignore[arg-type]
    (out_dir / FIXES_FILE).write_text(json.dumps(desc, ensure_ascii=False, indent=1) + "\n", encoding="utf-8")
    print(f"wrote {raster} and {out_dir / FIXES_FILE}")
    for f in recipe["fixes"]:
        if f["kind"] == "drain":
            n = pixels[f["id"]]
            print(f"  drain  {f['id']:20} {n:>8} px" + ("  (outside the canvas or nothing to drain here)" if n == 0 else ""))
        elif f["kind"] == "flood":
            print(f"  flood  {f['id']:20} from pixel {pixels[f['id']]} to {f['level_m']} m")
        else:
            print(f"  drop   {f['id']:20} {', '.join(f['river_keys'])}")
    return 0


def cmd_check(args: argparse.Namespace) -> int:
    try:
        data = json.loads(Path(args.recipe).read_text(encoding="utf-8"))
    except (OSError, ValueError) as exc:
        print(f"error: cannot read {args.recipe}: {exc}")
        return 1
    errors = check_recipe(data)
    if not errors:
        manifest, manifest_errors = geo_manifest.load_manifest(Path(args.manifest))
        errors = manifest_errors or check_manifest_links(data, manifest)
    for e in errors:
        print("error: " + e)
    if not errors:
        print(f"{Path(args.recipe).name}: OK")
    return 1 if errors else 0


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--recipe", default=str(RECIPE_PATH))
    sub = parser.add_subparsers(dest="command", required=True)
    c = sub.add_parser("check", help="validate the recipe and its links to the manifest")
    c.add_argument("--manifest", default=str(geo_manifest.DEFAULT_MANIFEST))
    b = sub.add_parser("build", help="rasterize the drains and place the flood points")
    b.add_argument("--work", required=True, help="stage-1 output directory of one projection")
    b.add_argument("--cache", default=None)
    b.add_argument("--manifest", default=str(geo_manifest.DEFAULT_MANIFEST))
    b.add_argument("--allow-unverified", action="store_true")
    b.add_argument("--gdal-bin", default=None)
    b.add_argument("--allow-other-gdal", action="store_true")
    return parser


def main(argv: list[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    try:
        if args.command == "check":
            return cmd_check(args)
        return build(args)
    except (FixesError, history.HistoryError, stage1.Stage1Error) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
