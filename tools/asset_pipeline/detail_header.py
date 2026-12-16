"""Build the close settlement meshes using only the Python standard library.

Source metres are fitted to the runtime heights and occupied plots. The map LODs
remain independent; export_map.pack owns triangulation and the engine layout.
"""
import argparse
from math import hypot
from pathlib import Path

from close_house import House
from export_map import BUILDING, pack
from models import build
from settlement_header import model_header
from timber import Frame, cross, sub, unit
from town import build as build_town


# Keep these contracts aligned with kBuildingHeights in settlements.hpp.
HEIGHTS = {"Izba": 1.0, "TentChurch": 3.75, "Cathedral": 4.35,
           "BellTower": 6.1, "Windmill": 1.85, "WoodTower": 2.2,
           "RaisedIzba": 1., "Church": 3.3, "TownCathedral": 4.35}
HOUSES = ("Izba", "RaisedIzba")
CHURCHES = {"Church": 1, "TownCathedral": 3, "Cathedral": 5}
# Circumscribed radii leave 0.18 units between the capital's nearest cathedral
# and bell tower (centres 1.87 apart), even with independently rotated buildings.
RADII = {"Cathedral": 1.04, "TownCathedral": 1.04, "Church": .80, "BellTower": .65}
PALETTE = {**BUILDING, "Pine": 0, "Cedar": 0, "Cut": 14,
           "Trim": 14, "Ridge": 1, "Rope": 1, "Door": 13,
           "Pitch": 13, "Mica": 13, "Iron": 13, "Ochre": 3,
           "Bale": 7, "CornerGold": 6}


def source(name):
    """Return a fresh approved source, never mutate shared LOD generators."""
    if name in HOUSES:
        return House()
    if name in CHURCHES:
        return build_town("church", 0, domes=CHURCHES[name])
    if name == "BellTower":
        return build_town("belfry", 0)
    return build({"TentChurch": "church", "Windmill": "mill",
                  "WoodTower": "tower"}[name], 0)


def parts_for(name, frame):
    """Fit a source to its plot, retaining attached details and correct normals."""
    original = [p for points, _ in frame.parts.values() for p in points]
    height = max(p[2] for p in original)
    scale = (.90 if name in HOUSES else HEIGHTS[name]) / height
    radius = max(hypot(*p[:2]) for p in original) * scale
    plan_scale = min(1., RADII.get(name, radius) / radius)
    for group, (points, faces) in frame.parts.items():
        transformed = []
        for x, y, z in points:
            x, y, z = x*scale*plan_scale, y*scale*plan_scale, z*scale
            if name in HOUSES:
                # Match the old ~1 x .72 body. Shorten front eaves and porch
                # together so steps, canopy, rails and entrance remain attached.
                x, y = x*.8, y*.85
                if y < -.35:
                    y = -.35 + (y+.35)*.45
                if name == "RaisedIzba":
                    lift = .23
                    if group == "Porch":
                        lift *= min(1., z/.10)
                    elif group == "Firewood":
                        lift = 0.
                    z = .81*z + lift
            transformed.append((x, y, z))
        prepared = []
        for material, ids, uv, normal in faces:
            if name in CHURCHES and group == "Domes" and material == "Verdigris":
                # Corner crowns start at 14.47 m. The lower roof stays green;
                # the central Brass crown stays full-bright gold.
                if min(points[i][2] for i in ids) >= 14.47 - 1e-6:
                    material = "CornerGold"
            if name in CHURCHES and group == "Domes" and material == "Brass":
                centre = [sum(points[i][axis] for i in ids) / len(ids) for axis in (0, 1)]
                if hypot(*centre) > 2.:
                    material = "CornerGold"
            if name in HOUSES:
                # House's flat opening panels use one winding on every wall.
                # Reverse the rear and west panels for correct outward normals.
                if ((normal[0] > .99 and max(points[i][0] for i in ids) < -3.89)
                        or (normal[1] < -.99 and min(points[i][1] for i in ids) > 2.62)):
                    ids = ids[::-1]
                    uv = uv[::-1]
            # A different XY fit changes roof slopes and masonry profiles.
            a, b, c = (transformed[i] for i in ids[:3])
            normal = unit(cross(sub(b, a), sub(c, a)))
            prepared.append((material, ids, uv, normal))
        yield transformed, prepared


def flatten(name):
    frame = source(name)
    # Keep contact shading and coordinate conversion authoritative in pack().
    vertices, indices = pack(name, parts_for(name, frame), HEIGHTS[name], 1., PALETTE,
                             material_shades={"Pine": .91, "Cedar": .82, "CornerGold": .82},
                             underside_shade=.64)

    if name in HOUSES:
        # Source House has no chimney. Build it in runtime coordinates so the
        # smoke origin remains (0.21 * length, 0, 1.0) at both model distances.
        chimney = Frame(0)
        if name == "RaisedIzba":
            chimney.box(0, 0, 0, .98, .70, .23, "SlateWood")
        chimney.box(.21, 0, .55, .12, .14, .45, "Brick")
        chimney.box(.21, 0, .94, .15, .17, .05, "Lime")
        chimney.box(.21, 0, .999, .080, .095, .001, "Pitch")
        cv, ci = pack(name, chimney.parts.values(), 1., 1., PALETTE)
        indices.extend(i + len(vertices) for i in ci)
        vertices.extend(cv)
    validate(name, vertices, indices)
    return vertices, indices


def validate(name, vertices, indices):
    """Fail the build before exporting invalid draw or culling bounds."""
    if len(vertices) > 65535 or not indices or len(indices) % 3:
        raise ValueError(f"Invalid index count for {name}")
    if min(indices) < 0 or max(indices) >= len(vertices):
        raise ValueError(f"Index outside {name} vertices")
    if abs(max(v[2] for v in vertices) - HEIGHTS[name]) > 1e-6:
        raise ValueError(f"Height contract changed for {name}")
    # terrain.hlsl reserves at least two map units around every ordinary site.
    if max(hypot(v[0], v[1]) for v in vertices) > 2.:
        raise ValueError(f"{name} exceeds the existing culling extent")


def header():
    meshes = ((f"kDetail{name}", *flatten(name)) for name in HEIGHTS)
    return model_header("detail_header.py", meshes)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    path = parser.parse_args().output
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(header(), encoding="utf-8", newline="\n")


if __name__ == "__main__":
    main()
