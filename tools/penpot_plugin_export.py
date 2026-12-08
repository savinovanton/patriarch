#!/usr/bin/env python3
"""Penpot plugin-tree dump -> data/ui/layout/*.pd exporter (UI-D14).

The second export path next to tools/penpot_export.py: instead of the backend `get-file` snapshot it reads the
trees that the Penpot plugin API returns for a page (a JSON list of top-level boards with the plugin field
names: x y width height fills strokes shadows borderRadius* characters fontFamily ... children). The dump of one
page is one `NN.json`; `pages.json` in the same directory maps each file to its page name and board names.
Both live OUTSIDE the repository.

The plugin tree is first normalised to the backend shape that tools/penpot_export.py understands, and then
that module's BoardExporter and renderers write the `.pd` blocks: same key order, same rules (hidden layers
skipped, no default values), no second copy of the renderer. Only the icon collapse differs, because the
imported SVG icons carry other group names ("svg-g", "Иконка · …", "Значок · …").

Pure standard library, no network and no access tokens. Run it isolated:

    python -I tools/penpot_plugin_export.py <review-dir> --list
    python -I tools/penpot_plugin_export.py <review-dir> --manifest tools/penpot_review_layouts.json \\
        --out-dir data/ui/layout --snapshot-date 2026-12-07

Never write a token, a share link or a user id into a layout file, a comment or a commit message.
"""

from __future__ import annotations

import argparse
import importlib.util
import json
import re
import sys
from pathlib import Path
from typing import Any

_HERE = Path(__file__).resolve().parent
_spec = importlib.util.spec_from_file_location("penpot_export", _HERE / "penpot_export.py")
pe = importlib.util.module_from_spec(_spec)
sys.modules.setdefault("penpot_export", pe)
_spec.loader.exec_module(pe)

GENERATOR = "tools/penpot_plugin_export.py"

PLUGIN_TYPES = {
    "board": "frame",
    "rectangle": "rect",
    "ellipse": "circle",
    "text": "text",
    "group": "group",
    "path": "path",
    "boolean": "bool",
    "image": "image",
}

# A group named like this holds one imported vector icon (an invisible base rectangle plus its strokes).
ICON_NAME = re.compile(r"^(svg-g$|Иконка |Значок)")
VECTOR_TYPES = ("path", "circle")  # backend names after normalisation


# --------------------------------------------------------------------------------------------------
# Plugin tree -> backend-shaped objects
# --------------------------------------------------------------------------------------------------

def _flex_fields(flex: dict[str, Any]) -> dict[str, Any]:
    return {
        "layout": "flex",
        "layoutFlexDir": flex.get("dir", "row"),
        "layoutWrapType": flex.get("wrap", "nowrap"),
        "layoutAlignItems": flex.get("alignItems", "start"),
        "layoutJustifyContent": flex.get("justifyContent", "start"),
        "layoutAlignContent": flex.get("alignContent", "stretch"),
        "layoutGap": {"rowGap": flex.get("rowGap", 0), "columnGap": flex.get("columnGap", 0)},
        "layoutPadding": _padding(flex),
    }


def _grid_fields(grid: dict[str, Any]) -> dict[str, Any]:
    return {
        "layout": "grid",
        "layoutGridDir": grid.get("dir", "row"),
        "layoutGap": {"rowGap": grid.get("rowGap", 0), "columnGap": grid.get("columnGap", 0)},
        "layoutPadding": _padding(grid),
        "layoutGridRows": grid.get("rows") or [],
        "layoutGridColumns": grid.get("columns") or [],
    }


def _padding(layout: dict[str, Any]) -> dict[str, Any]:
    return {
        "p1": layout.get("topPadding", 0),
        "p2": layout.get("rightPadding", 0),
        "p3": layout.get("bottomPadding", 0),
        "p4": layout.get("leftPadding", 0),
    }


def _child_fields(child: dict[str, Any]) -> dict[str, Any]:
    out: dict[str, Any] = {
        "layoutItemHSizing": child.get("horizontalSizing", "fix"),
        "layoutItemVSizing": child.get("verticalSizing", "fix"),
        "layoutItemAlignSelf": child.get("alignSelf") or "auto",
        "layoutItemAbsolute": bool(child.get("absolute")),
        "layoutItemMargin": {
            "m1": child.get("topMargin", 0),
            "m2": child.get("rightMargin", 0),
            "m3": child.get("bottomMargin", 0),
            "m4": child.get("leftMargin", 0),
        },
    }
    for key, name in (
        ("layoutItemMinW", "minWidth"),
        ("layoutItemMaxW", "maxWidth"),
        ("layoutItemMinH", "minHeight"),
        ("layoutItemMaxH", "maxHeight"),
    ):
        out[key] = child.get(name)
    return out


