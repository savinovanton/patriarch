"""Standalone D3D11 close-up study for Blender source geometry. Windows x64 only."""
import argparse
import ctypes as C
import math
import struct
import zlib
from pathlib import Path

from models import TYPES, build
from pilot_palette import PALETTE, angles
from timber import dot

SHADER = Path(__file__).with_name("close_view.hlsl").read_bytes()
P, U, I, F = C.c_void_p, C.c_uint, C.c_int32, C.c_float
ref = C.byref


def invoke(obj, slot, result, types, *args):
    address = C.cast(obj, C.POINTER(C.POINTER(P)))[0][slot]
    return C.WINFUNCTYPE(result, P, *types)(address)(obj, *args)


def check(hr):
    if hr < 0:
        raise RuntimeError(f"D3D11 HRESULT 0x{hr & 0xffffffff:08x}")


class Element(C.Structure):
    _fields_ = [("name", C.c_char_p), ("index", U), ("format", U), ("slot", U),
                ("offset", U), ("per_instance", U), ("rate", U)]


class Device:
    """Own the D3D11 COM references for one offscreen capture."""

    def __init__(self):
        if not hasattr(C, "WinDLL"):
            raise RuntimeError("The offscreen renderer needs Windows and D3D11")
        if C.sizeof(P) != 8:
            raise RuntimeError("64-bit Python is required")
        self.device, self.ctx = P(), P()
        level = U()
        check(C.WinDLL("d3d11").D3D11CreateDevice(
            None, 1, None, 0, None, 0, 7, ref(self.device), ref(level), ref(self.ctx)))
        self.objects = [self.device, self.ctx]

    def close(self):
        for obj in reversed(self.objects):
            invoke(obj, 2, U, [])
        self.objects.clear()

    def create(self, slot, types, *args):
        obj = P()
        check(invoke(self.device, slot, I, [*types, P], *args, ref(obj)))
        self.objects.append(obj)
        return obj

    def command(self, slot, types, *args):
        invoke(self.ctx, slot, None, types, *args)

    def shader(self, name, vertex=False, *, source=SHADER, layout_elements=None):
        compile_shader = C.WinDLL("d3dcompiler_47").D3DCompile
        compile_shader.argtypes = [C.c_char_p, C.c_size_t, P, P, P, C.c_char_p, C.c_char_p, U, U, P, P]
        out, error = P(), P()
        hr = compile_shader(source, len(source), None, None, None, name,
                            b"vs_5_0" if vertex else b"ps_5_0", 0, 0, ref(out), ref(error))
        if error:
            self.objects.append(error)
            if hr < 0:
                raise RuntimeError(C.string_at(invoke(error, 3, P, [])).decode(errors="replace"))
        check(hr)
        self.objects.append(out)
        data, size = invoke(out, 3, P, []), invoke(out, 4, C.c_size_t, [])
        if vertex:
            elements = layout_elements if layout_elements is not None else (Element*4)(
                Element(b"POSITION", 0, 6, 0, 0, 0, 0), Element(b"NORMAL", 0, 6, 0, 12, 0, 0),
                Element(b"TEXCOORD", 0, 16, 0, 24, 0, 0), Element(b"COLOR", 0, 2, 0, 32, 0, 0))
            layout = self.create(11, [P, U, P, C.c_size_t], elements, len(elements), data, size)
            self.command(17, [P], layout)
        return self.create(12 if vertex else 15, [P, C.c_size_t, P], data, size, None)

    def buffer(self, data, bind):
        storage = C.create_string_buffer(data)
        desc = (U*6)(len(data), 0, bind, 0, 0, 0)
        return self.create(3, [P, P], desc, (P*2)(C.addressof(storage), 0))

    def texture(self, size, fmt, bind):
        desc = (U*11)(size, size, 1, 1, fmt, 1, 0, 0 if bind else 3, bind, 0 if bind else 0x20000, 0)
        return self.create(5, [P, P], desc, None)

    def readback(self, target, size):
        read = self.texture(size, 28, 0)
        self.command(47, [P, P], read, target)
        mapped = (P*2)()
        check(invoke(self.ctx, 14, I, [P, U, U, U, P], read, 0, 1, 0, mapped))
        try:
            pitch = mapped[1] & 0xffffffff
            return b"".join(C.string_at(mapped[0]+y*pitch, size*4) for y in range(size))
        finally:
            self.command(15, [P, U], read, 0)


