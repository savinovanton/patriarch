#!/usr/bin/env python3
"""Historical zones of the start date (Geo-7, docs/dev/history-1703.md).

Turns the polity polygons of OpenHistoricalMap (CC0) valid on the start date, plus our own
corrections, into the zone raster that `mapgen --import STAGE1DIR OUT --zones zones.json` splits into
provinces (src/mapdata/province_zones.hpp):

    data/history/1703/zones.json (recipe)  +  cache/openhistoricalmap/*.osm|json  +  <work>/<proj>/stage1.json
      ->  history.py build  ->  <work>/<proj>/zones.u16 + zones.json (seeds of provinces)

Province seats: the dated towns of OHM, except inside the coverage regions of the recipe's seats file
(seats.geojson, Geo-19): there the own table of uezd centres (towns, ostrogs and split points of large
uezds, each with its hist_unit, sources and confidence) replaces the OHM towns.

Province growth (Geo-24): the recipe's "growth" weights go to zones.json; mapgen then grows every
province from its seat by the cheapest path, where a climb, a river crossing and a bog cost more than a
step over flat land, so borders settle on watersheds and rivers (docs/dev/history-1703.md section 16).

Commands:
    check                       validate the recipe, the corrections and the seats (no network, no GDAL; CI)
    fetch                       download the OHM relations and towns of the recipe into the cache
    build --work DIR            rasterize the zones and pick the province seats (needs GDAL)
    preview --work DIR --out P  PNG of the zones over the relief with the seats (no GDAL)

Overpass answers carry a timestamp, so their SHA-256 changes on every download: the manifest entry
`openhistoricalmap` lists no files (fetch.py would refuse files without a hash), `history.py fetch`
downloads the queries of the recipe, and the recipe pins the version of every relation instead
(`build` refuses a cached relation of another version unless --allow-version-drift). The SHA-256 of
what was used goes to the provenance of zones.json.
"""

from __future__ import annotations

import argparse
import array
import json
import re
import struct
import sys
import urllib.parse
import zlib
from dataclasses import dataclass
from pathlib import Path
from typing import Iterable, Mapping, Sequence

_HERE = Path(__file__).resolve().parent
if str(_HERE) not in sys.path:
    sys.path.insert(0, str(_HERE))

import fetch  # noqa: E402
import geo_manifest  # noqa: E402
import stage1  # noqa: E402

REPO_ROOT = geo_manifest.REPO_ROOT
RECIPE_PATH = REPO_ROOT / "data" / "history" / "1703" / "zones.json"
RECIPE_FORMAT = "patriarch-history-zones-recipe"
ZONES_FORMAT = "patriarch-geo-zones"  # read by pat::mapdata::read_zones
FORMAT_VERSION = 2  # zones.json for mapgen: version 2 carries the growth weights (Geo-24)
ZONES_FILE = "zones.json"
RASTER_FILE = "zones.u16"
OHM_SOURCE = "openhistoricalmap"
OVERPASS = "https://overpass-api.openhistoricalmap.org/api/interpreter"
PLACES_FILE = "places-city-town.json"

ZONE_KEY = re.compile(r"^[a-z0-9-]{1,24}$")
SEED_KEY = re.compile(r"^[a-z0-9-]{1,32}$")
COLOR = re.compile(r"^#[0-9a-f]{6}$")
CONFIDENCE = ("documented", "reconstructed", "approximate")
SEATS_FORMAT = "patriarch-history-seats"
SEAT_KINDS = ("town", "ostrog", "split")  # split: a point dividing a large uezd (#814 A), not its seat
UNIT_ID = re.compile(r"^[a-z0-9_]+$")
SNAP_WINDOW = 3  # pixels around a seat with no zone (coastal towns) searched for a seeded zone


class HistoryError(Exception):
    """Problem in the recipe, the cache or the inputs (exit code 2)."""


# --------------------------------------------------------------------------------------
# Dates (OpenHistoricalMap start_date / end_date)
# --------------------------------------------------------------------------------------


def parse_date(text: object, end: bool = False) -> tuple[int, int, int] | None:
    """'1703', '1703-05', '1703-05-27' (also '0860') -> (y, m, d). A year or month alone means its first
    day for a start and its last day for an end. BCE dates ('-0500') and junk -> None."""
    if not isinstance(text, str):
        return None
    m = re.fullmatch(r"(\d{1,4})(?:-(\d\d))?(?:-(\d\d))?", text.strip())
    if not m:
        return None
    year = int(m.group(1))
    month = int(m.group(2)) if m.group(2) else (12 if end else 1)
    day = int(m.group(3)) if m.group(3) else (31 if end else 1)
    return year, month, day


def valid_on(tags: Mapping[str, str], date: tuple[int, int, int]) -> bool:
    """True when an OHM object with these tags exists on `date` (start inclusive, end inclusive)."""
    start = parse_date(tags.get("start_date"))
    if start is None or start > date:
        return False
    if "end_date" not in tags:
        return True
    end = parse_date(tags.get("end_date"), end=True)
    return end is not None and end >= date


# --------------------------------------------------------------------------------------
# Keys
# --------------------------------------------------------------------------------------

