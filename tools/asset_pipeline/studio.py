"""Blender 4.5 LTS background authoring and contact renders."""
import argparse
import sys
from pathlib import Path
from math import radians, sin, cos

import bpy
from mathutils import Vector

sys.path.insert(0, str(Path(__file__).resolve().parent))
from models import build, TYPES

PALETTE = {
    "Oak":"66503f", "Cedar":"785d42", "Pine":"75604e", "Cut":"967151",
    "Ridge":"594637", "Pitch":"39291f", "Trim":"8f704f", "Lime":"e0cba1",
    "Verdigris":"344941", "Shake":"564c40", "SlateWood":"474540", "Ochre":"903e28",
    "Mica":"213135", "Door":"69402b", "Brick":"994c36", "Stone":"6a635a",
    "Aspen":"a5a49a", "Silver":"8d938f", "Brass":"c38f41", "Iron":"343332",
    "Rope":"715233", "Canvas":"bfaf89", "Deck":"a08763", "Hull":"74452b",
    "Bale":"b99866", "Ground":"6c7064", "Water":"223e42", "Snow":"e2edf2",
}


def color(hexcode, k=1):
    return [min(1,(v/255)**2.2*k) for v in bytes.fromhex(hexcode)] + [1]


def material(name):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    m.diffuse_color = color(PALETTE[name])
    nt = m.node_tree
    bs = nt.nodes.get("Principled BSDF")
    metal = name in ("Iron","Brass")
    bs.inputs["Metallic"].default_value = .86 if metal else 0
    bs.inputs["Roughness"].default_value = (.20 if name in ("Water","Mica") else
                                           .37 if metal else .76)
    tex = nt.nodes.new("ShaderNodeTexCoord")
    tex.location = (-1190,130)
    stretch = nt.nodes.new("ShaderNodeVectorMath")
    stretch.operation = "MULTIPLY"
    stretch.location = (-990,90)
    plain = name in ("Stone","Snow","Ground","Lime","Cut","Water","Brick","Bale","Canvas")
    stretch.inputs[1].default_value = ((55,190,1) if name=="Water" else
                                      (5,6,1) if plain else (1.05,16,1))
    nt.links.new(tex.outputs["UV"],stretch.inputs[0])
    noise = nt.nodes.new("ShaderNodeTexNoise")
    noise.location = (-780,90)
    nt.links.new(stretch.outputs[0],noise.inputs["Vector"])
    noise.inputs["Scale"].default_value = 2.45
    noise.inputs["Detail"].default_value = 5.2
    noise.inputs["Roughness"].default_value = .67
    noise.inputs["Distortion"].default_value = .26
    ramp = nt.nodes.new("ShaderNodeValToRGB")
    ramp.location = (-530,190)
    for el,pos,k in zip(ramp.color_ramp.elements,(.33,.67),(.89,1.04) if name=="Ground" else (.63,1.28) if plain else (.29,1.98)):
        el.position = pos
        el.color = color(PALETTE[name], k)
    nt.links.new(noise.outputs["Fac"],ramp.inputs["Fac"])
    # Large spatial variation across multiple boards, independent of the grain.
    cloud = nt.nodes.new("ShaderNodeTexNoise")
    cloud.location = (-990,-360)
    nt.links.new(tex.outputs["Object"],cloud.inputs["Vector"])
    cloud.inputs["Scale"].default_value = .57 if name!="Ground" else .19
    cloud.inputs["Detail"].default_value = 7
    cloud.inputs["Roughness"].default_value = .69
    stain = nt.nodes.new("ShaderNodeValToRGB")
    stain.location = (-750,-390)
    for el,pos,k in zip(stain.color_ramp.elements,(.32,.68),(.33,1.0)):
        el.position = pos
        el.color = (k,k,k,1)
    nt.links.new(cloud.outputs[0],stain.inputs[0])
    mix = nt.nodes.new("ShaderNodeMixRGB")
    mix.location = (-231,301)
    mix.blend_type = "MULTIPLY"
    mix.inputs[0].default_value = .87 if name not in ("Snow","Ground") else .23
    nt.links.new(ramp.outputs[0],mix.inputs[1])
    nt.links.new(stain.outputs[0],mix.inputs[2])
    nt.links.new(mix.outputs[0],bs.inputs["Base Color"])
    bump = nt.nodes.new("ShaderNodeBump")
    bump.location = (-370,-120)
    bump.inputs["Strength"].default_value = .29 if name!="Water" else .62
    bump.inputs["Distance"].default_value = .009 if name!="Water" else .095
    nt.links.new(noise.outputs["Fac"],bump.inputs["Height"])
    nt.links.new(bump.outputs["Normal"],bs.inputs["Normal"])
    return m


