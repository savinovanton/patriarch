"""Retry policy of the performance gate (no timings, no builds)."""

import importlib.util
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
SPEC = importlib.util.spec_from_file_location("bench_gate", ROOT / "tools" / "bench_gate.py")
gate = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(gate)


def runner(*candidate_samples):
    calls = []
    suite = {"schema": 1, "benchmarks": ["core.work"], "threshold": 0.1,
             "max_rsd": 0.05, "min_samples": 3}

    def measurement(samples):
        return {"schema": 1, "source_sha": "a" * 40, "profile": {"configuration": "Release"},
                "benchmarks": [{"name": "core.work", "time_unit": "ns", "samples": samples}]}

    def measure(attempt):
        calls.append(attempt)
        return gate.bench_compare.compare_measurements(
            measurement([100] * 3), measurement(candidate_samples[len(calls) - 1]), suite)

    return measure, calls


class CompareWithRetryTests(unittest.TestCase):
    def test_pass_is_measured_once(self):
        measure, calls = runner([100] * 3)
        self.assertEqual(gate.compare_with_retry(measure)["status"], "pass")
        self.assertEqual(calls, [0])

    def test_regression_then_pass_passes_with_warning(self):
        measure, calls = runner([120] * 3, [100] * 3)
        report = gate.compare_with_retry(measure)
        self.assertEqual(report["status"], "pass")
        self.assertEqual(report["exit_code"], 0)
        self.assertEqual(calls, [0, 1])
        self.assertTrue(report["warnings"])

    def test_regression_then_inconclusive_preserves_exit_code_and_warning(self):
        measure, calls = runner([120] * 3, [50, 100, 150])
        report = gate.compare_with_retry(measure)
        self.assertEqual(report["status"], "inconclusive")
        self.assertEqual(report["exit_code"], 3)
        self.assertEqual(calls, [0, 1])
        self.assertTrue(report["warnings"])

    def test_summary_displays_retry_warning_and_escapes_warning_text(self):
        measure, _ = runner([120] * 3, [100] * 3)
        report = gate.compare_with_retry(measure)
        report["warnings"].append("Result <changed> & [details](https://example.test)\n\n## Heading")
        with tempfile.TemporaryDirectory() as directory:
            summary = Path(directory) / "summary.md"
            with patch.dict(os.environ, {"GITHUB_STEP_SUMMARY": str(summary)}):
                gate.record_summary(report)
            output = summary.read_text(encoding="utf-8")
        self.assertIn("## Performance: pass", output)
        self.assertIn("<li>" + report["warnings"][0] + "</li>", output)
        self.assertIn(
            "<li>Result &lt;changed&gt; &amp; [details](https://example.test)  ## Heading</li>", output)

    def test_regression_twice_fails(self):
        measure, calls = runner([120] * 3, [120] * 3)
        report = gate.compare_with_retry(measure)
        self.assertEqual(report["status"], "regression")
        self.assertEqual(report["exit_code"], 1)
        self.assertEqual(calls, [0, 1])

    def test_inconclusive_is_not_retried(self):
        measure, calls = runner([50, 100, 150])
        report = gate.compare_with_retry(measure)
        self.assertEqual(report["status"], "inconclusive")
        self.assertEqual(report["exit_code"], 3)
        self.assertEqual(calls, [0])


if __name__ == "__main__":
    unittest.main()
