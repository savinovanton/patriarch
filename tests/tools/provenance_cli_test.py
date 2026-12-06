#!/usr/bin/env python3
"""End to end, offline (Geo-16): corrections container + provenance of a built map + tools/geo/provenance.py.

    provenance_cli_test.py PATH/TO/mapgen

A 64x32 synthetic stage-1 input and a physical_fixes.json (format 3) are packed into a corrections container
(`mapgen --pack-fixes`), imported once from the JSON and once from the container (`--physical-fixes`), and the
provenance of every file is written with `mapgen --info --provenance-json` and checked against a manifest and a
recipe catalog. Exit code 0 when everything holds."""

import json
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "geo"))
import provenance  # noqa: E402

W, H = 64, 32
SHA_DEM = "11" * 32
SHA_LAKES = "22" * 32


def run(*args, expect=0):
    done = subprocess.run([str(a) for a in args], capture_output=True, text=True, encoding="utf-8")
    if done.returncode != expect:
        sys.exit(f"{args}: exit {done.returncode}, expected {expect}\n{done.stdout}\n{done.stderr}")
    return done


def write_stage1(directory: Path):
    directory.mkdir()
    heights, water = bytearray(), bytearray()
    for y in range(H):
        for x in range(W):
            if x < 8:
                code, h = 1, -32768
            elif 30 <= x <= 33 and 10 <= y <= 12:
                code, h = 2, 50
            else:
                code, h = 0, 100 + 10 * x + 3 * y
            water.append(code)
            heights += struct.pack("<h", h)
    (directory / "height.i16").write_bytes(bytes(heights))
    (directory / "water.u8").write_bytes(bytes(water))
    descriptor = {
        "format": "patriarch-geo-stage1", "format_version": 1, "projection_id": "lcc", "width": W, "height": H,
        "area": {"west_udeg": 15000000, "south_udeg": 28000000, "east_udeg": 195000000, "north_udeg": 82000000},
        "georef": {"version": 1, "projection": 2, "datum": 1, "lat_origin_udeg": 58000000,
                   "lon_central_udeg": 100000000, "lat_std1_udeg": 47000000, "lat_std2_udeg": 69000000,
                   "false_easting_mm": 0, "false_northing_mm": 0, "origin_x_mm": -3200000000,
                   "origin_y_mm": 2000000000, "pixel_size_x_mm": 100000000, "pixel_size_y_mm": 100000000,
                   "bbox_min_lon_udeg": 15000000, "bbox_max_lon_udeg": -165000000,
                   "bbox_min_lat_udeg": 28000000, "bbox_max_lat_udeg": 82000000, "epsg": 0,
                   "proj_text": "+proj=lcc +lat_0=58 +lon_0=100 +lat_1=47 +lat_2=69"},
        "provenance": {"manifest_version": 1,
                       "sources": [{"id": "dem", "version": "2023", "files": [{"path": "dem.tif", "sha256": SHA_DEM}]}],
                       "steps": [{"id": "reproject:lcc-v1", "params_hash": "0x0000000000001234"}]},
        "files": {"height": {"path": "height.i16", "type": "int16le"}, "water": {"path": "water.u8", "type": "uint8"}},
    }  # fmt: skip
    (directory / "stage1.json").write_text(json.dumps(descriptor), encoding="utf-8")


def write_fixes(directory: Path):
    directory.mkdir()
    code = bytearray(W * H)
    for y in range(10, 13):
        for x in range(30, 34):
            code[y * W + x] = 1
    (directory / "physical_fixes.u8").write_bytes(bytes(code))
    descriptor = {
        "format": "patriarch-geo-physical-fixes", "format_version": 3, "width": W, "height": H,
        "projection_id": "lcc", "date": "1703-01-01",
        "raster": {"path": "physical_fixes.u8", "type": "uint8", "sha256": None},
        "references": [{"key": "atlas", "text": "An atlas of reservoirs"}],
        "provenance": {"manifest_version": 1,
                       "sources": [{"id": "lakes", "version": "5.1.1", "files": [{"path": "lakes.zip", "sha256": SHA_LAKES}]}],
                       "steps": [{"id": "history:physical-recipe-v1", "params_hash": "0x0000000000000042"}]},
        "fixes": [
            {"id": "lake-reservoir", "kind": "drain", "code": 1, "lower_m": 30, "name": "Lake", "year": 1950,
             "confidence": "documented", "sources": ["lakes"], "refs": ["atlas"], "note": "a reservoir"},
            {"id": "canals", "kind": "drop_river", "river_keys": ["moscow-canal"], "name": "Canals", "year": 1937,
             "confidence": "reconstructed", "sources": [], "refs": ["atlas"], "note": "a canal"},
        ],
    }  # fmt: skip
    (directory / "physical_fixes.json").write_text(json.dumps(descriptor), encoding="utf-8")