_TRANSLIT = {
    "а": "a", "б": "b", "в": "v", "г": "g", "д": "d", "е": "e", "ё": "e", "ж": "zh", "з": "z", "и": "i",
    "й": "i", "к": "k", "л": "l", "м": "m", "н": "n", "о": "o", "п": "p", "р": "r", "с": "s", "т": "t",
    "у": "u", "ф": "f", "х": "kh", "ц": "ts", "ч": "ch", "ш": "sh", "щ": "shch", "ъ": "", "ы": "y",
    "ь": "", "э": "e", "ю": "iu", "я": "ia", "і": "i", "ї": "i", "є": "e", "ѣ": "e", "ґ": "g", "ў": "u",
}  # fmt: skip


def translit(text: str) -> str:
    """Russian (also Ukrainian, Belarusian, pre-reform) Cyrillic -> ASCII, other letters folded."""
    out = "".join(_TRANSLIT.get(ch, ch) for ch in text.lower())
    return stage1.slug_key(out) if out else "-"


def seed_key(prefix: str, name: str, max_len: int = 32) -> str:
    base = translit(name)
    key = f"{prefix}-{base}"[:max_len].strip("-")
    return key


# --------------------------------------------------------------------------------------
# Recipe
# --------------------------------------------------------------------------------------


@dataclass(frozen=True)
class Zone:
    id: int
    key: str
    color_rgb: int
    relation: int | None
    version: int | None
    seed_prefix: str | None


@dataclass(frozen=True)
class Recipe:
    date: tuple[int, int, int]
    zones: list[Zone]
    corrections: dict  # GeoJSON FeatureCollection
    corrections_path: Path
    seats: dict | None = None  # GeoJSON FeatureCollection of the own seats (format SEATS_FORMAT)
    seats_path: Path | None = None
    growth: dict | None = None  # weights of the province growth (GROWTH_LIMITS), copied to zones.json


# Weights of the weighted province growth (Geo-24, pat::mapdata::ZoneGrowth): name -> (least, largest).
# "step" is required in a "growth" object, the others default to 0; "about" may explain them.
GROWTH_LIMITS = {
    "step": (1, 10000),
    "climb_per_m": (0, 10000),
    "relief_radius": (0, 32),
    "river_per_class": (0, 10000),
    "river_min_class": (0, 255),
    "bog": (0, 10000),
}


def check_growth(growth: object) -> list[str]:
    """Problems of the recipe's "growth" object (empty list = fine)."""
    if not isinstance(growth, dict):
        return ["recipe: growth must be an object"]
    errors = []
    if "step" not in growth:
        errors.append("recipe: growth.step is required")
    for name, value in growth.items():
        if name == "about":
            if not isinstance(value, str):
                errors.append("recipe: growth.about must be a string")
            continue
        limits = GROWTH_LIMITS.get(name)
        if limits is None:
            errors.append(f"recipe: growth.{name} is not a known weight ({', '.join(GROWTH_LIMITS)})")
        elif isinstance(value, bool) or not isinstance(value, int) or not limits[0] <= value <= limits[1]:
            errors.append(f"recipe: growth.{name} must be an integer {limits[0]}..{limits[1]}")
    return errors


def load_json(path: Path) -> object:
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError) as exc:
        raise HistoryError(f"cannot read {path}: {exc}") from exc


def check_recipe(data: object, corrections: object, seats: object = None) -> list[str]:
    """All problems of the recipe, the corrections file and the seats file (empty list = fine)."""
    errors: list[str] = []
    if not isinstance(data, dict) or data.get("format") != RECIPE_FORMAT or data.get("format_version") != 1:
        return [f"recipe: format must be {RECIPE_FORMAT} version 1"]
    if parse_date(data.get("date")) is None:
        errors.append("recipe: date must be YYYY-MM-DD (Gregorian, as OpenHistoricalMap)")
    if "growth" in data:
        errors += check_growth(data["growth"])
    zones = data.get("zones")
    if not isinstance(zones, list) or not zones:
        return errors + ["recipe: zones must be a non-empty list"]
    keys: set[str] = set()
    relations: set[int] = set()
    for i, z in enumerate(zones):
        where = f"recipe: zones[{i}]"
        if not isinstance(z, dict):
            errors.append(f"{where} must be an object")
            continue
        key = z.get("key")
        if not isinstance(key, str) or not ZONE_KEY.match(key) or key == "unclaimed":
            errors.append(f"{where}: key must match [a-z0-9-]{{1,24}} and not be 'unclaimed'")
        elif key in keys:
            errors.append(f"{where}: key '{key}' repeats")
        else:
            keys.add(key)
        if not isinstance(z.get("color"), str) or not COLOR.match(z["color"]):
            errors.append(f"{where}: color must be #rrggbb (lower case)")
        rel = z.get("relation")
        if rel is not None:
            if not isinstance(rel, int) or rel <= 0 or not isinstance(z.get("version"), int):
                errors.append(f"{where}: relation and version must be positive integers")
            elif rel in relations:
                errors.append(f"{where}: relation {rel} repeats")
            else:
                relations.add(rel)
        prefix = z.get("seed_prefix")
        if prefix is not None and (not isinstance(prefix, str) or not re.fullmatch(r"[a-z]{2,4}", prefix)):
            errors.append(f"{where}: seed_prefix must be 2-4 latin letters")
        if not isinstance(z.get("polity"), str) or not z["polity"]:
            errors.append(f"{where}: polity (id of a hist_polity in data/history/1703) is required")
    if not isinstance(corrections, dict) or corrections.get("type") != "FeatureCollection":
        return errors + ["corrections: must be a GeoJSON FeatureCollection"]
    ids: set[str] = set()
    for i, f in enumerate(corrections.get("features", [])):
        p = f.get("properties", {}) if isinstance(f, dict) else {}
        where = f"corrections: features[{i}]"
        fid = p.get("id")
        if not isinstance(fid, str) or not ZONE_KEY.match(fid) or fid in ids:
            errors.append(f"{where}: id must be a unique [a-z0-9-] key")
        ids.add(fid if isinstance(fid, str) else "")
        if p.get("zone") not in keys:
            errors.append(f"{where}: zone '{p.get('zone')}' is not a zone of the recipe")
        if p.get("confidence") not in CONFIDENCE:
            errors.append(f"{where}: confidence must be one of {', '.join(CONFIDENCE)}")
        for field in ("source", "from", "note"):
            if not isinstance(p.get(field), str) or not p[field]:
                errors.append(f"{where}: {field} is required")
        geom = f.get("geometry") if isinstance(f, dict) else None
        if not isinstance(geom, dict) or geom.get("type") not in {"Polygon", "MultiPolygon"}:
            errors.append(f"{where}: geometry must be a Polygon or MultiPolygon")
    if data.get("seats") is not None:
        errors += check_seats(seats)
    return errors


