"""Generate standalone ModelVertex tables, never edit the runtime atlas."""
import argparse
import json
from pathlib import Path

from compact import BUILDERS
from models import TYPES, build

# Values at size 1 from settlements.hpp. Manor has no allocated BuildingKind.
HEIGHTS = {"izba":1., "manor":2.25, "church":3.75, "mill":1.85, "tower":2.2}
BUILDING = {"Oak":0, "Trim":0, "Pitch":0, "Shake":1, "SlateWood":1,
            "Stone":2, "Lime":2, "Brick":3, "Verdigris":4, "Aspen":5, "Brass":6, "Canvas":7}
VESSEL = {"Trim":1, "Hull":0, "Pitch":0, "Deck":1, "Shake":2, "Oak":3, "Bale":3}
KINDS = {"izba":"Izba", "church":"TentChurch", "tower":"WoodTower", "mill":"Windmill",
         "manor":None, "barge":"Barge"}


def flatten(name, lod, *, compact=False):
    frame = BUILDERS[name](lod) if compact and name in BUILDERS else build(name, lod)
    parts = frame.parts.values()
    height = max(p[2] for points,_ in parts for p in points)
    vessel = name=="barge"
    scale = .93/12.2 if vessel else HEIGHTS[name]/height
    palette = VESSEL if vessel else BUILDING
    return pack(name, parts, height, scale, palette, vessel)


def pack(name, parts, height, scale, palette, vessel=False, *, material_shades=None,
         underside_shade=1.):
    """Convert source groups to the engine vertex layout and relative uint16 indices."""
    vertices, indices = {}, []
    for points,faces in parts:
        for material,ids,_,(nx,ny,nz) in faces:
            # Drop buried bottom caps. Keep overhang undersides.
            if nz < -.999 and max(points[i][2] for i in ids)<=0:
                continue
            corners = []
            for i in ids:
                x,y,z = points[i]
                if vessel:
                    z += .58
                elif z==0:
                    z = -height*.10
                shade = max(.45,min(1.,.79+.18*z/height+.1*nz))
                if material == "Oak" and abs(nz) < .1:
                    # Bake contact shading into the existing vertex channel.
                    shade *= .68 + .32 * max(0., min(1., z / (.26 * height)))
                if material=="Pitch":
                    shade *= .29
                if material_shades is not None:
                    shade *= material_shades.get(material, 1.)
                if nz < -.15:
                    shade *= underside_shade
                # Blender north +Y -> map south +Y. Reverse triangle winding too.
                key = (x*scale,-y*scale,z*scale,nx,-ny,nz,palette[material],shade)
                corners.append(vertices.setdefault(key,len(vertices)))
            for i in range(2,len(corners)):
                indices.extend((corners[0],corners[i],corners[i-1]))
    if len(vertices)>65535:
        raise ValueError(f"{name} exceeds R16_UINT")
    return list(vertices),indices


def tables(*, compact=False):
    lines = ['#pragma once', '#include "pat/engine/model_mesh.hpp"',
             'namespace pat::engine::pilot {']
    report = {}
    for name in TYPES:
        master = build(name)
        report[name] = dict(kind=KINDS[name], winter=name!="barge",
                            source_triangles=sum(len(ids)-2 for _,faces in master.parts.values()
                                                 for _,ids,_,_ in faces))
        for lod in (0,1):
            verts,idx = flatten(name, lod, compact=compact)
            key = f"k{name.title()}Lod{lod}"
            lines.append(f"inline constexpr ModelVertex {key}Vertices[] = {{")
            for v in verts:
                lines.append("    {"+", ".join(f"{x:.8f}f" for x in v)+"},")
            lines.extend(["};",f"inline constexpr std::uint16_t {key}Indices[] = {{"])
            for i in range(0,len(idx),18):
                lines.append("    "+", ".join(map(str,idx[i:i+18]))+",")
            lines.extend(["};",f"inline constexpr ModelMeshRange {key}Range{{0, {len(idx)}, 0}};"])
            report[name][f"lod{lod}"] = dict(vertices=len(verts),triangles=len(idx)//3,
                                             bytes=32*len(verts)+2*len(idx))
    lines.append("}  // namespace pat::engine::pilot")
    return {"pilot.hpp": "\n".join(lines)+"\n", "meshes.json": json.dumps(report,indent=2)+"\n"}


def emit(out, *, compact=False):
    out.mkdir(exist_ok=True,parents=True)
    for name, content in tables(compact=compact).items():
        (out/name).write_text(content,encoding="utf-8")


if __name__=="__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("out",type=Path)
    parser.add_argument("--compact", action="store_true", help="Use T13 budgets for the four supported buildings")
    args = parser.parse_args()
    emit(args.out, compact=args.compact)
