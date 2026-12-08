#!/usr/bin/env python3
"""Teaser post-production: frames + titles + corner caption + end banner + music -> mp4 (issue #921).

Everything big stays outside the repo. Inputs are parameters, so the same script builds from the v1 frames and from
a smoother re-render later:

  python build_teaser.py --frames D:/patriarch-teaser/frames --music D:/patriarch-teaser/music/x.wav \
      --titles titles.txt --shots shots.txt --brand D:/patriarch-teaser/brand --out D:/patriarch-teaser/teaser_A_final.mp4

Look: the design system "Rodovaya kantselyariya" (docs/dev/ui-design.md, data/ui/theme.pd): PT Serif for titles,
PT Sans Caption (bold, tracked, upper case) for labels, colours ink / light / gold / green; the brand logo exported
from Penpot page 04. Fonts are the OFL files from assets/fonts (assets/LICENSES.csv). Needs Pillow and ffmpeg.
"""
from __future__ import annotations

import argparse
import json
import os
import re
import subprocess
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFilter, ImageFont

W, H = 1920, 1080
FPS = 60
# Tokens (data/ui/theme.pd) and the brand colours of the Penpot cover boards (page 04).
INK = (0x17, 0x2B, 0x23)  # cover background #172b23 (brand dark green; theme "ink" is #1B2523)
LIGHT = (0xF3, 0xEA, 0xD6)
GOLD = (0xD2, 0xB7, 0x7D)
QUIET = (0xBA, 0xC1, 0xB1)
GREEN = (0x36, 0x58, 0x47)
FADE = 0.8  # card fade in/out, seconds


def find_repo_fonts() -> Path:
    here = Path(__file__).resolve()
    for p in [here.parents[3] / "assets" / "fonts", Path("D:/Projects/patriarch/assets/fonts")]:
        if p.is_dir():
            return p
    return Path("assets/fonts")


class Fonts:
    def __init__(self, root: Path):
        self.root = root

    def serif(self, size: int, bold: bool = False) -> ImageFont.FreeTypeFont:
        return ImageFont.truetype(str(self.root / "pt-serif" / ("PT_Serif-Web-Bold.ttf" if bold else "PT_Serif-Web-Regular.ttf")), size)

    def caption(self, size: int, bold: bool = True) -> ImageFont.FreeTypeFont:
        n = "PT_Sans-Caption-Web-Bold.ttf" if bold else "PT_Sans-Caption-Web-Regular.ttf"
        return ImageFont.truetype(str(self.root / "pt-sans-caption" / n), size)


def tracked_width(font, text: str, tracking: float) -> float:
    return sum(font.getlength(c) for c in text) + tracking * (len(text) - 1)


def draw_tracked(draw, xy, text, font, fill, tracking: float, anchor_center: bool = True):
    x, y = xy
    if anchor_center:
        x -= tracked_width(font, text, tracking) / 2
    for c in text:
        draw.text((x, y), c, font=font, fill=fill)
        x += font.getlength(c) + tracking


def text_layer(draw_fn, shadow: int = 10, shadow_alpha: int = 170) -> Image.Image:
    """Transparent full-frame layer with a soft drop shadow under whatever draw_fn draws (ink, alpha-aware)."""
    mask = Image.new("L", (W, H), 0)
    draw_fn(ImageDraw.Draw(mask), 255)
    glow = mask.filter(ImageFilter.GaussianBlur(shadow)).point(lambda v: min(255, int(v * shadow_alpha / 255 * 2)))
    layer = Image.new("RGBA", (W, H), INK + (0,))
    layer.putalpha(glow)
    return layer


def vignette(cx: float, cy: float, rx: float, ry: float, alpha: int) -> Image.Image:
    m = Image.new("L", (W, H), 0)
    ImageDraw.Draw(m).ellipse((cx - rx, cy - ry, cx + rx, cy + ry), fill=alpha)
    m = m.filter(ImageFilter.GaussianBlur(min(rx, ry) * 0.45))
    layer = Image.new("RGBA", (W, H), INK + (0,))
    layer.putalpha(m)
    return layer