def tint(material):
    kind = {"Cut": 1, "Stone": 2, "Lime": 2, "Brick": 2, "Bale": 2, "Canvas": 2,
            "Mica": 3, "Brass": 4, "Iron": 4, "Silver": 4, "Ground": 5, "Snow": 6, "Water": 7,
            "Leaf": 8, "Sunleaf": 8, "DeepLeaf": 8, "Rye": 9, "Shoots": 9,
            "Hay": 10, "Straw": 10, "Stubble": 10, "Soil": 11, "Apple": 2, "Hide": 2, "Cream": 2}
    return (*(v/255 for v in bytes.fromhex(PALETTE[material])), kind.get(material, 0))


def projection(points, yaw, elevation, pad):
    a, e = math.radians(yaw), math.radians(elevation)
    ca, sa, ce, se = math.cos(a), math.sin(a), math.cos(e), math.sin(e)
    right, up, eye = (ca, sa, 0), (-sa*se, ca*se, ce), (sa*ce, -ca*ce, se)

    def extent(axis):
        values = [dot(axis, p) for p in points]
        lo, hi = min(values), max(values)
        return (lo+hi)/2, hi-lo

    x, w = extent(right)
    y, h = extent(up)
    z, depth = extent(eye)
    span = pad*max(w, h, depth*.65)

    def row(axis, scale, bias):
        return (*(t*scale for t in axis), bias)

    return [row(right, 2/span, -2*x/span), row(up, 2/span, -2*y/span),
            row(eye, -.5/span, .5+.5*z/span)], span


def mesh(frame, winter, water, *, isolated=False):
    vertices, indices = bytearray(), bytearray()

    def face(points, uv, normal, name):
        start = len(vertices)//48
        if winter and normal[2] > .44 and name in ("Shake", "SlateWood", "Verdigris", "Ridge", "Trim"):
            name = "Snow"
        color = tint(name)
        for p, st in zip(points, uv, strict=True):
            vertices.extend(struct.pack("<12f", *p, *normal, *st, *color))
        for i in range(2, len(points)):
            indices.extend(struct.pack("<3I", start, start+i-1, start+i))

    for points, faces in frame.parts.values():
        for material, ids, uv, normal in faces:
            face([points[i] for i in ids], uv, normal, material)
    if isolated:
        return bytes(vertices), bytes(indices)
    ground = [(-120, -120), (120, -120), (120, 120), (-120, 120)]
    face([(x, y, -.015) for x, y in ground], ground, (0, 0, 1),
         "Water" if water else "Snow" if winter else "Ground")
    return bytes(vertices), bytes(indices)


