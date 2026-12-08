"""Targeted checks for the standalone soundtrack pipeline."""

from pathlib import Path
from hashlib import sha1, sha256
import json
import struct
from tempfile import TemporaryDirectory
import unittest

from midi import PPQ, bounds, write_midi
from render import timeline
import score
import score_weight_of_the_crown as crown
from score import PARTS, ROWS, perform
from soundtrack import MANIFEST, PIECES, piece_entries, verify_sample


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
        self.assertEqual(len(entries), 33)
        self.assertEqual(len({entry["file"] for entry in entries}), len(entries))
        for entry in entries:
            self.assertRegex(entry["ref"], r"^[0-9a-f]{40}$")
            self.assertRegex(entry["sha256"], r"^[0-9a-f]{64}$")
            self.assertRegex(entry["git_blob"], r"^[0-9a-f]{40}$")
            self.assertEqual(entry["license"], "CC0-1.0")
            self.assertIn(entry["ref"], entry["license_url"])

    def test_each_piece_loads_only_its_own_sample_families(self):
        entries = json.loads(MANIFEST.read_text(encoding="utf-8"))
        self.assertEqual(set(PIECES), {"before-the-council", "weight-of-the-crown"})
        self.assertEqual(len(piece_entries(entries, score)), 25)
        crown_families = {entry["family"] for entry in piece_entries(entries, crown)}
        self.assertEqual(crown_families, {part.family for part in crown.PARTS})
        self.assertEqual(crown_families, {"cello", "violin", "bass", "cellospic", "timpani"})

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


class WeightOfTheCrownTest(unittest.TestCase):
    def test_pieces_keep_separate_names_and_outputs(self):
        self.assertEqual(crown.SLUG, "weight-of-the-crown")
        self.assertNotEqual(crown.SLUG, score.SLUG)
        self.assertNotEqual(crown.TITLE, score.TITLE)
        self.assertTrue(Path(__file__).with_name("weight-of-the-crown.mid").is_file())

    def test_performance_is_reproducible_and_stays_in_range(self):
        notes = crown.perform()
        self.assertEqual(crown.perform(), notes)
        self.assertNotEqual(crown.perform(1), notes)
        self.assertEqual({note.part for note in notes}, set(range(len(crown.PARTS))))
        ends = {}
        limit = (len(crown.ROWS) * 4 + crown.RING_BEATS) * PPQ
        for note in notes:
            start, end = bounds(note)
            key = note.part, note.pitch
            self.assertLess(start, end)
            self.assertLessEqual(end, limit)
            self.assertLessEqual(ends.get(key, 0), start)
            ends[key] = end
            self.assertLessEqual(crown.PARTS[note.part].low, note.pitch)
            self.assertLessEqual(note.pitch, crown.PARTS[note.part].high)

    def test_length_is_teaser_sized(self):
        _, score_length = timeline(crown)
        total = score_length + crown.TAIL_SECONDS
        self.assertLessEqual(55, total)
        self.assertLessEqual(total, 60)
        self.assertEqual(len(crown.tempos()), len(crown.ROWS))
        fade_start, fade_end = crown.FADE_OUT
        self.assertLess(fade_start, fade_end)
        self.assertLessEqual(fade_end, total)

    def test_form_follows_the_brief(self):
        seconds_at, _ = timeline(crown)
        bar = 4 * PPQ
        notes = crown.perform()
        first = {}
        for note in notes:
            first.setdefault(note.part, note.start)
        # The solo cello begins alone; violins, ostinato and timpani come later.
        self.assertEqual(min(first, key=first.get), crown.SOLO_CELLO)
        self.assertEqual(first[crown.SOLO_CELLO], min(first.values()))
        for part in (crown.VIOLIN_I, crown.VIOLIN_II, crown.BASS, crown.OSTINATO, crown.TIMPANI):
            self.assertGreater(first[part], 1.9 * 4)
        # The dynamic apex lies in the 38 to 46 second climax window.
        apex = max(crown.INTENSITY, key=lambda point: point[1])[0]
        self.assertTrue(38 <= seconds_at(round(apex * bar)) <= 46)
        # Restrained percussion: few timpani hits, none before the violins settle.
        timpani = [note for note in notes if note.part == crown.TIMPANI]
        self.assertLessEqual(len(timpani), 16)
        self.assertEqual({note.pitch for note in timpani}, {43, 50})
        # The last bar only decays.
        loudest = max(note.velocity for note in notes if note.start >= 15 * 4)
        self.assertLess(loudest, 50)

    def test_midi_matches_committed_file(self):
        with TemporaryDirectory() as directory:
            path = Path(directory) / "crown.mid"
            write_midi(path, crown.perform(), crown)
            data = path.read_bytes()
        self.assertEqual(struct.unpack_from(">IHHH", data, 4), (6, 1, len(crown.PARTS) + 1, PPQ))
        self.assertEqual(data, Path(__file__).with_name("weight-of-the-crown.mid").read_bytes())
        self.assertIn(bytes((0xff, 0x59, 0x02, 0xfe, 0x01)), data)  # two flats, minor


if __name__ == "__main__":
    unittest.main()
