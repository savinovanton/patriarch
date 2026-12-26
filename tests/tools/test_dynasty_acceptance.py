"""Exercise the acceptance gate using synthetic observations, never a simulation."""

import copy
import importlib.util
import json
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch


ROOT = Path(__file__).resolve().parents[2]
SPEC = importlib.util.spec_from_file_location("dynasty_acceptance", ROOT / "tools" / "dynasty_acceptance.py")
acceptance = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(acceptance)


def sample_text():
    population = "".join(f"dynasty_population date={year}-01-01 living=48 archived=8 houses=4 extinct=0\n"
                         for year in range(1703, 1804))
    return population + """dynasty_statistics start=1703-01-01 end=1803-01-01 days=36525 calendar=Julian
dynasty_births interval=(1703-01-01,1803-01-01] live_births=1000 boys=515 boys_percent=51.500 excluded=initial_people,stillbirths,miscarriages
dynasty_early_cohort birth_interval=(1703-01-01,1723-01-01] births=100 minimum_followup_days=29220 deceased=99 living_censored=1 followup_horizon_days=29220 restricted_lifespan_days=1461000 lifespan_days=1431780 observed_death_mean_years=39.596 year_unit_days=365.25
dynasty_fertility cohort=early_births completion=death_or_age_46 ever_married_deceased_women=19 liveborn_children=114 children_per_woman=6.000 ever_married_living_incomplete=0 children_of_incomplete_women=0 completed_ever_married_women=20 completed_liveborn_children=120
dynasty_extinction initially_nonempty_houses=4 extinct=0 percent=0.000 initially_twelve_houses=4 extinct_twelve=0 percent_twelve=0.000 threshold_X=20
dynasty_statistics_note provisional_GDD_13.1_ranges=not_pass_fail
"""


def records():
    return [{"seed": seed, **acceptance.parse_statistics(sample_text())} for seed in range(1, 11)]