def render(d, frame, points, size, yaw, elevation, winter=False, water=False, flat=False, farmstead=False, *,
           isolated=False):
    vs = d.shader(b"vertex", True)
    depth_shader = d.shader(b"depthOnly")
    color_shader = d.shader(b"surface")
    vertices, indices = mesh(frame, winter, water, isolated=isolated)
    vb, ib = d.buffer(vertices, 1), d.buffer(indices, 2)
    cmd = d.command
    cmd(18, [U, U, P, P, P], 0, 1, ref(vb), ref(U(48)), ref(U(0)))
    cmd(19, [P, U, U], ib, 42, 0)  # R32_UINT
    cmd(24, [U], 4)
    cmd(11, [P, P, U], vs, None, 0)
    raster = d.create(22, [P], (U*10)(3, 1, 0, 0, 0, 0, 1, 0, 0, 0))
    cmd(43, [P], raster)

    views, _ = projection(points, yaw, elevation, 1.21)
    # Keep the stage in the camera frustum even at a low elevation.
    depth = views[2]
    views[2] = (*(x/12 for x in depth[:3]), .5+(depth[3]-.5)/12)
    sun, sun_span = projection(points, yaw-math.degrees(.96), math.degrees(math.atan(1.21)), 1.75)
    views.extend(sun)
    spans = []
    for j in range(16):
        rows, span = projection(points, j*137.50776, math.degrees(math.asin((j+.5)/16)), 1.55)
        views.extend(rows)
        spans.append(span)
    views.append((sun_span, sum(spans)/16, float(flat), float(farmstead)))
    constants = d.buffer(b"".join(struct.pack("<4f", *row) for row in views), 4)
    cmd(7, [U, U, P], 0, 1, ref(constants))
    cmd(16, [U, U, P], 0, 1, ref(constants))

    def draw_pass(index, x, y, width):
        pass_id = d.buffer(struct.pack("<4I", index, 0, 0, 0), 4)
        cmd(7, [U, U, P], 1, 1, ref(pass_id))
        cmd(44, [U, P], 1, (F*6)(x, y, width, width, 0, 1))
        cmd(12, [U, U, I], len(indices)//4, 0, 0)

    def target(width, shadow):
        img = d.texture(width, 41 if shadow else 28, 40 if shadow else 32)
        rt = d.create(9, [P, P], img, None)
        ds = d.create(10, [P, P], d.texture(width, 45, 64), None)
        cmd(33, [U, P, P], 1, ref(rt), ds)
        cmd(50, [P, P], rt, (F*4)(1, 1, 1, 1) if shadow or not isolated else (F*4)())
        cmd(53, [P, U, F, U], ds, 1, 1, 0)
        return img

    cmd(9, [P, P, U], depth_shader, None, 0)
    sunlight = target(2048, True)
    draw_pass(1, 0, 0, 2048)
    sky = target(2048, True)
    for j in range(16):
        draw_pass(j+2, (j%4)*512, (j//4)*512, 512)
    result = target(size, False)
    resources = (P*2)(d.create(7, [P, P], sunlight, None), d.create(7, [P, P], sky, None))
    cmd(8, [U, U, P], 0, 2, resources)
    cmd(9, [P, P, U], color_shader, None, 0)
    draw_pass(0, 0, 0, size)
    return d.readback(result, size)


def png(size, rgba):
    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag+data))

    if len(rgba) != 4*size*size:
        raise ValueError("Invalid RGBA size")
    stride = 4*size
    rows = b"".join(b"\0"+rgba[i:i+stride] for i in range(0, len(rgba), stride))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">2I5B", size, size, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(rows, 5)) + chunk(b"IEND", b""))


def capture(name, profile, view, size, flat=False):
    if not 64 <= size <= 4096:
        raise ValueError("Use a size between 64 and 4096")
    if name == "barge" and view == "snow":
        raise ValueError("Vessels are hidden on frozen rivers")
    master = build(name)
    frame = master
    if profile == "house":
        if name != "izba":
            raise ValueError("The intermediate profile is only available for izba")
        from close_house import House
        frame = House()
    elif profile == "compact":
        try:
            from compact import BUILDERS
        except ModuleNotFoundError as error:
            raise RuntimeError("The compact control requires the optional #971 profile") from error
        if name not in BUILDERS:
            raise ValueError("No compact mesh for this model")
        frame = BUILDERS[name](0)
    elif profile != "master":
        raise ValueError(profile)
    points = [p for vertices, _ in master.parts.values() for p in vertices]
    yaw, elevation = angles(name)[view]
    device = Device()
    try:
        pixels = render(device, frame, points, size, yaw, elevation, view == "snow", name == "barge", flat)
    finally:
        device.close()
    return png(size, pixels)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path)
    parser.add_argument("--model", choices=TYPES, default="izba")
    parser.add_argument("--profile", choices=["master", "house", "compact"], default="master")
    parser.add_argument("--view", choices=["front", "back", "map", "snow"], default="front")
    parser.add_argument("--size", type=int, default=2048)
    parser.add_argument("--flat", action="store_true", help="Disable surface variation and specular highlights")
    opts = parser.parse_args()
    image = capture(opts.model, opts.profile, opts.view, opts.size, opts.flat)
    opts.out.parent.mkdir(parents=True, exist_ok=True)
    opts.out.write_bytes(image)


if __name__ == "__main__":
    main()
