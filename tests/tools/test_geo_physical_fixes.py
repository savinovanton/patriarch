"""Tests for tools/geo/physical_fixes.py (Geo-6): pure logic only (no GDAL, no network)."""

import copy
import importlib.util
import json
import sys
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
SCRIPT = REPO_ROOT / "tools" / "geo" / "physical_fixes.py"
spec = importlib.util.spec_from_file_location("geo_physical_fixes_under_test", SCRIPT)
fixes = importlib.util.module_from_spec(spec)
sys.modules[spec.name] = fixes
spec.loader.exec_module(fixes)


def recipe_dict():
    return {
        "format": fixes.RECIPE_FORMAT,
        "format_version": 1,
        "date": "1703-01-01",
        "sources": {"ne-lakes": "Natural Earth lakes", "atlas": "an atlas"},
        "manifest_sources": {"ne-lakes": "natural-earth-10m-physical"},
        "fixes": [
            {"id": "rybinsk", "kind": "drain", "ne_lakes": [11, 12], "name": "Рыбинское", "year": 1941,
             "lower_m": 6, "confidence": "documented", "sources": ["ne-lakes"], "note": "25,4 км³ / 4580 км²"},
            {"id": "uglich", "kind": "drain", "ne_lakes": [13], "hydrolakes": [1167], "name": "Угличское",
             "year": 1940, "lower_m": 5, "confidence": "documented", "sources": ["ne-lakes", "atlas"], "note": "n"},
            {"id": "kureyka", "kind": "drain", "hydrolakes": [1058], "name": "Курейское", "year": 1987,
             "lower_m": 18, "confidence": "documented", "sources": ["atlas"], "note": "n"},
            {"id": "caspian", "kind": "flood", "at": [50.5, 42.0], "level_m": -26, "name": "Каспий",
             "year": 1703, "confidence": "approximate", "sources": ["atlas"], "note": "n"},
            {"id": "canals", "kind": "drop_river", "river_keys": ["moscow-canal"], "name": "Каналы",
             "year": 1937, "confidence": "documented", "sources": ["atlas"], "note": "n"},
        ],
    }  # fmt: skip