def _text_content(node: dict[str, Any]) -> dict[str, Any]:
    """The backend text tree (root > paragraph-set > paragraph > leaf) of a plugin text node."""
    leaf = {
        "fontFamily": node.get("fontFamily"),
        "fontSize": node.get("fontSize"),
        "fontWeight": node.get("fontWeight"),
        "fontStyle": node.get("fontStyle"),
        "lineHeight": node.get("lineHeight"),
        "letterSpacing": node.get("letterSpacing"),
        "textAlign": node.get("align"),
        "textTransform": node.get("textTransform"),
        "textDecoration": node.get("textDecoration"),
        "fills": node.get("fills") or [],
    }
    leaf = {k: v for k, v in leaf.items() if v is not None}
    lines = str(node.get("characters", "")).split("\n")
    return {
        "type": "root",
        "verticalAlign": node.get("verticalAlign") or "top",
        "children": [
            {
                "type": "paragraph-set",
                "children": [{"type": "paragraph", "children": [dict(leaf, text=line)]} for line in lines],
            }
        ],
    }


class PluginTree:
    """The backend-shaped `objects` table of one dumped page."""

    def __init__(self, boards: list[dict[str, Any]]) -> None:
        self.objects: dict[str, dict[str, Any]] = {}
        self._next = 0
        root_ids = [self._add(board) for board in boards]
        self.objects[pe.ROOT_ID] = {"id": pe.ROOT_ID, "type": "frame", "shapes": root_ids}

    def _add(self, node: dict[str, Any]) -> str:
        self._next += 1
        sid = f"s{self._next}"
        kind = str(node.get("type", ""))
        shape: dict[str, Any] = {
            "id": sid,
            "name": str(node.get("name", "")),
            "type": PLUGIN_TYPES.get(kind, kind),
            "x": node.get("x", 0),
            "y": node.get("y", 0),
            "width": node.get("width", 0),
            "height": node.get("height", 0),
            "rotation": node.get("rotation", 0),
            "hidden": bool(node.get("hidden")),
            "opacity": node.get("opacity"),
            "fills": node.get("fills") or [],
            "strokes": node.get("strokes") or [],
            "shadow": node.get("shadows") or [],
            "r1": node.get("borderRadiusTopLeft", node.get("borderRadius", 0)),
            "r2": node.get("borderRadiusTopRight", node.get("borderRadius", 0)),
            "r3": node.get("borderRadiusBottomRight", node.get("borderRadius", 0)),
            "r4": node.get("borderRadiusBottomLeft", node.get("borderRadius", 0)),
        }
        if node.get("blur"):
            shape["blur"] = node["blur"]
        if kind == "board":
            shape["showContent"] = node.get("clipContent") is False
        if kind == "text":
            shape["content"] = _text_content(node)
            shape["growType"] = node.get("growType")
        if isinstance(node.get("flex"), dict):
            shape.update(_flex_fields(node["flex"]))
        elif isinstance(node.get("grid"), dict):
            shape.update(_grid_fields(node["grid"]))
        if isinstance(node.get("layoutChild"), dict):
            shape.update(_child_fields(node["layoutChild"]))
        self.objects[sid] = shape
        shape["shapes"] = [self._add(child) for child in node.get("children") or []]
        return sid


class PluginBoardExporter(pe.BoardExporter):
    """BoardExporter over a PluginTree; imported vector icons are collapsed by their group names."""

    def __init__(self, boards: list[dict[str, Any]], icon_names: str | None = None) -> None:
        tree = PluginTree(boards)
        self._icon_names = re.compile(f"(?:{ICON_NAME.pattern})|(?:{icon_names})") if icon_names else ICON_NAME
        empty = pe.Snapshot({"data": {"pagesIndex": {}, "components": {}}})
        super().__init__(empty, {"objects": tree.objects})

    def collapse_icon(self, shape: dict[str, Any], el: dict[str, Any]) -> bool:
        if shape.get("type") != "group" or not self._icon_names.match(str(shape.get("name", ""))):
            return False
        parts = [c for c in self.children(shape) if not c.get("hidden")]
        if not parts or any(c.get("type") not in (*VECTOR_TYPES, "rect") or c.get("shapes") for c in parts):
            return False  # an icon sheet or a group with text: keep its layers
        vectors = [c for c in parts if c.get("type") in VECTOR_TYPES]
        if not vectors:
            return False
        el["paths"] = len(vectors)
        strokes = pe.strokes_of(vectors[0].get("strokes"))
        if strokes:
            el["s"] = strokes
        fills = pe.fills_of(vectors[0].get("fills"))
        if fills:
            el["f"] = fills
        return True


# --------------------------------------------------------------------------------------------------
# Dump directory, manifest, output
# --------------------------------------------------------------------------------------------------

def load_pages(directory: Path) -> dict[str, str]:
    """`NN.json` -> page name, from pages.json."""
    with open(directory / "pages.json", "r", encoding="utf-8") as handle:
        return {str(item["file"]): str(item["page"]) for item in json.load(handle)}


