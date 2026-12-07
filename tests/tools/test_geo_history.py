"""Tests for tools/geo/history.py (Geo-7): pure logic only (no GDAL, no network)."""

import array
import importlib.util
import json
import struct
import sys
import unittest
import zlib
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
SCRIPT = REPO_ROOT / "tools" / "geo" / "history.py"
spec = importlib.util.spec_from_file_location("geo_history_under_test", SCRIPT)
history = importlib.util.module_from_spec(spec)
sys.modules[spec.name] = history  # dataclasses looks the module up by name
spec.loader.exec_module(history)
stage1 = history.stage1

DATE = (1703, 1, 12)


def recipe_dict():
    return {
        "format": history.RECIPE_FORMAT,
        "format_version": 1,
        "date": "1703-01-12",
        "corrections": "c.geojson",
        "zones": [
            {"key": "sweden", "polity": "sweden", "relation": 1, "version": 3, "color": "#4a72a8"},
            {"key": "russia", "polity": "russia", "relation": 2, "version": 5, "color": "#4e7d3a", "seed_prefix": "ru"},
        ],
    }


def corrections_dict():
    return {
        "type": "FeatureCollection",
        "features": [
            {
                "type": "Feature",
                "properties": {"id": "fort", "zone": "russia", "confidence": "approximate", "from": "1702-10-11",
                               "source": "a treaty", "note": "why"},
                "geometry": {"type": "Polygon", "coordinates": [[[30, 59], [31, 59], [31, 60], [30, 59]]]},
            }
        ],
    }


class DatesTest(unittest.TestCase):
    def test_parse_date_fills_start_and_end(self):
        self.assertEqual(history.parse_date("1703"), (1703, 1, 1))
        self.assertEqual(history.parse_date("1703", end=True), (1703, 12, 31))
        self.assertEqual(history.parse_date("1703-05"), (1703, 5, 1))
        self.assertEqual(history.parse_date("0860"), (860, 1, 1))
        self.assertIsNone(history.parse_date("-0500"))
        self.assertIsNone(history.parse_date("c. 1700"))
        self.assertIsNone(history.parse_date(None))

    def test_valid_on(self):
        self.assertTrue(history.valid_on({"start_date": "1156"}, DATE))
        self.assertTrue(history.valid_on({"start_date": "1611", "end_date": "1703"}, DATE))  # Nyen, until May
        self.assertFalse(history.valid_on({"start_date": "1703-05-27"}, DATE))  # St Petersburg
        self.assertFalse(history.valid_on({"start_date": "1500", "end_date": "1702-12-31"}, DATE))
        self.assertFalse(history.valid_on({"start_date": "1500", "end_date": "junk"}, DATE))
        self.assertFalse(history.valid_on({}, DATE))


class KeysTest(unittest.TestCase):
    def test_translit(self):
        self.assertEqual(history.translit("Москва"), "moskva")
        self.assertEqual(history.translit("Переславль-Залесский"), "pereslavl-zalesskii")
        self.assertEqual(history.translit("Кіевъ"), "kiev")
        self.assertEqual(history.seed_key("ru", "Нижний Новгород"), "ru-nizhnii-novgorod")
        self.assertLessEqual(len(history.seed_key("ru", "Югская Дорофеевская пустынь и ещё длинное имя")), 32)


