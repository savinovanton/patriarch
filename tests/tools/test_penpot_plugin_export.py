"""Tests for tools/penpot_plugin_export.py on a tiny synthetic plugin-tree dump (the real dump lives outside
the repository)."""

import contextlib
import importlib.util
import io
import json
import tempfile
import unittest
from pathlib import Path

SCRIPT = Path(__file__).resolve().parents[2] / "tools" / "penpot_plugin_export.py"
spec = importlib.util.spec_from_file_location("penpot_plugin_export", SCRIPT)
ppe = importlib.util.module_from_spec(spec)
spec.loader.exec_module(ppe)


def fill(color, opacity=1):
    return {"fillColor": color, "fillOpacity": opacity, "fillColorGradient": None, "fillImage": None}


def stroke(color, width=1.5, cap=None):
    return {
        "strokeColor": color,
        "strokeOpacity": 1,
        "strokeWidth": width,
        "strokeStyle": None,
        "strokeAlignment": None,
        "strokeCapStart": cap,
        "strokeColorGradient": None,
    }


def node(kind, name, x, y, w, h, **extra):
    out = {
        "name": name,
        "type": kind,
        "x": x,
        "y": y,
        "width": w,
        "height": h,
        "rotation": 0,
        "hidden": False,
        "fills": [],
        "strokes": [],
        "shadows": [],
    }
    out.update(extra)
    return out


def text(name, x, y, w, h, chars, **extra):
    fields = dict(
        characters=chars,
        fontFamily="PT Serif",
        fontSize="22",
        fontWeight="700",
        lineHeight="1.25",
        letterSpacing="0",
        align="left",
        verticalAlign="center",
        textTransform="none",
        textDecoration="none",
        fontStyle="normal",
        growType="fixed",
        fills=[fill("#f3ead6")],
    )
    fields.update(extra)
    return node("text", name, x, y, w, h, **fields)


def sample_board():
    icon = node(
        "group",
        "Иконка · coin",
        1130,
        215,
        24,
        24,
        children=[
            node("rectangle", "base-background", 1130, 215, 24, 24),
            node("ellipse", "svg-ellipse", 1134, 218, 16, 6, strokes=[stroke("#d2b77d")]),
            node("path", "svg-path", 1134, 221, 16, 14, strokes=[stroke("#d2b77d", cap="round")]),
        ],
    )
    sheet = node(
        "group",
        "Иконки · Patriarch",
        1100,
        200,
        100,
        100,
        children=[icon, node("text", "x", 0, 0, 1, 1, characters="x")],
    )
    return node(
        "board",
        "Окно",
        1100,
        200,
        400,
        300,
        fills=[fill("#1b2523")],
        clipContent=False,
        borderRadius=8,
        borderRadiusTopLeft=8,
        borderRadiusTopRight=8,
        borderRadiusBottomRight=8,
        borderRadiusBottomLeft=8,
        children=[
            node("rectangle", "Основа", 1100, 200, 400, 300, fills=[fill("#223330", 0.5)], strokes=[stroke("#6e7158", 1)]),
            text("Заголовок", 1130, 230, 200, 30, "Казна\nза месяц"),
            node("rectangle", "Скрытый", 1100, 200, 10, 10, hidden=True),
            sheet,
            node(
                "rectangle",
                "Угол",
                1200,
                300,
                50,
                20,
                borderRadiusTopLeft=4,
                borderRadiusTopRight=0,
                borderRadiusBottomRight=0,
                borderRadiusBottomLeft=0,
                opacity=0.5,
            ),
        ],
    )


