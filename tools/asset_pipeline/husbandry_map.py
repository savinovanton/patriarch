"""Emit an isolated ModelVertex header for review. No runtime atlas writes."""
import argparse
from pathlib import Path

from export_map import BUILDING, pack
from husbandry import MODES, build

# Compact tables share the existing building material enum.
PALETTE = {**BUILDING, "Cedar": 0, "Pine": 0, "Cut": 0, "Ridge": 1,
           "Rope": 1, "Door": 0, "Iron": 0, "Mica": 0, "Ochre": 3, "Bale": 7,
           "Soil": 9, "Rye": 9, "Shoots": 9, "Stubble": 9, "Hay": 10, "Straw": 10,
           "Leaf": 11, "Sunleaf": 11, "DeepLeaf": 11, "Apple": 11,
           "Hide": 0, "Cream": 2, "Snow": 2}


def flatten(name, winter=False):
    parts = build(name, 0, winter).parts.values()
    height = max(p[2] for points, _ in parts for p in points)
    return pack(name, parts, height, .18, PALETTE)


def header(winter=False):
    lines = ["#pragma once", '#include "pat/engine/model_mesh.hpp"',
             "namespace pat::engine::husbandry {"]
    for name in MODES:
        vertices, indices = flatten(name, winter)
        key = "k" + name.title() + ("Winter" if winter else "")
        lines.append(f"inline constexpr ModelVertex {key}Vertices[] = {{")
        for vertex in vertices:
            lines.append("    {" + ", ".join(f"{x:.8f}f" for x in vertex) + "},")
        lines.extend(["};", f"inline constexpr std::uint16_t {key}Indices[] = {{"])
        for i in range(0, len(indices), 18):
            lines.append("    " + ", ".join(map(str, indices[i:i+18])) + ",")
        lines.extend(["};", f"inline constexpr ModelMeshRange {key}Range{{0, {len(indices)}, 0}};"])
    return "\n".join(lines + ["}  // namespace pat::engine::husbandry", ""])


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("out", type=Path)
    parser.add_argument("--winter", action="store_true")
    args = parser.parse_args()
    path = args.out
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("x", encoding="utf-8") as out:
        out.write(header(args.winter))