def realize(frame, collection, mats):
    for group,(verts,faces) in frame.parts.items():
        mesh = bpy.data.meshes.new(group)
        mesh.from_pydata(verts,[],[ids for _,ids,_,_ in faces])
        if mesh.validate():
            raise ValueError(group)
        uv = mesh.uv_layers.new(name="Grain_Metres")
        names = sorted({face[0] for face in faces})
        for name in names:
            mesh.materials.append(mats[name])
        for poly,(m,ids,coords,n) in zip(mesh.polygons,faces):
            poly.material_index = names.index(m)
            for loop,coord in zip(poly.loop_indices,coords):
                uv.data[loop].uv = coord
        obj = bpy.data.objects.new(group,mesh)
        collection.objects.link(obj)
        if frame.fine:
            bevel = obj.modifiers.new("Hand planed edges","BEVEL")
            bevel.width = .009
            bevel.segments = 2
            bevel.angle_limit = radians(38)
            bevel.harden_normals = True
            bevel.use_clamp_overlap = True


def setup(name, opts):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    scene.render.engine = "CYCLES"
    scene.cycles.samples = opts.samples
    scene.cycles.use_denoising = True
    scene.cycles.max_bounces = 4
    scene.cycles.diffuse_bounces = 2
    scene.render.resolution_percentage = 100
    scene.render.resolution_x = opts.size
    scene.render.resolution_y = opts.size
    scene.render.image_settings.file_format = "PNG"
    scene.view_settings.view_transform = "AgX"
    scene.view_settings.look = "AgX - Medium High Contrast"
    scene.view_settings.exposure = .59
    scene.world = bpy.data.worlds.new("Skylight")
    scene.world.use_nodes = True
    bg = scene.world.node_tree.nodes.get("Background")
    bg.inputs[0].default_value = (.62,.75,1,1)
    bg.inputs[1].default_value = .68
    mats = {m:material(m) for m in PALETTE}
    for l,key in [(-1,"Master"),(0,"Map LOD0"),(1,"Map LOD1")]:
        coll = bpy.data.collections.new(key)
        scene.collection.children.link(coll)
        realize(build(name,l),coll,mats)
        coll.hide_render = coll.hide_viewport = l!=-1
    stage = bpy.data.collections.new("Studio")
    scene.collection.children.link(stage)
    bpy.context.view_layer.active_layer_collection = bpy.context.view_layer.layer_collection.children[stage.name]
    bpy.ops.mesh.primitive_plane_add(size=220,location=(0,0,-.015))
    ground = bpy.context.object
    ground.name = "Backdrop"
    ground.data.materials.append(mats["Water" if name=="barge" else "Ground"])
    bpy.ops.object.light_add(type="SUN", location=(0,0,23))
    light = bpy.context.object
    light.data.energy = 4.1
    light.data.angle = radians(9)
    light.data.color = (1,.82,.60)
    bpy.ops.object.camera_add()
    cam = scene.camera = bpy.context.object
    cam.data.type = "ORTHO"
    cam.data.clip_end = 300
    bpy.context.view_layer.update()
    points = [Vector(v.co) for obj in bpy.data.collections["Master"].objects for v in obj.data.vertices]
    if name!="barge":
        winter = bpy.data.collections.new("Winter")
        scene.collection.children.link(winter)
        winter.hide_render = winter.hide_viewport = True
        for source in bpy.data.collections["Master"].objects:
            obj = source.copy()
            obj.data = source.data.copy()
            winter.objects.link(obj)
            obj.data.materials.append(mats["Snow"])
            for p in obj.data.polygons:
                slot = obj.data.materials[p.material_index].name
                if p.normal.z>.44 and slot in ("Shake","SlateWood","Verdigris","Ridge","Trim"):
                    p.material_index = len(obj.data.materials)-1
    return scene,cam,light,ground,mats,points