class RecipeTest(unittest.TestCase):
    def test_valid_recipe(self):
        self.assertEqual(fixes.check_recipe(recipe_dict()), [])

    def test_the_repository_recipe_is_valid(self):
        data = json.loads(fixes.RECIPE_PATH.read_text(encoding="utf-8"))
        self.assertEqual(fixes.check_recipe(data), [])
        kinds = {f["kind"] for f in data["fixes"]}
        self.assertEqual(kinds, set(fixes.KINDS))

    def test_problems_are_reported(self):
        cases = [
            (lambda r: r["fixes"][1].update(id="rybinsk"), "unique"),
            (lambda r: r["fixes"][0].update(kind="dam"), "kind"),
            (lambda r: r["fixes"][0].update(lower_m=-1), "lower_m"),
            (lambda r: r["fixes"][0].update(lower_m=2.5), "lower_m"),
            (lambda r: r["fixes"][1].update(ne_lakes=[12]), "drained twice"),
            (lambda r: r["fixes"][0].update(ne_lakes=[]), "ne_lakes"),
            (lambda r: r["fixes"][2].update(hydrolakes=[1167]), "drained twice"),
            (lambda r: r["fixes"][2].update(hydrolakes=[0]), "hydrolakes"),
            (lambda r: r["fixes"][2].pop("hydrolakes"), "ne_lakes and/or hydrolakes"),
            (lambda r: r["fixes"][3].update(at=[50.5]), "at must be"),
            (lambda r: r["fixes"][3].update(level_m=-500), "level_m"),
            (lambda r: r["fixes"][4].update(river_keys=["Moscow Canal"]), "river_keys"),
            (lambda r: r["fixes"][0].update(sources=["unknown"]), "sources"),
            (lambda r: r["fixes"][0].update(confidence="sure"), "confidence"),
            (lambda r: r["fixes"][0].pop("note"), "note"),
            (lambda r: r["fixes"][0].pop("year"), "year"),
        ]
        for change, needle in cases:
            r = copy.deepcopy(recipe_dict())
            change(r)
            text = "\n".join(fixes.check_recipe(r))
            self.assertIn(needle, text, msg=needle)
        self.assertTrue(fixes.check_recipe({"format": "other"}))

    def test_codes_and_sql(self):
        r = recipe_dict()
        self.assertEqual(fixes.drain_codes(r), {"rybinsk": 1, "uglich": 2, "kureyka": 3})
        sql = fixes.lakes_sql(r)
        self.assertIn("WHEN 11 THEN 1 WHEN 12 THEN 1 WHEN 13 THEN 2", sql)
        self.assertIn("WHERE ne_id IN (11, 12, 13)", sql)
        self.assertEqual(fixes.hydrolakes_codes(r), {1167: 2, 1058: 3})
        self.assertEqual(fixes.hydrolakes_where(r), "Hylak_id IN (1167, 1058)")
        ids = b"".join(v.to_bytes(4, "little") for v in (0, 1058, 1167, 99))
        self.assertEqual(fixes.hydrolakes_raster_codes(ids, fixes.hydrolakes_codes(r)), bytes([0, 3, 2, 0]))
        r["fixes"] = [f for f in r["fixes"] if "hydrolakes" not in f]
        self.assertIsNone(fixes.hydrolakes_where(r))

    def test_merge_keeps_lake_codes_on_lakes_and_hydrolakes_codes_on_land(self):
        land, sea, lake = fixes.stage1.WATER_LAND, fixes.stage1.WATER_SEA, fixes.stage1.WATER_LAKE
        water = bytes([lake, lake, land, land, sea, lake, land])
        ne = bytes([1, 0, 1, 0, 1, 0, 0])
        hl = bytes([2, 2, 2, 3, 3, 0, 0])
        # NE code on lake; HydroLAKES code only on land (never a natural lake or the sea)
        self.assertEqual(fixes.merge_codes(ne, hl, water), bytes([1, 0, 2, 3, 0, 0, 0]))

    def test_descriptor_matches_the_stage_2_reader(self):
        r = recipe_dict()
        canvas = fixes.stage1.PROJECTIONS["eqc"].canvas
        pixels = {"rybinsk": 900, "uglich": 0, "kureyka": 380, "caspian": (2400, 2600)}
        d = fixes.descriptor(r, "eqc", canvas, "ab" * 32, pixels, {})
        self.assertEqual(d["format"], "patriarch-geo-physical-fixes")
        self.assertEqual(d["raster"], {"path": "physical_fixes.u8", "type": "uint8", "sha256": "ab" * 32})
        self.assertEqual(d["fixes"][0]["code"], 1)
        self.assertEqual(d["format_version"], 3)
        self.assertEqual(d["fixes"][1]["sources"], ["natural-earth-10m-physical"])  # atlas is no manifest source
        self.assertEqual(d["fixes"][1]["refs"], ["ne-lakes", "atlas"])
        self.assertEqual(d["fixes"][0]["confidence"], "documented")
        self.assertEqual(d["fixes"][0]["note"], "25,4 км³ / 4580 км²")
        self.assertEqual(d["references"][1], {"key": "atlas", "text": "an atlas"})
        self.assertEqual(d["fixes"][0]["lower_m"], 6)
        self.assertEqual(d["fixes"][1]["hydrolakes"], [1167])
        self.assertNotIn("ne_lakes", d["fixes"][2])
        self.assertEqual(d["fixes"][2]["pixels"], 380)
        self.assertEqual((d["fixes"][3]["x"], d["fixes"][3]["y"], d["fixes"][3]["level_m"]), (2400, 2600, -26))
        self.assertEqual(d["fixes"][4]["river_keys"], ["moscow-canal"])

    def test_check_command(self):
        self.assertEqual(fixes.main(["check"]), 0)

    def test_links_to_the_manifest(self):
        manifest = json.loads(fixes.geo_manifest.DEFAULT_MANIFEST.read_text(encoding="utf-8"))
        repo = json.loads(fixes.RECIPE_PATH.read_text(encoding="utf-8"))
        self.assertEqual(fixes.check_manifest_links(repo, manifest), [])
        self.assertTrue(repo["manifest_sources"])
        # every fix of the repository recipe that drains a lake is built from a manifest data set
        for f in repo["fixes"]:
            if f["kind"] == "drain":
                self.assertTrue(fixes.fix_manifest_sources(repo, f), f["id"])
        bad = copy.deepcopy(repo)
        bad["manifest_sources"]["ne-lakes"] = "no-such-source"
        self.assertEqual(len(fixes.check_manifest_links(bad, manifest)), 1)
        rejected = {"sources": [{"id": "natural-earth-10m-physical", "status": "rejected"}]}
        self.assertEqual(len(fixes.check_manifest_links(recipe_dict(), rejected)), 1)

    def test_bad_manifest_sources(self):
        r = recipe_dict()
        r["manifest_sources"] = {"unknown-key": "natural-earth-10m-physical"}
        self.assertTrue(any("manifest_sources" in e for e in fixes.check_recipe(r)))


if __name__ == "__main__":
    unittest.main()