def check_seats(seats: object) -> list[str]:
    """Problems of the seats file: Point features are seats (unique province key, name, kind, hist_unit,
    region, sources, confidence), Polygon features are the coverage regions where the seats replace the
    OHM towns (unique region key, name)."""
    if not isinstance(seats, dict) or seats.get("type") != "FeatureCollection" or seats.get("format") != SEATS_FORMAT:
        return [f"seats: must be a GeoJSON FeatureCollection with format {SEATS_FORMAT}"]
    errors: list[str] = []
    regions: set[str] = set()
    used_regions: set[str] = set()
    keys: set[str] = set()
    for i, f in enumerate(seats.get("features", [])):
        p = f.get("properties", {}) if isinstance(f, dict) else {}
        geom = f.get("geometry") if isinstance(f, dict) else None
        kind = geom.get("type") if isinstance(geom, dict) else None
        where = f"seats: features[{i}]"
        if kind == "Polygon":
            key = p.get("region")
            if not isinstance(key, str) or not ZONE_KEY.match(key) or key in regions:
                errors.append(f"{where}: region must be a unique [a-z0-9-] key")
            regions.add(key if isinstance(key, str) else "")
            if not isinstance(p.get("name"), str) or not p["name"]:
                errors.append(f"{where}: name is required")
            continue
        if kind != "Point":
            errors.append(f"{where}: geometry must be a Point (seat) or a Polygon (coverage region)")
            continue
        coords = geom.get("coordinates")
        if not (isinstance(coords, list) and len(coords) == 2 and all(isinstance(c, (int, float)) for c in coords)
                and -180 <= coords[0] <= 360 and -90 <= coords[1] <= 90):
            errors.append(f"{where}: coordinates must be [lon, lat]")
        key = p.get("key")
        if not isinstance(key, str) or not SEED_KEY.match(key) or key in keys:
            errors.append(f"{where}: key must be a unique province key [a-z0-9-]{{1,32}}")
        keys.add(key if isinstance(key, str) else "")
        if not isinstance(p.get("name"), str) or not p["name"]:
            errors.append(f"{where}: name is required")
        if p.get("kind") not in SEAT_KINDS:
            errors.append(f"{where}: kind must be one of {', '.join(SEAT_KINDS)}")
        if not isinstance(p.get("unit"), str) or not UNIT_ID.match(p["unit"]):
            errors.append(f"{where}: unit (id of a hist_unit) is required")
        sources = p.get("sources")
        if not isinstance(sources, list) or not sources or not all(isinstance(x, str) and UNIT_ID.match(x) for x in sources):
            errors.append(f"{where}: sources must be a non-empty list of hist_source ids")
        if p.get("confidence") not in CONFIDENCE:
            errors.append(f"{where}: confidence must be one of {', '.join(CONFIDENCE)}")
        if "disputed" in p and not isinstance(p["disputed"], bool):
            errors.append(f"{where}: disputed must be true or false")
        used_regions.add(p.get("region") if isinstance(p.get("region"), str) else "")
    for region in sorted(used_regions - regions):
        errors.append(f"seats: region '{region}' has no coverage polygon")
    return errors


UNIT_OBJECT = re.compile(r'^hist_unit "([a-z0-9_]+)"\s*\{(.*?)^\}', re.M | re.S)
PROVINCES_FIELD = re.compile(r"\bprovinces\s*=\s*\[([^\]]*)\]")
SEAT_FIELD = re.compile(r'\bseat\s*=\s*"([^"]*)"')


