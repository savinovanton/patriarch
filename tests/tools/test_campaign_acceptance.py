"""Synthetic M1 reports only. No campaign is launched in these tests."""

import importlib.util
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch


ROOT = Path(__file__).resolve().parents[2]
SPEC = importlib.util.spec_from_file_location("campaign_acceptance", ROOT / "tools" / "campaign_acceptance.py")
runner = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(runner)


def sample(seed=1):
    return dict(seed=seed, content="1234567890abcdef", start=1703, years=50, days=18263,
                phase_days=[1, 18263, 0, 0], first_plots=-1, first_window=-1,
                vacant_days=0, occupied_window_days=0, plots=1, reports=0,
                attempts=0, success=0, partial=0, failed=0, exposed=1,
                low=1200, high=5800, zero=[0, 0, 0], full=[0, 0, 0])


class CrisisReport(unittest.TestCase):
    def test_denominators_include_censored_seeds_and_do_not_count_exposures_as_attempts(self):
        rows = [sample(seed) for seed in runner.SEEDS]
        for row in rows[:30]:
            row.update(phase_days=[0, 18260, 2, 2], first_plots=2, first_window=5,
                       vacant_days=2)
        rows[0].update(first_plots=0, vacant_days=0, occupied_window_days=2,
                       plots=4, attempts=3, failed=2, success=1)
        rows[1].update(plots=2, attempts=1)  # last-day launch, outcome not yet known
        matrix = {("observer", r["seed"]): r for r in rows}
        report = runner.summarize(matrix, runner.CRISIS, 50)
        self.assertTrue(report["phase3_target"])
        self.assertEqual(report["reached_window"], 30)
        self.assertEqual(report["occupied_window"], 1)
        self.assertEqual(report["vacant_throne"], 29)
        self.assertEqual(report["attempted"], 2)
        self.assertEqual(report["totals"]["attempts"], 4)
        self.assertEqual(report["won"], 1)
        self.assertEqual(report["totals"]["failed"], 2)
        self.assertEqual(report["totals"]["exposed"], 100)
        times = report["first_phase_2_or_higher_days"]
        self.assertEqual((times["n"], times["min"], times["max"]), (30, 0, 2))
        self.assertAlmostEqual(times["mean"], 58 / 30)
        self.assertFalse(runner.crisis_summary([sample()])["phase3_target"])
        self.assertEqual(runner.crisis_summary([sample()])["first_phase_3_days"], {"n": 0})

    def test_missing_seed_mixed_content_and_partial_calendar_are_rejected(self):
        matrix = {("observer", seed): sample(seed) for seed in runner.SEEDS}
        matrix[("observer", 1)]["content"] = "0000000000000000"
        with self.assertRaisesRegex(ValueError, "content"):
            runner.summarize(matrix, runner.CRISIS, 50)
        del matrix[("observer", 1)]
        with self.assertRaisesRegex(ValueError, "incomplete"):
            runner.summarize(matrix, runner.CRISIS, 50)
        for changes in (dict(first_window=0), dict(phase_days=[1, 12, 0, 0]),
                        dict(low=0), dict(low=0, zero=[1, 2, 0]), dict(high=10001),
                        dict(vacant_days=1), dict(first_plots=20000), dict(seed=7)):
            with self.subTest(changes=changes), self.assertRaises(ValueError):
                runner.validate(dict(sample(), **changes), 1, 50)

    def test_io_does_not_repeat_or_lose_an_interrupted_seed(self):
        row = sample()
        text = "campaign_stats " + json.dumps(row) + "\n"
        with self.assertRaises(ValueError):
            runner.record(text + text, "campaign_stats")
        with tempfile.TemporaryDirectory() as root, patch.object(runner.subprocess, "run") as run:
            directory = Path(root)
            run.return_value.returncode = 0
            run.return_value.stdout = text
            for _ in range(2):
                self.assertEqual(runner.observe("simcli", directory, "observer", (), 1, 50), row)
            run.assert_called_once()
            (directory / "observer-002.started").touch()
            with self.assertRaises(FileExistsError):
                runner.observe("simcli", directory, "observer", (), 2, 50)
            run.assert_called_once()


def house_sample(name, seed, died=None):
    row = sample(seed)
    annual = []
    for year in range(26):
        count = 1 if name == "alone" else 4
        if died is not None and year >= died:
            count = 0
        annual.append([year * 365 + (year + 2) // 4, count, 10 - year, 42000 - 2400 * year])
    final_day = annual[-1][0]
    row.update(years=25, days=final_day, phase_days=[1, final_day, 0, 0],
               house=dict(annual=annual, extinct=-1 if died is None else annual[died][0], first_wedding=-1))
    return row


class HouseReport(unittest.TestCase):
    def test_paired_matrix_checks_ten_year_and_twenty_year_survival_separately(self):
        variants = runner.start_variants(Path("."), False)
        records = {(name, seed): house_sample(name, seed)
                   for name in variants for seed in runner.SEEDS}
        for seed in range(1, 11):
            records["family", seed] = house_sample("family", seed, 10)
            records["alone", seed] = house_sample("alone", seed, 5)
        records["alone", 11] = house_sample("alone", 11, 20)
        records["family", 12]["house"]["first_wedding"] = 732
        result = runner.summarize(records, variants, 25)
        self.assertEqual(result["runs"], 500)
        self.assertEqual(result["ready_pct_1723"], 100)
        family = result["starts"]["family"]
        alone = result["starts"]["alone"]
        self.assertTrue(family["ten_year_target"])
        self.assertTrue(alone["ten_year_target"])
        self.assertTrue(family["within_tolerance"])
        self.assertEqual(family["gap_pp"], 10)
        self.assertFalse(alone["within_tolerance"])
        self.assertEqual(alone["gap_pp"], 11)
        self.assertEqual(alone["annual"][20]["survived"], 89)
        self.assertEqual(alone["annual"][25]["treasury_kop"]["n"], 89)
        self.assertLess(alone["annual"][25]["honor"]["mean"], 0)
        self.assertEqual(family["first_wedding_days"]["mean"], 732)
        self.assertEqual(family["no_wedding"], 99)
        self.assertEqual(alone["first_wedding_days"], {"n": 0})

    def test_missing_or_mislabeled_family_is_an_error(self):
        with self.assertRaisesRegex(ValueError, "family"):
            runner.validate_house(house_sample("family", 1), "alone", 25)
        row = house_sample("alone", 1, 10)
        row["house"]["extinct"] = -1
        with self.assertRaisesRegex(ValueError, "extinction"):
            runner.validate_house(row, "alone", 25)
        with tempfile.TemporaryDirectory() as root:
            directory = Path(root)
            variants = runner.start_variants(directory, True)
            family = Path(variants["family"][1]).read_text(encoding="utf-8")
            alone = Path(variants["alone"][1]).read_text(encoding="utf-8")
            self.assertIn("family = yes", family)
            self.assertEqual(family.replace("family = yes", "family = no"), alone)


if __name__ == "__main__":
    unittest.main()