def _page_parts(directory: Path, prefix: str) -> tuple[str, list[str]]:
    """Chunked dump (index.json: file, page, from, to): the page whose name starts with `prefix`, its files in order."""
    with open(directory / "index.json", "r", encoding="utf-8") as handle:
        index = json.load(handle)
    parts = [item for item in index if str(item["page"]).startswith(prefix)]
    if not parts:
        raise pe.SnapshotError(f"no page starting with {prefix!r} in index.json")
    parts.sort(key=lambda item: int(item.get("from", 0)))
    return str(parts[0]["page"]), [str(item["file"]) for item in parts]


def load_boards(directory: Path, source: str) -> list[dict[str, Any]]:
    """Top-level boards of `source`: a page file `NN.json`, or `page:<prefix>` for a page cut into chunks by index.json."""
    names = _page_parts(directory, source[len("page:") :])[1] if source.startswith("page:") else [source]
    boards: list[dict[str, Any]] = []
    for name in names:
        with open(directory / name, "r", encoding="utf-8") as handle:
            chunk = json.load(handle)
        if not isinstance(chunk, list):
            raise pe.SnapshotError(f"{name}: expected a list of top-level boards")
        boards.extend(chunk)
    return boards


def select_boards(boards: list[dict[str, Any]], names: list[str] | None) -> list[dict[str, Any]]:
    if not names:
        return boards
    out = []
    for selector in names:
        # A plain string must match exactly one board; {"name": ..., "nth": k} picks the k-th (1-based) of boards sharing a name.
        name, nth = (selector["name"], selector["nth"]) if isinstance(selector, dict) else (selector, None)
        found = [b for b in boards if b.get("name") == name]
        if nth is None:
            if len(found) != 1:
                raise pe.SnapshotError(f"board {name!r}: {len(found)} matches")
            out.append(found[0])
        else:
            if not 1 <= nth <= len(found):
                raise pe.SnapshotError(f"board {name!r}: no occurrence {nth} (found {len(found)})")
            out.append(found[nth - 1])
    return out


def build_file(directory: Path, entry: dict[str, Any], snapshot_date: str) -> str:
    source = str(entry["source"])
    if source.startswith("page:"):
        pages = {source: _page_parts(directory, source[len("page:") :])[0]}
    else:
        pages = load_pages(directory)
    if source not in pages:
        raise pe.SnapshotError(f"{source} is not listed in pages.json")
    boards = select_boards(load_boards(directory, source), entry.get("boards"))
    if not boards:
        raise pe.SnapshotError(f"{entry['file']}: no boards")
    exporter = PluginBoardExporter(boards, entry.get("icon_names"))
    blocks = []
    for shape_id in exporter.objects[pe.ROOT_ID]["shapes"]:
        board = exporter.objects[shape_id]
        blocks.append(pe.render_board(str(board["name"]), exporter.export(board)))
    return pe.render_file(pages[source], snapshot_date, entry.get("description"), blocks, GENERATOR)


def load_manifest(path: Path) -> dict[str, Any]:
    with open(path, "r", encoding="utf-8") as handle:
        manifest = json.load(handle)
    if not isinstance(manifest.get("files"), list):
        raise pe.SnapshotError(f"{path}: expected a 'files' list")
    for entry in manifest["files"]:
        if not entry.get("file") or not entry.get("source"):
            raise pe.SnapshotError(f"{path}: every file entry needs 'file' and 'source'")
    return manifest


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("directory", type=Path, help="directory with NN.json and pages.json (outside the repository)")
    ap.add_argument("--list", action="store_true", help="list the pages and their boards and exit")
    ap.add_argument("--manifest", type=Path, help="JSON manifest: output files, source page and boards")
    ap.add_argument("--only", action="append", default=[], help="with --manifest: only this output file name")
    ap.add_argument("--out-dir", type=Path, default=Path("data/ui/layout"), help="output directory")
    ap.add_argument("--snapshot-date", default="2026-12-07", help="date written into the file header")
    args = ap.parse_args(argv)
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8")  # Cyrillic names on a legacy Windows console

    try:
        if args.list:
            for source, page in sorted(load_pages(args.directory).items()):
                print(f"{source}  {page}")
                for index, board in enumerate(load_boards(args.directory, source)):
                    print(f"  {index:2d}  {pe.rnd(board['width']):g}x{pe.rnd(board['height']):g}  {board['name']}")
            return 0
        if args.manifest:
            manifest = load_manifest(args.manifest)
            args.out_dir.mkdir(parents=True, exist_ok=True)
            for entry in manifest["files"]:
                if args.only and entry["file"] not in args.only:
                    continue
                text = build_file(args.directory, entry, args.snapshot_date)
                target = args.out_dir / entry["file"]
                with open(target, "w", encoding="utf-8", newline="\n") as handle:
                    handle.write(text)
                print(f"{target}: {text.count(chr(10) + 'board ') + text.startswith('board ')} boards, {len(text)} bytes")
            return 0
        ap.error("give --list or --manifest")
    except (pe.SnapshotError, OSError, json.JSONDecodeError) as exc:
        print(f"penpot_plugin_export: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
