"""Blender background batch export. Supply a new destination directory after --."""
import sys
from pathlib import Path

import bpy

sys.path.insert(0, str(Path(__file__).resolve().parent))
from crossing import build, MODES
from farmstead import save_blend


def check_scene(name, frame):
    objects = bpy.data.collections[name].objects
    if set(objects.keys()) != set(frame.parts):
        raise ValueError(f"{name} object list changed")
    for obj in objects:
        mesh = obj.data
        points, faces = frame.parts[obj.name]
        if len(mesh.vertices) != len(points) or len(mesh.polygons) != len(faces):
            raise ValueError(obj.name)
        if mesh.validate() or not mesh.materials or not mesh.uv_layers.get("Grain_Metres"):
            raise ValueError(f"{name} invalid mesh or missing UV/material on {obj.name}")


def main():
    directory = Path(sys.argv[sys.argv.index("--")+1]).resolve()
    directory.mkdir(parents=True, exist_ok=False)
    for name in MODES:
        for lod, suffix in ((-1, "detail"), (0, "compact")):
            frame = build(name, lod)
            path = directory / f"{name}-{suffix}.blend"
            save_blend(frame, path, label=name, water="Shore" in frame.parts)
            if bpy.ops.wm.open_mainfile(filepath=str(path), load_ui=False) != {"FINISHED"}:
                raise RuntimeError(f"Cannot reopen {path}")
            check_scene(name, frame)
            print("Verified", path)


if __name__ == "__main__":
    main()