class RecipeTest(unittest.TestCase):
    def test_valid_recipe(self):
        self.assertEqual(history.check_recipe(recipe_dict(), corrections_dict()), [])

    def test_errors(self):
        r = recipe_dict()
        r["zones"][1]["key"] = "sweden"
        r["zones"][0]["color"] = "#ABCDEF"
        r["zones"][1]["relation"] = 1
        c = corrections_dict()
        c["features"][0]["properties"]["confidence"] = "maybe"
        c["features"][0]["properties"]["zone"] = "persia"
        del c["features"][0]["properties"]["source"]
        text = "\n".join(history.check_recipe(r, c))
        for needle in ("repeats", "color", "relation 1 repeats", "confidence", "persia", "source is required"):
            self.assertIn(needle, text)

    def test_unclaimed_is_reserved(self):
        r = recipe_dict()
        r["zones"][0]["key"] = "unclaimed"
        self.assertTrue(history.check_recipe(r, corrections_dict()))

    def test_polity_links(self):
        pd = 'hist_polity "russia" {\n  zone = "russia"\n}\nhist_polity "sweden" {\n  zone = "sweden"\n}\n'
        self.assertEqual(history.check_polity_links(recipe_dict(), [pd]), [])
        bad = pd.replace('zone = "sweden"', 'zone = "svea"')
        self.assertTrue(any("svea" in e for e in history.check_polity_links(recipe_dict(), [bad])))
        self.assertTrue(any("sweden" in e for e in history.check_polity_links(recipe_dict(), [pd.split("hist_polity \"sweden\"")[0]])))

    def test_shipped_recipe_is_valid(self):
        data = json.loads(history.RECIPE_PATH.read_text(encoding="utf-8"))
        corrections = json.loads((history.RECIPE_PATH.parent / data["corrections"]).read_text(encoding="utf-8"))
        seats = json.loads((history.RECIPE_PATH.parent / data["seats"]).read_text(encoding="utf-8"))
        self.assertEqual(history.check_recipe(data, corrections, seats), [])
        texts = [f.read_text(encoding="utf-8") for f in sorted(history.RECIPE_PATH.parent.glob("*.pd"))]
        self.assertEqual(history.check_polity_links(data, texts), [])
        recipe = history.load_recipe()
        self.assertEqual(recipe.date, (1703, 1, 12))
        self.assertEqual(recipe.zones[-1].key, "russia")  # burnt last (#815 C: no zones of its own lands)
        self.assertIsNotNone(recipe.growth)
        self.assertNotIn("about", recipe.growth)

    def test_growth_weights(self):
        r = recipe_dict()
        r["growth"] = {"about": "why", "step": 100, "climb_per_m": 40, "relief_radius": 6, "river_per_class": 200}
        self.assertEqual(history.check_recipe(r, corrections_dict()), [])
        r["growth"] = {"climb_per_m": -1, "relief_radius": 33, "rivers": 5, "bog": True}
        text = "\n".join(history.check_recipe(r, corrections_dict()))
        for needle in ("step is required", "climb_per_m must be", "relief_radius must be", "rivers is not", "bog must"):
            self.assertIn(needle, text)
        r["growth"] = [100]
        self.assertIn("recipe: growth must be an object", history.check_recipe(r, corrections_dict()))

    def test_descriptor_carries_the_growth(self):
        canvas = stage1.PROJECTIONS["eqc"].canvas
        recipe = history.Recipe(DATE, [], {}, Path("c.geojson"), growth={"step": 100, "bog": 7})
        d = history.zones_descriptor(recipe, "eqc", canvas, "0" * 64, [], {})
        self.assertEqual(d["format_version"], 2)
        self.assertEqual(d["growth"], {"step": 100, "bog": 7})
        plain = history.zones_descriptor(history.Recipe(DATE, [], {}, Path("c.geojson")), "eqc", canvas, "0" * 64, [], {})
        self.assertNotIn("growth", plain)

    def test_query_files_of_the_recipe(self):
        recipe = history.load_recipe()
        files = history.query_files(recipe)
        self.assertEqual(len(files), sum(1 for z in recipe.zones if z.relation) + 1)
        self.assertTrue(all(f["url"].startswith(history.OVERPASS + "?data=") for f in files))
        self.assertIn("rel(2851289)", history.relation_query(2851289))
        manifest = json.loads((REPO_ROOT / "data-sources" / "geodata.manifest.json").read_text(encoding="utf-8"))
        entry = next(s for s in manifest["sources"] if s["id"] == history.OHM_SOURCE)
        self.assertEqual(entry["files"], [])  # Overpass answers have no stable hash: history.py fetch
        history.check_source_status(manifest, allow_unverified=True)
        with self.assertRaises(history.HistoryError):
            history.check_source_status(manifest, allow_unverified=False)

    def test_relation_version(self):
        xml = '<osm><node id="1"/><relation id="42" version="7" timestamp="x"></relation></osm>'
        self.assertEqual(history.relation_version(xml, 42), 7)
        self.assertIsNone(history.relation_version(xml, 4))