class DynastyAcceptanceTests(unittest.TestCase):
    def test_exact_pooled_numerators_and_completed_denominators(self):
        rows = records()
        rows[0]["counts"].update(live_births=2000, boys=1030,
                                ever_married_deceased_women=29, liveborn_children_of_deceased_women=145,
                                completed_ever_married_women=30, completed_liveborn_children=150)
        report = json.loads(json.dumps(acceptance.aggregate(rows), allow_nan=False))
        self.assertTrue(report["passed"])
        pooled = report["pooled"]
        self.assertEqual(pooled["counts"]["live_births"], 11000)
        self.assertEqual(pooled["counts"]["cohort_living_censored"], 10)
        self.assertEqual(pooled["metrics"]["restricted_life_at_birth_years"], 40)
        self.assertEqual(pooled["metrics"]["boys_percent"], 51.5)
        self.assertAlmostEqual(pooled["metrics"]["completed_children_per_married_woman"], 1230 / 210)
        self.assertNotEqual(pooled["metrics"]["completed_children_per_married_woman"], 5.9)
        self.assertEqual(report["seeds"][0]["metrics"]["completed_children_per_married_woman"], 5)

    def test_missing_raw_censored_and_inconsistent_observations_fail_closed(self):
        base = sample_text()
        cases = [base.replace("restricted_lifespan_days=1461000 ", ""),
                 base.replace("restricted_lifespan_days=1461000", "restricted_lifespan_days=n/a"),
                 base.replace("living_censored=1", "living_censored=2"),
                 base.replace("boys=515", "boys=1001"),
                 base.replace("followup_horizon_days=29220", "followup_horizon_days=1000"),
                 base.replace("restricted_lifespan_days=1461000", "restricted_lifespan_days=1"),
                 base.replace("extinct_twelve=0", "extinct_twelve=5"),
                 base.replace("births=100 ", "births=-1 "),
                 base.replace("living=48 ", "living=48 living=48 ", 1),
                 base.replace("date=1720-01-01", "date=1719-01-01"),
                 base + "dynasty_births live_births=1000 boys=515\n",
                 base.replace("days=36525", "days=36524")]
        for text in cases:
            with self.subTest(text=text[-100:]), self.assertRaises(ValueError):
                acceptance.parse_statistics(text)

    def test_completed_fertility_must_agree_with_the_observed_cohort(self):
        base = sample_text()
        changes = (
            ("completion=death_or_age_46", "completion=death"),
            ("ever_married_living_incomplete=0", "ever_married_living_incomplete=1"),
            ("children_of_incomplete_women=0", "children_of_incomplete_women=1"),
            ("completed_ever_married_women=20", "completed_ever_married_women=18"),
            ("completed_ever_married_women=20", "completed_ever_married_women=19"),
            ("completed_ever_married_women=20", "completed_ever_married_women=21"),
            ("completed_liveborn_children=120", "completed_liveborn_children=113"),
        )
        for field, altered in changes:
            with self.subTest(altered=altered), self.assertRaises(ValueError):
                acceptance.parse_statistics(base.replace(field, altered))

    def test_ten_distinct_seeds_and_common_interval_are_required(self):
        rows = records()
        for data in (rows[:9], rows[:9] + [rows[0]],
                     [dict(row, end="1903-01-01") if index == 0 else row
                      for index, row in enumerate(rows)]):
            with self.assertRaises(ValueError):
                acceptance.aggregate(data)

    def test_empty_demographic_denominators_cannot_pass(self):
        rows = records()
        for row in rows:
            row["counts"] = {key: 0 for key in row["counts"]}
        report = acceptance.aggregate(rows)
        self.assertFalse(report["passed"])
        self.assertFalse(report["checks"]["restricted_life_at_birth_years"])
        self.assertFalse(report["checks"]["completed_children_per_married_woman"])
        self.assertFalse(report["checks"]["boys_percent"])
        self.assertFalse(report["checks"]["extinct_initially_twelve_percent"])

    def test_plateau_population_ceiling_and_collapse(self):
        for earlier, later, expected in ((50, 60, True), (50, 61, False),
                                         (50, 39, False), (0, 0, False)):
            rows = records()
            for row in rows:
                row["population"][-20:] = [earlier] * 10 + [later] * 10
            with self.subTest(earlier=earlier, later=later):
                self.assertEqual(acceptance.aggregate(rows)["checks"]["population_plateau"], expected)
        rows = records()
        rows[0]["population"][10] = 5001
        self.assertFalse(acceptance.aggregate(rows)["checks"]["population_ceiling_each_seed"])
        rows = records()
        for row in rows:
            row["counts"]["extinct_twelve"] = 4
            row["counts"]["extinct"] = 4
            row["population"][-20:] = [0] * 20
        self.assertFalse(acceptance.aggregate(rows)["passed"])

    def test_plateau_accepts_an_exact_twenty_percent_change_from_510_to_612(self):
        rows = records()
        for row in rows:
            row["population"][-20:] = [5] * 10 + [6] * 10
        rows[0]["population"][-20:] = [6] * 10 + [7] * 8 + [8] * 2
        report = acceptance.aggregate(rows)
        self.assertEqual(report["pooled"]["metrics"]["penultimate_decade_mean_living"], 51)
        self.assertEqual(report["pooled"]["metrics"]["final_decade_mean_living"], 61.2)
        self.assertTrue(report["checks"]["population_plateau"])

        rows[0]["population"][-1] += 1
        self.assertFalse(acceptance.aggregate(rows)["checks"]["population_plateau"])

    def test_extinction_twenty_percent_is_hard_upper_fifteen_is_context(self):
        rows = records()
        for row in rows[:8]:
            row["counts"]["extinct_twelve"] = 1
            row["counts"]["extinct"] = 1
        report = acceptance.aggregate(rows)
        self.assertTrue(report["checks"]["extinct_initially_twelve_percent"])
        self.assertEqual(report["pooled"]["metrics"]["extinct_initially_twelve_percent"], 20)
        rows[8]["counts"]["extinct_twelve"] = 1
        self.assertFalse(acceptance.aggregate(rows)["checks"]["extinct_initially_twelve_percent"])

    def test_subprocess_failure_timeout_and_malformed_output_include_seed(self):
        malformed = "dynasty_settings matchmaking=monthly succession=enabled\nunavailable"
        failures = [OSError("not found"), subprocess.TimeoutExpired("simcli", 1),
                    subprocess.CompletedProcess([], 1, "", "bad data"),
                    subprocess.CompletedProcess([], 0, malformed, "")]
        for failure in failures:
            options = {"side_effect": failure} if isinstance(failure, Exception) else {"return_value": failure}
            with patch.object(acceptance.subprocess, "run", **options), self.assertRaisesRegex(ValueError, "seed 7"):
                acceptance.run_seed(Path("simcli.exe"), 7, 1)

    def test_run_uses_the_repository_calibration_directory(self):
        settings = "dynasty_settings matchmaking=monthly succession=enabled\r\n"
        result = subprocess.CompletedProcess([], 0, settings + sample_text(), "")
        executable = Path("simcli.exe")
        with patch.object(acceptance.subprocess, "run", return_value=result) as run:
            record = acceptance.run_seed(executable, 7, 42)
        run.assert_called_once_with(
            [str(executable), "--scenario", "dynasty", "--dynasty-stats",
             "--dynasty-calibration", str(ROOT / "data" / "balance"),
             "--seed", "7", "--days", "36525"],
            capture_output=True, encoding="utf-8", errors="replace", timeout=42, check=False,
        )
        self.assertEqual(record, {"seed": 7, **acceptance.parse_statistics(sample_text())})

    def test_run_rejects_output_without_confirmed_monthly_matchmaking_and_succession(self):
        for settings in ("", "dynasty_settings matchmaking=legacy succession=enabled\n",
                         "dynasty_settings matchmaking=monthly succession=disabled\n"):
            result = subprocess.CompletedProcess([], 0, settings + sample_text(), "")
            with self.subTest(settings=settings), patch.object(acceptance.subprocess, "run", return_value=result):
                with self.assertRaisesRegex(ValueError, "seed 7: .*dynasty_settings matchmaking=monthly succession=enabled"):
                    acceptance.run_seed(Path("simcli.exe"), 7, 1)

    def test_cli_retains_failed_seed_and_never_accepts_successful_subset(self):
        rows = records()
        with tempfile.TemporaryDirectory() as directory:
            destination = Path(directory) / "report.json"
            outcomes = [copy.deepcopy(row) for row in rows[:9]] + [ValueError("seed 10: failed")]
            with patch.object(acceptance, "run_seed", side_effect=outcomes):
                code = acceptance.main(["--simcli", "simcli.exe", "--output", str(destination)])
            report = json.loads(destination.read_text(encoding="utf-8"))
            self.assertEqual(code, 1)
            self.assertFalse(report["passed"])
            self.assertEqual(len(report["seeds"]), 9)
            self.assertEqual(report["errors"], ["seed 10: failed"])
            self.assertNotIn("pooled", report)


if __name__ == "__main__":
    unittest.main()
