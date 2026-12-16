"""Reopen all six deliverables and check their saved state inside Blender."""
import sys
from pathlib import Path
import bpy

sys.path.insert(0,str(Path(__file__).resolve().parent))
from models import TYPES

args = sys.argv[sys.argv.index("--")+1:]
folder = Path(args[0]).resolve()
for name in TYPES:
    bpy.ops.wm.open_mainfile(filepath=str(folder/(name+".blend")),load_ui=False)
    scene = bpy.context.scene
    assert scene.camera and scene.render.engine=="CYCLES"
    assert not bpy.utils.blend_paths(absolute=True, packed=False)
    expected = {"Master","Map LOD0","Map LOD1","Studio"}
    if name!="barge":
        expected.add("Winter")
    if name=="izba" and "--house-study" in args[1:]:
        expected.add("Close house study")
    assert set(scene.collection.children.keys())==expected
    for collection in scene.collection.children:
        if collection.name=="Studio":
            continue
        assert collection.hide_render==(collection.name!="Master")
        assert len(collection.objects)
        for obj in collection.objects:
            assert obj.data.uv_layers.active.name=="Grain_Metres"
            assert all(m.use_nodes for m in obj.data.materials)
            assert not obj.data.validate()
    print("Verified",name)