def check_unit_links(seats: Mapping, pd_texts: Iterable[str]) -> list[str]:
    """Every seat names a hist_unit of the same directory that lists its key in `provinces`; a unit's
    `seat` that is a key of the seats file is a town or an ostrog, not a split point (a light text scan
    of the .pd files; the full checks are contentlint's)."""
    units: dict[str, tuple[set[str], str | None]] = {}
    for text in pd_texts:
        for m in UNIT_OBJECT.finditer(text):
            provinces = PROVINCES_FIELD.search(m.group(2))
            seat = SEAT_FIELD.search(m.group(2))
            keys = set(re.findall(r'"([^"]*)"', provinces.group(1))) if provinces else set()
            units[m.group(1)] = (keys, seat.group(1) if seat else None)
    errors = []
    kinds = {}
    for f in seats.get("features", []):
        p = f.get("properties", {})
        if f.get("geometry", {}).get("type") != "Point":
            continue
        kinds[p.get("key")] = p.get("kind")
        unit = units.get(p.get("unit"))
        if unit is None:
            errors.append(f"seat '{p.get('key')}': hist_unit '{p.get('unit')}' is not defined")
        elif p.get("key") not in unit[0]:
            errors.append(f"seat '{p.get('key')}': hist_unit '{p.get('unit')}' does not list it in provinces")
    for name, (_, seat) in sorted(units.items()):
        if seat in kinds and kinds[seat] == "split":
            errors.append(f"hist_unit '{name}': seat '{seat}' is a split point, not a town or an ostrog")
    return errors


POLITY_OBJECT = re.compile(r'^hist_polity "([a-z0-9_]+)"\s*\{(.*?)^\}', re.M | re.S)
ZONE_FIELD = re.compile(r'\bzone\s*=\s*"([^"]*)"')


def check_polity_links(data: Mapping, pd_texts: Iterable[str]) -> list[str]:
    """The recipe and the hist_polity objects of the same directory agree: every zone names an existing
    polity, and every polity `zone = "..."` is a zone of the recipe (a light text scan of the .pd files;
    the full schema checks are contentlint's)."""
    polities: dict[str, str | None] = {}
    for text in pd_texts:
        for m in POLITY_OBJECT.finditer(text):
            zone = ZONE_FIELD.search(m.group(2))
            polities[m.group(1)] = zone.group(1) if zone else None
    errors = []
    keys = {z.get("key") for z in data.get("zones", []) if isinstance(z, dict)}
    for z in data.get("zones", []):
        if isinstance(z, dict) and z.get("polity") not in polities:
            errors.append(f"recipe: zone '{z.get('key')}' names polity '{z.get('polity')}' that no hist_polity defines")
    for polity, zone in sorted(polities.items()):
        if zone is not None and zone not in keys:
            errors.append(f"hist_polity '{polity}': zone '{zone}' is not in the recipe")
    return errors


def load_recipe(path: Path = RECIPE_PATH) -> Recipe:
    data = load_json(path)
    corrections_path = path.parent / str(data.get("corrections", "") if isinstance(data, dict) else "")
    corrections = load_json(corrections_path)
    seats_path = path.parent / str(data["seats"]) if isinstance(data, dict) and data.get("seats") else None
    seats = load_json(seats_path) if seats_path else None
    errors = check_recipe(data, corrections, seats)
    if errors:
        raise HistoryError("; ".join(errors))
    zones = [
        Zone(
            id=i + 1,
            key=z["key"],
            color_rgb=int(z["color"][1:], 16),
            relation=z.get("relation"),
            version=z.get("version"),
            seed_prefix=z.get("seed_prefix"),
        )
        for i, z in enumerate(data["zones"])
    ]
    growth = {k: v for k, v in data["growth"].items() if k != "about"} if "growth" in data else None
    return Recipe(parse_date(data["date"]), zones, corrections, corrections_path, seats, seats_path, growth)  # type: ignore[arg-type]


# --------------------------------------------------------------------------------------
# Overpass queries (manifest files)
# --------------------------------------------------------------------------------------


def relation_query(relation: int) -> str:
    return f"[out:xml][timeout:600];(rel({relation});>;);out meta;"


def places_query(area: stage1.GeoBox = stage1.MAP_AREA) -> str:
    s, w, n = area.south_udeg / 1e6, area.west_udeg / 1e6, area.north_udeg / 1e6
    return f'[out:json][timeout:600];node["place"~"^(city|town)$"]({s:g},{w:g},{n:g},180);out body;'


def overpass_url(query: str) -> str:
    return OVERPASS + "?data=" + urllib.parse.quote(query, safe="")


def query_files(recipe: Recipe) -> list[dict]:
    """The Overpass downloads of the recipe: one file per relation plus the dated towns."""
    files = [
        {"path": f"rel-{z.relation}.osm", "url": overpass_url(relation_query(z.relation))}
        for z in recipe.zones
        if z.relation is not None
    ]
    files.append({"path": PLACES_FILE, "url": overpass_url(places_query())})
    return files


def ohm_cache(cache: Path) -> Path:
    return cache / OHM_SOURCE