def compose(cam,light,points,yaw,pitch):
    a,e = radians(yaw),radians(pitch)
    direction = Vector((sin(a)*cos(e),-cos(a)*cos(e),sin(e)))
    rot = (-direction).to_track_quat("-Z","Y")
    cam.rotation_euler = rot.to_euler()
    proj = [rot.inverted() @ p for p in points]
    xmin,xmax = min(p.x for p in proj),max(p.x for p in proj)
    ymin,ymax = min(p.y for p in proj),max(p.y for p in proj)
    cam.location = rot @ Vector(((xmin+xmax)/2,(ymin+ymax)/2,58))
    cam.data.ortho_scale = max(xmax-xmin,ymax-ymin)*1.21
    light.rotation_euler = Vector((-sin(a-.96),cos(a-.96),-1.21)).to_track_quat("-Z","Y").to_euler()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--out",type=Path,required=True)
    parser.add_argument("--models",nargs="+",choices=TYPES,default=list(TYPES))
    parser.add_argument("--views",nargs="+",choices=["front","back","map","snow","lod0","lod1"],default=["front","back","map","snow"])
    parser.add_argument("--samples",type=int,default=16)
    parser.add_argument("--size",type=int,default=1000)
    parser.add_argument("--gpu",action="store_true")
    parser.add_argument("--draft",action="store_true")
    parser.add_argument("--save-only",action="store_true")
    opts = parser.parse_args(sys.argv[sys.argv.index("--")+1:])
    out = opts.out.resolve()
    out.mkdir(exist_ok=True,parents=True)
    bpy.context.preferences.filepaths.save_version = 0
    for name in opts.models:
        scene,cam,light,ground,mats,pts = setup(name,opts)
        if opts.gpu:
            prefs = bpy.context.preferences.addons["cycles"].preferences
            prefs.compute_device_type = "OPTIX"
            for device in prefs.get_devices_for_type("OPTIX"):
                device.use = device.type=="OPTIX"
            scene.cycles.device = "GPU"
        angle = {"church":-42,"barge":26,"mill":23,"manor":29}.get(name,38)
        views = dict(front=(angle,24),back=(angle+172,31),map=(angle-13,55),lod0=(angle-13,55),lod1=(angle-13,55),snow=(angle-19,28))
        compose(cam,light,pts,*views["front"])
        if not opts.draft:
            for screen in bpy.data.screens:
                for area in screen.areas:
                    if area.type == "VIEW_3D":
                        area.spaces.active.region_3d.view_perspective = "CAMERA"
                        area.spaces.active.shading.color_type = "MATERIAL"
            scene.render.filepath = "//"+name+"_front.png"
            bpy.context.preferences.filepaths.save_version = 0
            bpy.ops.wm.save_as_mainfile(filepath=str(out/(name+".blend")),compress=True)
        if opts.save_only:
            continue
        for key,angles in views.items():
            if key not in opts.views or (key=="snow" and name=="barge"):
                continue
            active = {"lod0":"Map LOD0","lod1":"Map LOD1","snow":"Winter"}.get(key,"Master")
            for coll in scene.collection.children:
                if coll.name!="Studio":
                    coll.hide_render = coll.hide_viewport = coll.name!=active
            if key=="snow":
                ground.data.materials[0] = mats["Snow"]
                light.data.color = (1,.90,.80)
            compose(cam,light,pts,*angles)
            scene.render.filepath = str(out/(name+"_"+key+".png"))
            bpy.ops.render.render(write_still=True)


if __name__=="__main__":
    main()