class SeedsTest(unittest.TestCase):
    def test_places_on_date(self):
        data = {"elements": [
            {"type": "node", "id": 3, "lon": 37.6, "lat": 55.7, "tags": {"name": "Москва", "start_date": "1147"}},
            {"type": "node", "id": 2, "lon": 30.3, "lat": 59.9, "tags": {"name": "СПб", "start_date": "1703-05-27"}},
            {"type": "node", "id": 1, "lon": 36.0, "lat": 50.0, "tags": {"name": "X", "name:ru": "Харьков", "start_date": "1654"}},
            {"type": "node", "id": 4, "lon": 36.0, "lat": 50.0, "tags": {"start_date": "1654"}},
        ]}
        places = history.places_on(data, DATE)
        self.assertEqual([p.name for p in places], ["Харьков", "Москва"])

    def test_pixel_of(self):
        canvas = stage1.Canvas(width=8, height=4, pixel_size_mm=1_000_000)
        self.assertEqual(history.pixel_of(0.0, 0.0, canvas), (4, 2))
        self.assertEqual(history.pixel_of(-4000.0, 1999.0, canvas), (0, 0))
        self.assertIsNone(history.pixel_of(5000.0, 0.0, canvas))

    def test_pick_seeds(self):
        canvas = stage1.Canvas(width=8, height=4, pixel_size_mm=1_000_000)
        zones = array.array("H", [1, 1, 1, 0, 2, 2, 2, 2] * 4)
        recipe_zones = [
            history.Zone(1, "sweden", 0, 1, 1, None),
            history.Zone(2, "russia", 0, 2, 1, "ru"),
        ]
        places = [
            history.Place(10, "Москва", 0, 0),
            history.Place(11, "Москва", 0, 0),       # same name, another pixel -> key -2
            history.Place(12, "Тверь", 0, 0),        # same pixel as 10 -> dropped
            history.Place(13, "Нарва", 0, 0),        # Swedish zone -> not a seed
            history.Place(14, "Псков", 0, 0),        # sea pixel next to Russia -> snapped zone
        ]
        pixels = [(5, 1), (6, 2), (5, 1), (1, 1), (3, 0)]
        seeds, notes = history.pick_seeds(places, pixels, zones, canvas, recipe_zones)
        self.assertEqual([s.key for s in seeds], ["ru-moskva", "ru-moskva-2", "ru-pskov"])
        self.assertEqual(seeds[0].source, "ohm:node/10")
        self.assertEqual(len(notes), 1)
        self.assertIn("Тверь", notes[0])
        self.assertEqual(seeds[2].zone, 2)


def seats_dict():
    def seat(key, name, lon, lat, kind="town", unit="a_uezd"):
        return {"type": "Feature", "geometry": {"type": "Point", "coordinates": [lon, lat]},
                "properties": {"key": key, "name": name, "kind": kind, "unit": unit, "region": "centre",
                               "sources": ["gotye_1906"], "confidence": "documented"}}
    return {
        "type": "FeatureCollection",
        "format": history.SEATS_FORMAT,
        "features": [
            {"type": "Feature", "properties": {"region": "centre", "name": "Centre"},
             "geometry": {"type": "Polygon", "coordinates": [[[30, 50], [40, 50], [40, 60], [30, 60], [30, 50]]]}},
            seat("ru-a", "А", 35.0, 55.0),
            seat("ru-b", "Б", 36.0, 56.0, kind="split"),
        ],
    }


