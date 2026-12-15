"""Emit an isolated ModelVertex header for review. No runtime atlas writes."""
import argparse
from pathlib import Path

from export_map import BUILDING, pack
from industry import MODES, RIVER, build

# Compact tables share the existing building material enum.
PALETTE = {**BUILDING, "Cedar": 0, "Pine": 0, "Cut": 0, "Ridge": 1,
           "Rope": 1, "Door": 0, "Iron": 0, "Mica": 0, "Ochre": 3, "Bale": 7, "Canvas": 7}


def flatten(name):
    frame = build(name, 0)
    # Anchor waterfront sites on land. The water plane is 1.14 m below terrain.
    if name in RIVER:
        del frame.parts["Shore"]
        for vertices, _ in frame.parts.values():
            vertices[:] = [(x,y,z-1.14) for x,y,z in vertices]
    parts = frame.parts.values()
    height = max(p[2] for points, _ in parts for p in points)
    return pack(name, parts, height, .18, PALETTE)


def header():
    lines = ["#pragma once", '#include "pat/engine/model_mesh.hpp"',
             "namespace pat::engine::industry {"]
    for name in MODES:
        vertices, indices = flatten(name)
        key = "k" + name.title()
        lines.append(f"inline constexpr ModelVertex {key}Vertices[] = {{")
        for vertex in vertices:
            lines.append("    {" + ", ".join(f"{x:.8f}f" for x in vertex) + "},")
        lines.extend(["};", f"inline constexpr std::uint16_t {key}Indices[] = {{"])
        for i in range(0, len(indices), 18):
            lines.append("    " + ", ".join(map(str, indices[i:i+18])) + ",")
        lines.extend(["};", f"inline constexpr ModelMeshRange {key}Range{{0, {len(indices)}, 0}};"])
    return "\n".join(lines + ["}  // namespace pat::engine::industry", ""])


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("out", type=Path)
    path = parser.parse_args().out
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("x", encoding="utf-8") as out:
        out.write(header())