def main(mapgen: str) -> None:
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        write_stage1(root / "stage1")
        write_fixes(root / "fixes")
        manifest = {"manifest_version": 1, "sources": [
            {"id": "dem", "status": "ready", "version": "2023", "files": [{"path": "dem.tif", "sha256": SHA_DEM}]},
            {"id": "lakes", "status": "ready", "version": "5.1.1", "files": [{"path": "lakes.zip", "sha256": SHA_LAKES}]},
        ]}  # fmt: skip
        (root / "manifest.json").write_text(json.dumps(manifest), encoding="utf-8")
        recipe = {"fixes": [{"id": "lake-reservoir"}, {"id": "canals"}]}
        (root / "recipe.json").write_text(json.dumps(recipe), encoding="utf-8")
        common = ["--manifest", str(root / "manifest.json"), "--recipe", str(root / "recipe.json")]

        # 1. pack the corrections, describe the container, check it
        container = root / "corrections.pmd"
        run(mapgen, "--pack-fixes", root / "fixes" / "physical_fixes.json", container)
        run(mapgen, "--info", container, "--provenance-json", root / "c.json")
        doc = json.loads((root / "c.json").read_text(encoding="utf-8"))
        assert doc["kind"] == "corrections" and len(doc["corrections"]["fixes"]) == 2, doc
        assert provenance.main(["check", str(root / "c.json"), "--ready", *common]) == 0

        # 2. import with the JSON and with the container: the same map, the same corrections in PROV
        for name, fixes in (("json", root / "fixes" / "physical_fixes.json"), ("pmd", container)):
            out = root / name
            run(mapgen, "--import", root / "stage1", out, "--provinces", "4", "--seed", "7", "--threads", "1",
                "--physical-fixes", fixes)  # fmt: skip
            run(mapgen, "--info", out / "physical.pmd", "--provenance-json", root / f"{name}.json")
            assert provenance.main(["check", str(root / f"{name}.json"), "--ready", *common]) == 0
        from_json = json.loads((root / "json.json").read_text(encoding="utf-8"))
        from_pmd = json.loads((root / "pmd.json").read_text(encoding="utf-8"))
        assert from_json["content_id"] == from_pmd["content_id"], "container and JSON must give the same map"
        ids = [c["id"] for c in from_pmd["provenance"]["corrections"]]
        assert ids == ["lake-reservoir", "canals"], ids
        assert [c["content_id"] for c in doc["corrections"]["fixes"]] == [
            c["content_id"] for c in from_pmd["provenance"]["corrections"]
        ]  # the hash of the container equals the one recorded in the map
        assert {s["id"] for s in from_pmd["provenance"]["sources"]} == {"dem", "lakes"}

        # 3. the check fails when the manifest does not know a source, and --info refuses a damaged file
        broken = {"manifest_version": 1, "sources": manifest["sources"][:1]}
        (root / "broken.json").write_text(json.dumps(broken), encoding="utf-8")
        assert provenance.main(["check", str(root / "pmd.json"), "--manifest", str(root / "broken.json"),
                                "--recipe", str(root / "recipe.json")]) == 1  # fmt: skip
        damaged = bytearray(container.read_bytes())
        damaged[len(damaged) // 2] ^= 0x55
        (root / "damaged.pmd").write_bytes(bytes(damaged))
        run(mapgen, "--info", root / "damaged.pmd", "--provenance-json", root / "d.json", expect=1)
    print("provenance_cli_test: OK")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit("usage: provenance_cli_test.py PATH/TO/mapgen")
    main(sys.argv[1])
