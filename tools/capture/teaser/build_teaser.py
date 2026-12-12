#!/usr/bin/env python3
"""Teaser post-production: shots + titles + caption + end banner + music -> mp4 (issue #921).

Everything big stays outside the repo. Inputs are parameters; the timeline (shots.txt) and texts (titles_<lang>.txt)
are plain files next to this script.

  # one video
  python build_teaser.py --lang en --format 16x9 --frames D:/patriarch-teaser/frames_v2 D:/patriarch-teaser/frames \
      --ui-frames D:/patriarch-teaser/frames_ui --concepts D:/patriarch-teaser/concepts \
      --music D:/patriarch-teaser/music/x.wav --brand D:/patriarch-teaser/brand --out D:/patriarch-teaser/x.mp4
  # all four (ru/en x 16x9/9x16) + 720p copies into a folder; --tag preview gives *_preview.mp4, no tag = final names
  python build_teaser.py --all --out-dir D:/patriarch-teaser/out --tag preview ...same inputs...

Formats: 16x9 = 1920x1080 @60 (YouTube); 9x16 = 1080x1920 @30 (Reels): the 16:9 picture is contained in the middle
over a blurred, darkened, zoomed copy of itself, titles/caption/banner are laid out natively in the free bands and
keep out of the Reels UI zones (top 12 %, bottom 20 %).

Look: the design system "Rodovaya kantselyariya" (docs/dev/ui-design.md, data/ui/theme.pd): PT Serif for titles,
PT Sans Caption (bold, tracked, upper case) for labels, colours light / gold / green / cover ink #172b23, the brand
logo exported from Penpot page 04. Fonts: OFL files from assets/fonts (assets/LICENSES.csv). Needs Pillow and ffmpeg.
"""
from __future__ import annotations

import argparse
import copy
import json
import os
import re
import subprocess
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFilter, ImageFont

# Tokens (data/ui/theme.pd) and the brand colours of the Penpot cover boards (page 04).
INK = (0x17, 0x2B, 0x23)  # cover background #172b23 (brand dark green; theme "ink" is #1B2523)
LIGHT = (0xF3, 0xEA, 0xD6)
GOLD = (0xD2, 0xB7, 0x7D)
QUIET = (0xBA, 0xC1, 0xB1)
GREEN = (0x36, 0x58, 0x47)
FADE = 0.8  # card fade in/out, seconds
INK_HEX = "0x%02x%02x%02x" % INK


class Lay:
    """Output canvas. 9x16: the 1920x1080 picture sits in a 1080x608 window with free bands above and below."""

    def __init__(self, fmt: str):
        self.v = fmt == "9x16"
        self.W, self.H = (1080, 1920) if self.v else (1920, 1080)
        self.fps = 30 if self.v else 60
        self.pic_y = 656  # (1920 - 608) / 2
        # Reels safe zones: text stays in y 230 (12 %) .. 1536 (80 %)
        self.safe_top, self.safe_bottom = round(self.H * 0.12), round(self.H * 0.80)


def find_repo_fonts() -> Path:
    here = Path(__file__).resolve()
    for p in [*[q / "assets" / "fonts" for q in here.parents], Path("D:/Projects/patriarch/assets/fonts")]:
        if p.is_dir():
            return p
    return Path("assets/fonts")


class Fonts:
    def __init__(self, root: Path):
        self.root = root

    def serif(self, size: int) -> ImageFont.FreeTypeFont:
        return ImageFont.truetype(str(self.root / "pt-serif" / "PT_Serif-Web-Regular.ttf"), size)

    def caption(self, size: int, bold: bool = True) -> ImageFont.FreeTypeFont:
        n = "PT_Sans-Caption-Web-Bold.ttf" if bold else "PT_Sans-Caption-Web-Regular.ttf"
        return ImageFont.truetype(str(self.root / "pt-sans-caption" / n), size)


def tracked_width(font, text: str, tracking: float) -> float:
    return sum(font.getlength(c) for c in text) + tracking * (len(text) - 1)


def draw_tracked(draw, xy, text, font, fill, tracking: float):
    x, y = xy
    x -= tracked_width(font, text, tracking) / 2
    for c in text:
        draw.text((x, y), c, font=font, fill=fill)
        x += font.getlength(c) + tracking


def fit_caption(fonts: Fonts, text: str, size: int, tracking: float, maxw: float, bold: bool = True):
    while size > 12:
        f = fonts.caption(size, bold)
        if tracked_width(f, text, tracking) <= maxw:
            return f
        size -= 2
        tracking = max(1.0, tracking - 0.3)
    return fonts.caption(size, bold)


def wrap(font, text: str, maxw: float) -> list[str]:
    lines, cur = [], ""
    for w in text.split():
        t = (cur + " " + w).strip()
        if cur and font.getlength(t) > maxw:
            lines.append(cur)
            cur = w
        else:
            cur = t
    return lines + [cur]