def check_source_status(manifest: Mapping, allow_unverified: bool) -> None:
    entry = next((e for e in manifest.get("sources", []) if e.get("id") == OHM_SOURCE), None)
    if entry is None:
        raise HistoryError(f"source '{OHM_SOURCE}' is not in the manifest")
    status = entry.get("status")
    if status in {"rejected", "blocked-on-owner"}:
        raise HistoryError(f"source '{OHM_SOURCE}' is {status}: it may not be used")
    if status != "ready" and not allow_unverified:
        raise HistoryError(f"source '{OHM_SOURCE}' is {status}, not ready (pass --allow-unverified)")


def relation_version(osm_xml: str, relation: int) -> int | None:
    m = re.search(rf'<relation id="{relation}" version="(\d+)"', osm_xml)
    return int(m.group(1)) if m else None


# --------------------------------------------------------------------------------------
# Seeds (seats of provinces)
# --------------------------------------------------------------------------------------


@dataclass(frozen=True)
class Place:
    node: int
    name: str
    lon: float
    lat: float


def places_on(data: Mapping, date: tuple[int, int, int]) -> list[Place]:
    """City and town nodes of an Overpass JSON answer that exist on `date`, by node id."""
    out = []
    for e in data.get("elements", []):
        tags = e.get("tags", {})
        if e.get("type") != "node" or not valid_on(tags, date):
            continue
        name = tags.get("name:ru") or tags.get("name")
        if not name:
            continue
        out.append(Place(int(e["id"]), name, float(e["lon"]), float(e["lat"])))
    return sorted(out, key=lambda p: p.node)


