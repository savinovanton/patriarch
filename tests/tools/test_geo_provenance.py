"""Tests for tools/geo/provenance.py (Geo-16): the provenance of a map against the manifest, offline."""

import copy
import importlib.util
import json
import sys
import tempfile
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
SCRIPT = REPO_ROOT / "tools" / "geo" / "provenance.py"
spec = importlib.util.spec_from_file_location("geo_provenance_under_test", SCRIPT)
prov = importlib.util.module_from_spec(spec)
sys.modules[spec.name] = prov
spec.loader.exec_module(prov)

SHA = "ab" * 32


def manifest_dict():
    return {
        "manifest_version": 1,
        "sources": [
            {"id": "dem", "status": "ready", "version": "2023", "files": [{"path": "dem.tif", "sha256": SHA}]},
            {"id": "lakes", "status": "unverified", "version": "5.1.1", "files": [{"path": "l.zip", "sha256": None}]},
            {"id": "old", "status": "rejected", "files": []},
        ],
    }


def recipe_dict():
    return {"fixes": [{"id": "rybinsk"}, {"id": "caspian"}]}


def document(**kw):
    doc = {
        "format": prov.FORMAT,
        "format_version": 1,
        "container": "PMD2",
        "kind": "physical",
        "provenance": {
            "provenance_version": 1,
            "builder": "",
            "manifest_version": 1,
            "sources": [{"id": "dem", "version": "2023", "files": [{"path": "dem.tif", "sha256": SHA}]}],
            "steps": [],
            "corrections": [{"id": "rybinsk", "content_id": "0x1"}],
        },
    }
    doc.update(kw)
    return doc


def corrections_block():
    return {
        "projection_id": "eqc",
        "date": "1703-01-01",
        "references": [{"key": "atlas", "text": "an atlas"}],
        "fixes": [
            {"id": "rybinsk", "kind": "drain", "confidence": "documented", "name": "n", "year": 1941,
             "sources": ["dem"], "refs": ["atlas"], "note": "justified", "content_id": "0x2"},
        ],
    }  # fmt: skip


def check(doc, ready=False, recipe=True):
    return prov.check_provenance(doc, manifest_dict(), recipe_dict() if recipe else None, ready)


class CheckProvenanceTest(unittest.TestCase):
    def test_a_good_map_passes_even_as_ready(self):
        self.assertEqual(check(document(), ready=True), ([], []))

    def test_unknown_and_forbidden_sources(self):
        d = document()
        d["provenance"]["sources"][0]["id"] = "nope"
        errors, _ = check(d)
        self.assertEqual(len(errors), 1)
        self.assertIn("not in the manifest", errors[0])
        d["provenance"]["sources"][0]["id"] = "old"
        errors, _ = check(d)
        self.assertTrue(any("rejected" in e for e in errors))

    def test_unverified_source_is_a_warning_unless_ready(self):
        d = document()
        d["provenance"]["sources"] = [{"id": "lakes", "version": "5.1.1", "files": [{"path": "l.zip", "sha256": None}]}]
        errors, warnings = check(d)
        self.assertEqual(errors, [])
        self.assertEqual(len(warnings), 1)
        errors, _ = check(d, ready=True)
        self.assertTrue(any("not ready" in e for e in errors))
        self.assertTrue(any("no SHA-256" in e for e in errors))

    def test_version_files_and_hashes_must_agree_with_the_manifest(self):
        for change, text in [
            (lambda s: s.update(version="2024"), "differs from the manifest"),
            (lambda s: s["files"][0].update(path="other.tif"), "not listed"),
            (lambda s: s["files"][0].update(sha256="cd" * 32), "another SHA-256"),
        ]:
            d = document()
            change(d["provenance"]["sources"][0])
            errors, _ = check(d)
            self.assertTrue(any(text in e for e in errors), text)

    def test_ready_needs_a_prov_and_a_version(self):
        errors, _ = check(document(provenance=None), ready=True)
        self.assertEqual(len(errors), 1)
        self.assertEqual(check(document(provenance=None)), ([], []))
        d = document()
        d["provenance"]["sources"][0]["version"] = ""
        self.assertTrue(any("no version" in e for e in check(d, ready=True)[0]))

    def test_corrections_must_be_in_the_recipe(self):
        d = document()
        d["provenance"]["corrections"].append({"id": "zzz", "content_id": "0x3"})
        errors, _ = check(d)
        self.assertEqual(len(errors), 1)
        self.assertIn("zzz", errors[0])
        self.assertEqual(check(d, recipe=False), ([], []))
        d["provenance"]["corrections"] = [{"id": "caspian", "content_id": "0x1"}] * 2
        self.assertTrue(any("twice" in e for e in check(d)[0]))

    def test_corrections_container(self):
        d = document(kind="corrections", corrections=corrections_block())
        self.assertEqual(check(d, ready=True), ([], []))
        for change, text in [
            (lambda b: b["fixes"][0].update(sources=["nope"]), "not in the manifest"),
            (lambda b: b["fixes"][0].update(sources=["old"]), "rejected"),
            (lambda b: b["fixes"][0].update(refs=["missing"]), "reference"),
            (lambda b: b["fixes"][0].update(note=""), "justification"),
            (lambda b: b["fixes"][0].update(confidence="sure"), "confidence"),
            (lambda b: b["fixes"][0].update(id="other"), "recipe catalog"),
            (lambda b: b["fixes"].append(copy.deepcopy(b["fixes"][0])), "twice"),
        ]:
            d = document(kind="corrections", corrections=corrections_block())
            change(d["corrections"])
            self.assertTrue(any(text in e for e in check(d)[0]), text)

    def test_not_a_provenance_document(self):
        self.assertEqual(len(check({"format": "x"})[0]), 1)


class CommandTest(unittest.TestCase):
    def run_check(self, doc, *extra):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "prov.json").write_text(json.dumps(doc), encoding="utf-8")
            (root / "manifest.json").write_text(json.dumps(manifest_dict()), encoding="utf-8")
            (root / "recipe.json").write_text(json.dumps(recipe_dict()), encoding="utf-8")
            return prov.main(
                ["check", str(root / "prov.json"), "--manifest", str(root / "manifest.json"),
                 "--recipe", str(root / "recipe.json"), *extra]
            )  # fmt: skip

    def test_exit_codes(self):
        self.assertEqual(self.run_check(document()), 0)
        self.assertEqual(self.run_check(document(), "--ready"), 0)
        bad = document()
        bad["provenance"]["sources"][0]["id"] = "nope"
        self.assertEqual(self.run_check(bad), 1)

    def test_pmd_needs_mapgen(self):
        with tempfile.TemporaryDirectory() as tmp:
            pmd = Path(tmp) / "x.pmd"
            pmd.write_bytes(b"PMD2")
            self.assertEqual(prov.main(["check", str(pmd)]), 2)


class RepositoryDataTest(unittest.TestCase):
    def test_the_recipe_catalog_and_manifest_links_agree(self):
        manifest = json.loads(prov.geo_manifest.DEFAULT_MANIFEST.read_text(encoding="utf-8"))
        recipe = json.loads(prov.RECIPE_PATH.read_text(encoding="utf-8"))
        ids = {e["id"] for e in manifest["sources"]}
        self.assertTrue(set(recipe["manifest_sources"].values()) <= ids)
        self.assertEqual(len(prov.recipe_fix_ids(recipe)), len(recipe["fixes"]))


if __name__ == "__main__":
    unittest.main()