def shadow_layer(lay: Lay, draw_fn, radius: int = 10) -> Image.Image:
    mask = Image.new("L", (lay.W, lay.H), 0)
    draw_fn(ImageDraw.Draw(mask), 255)
    glow = mask.filter(ImageFilter.GaussianBlur(radius)).point(lambda v: min(255, int(v * 1.3)))
    layer = Image.new("RGBA", (lay.W, lay.H), INK + (0,))
    layer.putalpha(glow)
    return layer


def vignette(lay: Lay, cx: float, cy: float, rx: float, ry: float, alpha: int) -> Image.Image:
    m = Image.new("L", (lay.W, lay.H), 0)
    ImageDraw.Draw(m).ellipse((cx - rx, cy - ry, cx + rx, cy + ry), fill=alpha)
    m = m.filter(ImageFilter.GaussianBlur(min(rx, ry) * 0.45))
    layer = Image.new("RGBA", (lay.W, lay.H), INK + (0,))
    layer.putalpha(m)
    return layer


def render_title(fonts: Fonts, lay: Lay, text: str, style: str):
    """Returns (RGBA layer, (cx, y) of the brass rule drawn in by the filter graph or None)."""
    if lay.v:  # in the free top band, between the Reels top zone and the picture
        font = fonts.serif(76)
        lines = wrap(font, text, lay.W - 140)
        lh = 92
        cy = (lay.safe_top + lay.pic_y) / 2 - 10
        y0 = cy - lh * (len(lines) - 1) / 2

        def draw(d, fill):
            for i, ln in enumerate(lines):
                d.text((lay.W / 2, y0 + i * lh), ln, font=font, fill=fill, anchor="mm")

        img = shadow_layer(lay, draw, 8)
        d = ImageDraw.Draw(img)
        draw(d, LIGHT + (255,))
        return img, (lay.W / 2, y0 + lh * (len(lines) - 1) + 62)
    if style == "plate":  # over UI footage / concept boards: dark paper-like plate as in the panels, lower third
        font = fonts.serif(56)
        tw = font.getlength(text)
        cx, cy, bw, bh = lay.W / 2, 905, tw + 128, 112
        img = Image.new("RGBA", (lay.W, lay.H), (0, 0, 0, 0))
        d = ImageDraw.Draw(img)
        d.rounded_rectangle((cx - bw / 2, cy - bh / 2, cx + bw / 2, cy + bh / 2), radius=2, fill=INK + (232,))
        d.rectangle((cx - bw / 2, cy - bh / 2, cx + bw / 2, cy - bh / 2 + 1), fill=GOLD + (255,))
        d.text((cx, cy + 2), text, font=font, fill=LIGHT + (255,), anchor="mm")
        return img, None
    font = fonts.serif(88)
    cx, cy = lay.W / 2, lay.H * 0.5
    img = vignette(lay, cx, cy, font.getlength(text) / 2 + 260, 190, 150)

    def draw(d, fill):
        d.text((cx, cy), text, font=font, fill=fill, anchor="mm")

    img.alpha_composite(shadow_layer(lay, draw, 12))
    d = ImageDraw.Draw(img)
    d.text((cx, cy), text, font=font, fill=LIGHT + (255,), anchor="mm")
    return img, (cx, cy + 74)  # brass rule, as the dividers of the system, drawn in by the graph


def render_caption(fonts: Fonts, lay: Lay, text: str) -> Image.Image:
    if lay.v:  # centred in the free band under the picture, above the Reels bottom zone
        font = fonts.caption(30, bold=False)
        tw = font.getlength(text)
        x = (lay.W - tw - 18) / 2
        y = lay.pic_y + 608 + 56
        img = Image.new("RGBA", (lay.W, lay.H), (0, 0, 0, 0))
        d = ImageDraw.Draw(img)
        d.rectangle((x, y - 15, x + 2, y + 15), fill=GOLD + (255,))
        d.text((x + 18, y), text, font=font, fill=LIGHT + (235,), anchor="lm")
        return img
    font = fonts.caption(22, bold=False)
    x, y = 64, lay.H - 64  # safe margin ~3.3 % (title-safe for 16:9)
    img = vignette(lay, x + 230, y, 420, 90, 120)
    d = ImageDraw.Draw(img)
    d.rectangle((x, y - 12, x + 2, y + 12), fill=GOLD + (255,))  # thin brass tick, rule of the panels
    d.text((x + 16, y), text, font=font, fill=LIGHT + (230,), anchor="lm")
    return img


def crop_logo(path: Path, width: int) -> Image.Image:
    logo = Image.open(path).convert("RGBA")
    logo = logo.crop(logo.getchannel("A").getbbox())
    return logo.resize((width, round(logo.height * width / logo.width)), Image.LANCZOS)


ICONS = {"steam": "steam", "epic games store": "epicgames", "epic games": "epicgames", "vk": "vk", "telegram": "telegram", "youtube": "youtube", "instagram": "instagram"}