class OwnSeatsTest(unittest.TestCase):
    def test_valid_seats(self):
        r = recipe_dict()
        r["seats"] = "s.geojson"
        self.assertEqual(history.check_recipe(r, corrections_dict(), seats_dict()), [])

    def test_seat_errors(self):
        s = seats_dict()
        s["features"][2]["properties"].update(key="ru-a", kind="village", confidence="sure", sources=[], region="south")
        del s["features"][1]["properties"]["unit"]
        s["features"].append({"type": "Feature", "properties": {}, "geometry": {"type": "LineString", "coordinates": []}})
        text = "\n".join(history.check_seats(s))
        for needle in ("unique province key", "kind", "confidence", "sources", "unit", "'south' has no coverage",
                       "Point (seat) or a Polygon"):
            self.assertIn(needle, text)
        self.assertTrue(history.check_seats({"type": "FeatureCollection"}))  # no format

    def test_unit_links(self):
        pd = ('hist_unit "a_uezd" {\n    seat = "ru-a"\n    provinces = [ "ru-a", "ru-b" ]\n}\n')
        self.assertEqual(history.check_unit_links(seats_dict(), [pd]), [])
        text = "\n".join(history.check_unit_links(seats_dict(), [pd.replace('"ru-a", "ru-b"', '"ru-a"')]))
        self.assertIn("'ru-b'", text)
        text = "\n".join(history.check_unit_links(seats_dict(), [pd.replace('seat = "ru-a"', 'seat = "ru-b"')]))
        self.assertIn("split point", text)
        self.assertIn("not defined", "\n".join(history.check_unit_links(seats_dict(), [""])))

    def test_inside_polygon(self):
        square = [[[0, 0], [10, 0], [10, 10], [0, 10], [0, 0]], [[4, 4], [6, 4], [6, 6], [4, 6], [4, 4]]]
        self.assertTrue(history.inside_polygon(1, 1, square))
        self.assertFalse(history.inside_polygon(5, 5, square))  # in the hole
        self.assertFalse(history.inside_polygon(11, 5, square))

    def test_own_seeds_replace_places(self):
        canvas = stage1.Canvas(width=8, height=4, pixel_size_mm=1_000_000)
        zones = array.array("H", [1, 1, 1, 0, 2, 2, 2, 2] * 4)
        recipe_zones = [history.Zone(1, "sweden", 0, 1, 1, None), history.Zone(2, "russia", 0, 2, 1, "ru")]
        seats, cover = history.seats_of(seats_dict())
        self.assertEqual([s.key for s in seats], ["ru-a", "ru-b"])
        self.assertEqual(len(cover), 1)
        own = history.own_seeds(seats, [(5, 1), (3, 2)], zones, canvas, recipe_zones)  # ru-b: coast, snapped
        self.assertEqual([(s.key, s.zone, s.source) for s in own], [("ru-a", 2, "hist:gotye_1906"), ("ru-b", 2, "hist:gotye_1906")])
        places = [history.Place(10, "А", 0, 0), history.Place(11, "Тверь", 0, 0)]
        seeds, notes = history.pick_seeds(places, [(6, 2), (5, 1)], zones, canvas, recipe_zones, own)
        self.assertEqual([s.key for s in seeds], ["ru-a", "ru-a-2", "ru-b"])  # Тверь on the pixel of ru-a
        self.assertIn("Тверь", notes[0])
        with self.assertRaises(history.HistoryError):
            history.own_seeds(seats, [(1, 1), None], zones, canvas, recipe_zones)  # Swedish land, off canvas
        with self.assertRaises(history.HistoryError):
            history.own_seeds(seats, [(5, 1), (5, 1)], zones, canvas, recipe_zones)  # one pixel

    def test_shipped_seats(self):
        recipe = history.load_recipe()
        self.assertIsNotNone(recipe.seats)
        texts = [f.read_text(encoding="utf-8") for f in sorted(history.RECIPE_PATH.parent.glob("*.pd"))]
        self.assertEqual(history.check_unit_links(recipe.seats, texts), [])
        seats, cover = history.seats_of(recipe.seats)
        self.assertGreaterEqual(len(seats), 100)
        for seat in seats:  # every seat lies in a coverage region (so it replaces the OHM towns around it)
            self.assertTrue(any(history.inside_polygon(seat.lon, seat.lat, rings) for rings in cover), seat.key)


class PngTest(unittest.TestCase):
    def test_png_bytes(self):
        data = history.png_bytes(2, 1, [b"\x01\x02\x03\x04\x05\x06"])
        self.assertTrue(data.startswith(b"\x89PNG\r\n\x1a\n"))
        self.assertEqual(struct.unpack(">II", data[16:24]), (2, 1))
        idat = data.index(b"IDAT")
        length = struct.unpack(">I", data[idat - 4:idat])[0]
        self.assertEqual(zlib.decompress(data[idat + 4:idat + 4 + length]), b"\x00\x01\x02\x03\x04\x05\x06")


if __name__ == "__main__":
    unittest.main()