def pixel_of(x_m: float, y_m: float, canvas: stage1.Canvas) -> tuple[int, int] | None:
    col = int((x_m * 1000 - canvas.origin_x_mm) // canvas.pixel_size_mm)
    row = int((canvas.origin_y_mm - y_m * 1000) // canvas.pixel_size_mm)
    if 0 <= col < canvas.width and 0 <= row < canvas.height:
        return col, row
    return None


def zone_near(zones: Sequence[int], width: int, height: int, col: int, row: int, wanted: set[int]) -> int:
    """Zone of the pixel if it is in `wanted`; 0 if it is in another zone; for a pixel without a zone
    (a coastal town drawn on water) the most frequent wanted zone within SNAP_WINDOW (ties: the smaller
    id), 0 when none."""
    here = zones[row * width + col]
    if here in wanted:
        return here
    if here != 0:
        return 0  # inside another (unseeded) zone: a town of a neighbour, never pulled across the border
    counts: dict[int, int] = {}
    for y in range(max(0, row - SNAP_WINDOW), min(height, row + SNAP_WINDOW + 1)):
        for x in range(max(0, col - SNAP_WINDOW), min(width, col + SNAP_WINDOW + 1)):
            z = zones[y * width + x]
            if z in wanted:
                counts[z] = counts.get(z, 0) + 1
    if not counts:
        return 0
    return min(counts, key=lambda z: (-counts[z], z))


@dataclass(frozen=True)
class Seed:
    key: str
    zone: int
    x: int
    y: int
    name: str
    source: str


def pick_seeds(
    places: Sequence[Place],
    pixels: Sequence[tuple[int, int] | None],
    zones: Sequence[int],
    canvas: stage1.Canvas,
    recipe_zones: Sequence[Zone],
    reserved: Sequence[Seed] = (),
) -> tuple[list[Seed], list[str]]:
    """Seeds in the zones that have a seed_prefix; returns (seeds sorted by key, notes on dropped places).
    `reserved` are the own seats (they come first and are returned too); a place on the pixel of a
    reserved seat or of a place with a smaller node id is dropped; equal keys get -2, -3 ..."""
    by_id = {z.id: z for z in recipe_zones}
    wanted = {z.id for z in recipe_zones if z.seed_prefix}
    notes: list[str] = []
    taken: dict[tuple[int, int], Place] = {(s.x, s.y): Place(0, s.name, 0.0, 0.0) for s in reserved}
    chosen: list[tuple[Place, int, tuple[int, int]]] = []
    for place, px in zip(places, pixels):
        if px is None:
            continue
        zone = zone_near(zones, canvas.width, canvas.height, px[0], px[1], wanted)
        if zone == 0:
            continue
        if px in taken:
            notes.append(f"{place.name} (node {place.node}) shares a pixel with {taken[px].name}: dropped")
            continue
        taken[px] = place
        chosen.append((place, zone, px))
    keys: set[str] = {s.key for s in reserved}
    seeds = list(reserved)
    for place, zone, px in chosen:
        base = seed_key(by_id[zone].seed_prefix or "x", place.name)
        key, n = base, 1
        while key in keys:
            n += 1
            key = f"{base[:29]}-{n}"
        keys.add(key)
        seeds.append(Seed(key, zone, px[0], px[1], place.name, f"ohm:node/{place.node}"))
    return sorted(seeds, key=lambda s: s.key), notes


def inside_polygon(lon: float, lat: float, rings: Sequence[Sequence[Sequence[float]]]) -> bool:
    """Even-odd test of a GeoJSON Polygon (outer ring and holes) in plain lon/lat."""
    inside = False
    for ring in rings:
        for (x1, y1), (x2, y2) in zip(ring, list(ring[1:]) + [ring[0]]):
            if (y1 > lat) != (y2 > lat) and lon < x1 + (lat - y1) * (x2 - x1) / (y2 - y1):
                inside = not inside
    return inside


@dataclass(frozen=True)
class Seat:
    key: str
    name: str
    lon: float
    lat: float
    sources: tuple[str, ...]


def seats_of(seats: Mapping | None) -> tuple[list[Seat], list[list]]:
    """(own seats by key, coverage polygons) of a checked seats file."""
    if not seats:
        return [], []
    out, cover = [], []
    for f in seats.get("features", []):
        geom, p = f["geometry"], f["properties"]
        if geom["type"] == "Polygon":
            cover.append(geom["coordinates"])
        else:
            lon, lat = geom["coordinates"]
            out.append(Seat(p["key"], p["name"], float(lon), float(lat), tuple(p["sources"])))
    return sorted(out, key=lambda s: s.key), cover


def own_seeds(
    seats: Sequence[Seat],
    pixels: Sequence[tuple[int, int] | None],
    zones: Sequence[int],
    canvas: stage1.Canvas,
    recipe_zones: Sequence[Zone],
) -> list[Seed]:
    """Seeds of the own seats; a seat off the canvas, outside the seeded zones or on the pixel of
    another seat is an error of the data (all are reported at once)."""
    wanted = {z.id for z in recipe_zones if z.seed_prefix}
    errors: list[str] = []
    taken: dict[tuple[int, int], str] = {}
    out = []
    for seat, px in zip(seats, pixels):
        zone = zone_near(zones, canvas.width, canvas.height, px[0], px[1], wanted) if px else 0
        if px is None or zone == 0:
            errors.append(f"seat '{seat.key}' ({seat.lon}, {seat.lat}) is not in a zone with a seed_prefix")
            continue
        if px in taken:
            errors.append(f"seats '{taken[px]}' and '{seat.key}' share a pixel")
            continue
        taken[px] = seat.key
        out.append(Seed(seat.key, zone, px[0], px[1], seat.name, "hist:" + "+".join(seat.sources)))
    if errors:
        raise HistoryError("; ".join(errors))
    return out


# --------------------------------------------------------------------------------------
# Build
# --------------------------------------------------------------------------------------


def read_u16(path: Path, count: int) -> array.array:
    data = array.array("H")
    with path.open("rb") as handle:
        data.fromfile(handle, count)
    if sys.byteorder != "little":
        data.byteswap()
    return data


def zones_descriptor(
    recipe: Recipe, spec_id: str, canvas: stage1.Canvas, raster_sha: str, seeds: Sequence[Seed], provenance: dict
) -> dict:
    out = {
        "format": ZONES_FORMAT,
        "format_version": FORMAT_VERSION,
        "width": canvas.width,
        "height": canvas.height,
        "projection_id": spec_id,
        "date": "%04d-%02d-%02d" % recipe.date,
        "raster": {"path": RASTER_FILE, "type": "uint16le", "sha256": raster_sha},
        "zones": [
            {"id": z.id, "key": z.key, "color_rgb": z.color_rgb, "relation": z.relation, "version": z.version}
            for z in recipe.zones
        ],
        "seeds": [
            {"key": s.key, "zone": s.zone, "x": s.x, "y": s.y, "name": s.name, "source": s.source} for s in seeds
        ],
        "provenance": provenance,
    }
    if recipe.growth is not None:
        out["growth"] = dict(recipe.growth)
    return out


def build(args: argparse.Namespace) -> int:
    recipe = load_recipe(Path(args.recipe))
    out_dir = Path(args.work).resolve()
    meta = load_json(out_dir / stage1.METADATA_FILE)
    spec = stage1.PROJECTIONS[meta["projection_id"]]  # type: ignore[index]
    canvas = spec.canvas
    cache = fetch.resolve_cache(args.cache)
    manifest = load_json(Path(args.manifest))
    local = {f["path"]: ohm_cache(cache) / f["path"] for f in query_files(recipe)}
    check_source_status(manifest, args.allow_unverified)  # type: ignore[arg-type]
    tools = stage1.find_tools(args.gdal_bin, args.allow_other_gdal)
    runner = stage1.Runner(tools, dry_run=False)
    tmp = out_dir / "tmp"
    tmp.mkdir(exist_ok=True)
    area = tmp / "area_wgs84.geojson"
    area.write_text(stage1.area_geojson(), encoding="utf-8")
    gpkg = tmp / "zones.gpkg"
    if gpkg.exists():
        gpkg.unlink()
    proj = stage1.proj_string(spec)
    used = []
    for z in recipe.zones:
        if z.relation is None:
            continue
        osm = local.get(f"rel-{z.relation}.osm")
        if osm is None or not osm.is_file():
            raise HistoryError(f"relation {z.relation} ({z.key}) is not in the cache: run history.py fetch")
        version = relation_version(osm.read_text(encoding="utf-8", errors="replace")[:4_000_000], z.relation)
        if version is None:
            # the relation element follows its members in the file; read it all
            version = relation_version(osm.read_text(encoding="utf-8", errors="replace"), z.relation)
        if version != z.version:
            message = f"relation {z.relation} ({z.key}) is version {version} in the cache, the recipe pins {z.version}"
            if not args.allow_version_drift:
                raise HistoryError(message + " (review the change, then update the recipe)")
            print("warning: " + message)
        used.append({"path": osm.name, "sha256": fetch.sha256_file(osm)[0], "relation": z.relation, "version": version})
        runner.run(
            "ogr2ogr", "-f", "GPKG", "-append", "-nln", "zones", "-nlt", "MULTIPOLYGON", "-makevalid", "-t_srs", proj,
            "-dialect", "sqlite",
            "-sql", f"SELECT geometry, {z.id} AS zone FROM multipolygons WHERE osm_id = '{z.relation}'",
            str(gpkg), str(osm),
        )  # fmt: skip
    ids = {z.key: z.id for z in recipe.zones}
    fixed = {
        "type": "FeatureCollection",
        "features": [
            {"type": "Feature", "properties": {"zone": ids[f["properties"]["zone"]]}, "geometry": f["geometry"]}
            for f in recipe.corrections["features"]
        ],
    }
    fixed_path = tmp / "corrections_ids.geojson"
    fixed_path.write_text(json.dumps(fixed), encoding="utf-8")
    if fixed["features"]:
        runner.run(
            "ogr2ogr", "-f", "GPKG", "-append", "-nln", "zones", "-nlt", "MULTIPOLYGON", "-s_srs", stage1.WGS84_LONLAT,
            "-t_srs", proj, "-dialect", "sqlite", "-sql", "SELECT geometry, zone FROM corrections_ids",
            str(gpkg), str(fixed_path),
        )  # fmt: skip
    raster = out_dir / RASTER_FILE
    for stale in (raster, raster.with_suffix(".hdr")):
        if stale.exists():
            stale.unlink()
    xmin, ymin, xmax, ymax = (stage1.mm_text(v) for v in canvas.extent_mm())
    runner.run(
        "gdal_rasterize", "-of", "ENVI", "-ot", "UInt16", "-init", "0", "-a", "zone", "-l", "zones",
        "-a_srs", proj, "-te", xmin, ymin, xmax, ymax, "-ts", str(canvas.width), str(canvas.height),
        str(gpkg), str(raster),
    )  # fmt: skip
    zones = read_u16(raster, canvas.width * canvas.height)
    places_path = local.get(PLACES_FILE)
    if places_path is None or not places_path.is_file():
        raise HistoryError(f"{PLACES_FILE} is not in the cache: run history.py fetch")
    seats, cover = seats_of(recipe.seats)
    places = [
        p
        for p in places_on(load_json(places_path), recipe.date)  # type: ignore[arg-type]
        if not any(inside_polygon(p.lon, p.lat, rings) for rings in cover)
    ]
    points = [(s.lon, s.lat) for s in seats] + [(p.lon, p.lat) for p in places]
    projected = stage1.transform_lonlat(tools, spec, points) if points else []
    pixels = [pixel_of(x, y, canvas) for x, y in projected]
    reserved = own_seeds(seats, pixels[: len(seats)], zones, canvas, recipe.zones)
    seeds, notes = pick_seeds(places, pixels[len(seats) :], zones, canvas, recipe.zones, reserved)
    for note in notes:
        print("note: " + note)
    used.append({"path": places_path.name, "sha256": fetch.sha256_file(places_path)[0]})
    provenance = {
        "recipe": RECIPE_PATH.relative_to(REPO_ROOT).as_posix() if Path(args.recipe).resolve() == RECIPE_PATH else "custom",
        "recipe_sha256": fetch.sha256_file(Path(args.recipe))[0],
        "corrections_sha256": fetch.sha256_file(recipe.corrections_path)[0],
        "seats_sha256": fetch.sha256_file(recipe.seats_path)[0] if recipe.seats_path else None,
        "source": OHM_SOURCE,
        "files": used,
        "tools": tools.versions(),
    }
    descriptor = zones_descriptor(recipe, spec.id, canvas, fetch.sha256_file(raster)[0], seeds, provenance)
    (out_dir / ZONES_FILE).write_text(json.dumps(descriptor, ensure_ascii=False, indent=1) + "\n", encoding="utf-8")
    counts: dict[int, int] = {}
    for v in zones:
        counts[v] = counts.get(v, 0) + 1
    print(f"wrote {out_dir / RASTER_FILE} and {out_dir / ZONES_FILE}: {len(seeds)} seeds ({len(reserved)} own seats)")
    for z in recipe.zones:
        print(f"  {z.key:24} {counts.get(z.id, 0):>9} px  {sum(1 for s in seeds if s.zone == z.id):>4} seeds")
    print(f"  {'(no zone)':24} {counts.get(0, 0):>9} px")
    return 0


# --------------------------------------------------------------------------------------
# Preview (PNG, standard library only)
# --------------------------------------------------------------------------------------


def png_bytes(width: int, height: int, rgb_rows: Iterable[bytes]) -> bytes:
    """An 8-bit RGB PNG from rows of width*3 bytes."""
    raw = b"".join(b"\x00" + row for row in rgb_rows)

    def chunk(tag: bytes, data: bytes) -> bytes:
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    header = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b"")


def preview(args: argparse.Namespace) -> int:
    work = Path(args.work)
    desc = load_json(work / ZONES_FILE)
    w, h = desc["width"], desc["height"]  # type: ignore[index]
    zones = read_u16(work / desc["raster"]["path"], w * h)  # type: ignore[index]
    water = (work / "water.u8").read_bytes()
    colors = {z["id"]: z["color_rgb"] for z in desc["zones"]}  # type: ignore[index]
    step = args.scale
    x0, y0, x1, y1 = args.crop if args.crop else (0, 0, w, h)
    out_w, out_h = (x1 - x0) // step, (y1 - y0) // step
    seeds = {(s["x"] // step, s["y"] // step) for s in desc["seeds"]}  # type: ignore[index]
    rows = []
    for oy in range(out_h):
        y = y0 + oy * step
        row = bytearray()
        for ox in range(out_w):
            x = x0 + ox * step
            i = y * w + x
            if args.seeds and (x // step, y // step) in seeds:
                row += b"\xff\xff\xff"
                continue
            z = zones[i]
            border = (x + step < w and zones[i + step] != z) or (y + step < h and zones[i + step * w] != z)
            if water[i] != 0:
                row += b"\x2c\x3e\x52" if not border else b"\x10\x10\x10"
            elif border:
                row += b"\x10\x10\x10"
            elif z == 0:
                row += b"\x9a\x96\x8c"
            else:
                c = colors[z]
                row += bytes(((c >> 16) & 255, (c >> 8) & 255, c & 255))
        rows.append(bytes(row))
    Path(args.out).write_bytes(png_bytes(out_w, out_h, rows))
    print(f"wrote {args.out} ({out_w} x {out_h})")
    return 0


# --------------------------------------------------------------------------------------
# CLI
# --------------------------------------------------------------------------------------


def cmd_check(args: argparse.Namespace) -> int:
    data = load_json(Path(args.recipe))
    corrections = load_json(Path(args.recipe).parent / str(data.get("corrections", "")) if isinstance(data, dict) else Path())
    seats = load_json(Path(args.recipe).parent / str(data["seats"])) if isinstance(data, dict) and data.get("seats") else None
    errors = check_recipe(data, corrections, seats)
    if not errors and isinstance(data, dict):
        texts = [f.read_text(encoding="utf-8") for f in sorted(Path(args.recipe).parent.glob("*.pd"))]
        errors = check_polity_links(data, texts) + (check_unit_links(seats, texts) if seats else [])
    for e in errors:
        print("error: " + e)
    if not errors:
        print(f"{Path(args.recipe).name}: OK")
    return 1 if errors else 0


def cmd_fetch(args: argparse.Namespace) -> int:
    recipe = load_recipe(Path(args.recipe))
    check_source_status(load_json(Path(args.manifest)), args.allow_unverified)  # type: ignore[arg-type]
    target = ohm_cache(fetch.resolve_cache(args.cache))
    target.mkdir(parents=True, exist_ok=True)
    for item in query_files(recipe):
        dest = target / item["path"]
        if dest.is_file() and not args.refresh:
            print(f"[cached] {dest}")
            continue
        part = dest.with_name(dest.name + ".part")
        if args.dry_run:
            print(f"[would-download] {item['url']} -> {dest}")
            continue
        fetch.http_download(item["url"], part, 0, args.timeout)
        part.replace(dest)
        digest, size = fetch.sha256_file(dest)
        print(f"[downloaded] {dest} ({size} bytes, sha256 {digest})")
    return 0


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--recipe", default=str(RECIPE_PATH))
    sub = parser.add_subparsers(dest="command", required=True)
    sub.add_parser("check", help="validate the recipe and the corrections")
    f = sub.add_parser("fetch", help="download the Overpass queries of the recipe into the cache")
    f.add_argument("--cache", default=None)
    f.add_argument("--manifest", default=str(geo_manifest.DEFAULT_MANIFEST))
    f.add_argument("--allow-unverified", action="store_true")
    f.add_argument("--refresh", action="store_true", help="download again what is already cached")
    f.add_argument("--dry-run", action="store_true")
    f.add_argument("--timeout", type=float, default=600.0)
    b = sub.add_parser("build", help="rasterize the zones and pick the seeds")
    b.add_argument("--work", required=True, help="stage-1 output directory of one projection")
    b.add_argument("--cache", default=None)
    b.add_argument("--manifest", default=str(geo_manifest.DEFAULT_MANIFEST))
    b.add_argument("--allow-unverified", action="store_true")
    b.add_argument("--allow-version-drift", action="store_true")
    b.add_argument("--gdal-bin", default=None)
    b.add_argument("--allow-other-gdal", action="store_true")
    p = sub.add_parser("preview", help="PNG of the zones and seeds")
    p.add_argument("--work", required=True)
    p.add_argument("--out", required=True)
    p.add_argument("--scale", type=int, default=4)
    p.add_argument("--crop", type=int, nargs=4, metavar=("X0", "Y0", "X1", "Y1"))
    p.add_argument("--no-seeds", dest="seeds", action="store_false")
    return parser


def main(argv: list[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    try:
        if args.command == "check":
            return cmd_check(args)
        if args.command == "fetch":
            return cmd_fetch(args)
        if args.command == "build":
            return build(args)
        return preview(args)
    except (HistoryError, stage1.Stage1Error) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