def load_icon(brand: Path, label: str, color, height: int) -> Image.Image | None:
    """Single-colour platform mark, or None (then the row shows the name only, e.g. VK Play has no mark here)."""
    name = ICONS.get(label.strip().lower())
    path = brand / "platforms" / f"{name}.png" if name else None
    if not path or not path.exists():
        return None
    im = Image.open(path).convert("RGBA")
    a = im.getchannel("A")
    a = a.crop(a.getbbox())
    h = height
    w = max(1, round(a.width * h / a.height))
    a = a.resize((w, h), Image.LANCZOS)
    out = Image.new("RGBA", (w, h), color[:3] + (255,))
    out.putalpha(a)
    return out


def render_logo_sweep(lay: Lay, brand: Path, out_dir: Path, nframes: int):
    """Frames of a short soft light sweep clipped to the logo; returns (frame pattern, (x, y)) for the overlay."""
    from PIL import ImageChops

    lw = 840 if lay.v else 760
    logo = crop_logo(brand / "logo_light.png", lw)
    lh = logo.height
    tmpl = Image.new("L", (3 * lw, lh), 0)
    band = [(1.5 * lw - 40 + lh * 0.45, 0), (1.5 * lw + 40 + lh * 0.45, 0), (1.5 * lw + 40 - lh * 0.45, lh), (1.5 * lw - 40 - lh * 0.45, lh)]
    ImageDraw.Draw(tmpl).polygon(band, fill=255)
    tmpl = tmpl.filter(ImageFilter.GaussianBlur(16))
    out_dir.mkdir(parents=True, exist_ok=True)
    for k in range(nframes):
        pr = k / max(1, nframes - 1)
        e = pr * pr * (3 - 2 * pr)  # smoothstep
        x0 = round(2 * lw * (1 - e))
        m = ImageChops.multiply(tmpl.crop((x0, 0, x0 + lw, lh)), logo.getchannel("A")).point(lambda v: int(v * 0.85))
        fr = Image.new("RGBA", (lw, lh), (255, 247, 222, 0))
        fr.putalpha(m)
        fr.save(out_dir / f"sweep_{k + 1:03d}.png")
    top = 400 if lay.v else 170
    return out_dir / "sweep_%03d.png", (round((lay.W - lw) / 2), top)


def draw_icon_row(d, img, brand: Path, items, y: float, size: int, tracking: float, maxw: float, color, gap: int,
                  fonts: Fonts, bold: bool = True) -> None:
    """Centred row of [mark] NAME entries separated by small brass dots; shrinks to fit maxw."""
    while True:
        f = fonts.caption(size, bold)
        icons = [load_icon(brand, it, color, round(size * 1.15)) for it in items]
        ws = [(ic.width + 12 if ic else 0) + tracked_width(f, it.upper(), tracking) for ic, it in zip(icons, items)]
        total = sum(ws) + gap * (len(items) - 1)
        if total <= maxw or size <= 12:
            break
        size -= 2
        tracking = max(1.0, tracking - 0.3)
    x = (img.width - total) / 2
    for i, (ic, it, w) in enumerate(zip(icons, items, ws)):
        tx = x
        if ic:
            img.alpha_composite(ic, (round(x), round(y + size * 0.62 - ic.height / 2)))
            tx = x + ic.width + 12
        for ch in it.upper():
            d.text((tx, y), ch, font=f, fill=color, anchor="la")
            tx += f.getlength(ch) + tracking
        x += w
        if i < len(items) - 1:
            d.ellipse((x + gap / 2 - 2, y + size * 0.62 - 2, x + gap / 2 + 2, y + size * 0.62 + 2), fill=GOLD + (200,))
            x += gap


