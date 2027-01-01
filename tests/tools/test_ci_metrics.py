from pathlib import Path
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "agent"))
import ci_metrics as metrics
sys.path.pop(0)


class MatrixMetricsTest(unittest.TestCase):
    def jobs(self, names):
        return [dict(name=name, started_at="2026-12-12T00:01:00Z",
                     completed_at="2026-12-12T00:10:00Z") for name in sorted(names)]

    def collect(self, jobs, attempt=1):
        run = dict(id=1, name="CI", event="pull_request", conclusion="success", run_attempt=attempt,
                   created_at="2026-12-12T00:00:00Z", updated_at="2026-12-12T00:10:00Z")
        with patch.object(metrics, "pages", side_effect=[
            [{"workflow_runs": [run]}], [[]], [{"jobs": jobs}],
        ]):
            return metrics.collect()

    def test_current_and_historical_matrices_are_sampled(self):
        for names, count in ((metrics.CI_JOBS, 23), (metrics.THREE_SHARD_LOGIC_CI_JOBS, 22),
                             (metrics.TWO_SHARD_LOGIC_CI_JOBS, 21),
                             (metrics.THREE_SHARD_ASAN_CI_JOBS, 20),
                             (metrics.SPLIT_DEBUG_CI_JOBS, 17),
                             (metrics.PREVIOUS_CI_JOBS, 15),
                             (metrics.HISTORICAL_CI_JOBS, 14)):
            with self.subTest(count=count):
                result = self.collect(self.jobs(names))
                self.assertEqual(result["full_matrix_wait"]["n"], count)
                self.assertEqual(result["job_runtime"]["n"], count)
                self.assertEqual(result["pr_ci"], {"success": 1})
                self.assertEqual(result["successful_pr_ci"]["n"], 1)

    def test_missing_jobs_cannot_complete_any_supported_matrix(self):
        for names in (metrics.CI_JOBS, metrics.THREE_SHARD_LOGIC_CI_JOBS,
                      metrics.TWO_SHARD_LOGIC_CI_JOBS,
                      metrics.THREE_SHARD_ASAN_CI_JOBS):
            # Without the new library job this is the supported historical 22-job matrix.
            for missing in names - {metrics.OPTIMIZED_LOGIC_LIBRARY_JOB}:
                with self.subTest(count=len(names), missing=missing):
                    result = self.collect(self.jobs(names - {missing}))
                    self.assertEqual(result["full_matrix_wait"], {"n": 0})
                    self.assertEqual(result["job_runtime"], {"n": 0})

    def test_rerun_attempts_preserve_current_and_historical_samples(self):
        for names in metrics.METRICS_CI_MATRICES:
            with self.subTest(count=len(names)):
                result = self.collect(self.jobs(names), attempt=2)
                self.assertEqual(result["full_matrix_wait"]["n"], len(names))
                self.assertEqual(result["additional_attempts"], 1)

    def test_historical_matrix_requires_every_original_job(self):
        for names in (metrics.PREVIOUS_CI_JOBS, metrics.HISTORICAL_CI_JOBS):
            for missing in metrics.HISTORICAL_CI_JOBS:
                with self.subTest(count=len(names), missing=missing):
                    result = self.collect(self.jobs(names - {missing}))
                    self.assertEqual(result["full_matrix_wait"], {"n": 0})
                    self.assertEqual(result["job_runtime"], {"n": 0})

    def test_transient_split_matrix_cannot_use_historical_fallback(self):
        names = metrics.SPLIT_DEBUG_CI_JOBS - {"MSVC debug"}
        self.assertEqual(len(names), 16)
        result = self.collect(self.jobs(names))
        self.assertEqual(result["full_matrix_wait"], {"n": 0})
        self.assertEqual(result["job_runtime"], {"n": 0})

    def test_incomplete_mix_of_old_and_new_jobs_is_not_sampled(self):
        for names in (
            metrics.SPLIT_DEBUG_CI_JOBS | {"MSVC relwithdebinfo (logic 1/2)"},
            metrics.TWO_SHARD_LOGIC_CI_JOBS | {"MSVC relwithdebinfo (logic 1/3)"},
            metrics.TWO_SHARD_LOGIC_CI_JOBS | {metrics.OPTIMIZED_LOGIC_LIBRARY_JOB},
            metrics.CI_JOBS | metrics.optimized_logic_jobs(2),
            (metrics.CI_JOBS - {"MSVC relwithdebinfo (logic 3/3)"})
                | metrics.optimized_logic_jobs(2),
            metrics.THREE_SHARD_ASAN_CI_JOBS | {"MSVC AddressSanitizer (shard 1/4)"},
            metrics.CI_JOBS | metrics.THREE_SHARD_ASAN_JOBS,
            (metrics.CI_JOBS - {"MSVC AddressSanitizer (shard 4/4)"})
                | metrics.THREE_SHARD_ASAN_JOBS,
        ):
            with self.subTest(names=sorted(names)):
                result = self.collect(self.jobs(names))
                self.assertEqual(result["full_matrix_wait"], {"n": 0})
                self.assertEqual(result["job_runtime"], {"n": 0})

    def test_unrelated_jobs_do_not_complete_the_matrix(self):
        names = metrics.HISTORICAL_CI_JOBS - {"MSVC relwithdebinfo"} | {"unrelated"}
        result = self.collect(self.jobs(names))
        self.assertEqual(result["full_matrix_wait"], {"n": 0})

    def test_unfinished_job_excludes_runtime_sample_without_rewriting_run_success(self):
        for field in ("started_at", "completed_at"):
            with self.subTest(field=field):
                jobs = self.jobs(metrics.CI_JOBS)
                jobs[0][field] = None
                result = self.collect(jobs)
                self.assertEqual(result["full_matrix_wait"], {"n": 0})
                self.assertEqual(result["job_runtime"], {"n": 0})
                self.assertEqual(result["pr_ci"], {"success": 1})
                self.assertEqual(result["successful_pr_ci"]["n"], 1)


if __name__ == "__main__":
    unittest.main()