class PluginExportTest(unittest.TestCase):
    def export(self, board):
        exporter = ppe.PluginBoardExporter([board])
        shape = exporter.objects[ppe.pe.ROOT_ID]["shapes"][0]
        return ppe.pe.render_board(board["name"], exporter.export(exporter.objects[shape]))

    def test_geometry_is_relative_to_the_board_and_defaults_are_omitted(self):
        out = self.export(sample_board())
        self.assertIn('{ n = "Окно" t = board x = 0 y = 0 w = 400 h = 300 f = ["#1b2523"] r = 8 clip = 0 }', out)
        self.assertIn('{ n = "Основа" t = rectangle x = 0 y = 0 w = 400 h = 300 f = ["#223330@0.5"] s = [{ c = "#6e7158" w = 1 }] }', out)
        self.assertIn("w = 400 h = 300\n  el = [", out)

    def test_text_is_exported_with_paragraphs_and_its_own_fill(self):
        out = self.export(sample_board())
        self.assertIn(
            '{ n = "Заголовок" t = text x = 30 y = 30 w = 200 h = 30 f = ["#f3ead6"] txt = "Казна\\nза месяц" '
            'ff = "PT Serif" fs = 22 fw = 700 lh = 1.25 va = center }',
            out,
        )

    def test_hidden_layers_are_skipped(self):
        self.assertNotIn("Скрытый", self.export(sample_board()))

    def test_icon_group_collapses_and_the_icon_sheet_keeps_its_layers(self):
        out = self.export(sample_board())
        self.assertIn('{ n = "Иконка · coin" t = group x = 30 y = 15 w = 24 h = 24 s = [{ c = "#d2b77d" w = 1.5 }] paths = 2 }', out)
        self.assertNotIn("svg-path", out)
        self.assertIn('n = "Иконки · Patriarch" t = group', out)

    def test_corner_radii_and_opacity(self):
        out = self.export(sample_board())
        self.assertIn('{ n = "Угол" t = rectangle x = 100 y = 100 w = 50 h = 20 rc = [4 0 0 0] op = 0.5 }', out)

    def test_flex_layout_and_layout_child(self):
        board = node(
            "board",
            "Колонка",
            0,
            0,
            100,
            100,
            flex={"dir": "column", "wrap": "nowrap", "alignItems": "center", "justifyContent": "start", "rowGap": 8,
                  "topPadding": 4},
            children=[node("rectangle", "Ряд", 0, 4, 100, 20, layoutChild={"horizontalSizing": "fill"})],
        )
        out = self.export(board)
        self.assertIn("flex = { dir = column wrap = nowrap ai = center jc = start ac = stretch rg = 8 cg = 0 pad = [4 0 0 0]", out)
        self.assertIn("lc = { hs = fill }", out)

    def test_build_file_from_a_dump_directory(self):
        with tempfile.TemporaryDirectory() as tmp:
            directory = Path(tmp)
            (directory / "00.json").write_text(json.dumps([sample_board()]), encoding="utf-8")
            (directory / "pages.json").write_text(
                json.dumps([{"file": "00.json", "page": "Ревью · Тест", "boards": ["Окно"]}]), encoding="utf-8"
            )
            manifest = directory / "m.json"
            manifest.write_text(
                json.dumps({"files": [{"file": "review_test.pd", "source": "00.json", "description": "Test."}]}),
                encoding="utf-8",
            )
            out_dir = directory / "out"
            with contextlib.redirect_stdout(io.StringIO()):
                code = ppe.main([str(directory), "--manifest", str(manifest), "--out-dir", str(out_dir), "--snapshot-date", "2026-12-07"])
            self.assertEqual(code, 0)
            text_out = (out_dir / "review_test.pd").read_text(encoding="utf-8")
            self.assertTrue(text_out.startswith("format_version = 1\n"))
            self.assertIn('page "Ревью · Тест" (snapshot 2026-12-07)', text_out)
            self.assertIn("Generated by tools/penpot_plugin_export.py", text_out)
            self.assertIn('board "Окно" {', text_out)

    def test_chunked_page_dump_and_legacy_icon_names(self):
        icon = node(
            "group", "Icon / coin", 10, 10, 24, 24,
            children=[node("path", "svg-path", 12, 12, 10, 10, strokes=[stroke("#d2b77d", 1.5)])],
        )
        first = node("board", "A / первая", 0, 0, 100, 100, children=[icon])
        second = node("board", "B / вторая", 0, 120, 100, 100)
        with tempfile.TemporaryDirectory() as tmp:
            directory = Path(tmp)
            (directory / "00_000.json").write_text(json.dumps([first]), encoding="utf-8")
            (directory / "00_001.json").write_text(json.dumps([second]), encoding="utf-8")
            (directory / "01_000.json").write_text(json.dumps([second]), encoding="utf-8")
            (directory / "index.json").write_text(
                json.dumps(
                    [
                        {"file": "00_001.json", "page": "00 · Сквозной", "from": 1, "to": 2},
                        {"file": "00_000.json", "page": "00 · Сквозной", "from": 0, "to": 1},
                        {"file": "01_000.json", "page": "01 · Другая", "from": 0, "to": 1},
                    ]
                ),
                encoding="utf-8",
            )
            entry = {"file": "x.pd", "source": "page:00", "boards": ["B / вторая", "A / первая"], "icon_names": "Icon"}
            out = ppe.build_file(directory, entry, "2026-12-07")
            self.assertIn('page "00 · Сквозной"', out)
            self.assertLess(out.index('board "B / вторая"'), out.index('board "A / первая"'))
            self.assertIn('{ n = "Icon / coin" t = group x = 10 y = 10 w = 24 h = 24 s = [{ c = "#d2b77d" w = 1.5 }] paths = 1 }', out)
            plain = ppe.build_file(directory, {"file": "x.pd", "source": "page:00", "boards": ["A / первая"]}, "2026-12-07")
            self.assertIn("svg-path", plain)  # without icon_names the group is not collapsed

    def test_unknown_board_name_is_an_error(self):
        with self.assertRaises(ppe.pe.SnapshotError):
            ppe.select_boards([sample_board()], ["Нет такой"])

    def test_boards_with_a_shared_name_are_picked_by_occurrence(self):
        first, second = sample_board(), sample_board()
        first["id"], second["id"] = "first", "second"
        with self.assertRaises(ppe.pe.SnapshotError):
            ppe.select_boards([first, second], [first["name"]])  # ambiguous without "nth"
        picked = ppe.select_boards([first, second], [{"name": first["name"], "nth": 2}])
        self.assertEqual([b["id"] for b in picked], ["second"])
        with self.assertRaises(ppe.pe.SnapshotError):
            ppe.select_boards([first, second], [{"name": first["name"], "nth": 3}])


if __name__ == "__main__":
    unittest.main()
