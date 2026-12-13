"""Blender background batch export. Supply a new destination directory after --."""
import sys
from pathlib import Path

import bpy

sys.path.insert(0, str(Path(__file__).resolve().parent))
from husbandry import build, MODES
from export_crossing import check_scene
from farmstead import save_blend


def main():
    directory = Path(sys.argv[sys.argv.index("--")+1]).resolve()
    directory.mkdir(parents=True, exist_ok=False)
    for name in MODES:
        for lod, suffix in ((-1, "detail"), (0, "compact")):
            for winter in (False, True):
                frame = build(name, lod, winter)
                season = "winter" if winter else "summer"
                path = directory / f"{name}-{suffix}-{season}.blend"
                save_blend(frame, path, label=name)
                if bpy.ops.wm.open_mainfile(filepath=str(path), load_ui=False) != {"FINISHED"}:
                    raise RuntimeError(f"Cannot reopen {path}")
                check_scene(name, frame)
                print("Verified", path)


if __name__ == "__main__":
    main()