def render_title(fonts: Fonts, text: str) -> Image.Image:
    font = fonts.serif(88)
    tw = font.getlength(text)
    cx, cy = W / 2, H * 0.5
    img = vignette(cx, cy, tw / 2 + 260, 190, 150)

    def draw(d, fill):
        d.text((cx, cy), text, font=font, fill=fill, anchor="mm")

    img.alpha_composite(text_layer(draw, shadow=12))
    d = ImageDraw.Draw(img)
    d.text((cx, cy), text, font=font, fill=LIGHT + (255,), anchor="mm")
    # short brass rule under the text, as the gold dividers of the design system
    d.rectangle((cx - 48, cy + 74, cx + 48, cy + 75), fill=GOLD + (255,))
    return img


def render_caption(fonts: Fonts, text: str) -> Image.Image:
    font = fonts.caption(22, bold=False)
    x, y = 64, H - 64  # safe margin ~3.3 % (title-safe for 16:9)
    img = vignette(x + 230, y, 420, 90, 120)
    d = ImageDraw.Draw(img)
    # thin gold tick before the text (rule of the panels)
    d.rectangle((x, y - 12, x + 2, y + 12), fill=GOLD + (255,))
    d.text((x + 16, y), text, font=font, fill=LIGHT + (230,), anchor="lm")
    return img


def crop_logo(path: Path, width: int) -> Image.Image:
    logo = Image.open(path).convert("RGBA")
    logo = logo.crop(logo.getchannel("A").getbbox())
    return logo.resize((width, round(logo.height * width / logo.width)), Image.LANCZOS)


def render_banner_part(fonts: Fonts, brand: Path, kind: str, text: str) -> Image.Image:
    img = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    cx = W / 2
    if kind == "banner_logo":
        logo = crop_logo(brand / "logo_light.png", 760)  # cream logo reads on the dark plate
        top = 170
        img.alpha_composite(logo, (round(cx - logo.width / 2), top))
        ry = top + logo.height + 44
        d.rectangle((cx - 48, ry, cx + 48, ry + 1), fill=GOLD + (255,))
    elif kind == "banner_tagline":
        draw_tracked(d, (cx, 560), text.upper(), fonts.caption(30), GOLD + (255,), 7)
    elif kind == "banner_wishlist":
        font = fonts.caption(32)
        tw = tracked_width(font, text.upper(), 4)
        bw, bh = max(760, tw + 96), 76
        x0, y0 = cx - bw / 2, 650
        d.rounded_rectangle((x0, y0, x0 + bw, y0 + bh), radius=2, fill=GREEN + (255,), outline=GOLD + (200,), width=1)
        draw_tracked(d, (cx, y0 + 18), text.upper(), font, LIGHT + (255,), 4)
    elif kind == "banner_stores":
        draw_tracked(d, (cx, 780), text.upper(), fonts.caption(22), QUIET + (255,), 5)
    elif kind == "banner_release":
        draw_tracked(d, (cx, 830), text.upper(), fonts.caption(20, bold=False), QUIET + (230,), 5)
    else:
        raise SystemExit(f"unknown banner kind {kind}")
    return img


class Card:
    def __init__(self, kind: str, start: float, end: float, text: str):
        self.kind, self.start, self.end, self.text = kind, start, end, text
        self.png: Path | None = None


def read_titles(path: Path) -> list[Card]:
    cards = []
    for n, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        parts = [p.strip() for p in line.split("|", 3)]
        if len(parts) != 4:
            raise SystemExit(f"{path}:{n}: expected 'kind | start | end | text'")
        cards.append(Card(parts[0], float(parts[1]), float(parts[2]), parts[3]))
    return cards


class Timeline:
    def __init__(self):
        self.shots: list[tuple[str, float | None]] = []
        self.xfade = 0.5
        self.banner = 10.0


def read_shots(path: Path) -> Timeline:
    t = Timeline()
    for line in path.read_text(encoding="utf-8").splitlines():
        s = line.split("#")[0].split()
        if not s:
            continue
        if s[0] == "shot":
            t.shots.append((s[1], float(s[2]) if len(s) > 2 and s[2] != "auto" else None))
        elif s[0] == "xfade":
            t.xfade = float(s[1])
        elif s[0] == "banner":
            t.banner = float(s[1])
        else:
            raise SystemExit(f"{path}: unknown directive {s[0]}")
    return t


def shot_dir(frames: Path, name: str) -> Path:
    c = sorted(frames.glob(f"{name}_*x*_{FPS}fps"))
    if not c:
        c = sorted(frames.glob(f"{name}_*"))
    if not c:
        raise SystemExit(f"no frame folder for shot {name} in {frames}")
    return c[0]