def render_banner_part(fonts: Fonts, lay: Lay, brand: Path, kind: str, text: str) -> Image.Image:
    img = Image.new("RGBA", (lay.W, lay.H), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    cx = lay.W / 2
    lw = 840 if lay.v else 760
    logo = crop_logo(brand / "logo_light.png", lw)  # cream logo reads on the dark plate
    top = 400 if lay.v else 170
    rule = top + logo.height + (48 if lay.v else 44)
    off = dict(banner_tagline=80, banner_wishlist=190, banner_stores=350, banner_release=410) if lay.v else dict(
        banner_tagline=75, banner_wishlist=165, banner_stores=295, banner_release=345)
    maxw = lay.W - 140
    T = text.upper()
    if kind == "banner_logo":
        img.alpha_composite(logo, (round(cx - logo.width / 2), top))
        d.rectangle((cx - 48, rule, cx + 48, rule + 1), fill=GOLD + (255,))
    elif kind == "banner_tagline":
        f = fit_caption(fonts, T, 30, 7, maxw)
        draw_tracked(d, (cx, rule + off[kind]), T, f, GOLD + (255,), 7)
    elif kind == "banner_wishlist":
        f = fit_caption(fonts, T, 32, 4, maxw - 96)
        bw, bh = max(lw, tracked_width(f, T, 4) + 96), 76
        x0, y0 = cx - bw / 2, rule + off[kind]
        d.rounded_rectangle((x0, y0, x0 + bw, y0 + bh), radius=2, fill=GREEN + (255,), outline=GOLD + (200,), width=1)
        draw_tracked(d, (cx, y0 + 38 - f.size * 0.62), T, f, LIGHT + (255,), 4)
    elif kind == "banner_stores":
        draw_icon_row(d, img, brand, [x.strip() for x in text.split(" · ")], rule + off[kind], 22, 5, maxw, QUIET + (255,), 44, fonts)
    elif kind == "banner_release":
        draw_tracked(d, (cx, rule + off[kind]), T, fit_caption(fonts, T, 20, 5, maxw, bold=False), QUIET + (230,), 5)
    elif kind == "banner_links":  # "Label — url | ...": 2x2 grid on 16:9, one line per link on 9:16
        items = [tuple(x.strip() for x in it.split(" — ", 1)) for it in text.split(" | ")]
        size, gap = 26, 90
        while True:
            fl, fu = fonts.caption(size, bold=True), fonts.caption(size, bold=False)
            icons = [load_icon(brand, lb, GOLD, round(size * 1.05)) for lb, _ in items]
            widths = [(ic.width + 10 if ic else 0) + fl.getlength(lb) + 14 + fu.getlength(u) for (lb, u), ic in zip(items, icons)]
            colw = [max(widths[c::2]) for c in (0, 1)]
            need = max(widths) if lay.v else sum(colw) + gap
            if need <= maxw or size <= 14:
                break
            size -= 2
        step = 54 if lay.v else 56
        y0 = rule + (500 if lay.v else 425)
        pos = []
        for i in range(len(items)):
            if lay.v:
                pos.append(((lay.W - widths[i]) / 2, y0 + i * step))
            else:
                pos.append(((lay.W - sum(colw) - gap) / 2 + (i % 2) * (colw[0] + gap), y0 + (i // 2) * step))
        for (lb, u), (x, y), ic in zip(items, pos, icons):
            if ic:
                img.alpha_composite(ic, (round(x), round(y - ic.height / 2)))
                x += ic.width + 10
            d.text((x, y), lb, font=fl, fill=GOLD + (255,), anchor="lm")
            d.text((x + fl.getlength(lb) + 14, y), u, font=fu, fill=LIGHT + (235,), anchor="lm")
        if not lay.v:  # thin brass divider between the two columns
            sx = pos[0][0] + colw[0] + gap / 2
            d.rectangle((sx, y0 - 16, sx + 1, y0 + step + 16), fill=GOLD + (160,))
    else:
        raise SystemExit(f"unknown banner kind {kind}")
    return img


def render_placeholder(path: Path, label: str) -> None:
    """Clearly marked stand-in for a shot whose frames or still do not exist yet."""
    img = Image.new("RGB", (1920, 1080), (0x3A, 0x1E, 0x24))
    d = ImageDraw.Draw(img)
    for x in range(-1080, 1920, 60):
        d.line((x, 1080, x + 1080, 0), fill=(0x4A, 0x2A, 0x30), width=6)
    f = ImageFont.truetype(str(find_repo_fonts() / "pt-sans-caption" / "PT_Sans-Caption-Web-Bold.ttf"), 64)
    d.text((960, 500), "PLACEHOLDER", font=f, fill=(255, 255, 255), anchor="mm")
    d.text((960, 600), label, font=f, fill=(0xE6, 0xB5, 0x9F), anchor="mm")
    img.save(path)


# ---------------------------------------------------------------- inputs: titles and timeline

class Card:
    def __init__(self, kind: str, start: float | None, end: float | None, text: str):
        self.kind, self.start, self.end, self.text = kind, start, end, text
        self.png: Path | None = None
        self.style = "center"
        self.rule = None
        self.sweep = None


def read_titles(path: Path) -> list[Card]:
    cards = []
    for n, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        p = [x.strip() for x in line.split("|", 3)]
        if len(p) != 4:
            raise SystemExit(f"{path}:{n}: expected 'kind | start | end | text'")
        num = lambda s: None if s in ("-", "") else float(s)  # noqa: E731
        cards.append(Card(p[0], num(p[1]), num(p[2]), p[3]))
    return cards


class Shot:
    def __init__(self, kind: str, name: str, dur: float | None, motion: str = "none"):
        self.kind, self.name, self.dur, self.motion = kind, name, dur, motion
        self.src: Path | None = None  # frame folder or still; None = placeholder
        self.start = 0.0
        self.placeholder = False
        self.at: float | None = None  # film time at which the transition into this shot starts (beat alignment)
        self.xin: tuple[str, float] | None = None  # (xfade transition, seconds) into this shot; None = timeline default
        self.first = 1  # first frame (1-based) when a long continuous sequence is cut into segments


class Timeline:
    def __init__(self):
        self.shots: list[Shot] = []
        self.xfade = 0.5
        self.banner = 9.0


def read_shots(path: Path) -> Timeline:
    t = Timeline()
    for line in path.read_text(encoding="utf-8").splitlines():
        s = line.split("#")[0].split()
        if not s:
            continue
        xin, at = None, None
        for tok in [x for x in s if x.startswith("xin=")]:  # xin=cut | xin=fadeblack:0.8 | xin=fade:0.5, optional @<film s>
            s.remove(tok)
            tok, _, atv = tok.partition("@")
            at = float(atv) if atv else None
            name, _, d = tok[4:].partition(":")
            xin = ("fade", 2 / 60) if name == "cut" else (name, float(d or 0.5))
        dur = lambda i: float(s[i]) if len(s) > i and s[i] != "auto" else None  # noqa: E731
        if s[0] in ("map", "ui"):
            sh = Shot(s[0], s[1], dur(2))
            sh.first = int(s[3]) if len(s) > 3 else 1  # optional first frame: cut a segment out of a long sequence
            sh.xin, sh.at = xin, at
            t.shots.append(sh)
        elif s[0] == "concept":
            sh = Shot("concept", s[1], dur(2), s[3] if len(s) > 3 else "push")
            sh.xin, sh.at = xin, at
            t.shots.append(sh)
        elif s[0] == "xfade":
            t.xfade = float(s[1])
        elif s[0] == "banner":
            t.banner = float(s[1])
        else:
            raise SystemExit(f"{path}: unknown directive {s[0]}")
    return t


def find_dir(roots: list[Path], name: str) -> Path | None:
    for r in roots:
        c = sorted(r.glob(f"{name}_*x*_60fps")) or sorted(r.glob(f"{name}_*"))
        c = [x for x in c if x.is_dir() and any(x.glob("frame_*.png"))]
        if c:
            return c[0]
    return None


# ---------------------------------------------------------------- ffmpeg

def run(cmd: list[str], env: dict, capture: bool = False) -> str:
    print(">", " ".join(f'"{c}"' if " " in c else c for c in cmd)[:300], flush=True)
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


def smoothstep(x: float) -> float:
    return x * x * (3 - 2 * x)


def motion_frames(still: Path, motion: str, n: int, out_dir: Path) -> Path:
    """Slow eased move on a still (starts at scale 1.0 with zero velocity, ends at rest): 3-5 % scale, rendered with
    sub-pixel bicubic resampling. (ffmpeg zoompan rounds the crop to whole pixels, which showed as 4-frame judder.)
    Frames are cached by still, motion and length."""
    key = f"{still.stem}_{motion}_{n}_{int(still.stat().st_mtime)}_{still.stat().st_size}"
    d = out_dir / key
    if (d / f"frame_{n:05d}.png").exists():
        return d
    d.mkdir(parents=True, exist_ok=True)
    im = Image.open(still).convert("RGB").resize((1920, 1080), Image.LANCZOS)
    for k in range(n):
        e = smoothstep(k / max(1, n - 1))
        if motion == "push":
            z, fx = 1 + 0.04 * e, 0.5
        elif motion == "pull":
            z, fx = 1.04 - 0.04 * e, 0.5
        elif motion == "panright":
            z, fx = 1.05, e
        elif motion == "panleft":
            z, fx = 1.05, 1 - e
        else:
            raise SystemExit(f"unknown motion {motion}")
        cw, ch = 1920 / z, 1080 / z
        x0, y0 = (1920 - cw) * fx, (1080 - ch) / 2
        im.transform((1920, 1080), Image.EXTENT, (x0, y0, x0 + cw, y0 + ch), resample=Image.BICUBIC).save(
            d / f"frame_{k + 1:05d}.png", compress_level=1)
    return d


def build_one(a, lang: str, fmt: str, out: Path, tl: Timeline, shots: list[Shot], ffmpeg: str, env: dict,
              fonts: Fonts, norm: Path) -> None:
    lay = Lay(fmt)
    cards = read_titles(a.titles_dir / f"titles_{lang}.txt")
    # shot start times: every shot overlaps the previous one by its transition (xin) or the default cross-dissolve
    t = 0.0
    for k, s in enumerate(shots):
        if k:
            if s.xin is None:
                s.xin = ("fade", tl.xfade)
            t -= s.xin[1]
            if s.at is not None:  # beat alignment: the previous shot is stretched or trimmed so the transition starts at `at`
                shots[k - 1].dur = s.at - shots[k - 1].start + s.xin[1]
                t = s.at
        s.start = t
        t += s.dur
    body = t
    total = body + tl.banner
    print(f"[{lang} {fmt}] body {body:.2f} s + banner {tl.banner:.1f} s = {total:.2f} s")

    def kind_at(time: float) -> str:
        for s in shots:
            if s.start <= time < s.start + s.dur:
                return "placeholder" if s.placeholder else s.kind
        return "map"

    cap = {c.kind: c for c in cards if c.kind.startswith("caption_")}
    for s in shots:
        s.group = "placeholder" if s.placeholder else ("concept" if s.kind == "concept" else "engine")  # type: ignore[attr-defined]
    runs: list[list[Shot]] = []
    for s in shots:
        if runs and runs[-1][0].group == s.group:  # type: ignore[attr-defined]
            runs[-1].append(s)
        else:
            runs.append([s])
    cards = [c for c in cards if not c.kind.startswith("caption_")]
    for r in runs:
        g = r[0].group  # type: ignore[attr-defined]
        if g != "engine":  # no caption on concept shots (owner decision) and none on placeholders
            continue
        c = Card("caption", r[0].start + 0.4, r[-1].start + r[-1].dur - 0.1, cap[f"caption_{g}"].text)
        cards.append(c)

    ov = a.tmp / "overlays" / f"{lang}_{fmt}"
    ov.mkdir(parents=True, exist_ok=True)
    for i, c in enumerate(cards):
        if c.kind.startswith("banner_"):
            c.start, c.end = body + c.start, min(total, body + c.end)
            img = render_banner_part(fonts, lay, a.brand, c.kind, c.text)
        elif c.kind == "title":
            c.style = "plate" if kind_at((c.start + c.end) / 2) in ("ui", "concept", "placeholder") else "center"
            img, c.rule = render_title(fonts, lay, c.text, c.style)
        elif c.kind == "caption":
            img = render_caption(fonts, lay, c.text)
        else:
            raise SystemExit(f"unknown card kind {c.kind}")
        c.png = ov / f"{i:02d}_{c.kind}.png"
        img.save(c.png)
        if c.kind == "banner_logo":
            nfr = round(0.9 * lay.fps)
            c.sweep = render_logo_sweep(lay, a.brand, ov / "sweep", nfr)

    inputs, fc = [], []
    for k, s in enumerate(shots):
        n = round(s.dur * 60)
        frames = s.src if (s.kind in ("map", "ui") and not s.placeholder) else None
        if s.kind == "concept" and not s.placeholder and s.motion != "none":
            frames = motion_frames(s.src, s.motion, n + 1, a.tmp / "motion")
            s.first = 1
        if frames is not None:
            inputs += ["-framerate", "60", "-start_number", str(s.first), "-i", str(frames / "frame_%05d.png")]
            chain = "tpad=stop_mode=clone:stop_duration=12,trim=duration=%.3f,setpts=PTS-STARTPTS," % s.dur
            chain += "scale=1920:1080:flags=lanczos,"
            if s.kind == "map":  # gentle vignette on map footage only: the UI frames keep their HUD edges untouched
                chain += "vignette=angle=1.15,"
        else:  # still without motion, or placeholder
            inputs += ["-loop", "1", "-framerate", "60", "-t", f"{s.dur:.3f}", "-i", str(s.src)]
            chain = "scale=1920:1080:flags=lanczos,"
        fc.append(f"[{k}:v]{chain}setsar=1,format=yuv420p,fps=60[s{k}]")
    prev = "[s0]"
    for k in range(1, len(shots)):
        tr, xd = shots[k].xin
        fc.append(f"{prev}[s{k}]xfade=transition={tr}:duration={xd:.4f}:offset={shots[k].start:.4f}[x{k}]")
        prev = f"[x{k}]"
    # very light, seeded (deterministic) grain over every shot for cohesion (vignette is per map shot); text is added after
    tail = f"{prev}noise=alls=4:allf=t:all_seed=7,tpad=stop_mode=clone:stop_duration={tl.banner}"
    if lay.v:
        fc.append(f"{tail},fps=30,split=2[pa][pb]")
        fc.append("[pa]scale=-2:480,crop=270:480,boxblur=6:2,scale=1080:1920:flags=bicubic,eq=brightness=-0.32:saturation=0.8[bg]")
        fc.append("[pb]scale=1080:608:flags=lanczos[fg]")
        fc.append(f"[bg][fg]overlay=0:{lay.pic_y},format=rgba[base]")
    else:
        fc.append(f"{tail},format=rgba[base]")
    idx = len(shots)
    inputs += ["-f", "lavfi", "-i", f"color=c={INK_HEX}:s={lay.W}x{lay.H}:r={lay.fps}:d={tl.banner}"]
    fc.append(f"[{idx}:v]format=rgba,colorchannelmixer=aa={0.985 if lay.v else 0.93},fade=t=in:st=0:d=2.5:alpha=1,setpts=PTS-STARTPTS+{body:.3f}/TB[dim]")
    fc.append("[base][dim]overlay=eof_action=pass[b0]")
    cur, idx = "[b0]", idx + 1
    for j, c in enumerate(cards):
        dur = c.end - c.start
        banner = c.kind.startswith("banner_")
        fade = 0.6 if banner else FADE
        slide = 0 if c.kind == "banner_logo" else (10 if c.kind == "caption" else 22)  # px, eased ease-out cubic
        inputs += ["-loop", "1", "-framerate", str(lay.fps), "-t", f"{dur:.3f}", "-i", str(c.png)]
        fo = max(0.0, dur - fade)
        fc.append(f"[{idx}:v]format=rgba,fade=t=in:st=0:d={fade}:alpha=1,fade=t=out:st={fo:.3f}:d={fade}:alpha=1,"
                  f"setpts=PTS-STARTPTS+{c.start:.3f}/TB[o{j}]")
        ease = f"pow(1-min(1,max(0,(t-{c.start:.3f})/0.8)),3)"
        fc.append(f"{cur}[o{j}]overlay=x=0:y='{slide}*{ease}':eof_action=pass[b{j + 1}]")
        cur, idx = f"[b{j + 1}]", idx + 1
        if c.rule:  # brass hairline that draws in under the title, 0.35 s after it appears
            rx, ry = c.rule
            inputs += ["-f", "lavfi", "-i", f"color=c=0x{GOLD[0]:02x}{GOLD[1]:02x}{GOLD[2]:02x}:s=96x2:r={lay.fps}:d={dur:.3f}"]
            grow = "pow(1-min(1,max(0,(T-0.35)/0.7)),3)"
            fc.append(f"[{idx}:v]format=gbrap,geq=r={GOLD[0]}:g={GOLD[1]}:b={GOLD[2]}:"
                      f"a='255*lt(abs(X-47.5),48*(1-{grow}))',format=rgba,"
                      f"fade=t=out:st={fo:.3f}:d={fade}:alpha=1,setpts=PTS-STARTPTS+{c.start:.3f}/TB[r{j}]")
            fc.append(f"{cur}[r{j}]overlay=x={rx - 48:.1f}:y={ry:.1f}:eof_action=pass[rb{j}]")
            cur, idx = f"[rb{j}]", idx + 1
        if getattr(c, "sweep", None):  # short light sweep over the logo
            pat, (sx, sy) = c.sweep
            inputs += ["-framerate", str(lay.fps), "-i", str(pat)]
            fc.append(f"[{idx}:v]format=rgba,setpts=PTS-STARTPTS+{c.start + 0.7:.3f}/TB[sw{j}]")
            fc.append(f"{cur}[sw{j}]overlay=x={sx}:y={sy}:eof_action=pass[sb{j}]")
            cur, idx = f"[sb{j}]", idx + 1
    fc.append(f"{cur}fade=t=in:st=0:d=0.6:color={INK_HEX},fade=t=out:st={total - 1.5:.3f}:d=1.5:color={INK_HEX},scale=out_color_matrix=bt709:out_range=tv,format=yuv420p[v]")
    script = a.tmp / f"filter_{lang}_{fmt}.txt"
    script.write_text(";\n".join(fc), encoding="utf-8")

    afl = f"apad=whole_dur={total:.3f},afade=t=in:st=0:d=1,afade=t=out:st={total - 4:.3f}:d=4"
    # Reels: Instagram recompresses on upload, so feed it a rich source (10-12 Mbps target); keyframe every 2 s
    venc = (["-c:v", "libx264", "-preset", "slow", "-b:v", "11M", "-profile:v", "high", "-maxrate", "14M", "-bufsize", "28M", "-g", "60"]
            if lay.v else ["-c:v", "libx264", "-preset", "medium", "-crf", str(a.crf)])
    venc += ["-colorspace", "bt709", "-color_primaries", "bt709", "-color_trc", "bt709"]
    out.parent.mkdir(parents=True, exist_ok=True)
    run([ffmpeg, "-hide_banner", "-y", *inputs, "-i", str(norm), "-/filter_complex", str(script),
         "-map", "[v]", "-map", f"{idx}:a", "-af", afl, "-t", f"{total:.3f}", "-r", str(lay.fps), *venc,
         "-pix_fmt", "yuv420p", "-c:a", "aac", "-b:a", "256k" if lay.v else "320k", "-ar", "48000", "-movflags", "+faststart", str(out)], env)

    if not a.no_720:
        light = out.with_name(out.stem + "_720p.mp4")
        sc = "scale=720:1280:flags=lanczos" if lay.v else "scale=1280:720:flags=lanczos,fps=30"
        run([ffmpeg, "-hide_banner", "-y", "-i", str(out), "-vf", sc, "-c:v", "libx264", "-preset", "slow",
             "-b:v", "3300k", "-maxrate", "3800k", "-bufsize", "7600k", "-pix_fmt", "yuv420p",
             "-c:a", "aac", "-b:a", "128k", "-movflags", "+faststart", str(light)], env)
        print(f"720p copy: {light} ({light.stat().st_size / 1e6:.1f} MB)")
    if a.stills:
        sd = out.parent / (out.stem + "_stills")
        sd.mkdir(exist_ok=True)
        for k, c in enumerate(cards):
            run([ffmpeg, "-hide_banner", "-loglevel", "error", "-y", "-ss", f"{(c.start + c.end) / 2:.2f}", "-i", str(out),
                 "-frames:v", "1", "-update", "1", str(sd / f"{k:02d}_{c.kind}.png")], env)
    print(f"done: {out} ({out.stat().st_size / 1e6:.1f} MB)")


def lang_dir(base: Path, lang: str) -> Path | None:
    """Per-language input folder: <base>_<lang>; ru falls back to the plain <base> (the original Russian set)."""
    p = base.with_name(base.name + "_" + lang)
    if p.is_dir():
        return p
    return base if lang == "ru" and base.is_dir() else None


def resolve(tl: Timeline, a, lang: str) -> list[Shot]:
    """Sources of every shot for a language; whatever is missing becomes a clearly marked PLACEHOLDER."""
    ph = a.tmp / "placeholders" / lang
    ph.mkdir(parents=True, exist_ok=True)
    ui_dir, con_dir = lang_dir(a.ui_frames, lang), lang_dir(a.concepts, lang)
    shots = copy.deepcopy(tl.shots)
    for s in shots:
        if s.kind in ("map", "ui"):
            roots = a.frames if s.kind == "map" else ([ui_dir] if ui_dir else [])
            s.src = find_dir(roots, s.name)
            if s.src is not None and s.dur is None:
                s.dur = (len(list(s.src.glob("frame_*.png"))) - s.first + 1) / 60
        else:
            p = con_dir / f"{s.name}.png" if con_dir else None
            s.src = p if p and p.exists() else None
        if s.src is None:
            s.placeholder = True
            s.dur = s.dur or 4.0
            s.src = ph / f"{s.kind}_{s.name}.png"
            render_placeholder(s.src, f"{lang} {s.kind}: {s.name}")
            print(f"PLACEHOLDER [{lang}] for {s.kind} {s.name}")
    if a.strict and any(s.placeholder for s in shots):
        raise SystemExit(f"[{lang}] placeholders left, refusing to build a final: "
                         + ", ".join(s.name for s in shots if s.placeholder))
    return shots


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    here = Path(__file__).resolve().parent
    ap.add_argument("--lang", choices=["ru", "en"], default="en")
    ap.add_argument("--format", choices=["16x9", "9x16"], default="16x9")
    ap.add_argument("--all", action="store_true", help="ru+en x 16x9+9x16 into --out-dir")
    ap.add_argument("--frames", required=True, type=Path, nargs="+", help="map frame roots, searched in order")
    ap.add_argument("--ui-frames", type=Path, default=Path(r"D:\patriarch-teaser\frames_ui"))
    ap.add_argument("--concepts", type=Path, default=Path(r"D:\patriarch-teaser\concepts"))
    ap.add_argument("--music", required=True, type=Path)
    ap.add_argument("--titles-dir", dest="titles_dir", type=Path, default=here, help="folder with titles_ru.txt / titles_en.txt")
    ap.add_argument("--shots", type=Path, default=here / "shots.txt")
    ap.add_argument("--brand", required=True, type=Path, help="folder with logo_light.png exported from Penpot")
    ap.add_argument("--out", type=Path, help="single build: output mp4 (a *_720p copy is written next to it)")
    ap.add_argument("--out-dir", type=Path, help="--all: folder")
    ap.add_argument("--tag", default="", help="--all: file name tag, e.g. preview (no tag = final names)")
    ap.add_argument("--fonts", type=Path, default=find_repo_fonts())
    ap.add_argument("--ffmpeg", default=r"D:\patriarch-teaser\ffmpeg\ffmpeg-9.1-essentials_build\bin\ffmpeg.exe")
    ap.add_argument("--tmp", type=Path, default=Path(r"D:\patriarch-teaser\tmp"))
    ap.add_argument("--crf", type=int, default=18)
    ap.add_argument("--stills", action="store_true", help="also export a PNG still of each card")
    ap.add_argument("--no-720", action="store_true")
    ap.add_argument("--only", choices=["16x9", "9x16"], help="--all: build just this format")
    ap.add_argument("--strict", action="store_true", help="fail when any shot is a placeholder (use for final builds)")
    a = ap.parse_args()

    a.tmp.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ, TEMP=str(a.tmp), TMP=str(a.tmp))  # never write big temp files to C:
    fonts = Fonts(a.fonts)
    tl = read_shots(a.shots)

    norm = a.tmp / "music_norm.wav"
    normalise_audio(a.ffmpeg, a.music, norm, env)

    if a.all:
        shots_by_lang = {lg: resolve(tl, a, lg) for lg in ("ru", "en")}
        a.out_dir = a.out_dir or a.out.parent
        for lang in ("ru", "en"):
            for fmt in ("16x9", "9x16"):
                if a.only and fmt != a.only:
                    continue
                nm = f"teaser_{lang}_youtube_1080p60" if fmt == "16x9" else f"teaser_{lang}_instagram_1080x1920"
                out = a.out_dir / (nm + (f"_{a.tag}" if a.tag else "") + ".mp4")
                build_one(a, lang, fmt, out, tl, shots_by_lang[lang], a.ffmpeg, env, fonts, norm)
    else:
        build_one(a, a.lang, a.format, a.out, tl, resolve(tl, a, a.lang), a.ffmpeg, env, fonts, norm)


if __name__ == "__main__":
    main()
