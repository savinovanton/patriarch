"""Targeted checks for the standalone soundtrack pipeline."""

from pathlib import Path
from hashlib import sha1, sha256
import json
import struct
from tempfile import TemporaryDirectory
import unittest

from midi import PPQ, bounds, write_midi
from render import timeline
from score import PARTS, ROWS, perform
from soundtrack import MANIFEST, verify_sample


class SoundtrackTest(unittest.TestCase):
    def test_sample_checks_require_both_hashes(self):
        data = b"sample fixture"
        entry = {
            "file": "fixture.wav",
            "git_blob": sha1(f"blob {len(data)}\0".encode() + data).hexdigest(),
            "sha256": sha256(data).hexdigest(),
        }
        verify_sample(data, entry)
        with self.assertRaises(ValueError):
            verify_sample(data + b"corrupt", entry)
        with self.assertRaises(ValueError):
            verify_sample(data, dict(entry, sha256="0" * 64))
        with self.assertRaises(KeyError):
            verify_sample(data, {k: v for k, v in entry.items() if k != "sha256"})

    def test_manifest_pins_sources_and_licenses(self):
        entries = json.loads(MANIFEST.read_text(encoding="utf-8"))
        self.assertEqual(len(entries), 25)
        self.assertEqual(len({entry["file"] for entry in entries}), len(entries))
        for entry in entries:
            self.assertRegex(entry["ref"], r"^[0-9a-f]{40}$")
            self.assertRegex(entry["sha256"], r"^[0-9a-f]{64}$")
            self.assertRegex(entry["git_blob"], r"^[0-9a-f]{40}$")
            self.assertEqual(entry["license"], "CC0-1.0")
            self.assertIn(entry["ref"], entry["license_url"])

    def test_performance_is_reproducible_and_fits_the_score(self):
        notes = perform()
        self.assertEqual(perform(), notes)
        self.assertNotEqual(perform(1), notes)
        self.assertEqual({note.part for note in notes}, set(range(len(PARTS))))
        _, duration = timeline()
        self.assertLessEqual(180, duration)
        self.assertLessEqual(duration, 240)
        ends = {}
        for note in notes:
            start, end = bounds(note)
            key = note.part, note.pitch
            self.assertLess(start, end)
            self.assertLessEqual(end, len(ROWS) * 4 * PPQ)
            self.assertLessEqual(ends.get(key, 0), start)
            ends[key] = end

    def test_midi_contains_conductor_and_all_parts(self):
        with TemporaryDirectory() as directory:
            path = Path(directory) / "theme.mid"
            write_midi(path, perform())
            data = path.read_bytes()
        self.assertEqual(data[:4], b"MThd")
        self.assertEqual(struct.unpack_from(">IHHH", data, 4), (6, 1, len(PARTS) + 1, PPQ))
        offset = 14
        for _ in range(len(PARTS) + 1):
            self.assertEqual(data[offset:offset + 4], b"MTrk")
            length = struct.unpack_from(">I", data, offset + 4)[0]
            offset += 8 + length
            self.assertEqual(data[offset - 3:offset], b"\xff\x2f\0")
        self.assertEqual(offset, len(data))
        self.assertEqual(data, Path(__file__).with_name("before-the-council.mid").read_bytes())


if __name__ == "__main__":
    unittest.main()