def run(cmd: list[str], env: dict, capture: bool = False) -> str:
    print(">", " ".join(f'"{c}"' if " " in c else c for c in cmd)[:400], flush=True)
    r = subprocess.run(cmd, env=env, capture_output=capture, text=True, encoding="utf-8", errors="replace")
    if r.returncode:
        sys.stderr.write((r.stderr or "")[-3000:])
        raise SystemExit(f"command failed: {cmd[0]}")
    return (r.stderr or "") if capture else ""


def normalise_audio(ffmpeg: str, music: Path, out: Path, env: dict) -> None:
    """Two-pass loudnorm to -16 LUFS (TP -1.5), 48 kHz."""
    probe = "loudnorm=I=-16:TP=-1.5:LRA=11:print_format=json"
    log = run([ffmpeg, "-hide_banner", "-y", "-i", str(music), "-af", probe, "-f", "null", "-"], env, capture=True)
    m = json.loads(re.search(r"\{[^{}]*\"input_i\"[^{}]*\}", log, re.S).group(0))
    flt = (f"loudnorm=I=-16:TP=-1.5:LRA=11:measured_I={m['input_i']}:measured_TP={m['input_tp']}:"
           f"measured_LRA={m['input_lra']}:measured_thresh={m['input_thresh']}:offset={m['target_offset']}:linear=true")
    run([ffmpeg, "-hide_banner", "-y", "-i", str(music), "-af", flt, "-ar", "48000", str(out)], env)


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    here = Path(__file__).resolve().parent
    ap.add_argument("--frames", required=True, type=Path, help="folder with <shot>_1920x1080_60fps/frame_%%05d.png")
    ap.add_argument("--music", required=True, type=Path, help="WAV (or anything ffmpeg reads) to mux")
    ap.add_argument("--titles", type=Path, default=here / "titles.txt")
    ap.add_argument("--shots", type=Path, default=here / "shots.txt", help="shot timeline")
    ap.add_argument("--brand", required=True, type=Path, help="folder with logo_light.png exported from Penpot")
    ap.add_argument("--out", required=True, type=Path, help="1080p60 mp4; a 720p30 copy is written next to it (_720p)")
    ap.add_argument("--fonts", type=Path, default=find_repo_fonts())
    ap.add_argument("--ffmpeg", default=r"D:\patriarch-teaser\ffmpeg\ffmpeg-9.1-essentials_build\bin\ffmpeg.exe")
    ap.add_argument("--tmp", type=Path, default=Path(r"D:\patriarch-teaser\tmp"))
    ap.add_argument("--crf", type=int, default=18)
    ap.add_argument("--stills", action="store_true", help="also export a PNG still of each card over its mid frame")
    ap.add_argument("--no-720", action="store_true")
    a = ap.parse_args()

    a.tmp.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ, TEMP=str(a.tmp), TMP=str(a.tmp))  # never write big temp files to C:
    fonts = Fonts(a.fonts)
    tl = read_shots(a.shots)
    cards = read_titles(a.titles)

    # shot durations (default: frame count / fps)
    shots = []
    for name, dur in tl.shots:
        d = shot_dir(a.frames, name)
        n = len(list(d.glob("frame_*.png")))
        shots.append((name, d, dur if dur is not None else n / FPS, n))
        if dur is not None and n < round(dur * FPS):
            raise SystemExit(f"shot {name}: {n} frames, timeline wants {dur} s")
    body = sum(s[2] for s in shots) - tl.xfade * (len(shots) - 1)
    total = body + tl.banner
    print(f"video body {body:.2f} s + banner {tl.banner:.1f} s = {total:.2f} s")

    # overlays
    ov = a.tmp / "overlays"
    ov.mkdir(exist_ok=True)
    for i, c in enumerate(cards):
        if c.kind.startswith("banner_"):
            c.start += body
            c.end += body
            img = render_banner_part(fonts, a.brand, c.kind, c.text)
        elif c.kind == "title":
            img = render_title(fonts, c.text)
        elif c.kind == "caption":
            img = render_caption(fonts, c.text)
        else:
            raise SystemExit(f"unknown card kind {c.kind}")
        if c.kind.startswith("banner_") and c.end > total + 1e-6:
            c.end = total
        c.png = ov / f"{i:02d}_{c.kind}.png"
        img.save(c.png)

    # filter graph
    inputs, fc = [], []
    for name, d, dur, n in shots:
        inputs += ["-framerate", str(FPS), "-start_number", "1", "-i", str(d / "frame_%05d.png")]
    prev, off = "[0:v]", 0.0
    for k in range(1, len(shots)):
        off += shots[k - 1][2] - tl.xfade
        fc.append(f"{prev}[{k}:v]xfade=transition=fade:duration={tl.xfade}:offset={off:.3f}[x{k}]")
        prev = f"[x{k}]"
    fc.append(f"{prev}tpad=stop_mode=clone:stop_duration={tl.banner},format=rgba[base]")
    cur = "[base]"
    idx = len(shots)
    # dim plate for the end banner: ink at 93 %, fades in over 2.5 s after the body, hides the frozen frame
    inputs += ["-f", "lavfi", "-i", f"color=c=0x{INK[0]:02x}{INK[1]:02x}{INK[2]:02x}:s={W}x{H}:r={FPS}:d={tl.banner}"]
    fc.append(f"[{idx}:v]format=rgba,colorchannelmixer=aa=0.93,fade=t=in:st=0:d=2.5:alpha=1,setpts=PTS-STARTPTS+{body:.3f}/TB[dim]")
    fc.append(f"{cur}[dim]overlay=eof_action=pass[b0]")
    cur, idx = "[b0]", idx + 1
    for j, c in enumerate(cards):
        dur = c.end - c.start
        inputs += ["-loop", "1", "-framerate", str(FPS), "-t", f"{dur:.3f}", "-i", str(c.png)]
        fo = max(0.0, dur - FADE)
        fc.append(f"[{idx}:v]format=rgba,fade=t=in:st=0:d={FADE}:alpha=1,fade=t=out:st={fo:.3f}:d={FADE}:alpha=1,"
                  f"setpts=PTS-STARTPTS+{c.start:.3f}/TB[o{j}]")
        fc.append(f"{cur}[o{j}]overlay=eof_action=pass[b{j + 1}]")
        cur, idx = f"[b{j + 1}]", idx + 1
    fc.append(f"{cur}fade=t=in:st=0:d=0.6:color=0x{INK[0]:02x}{INK[1]:02x}{INK[2]:02x},"
              f"fade=t=out:st={total - 1.5:.3f}:d=1.5:color=0x{INK[0]:02x}{INK[1]:02x}{INK[2]:02x},format=yuv420p[v]")
    script = a.tmp / "filter.txt"
    script.write_text(";\n".join(fc), encoding="utf-8")

    # audio
    norm = a.tmp / "music_norm.wav"
    normalise_audio(a.ffmpeg, a.music, norm, env)
    afl = f"apad=whole_dur={total:.3f},afade=t=in:st=0:d=1,afade=t=out:st={total - 4:.3f}:d=4"

    a.out.parent.mkdir(parents=True, exist_ok=True)
    run([a.ffmpeg, "-hide_banner", "-y", *inputs, "-i", str(norm), "-/filter_complex", str(script),
         "-map", "[v]", "-map", f"{idx + 0}:a", "-af", afl, "-t", f"{total:.3f}", "-r", str(FPS),
         "-c:v", "libx264", "-preset", "medium", "-crf", str(a.crf), "-pix_fmt", "yuv420p",
         "-c:a", "aac", "-b:a", "320k", "-ar", "48000", "-movflags", "+faststart", str(a.out)], env)

    if not a.no_720:
        light = a.out.with_name(a.out.stem + "_720p.mp4")
        run([a.ffmpeg, "-hide_banner", "-y", "-i", str(a.out), "-vf", "scale=1280:720:flags=lanczos,fps=30",
             "-c:v", "libx264", "-preset", "slow", "-crf", "24", "-maxrate", "6M", "-bufsize", "12M", "-pix_fmt", "yuv420p",
             "-c:a", "aac", "-b:a", "192k", "-movflags", "+faststart", str(light)], env)
        print(f"720p copy: {light} ({light.stat().st_size / 1e6:.1f} MB)")

    if a.stills:
        sd = a.out.parent / (a.out.stem + "_stills")
        sd.mkdir(exist_ok=True)
        marks = {f"{c.kind}_{k}": (c.start + c.end) / 2 for k, c in enumerate(cards)}
        for nme, t in marks.items():
            run([a.ffmpeg, "-hide_banner", "-y", "-ss", f"{t:.2f}", "-i", str(a.out), "-frames:v", "1", "-update", "1", str(sd / f"{nme}.png")], env)
    print(f"done: {a.out} ({a.out.stat().st_size / 1e6:.1f} MB)")


if __name__ == "__main__":
    main()
