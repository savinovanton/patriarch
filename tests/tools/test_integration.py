import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "agent"))
import ci_metrics as metrics
import ci_paths
import integration as queue
sys.path.pop(0)


class QueueTests(unittest.TestCase):
    def test_owner_approval(self):
        sha = "a" * 40
        self.assertEqual(queue.approval("23@" + sha), (23, sha))
        pr = dict(state="open", draft=False, base={"ref": "main"}, labels=[],
                  head={"sha": sha, "repo": {"full_name": queue.REPO}, "ref": "work"})
        self.assertTrue(queue.eligible(pr, sha))
        self.assertFalse(queue.eligible(pr, "b" * 40))
        self.assertFalse(queue.eligible(dict(pr, draft=True), sha))
        self.assertFalse(queue.eligible(dict(pr, labels=[{"name": "needs:owner"}]), sha))

    def test_dependencies(self):
        self.assertEqual(queue.dependencies("Refs #4\nDepends-On: #1, #2\nDepends on: #3"), {1, 2, 3})
        with self.assertRaises(RuntimeError):
            queue.dependencies("Depends-On: another branch")

    def test_protection(self):
        checks = dict(strict=True, contexts=list(queue.CI_JOBS))
        config = dict(enforce_admins={"enabled": True}, required_status_checks=checks)
        self.assertTrue(queue.strong(config))
        self.assertFalse(queue.strong({}))
        self.assertFalse(queue.strong(dict(config, enforce_admins={"enabled": False})))
        checks["contexts"].pop()
        self.assertFalse(queue.strong(config))

    def test_incomplete_or_skipped_never_green(self):
        jobs = [dict(name=name, status="completed", conclusion="success") for name in queue.CI_JOBS]
        self.assertEqual(queue.check_state(jobs, False), "green")
        self.assertEqual(queue.check_state(jobs, True), "wait")
        self.assertEqual(queue.check_state(jobs[:-1], False), "wait")
        performance = [dict(name=name, status="completed", conclusion="success")
                       for name in queue.PERFORMANCE_JOBS]
        jobs.extend(performance)
        self.assertEqual(queue.check_state(jobs, True), "green")
        for missing in queue.PERFORMANCE_JOBS:
            without_one = [job for job in jobs if job["name"] != missing]
            self.assertEqual(queue.check_state(without_one, True), "wait")
        self.assertEqual(queue.check_state(jobs[:len(queue.CI_JOBS)], False), "green")
        failed_performance = [dict(job) for job in jobs]
        failed_performance[-1]["conclusion"] = "failure"
        self.assertEqual(queue.check_state(failed_performance, True), "failed")
        jobs[0]["conclusion"] = "skipped"
        self.assertEqual(queue.check_state(jobs, False), "blocked")
        jobs[0]["conclusion"] = "failure"
        self.assertEqual(queue.check_state(jobs, False), "failed")

    def test_each_ci_job_required_for_integration_and_protection(self):
        self.assertEqual(len(queue.CI_JOBS), 23)
        for missing in sorted(queue.CI_JOBS):
            with self.subTest(missing=missing):
                names = queue.CI_JOBS - {missing}
                jobs = [dict(name=name, status="completed", conclusion="success")
                        for name in names]
                self.assertEqual(queue.check_state(jobs, False), "wait")
                config = dict(enforce_admins={"enabled": True},
                              required_status_checks=dict(strict=True, contexts=list(names)))
                self.assertFalse(queue.strong(config))

        names = queue.CI_JOBS - {"MSVC debug (logic)", "MSVC debug (interface and other checks)"}
        jobs = [dict(name=name, status="completed", conclusion="success") for name in names]
        self.assertEqual(queue.check_state(jobs, False), "wait")
        config = dict(enforce_admins={"enabled": True},
                      required_status_checks=dict(strict=True, contexts=list(names)))
        self.assertFalse(queue.strong(config))

        names = {name for name in queue.CI_JOBS
                 if not name.startswith("MSVC relwithdebinfo (logic ")}
        names.update(f"MSVC relwithdebinfo (logic {shard}/2)" for shard in (1, 2))
        jobs = [dict(name=name, status="completed", conclusion="success") for name in names]
        self.assertEqual(queue.check_state(jobs, False), "wait")
        config = dict(enforce_admins={"enabled": True},
                      required_status_checks=dict(strict=True, contexts=list(names)))
        self.assertFalse(queue.strong(config))

    def test_status_requires_all_performance_jobs(self):
        self.assertEqual(queue.PERFORMANCE_JOBS, {
            "Build benchmark (baseline 1/2)", "Build benchmark (baseline 2/2)",
            "Build benchmark (candidate 1/2)", "Build benchmark (candidate 2/2)",
            "Performance regression",
        })
        runs = [
            dict(id=1, path=".github/workflows/ci.yml", status="completed", conclusion="success"),
            dict(id=2, path=".github/workflows/performance.yml", status="completed",
                 conclusion="success"),
        ]
        ci_jobs = [dict(name=name, status="completed", conclusion="success")
                   for name in queue.CI_JOBS]
        performance_jobs = [dict(name=name, status="completed", conclusion="success")
                            for name in queue.PERFORMANCE_JOBS]

        def api_response(path):
            if path.startswith("actions/runs?"):
                return {"total_count": len(runs), "workflow_runs": runs}
            if path == "actions/runs/1/jobs?per_page=100":
                return {"total_count": len(ci_jobs), "jobs": ci_jobs}
            if path == "actions/runs/2/jobs?per_page=100":
                return {"total_count": len(performance_jobs), "jobs": performance_jobs}
            raise AssertionError(path)

        with patch.object(queue, "api", side_effect=api_response):
            self.assertEqual(queue.status("sha", ["src/core/model.cpp"]), "green")

        performance_jobs.pop()
        with patch.object(queue, "api", side_effect=api_response):
            self.assertEqual(queue.status("sha", ["src/core/model.cpp"]), "blocked")

        performance_jobs[:] = [dict(name=name, status="completed", conclusion="success")
                               for name in ("Build benchmark (baseline)",
                                            "Build benchmark (candidate)", "Performance regression")]
        with patch.object(queue, "api", side_effect=api_response):
            self.assertEqual(queue.status("sha", ["src/core/model.cpp"]), "blocked")

    def test_bisection(self):
        items = [queue.Entry(n, "", set(), set()) for n in range(6)]
        with patch("builtins.print") as log:
            queue.diagnose(items, lambda part: "failed" if items[4] in part else "green")
            self.assertEqual(log.call_count, 1)
            self.assertEqual(log.call_args.args[-1], 4)
        with patch("builtins.print") as log:
            queue.diagnose(items, lambda part: "green")
            self.assertIn("Interaction", log.call_args.args[0])

    def test_never_merge_diagnostic_or_stage(self):
        with patch.object(queue, "candidate", return_value=("green", 42)), \
                patch.object(queue.subprocess, "run") as run:
            self.assertEqual(queue.integrate("base", [], "tip", False), 0)
            run.assert_not_called()

    def test_failed_batch_never_merges_probes(self):
        items = [queue.Entry(n, "", set(), set()) for n in range(3)]
        with patch.object(queue, "candidate", side_effect=[("failed", 1), ("green", 2),
                                                           ("green", 3)]) as candidate, \
                patch.object(queue, "select", side_effect=lambda b, part, n: (part, "tip")), \
                patch.object(queue.subprocess, "run") as run:
            self.assertEqual(queue.integrate("base", items, "tip", True), 1)
            self.assertTrue(all(call.args[-1] is True for call in candidate.call_args_list[1:]))
            run.assert_not_called()

    def test_stale_base_stops_before_publish(self):
        with patch.object(queue, "main_green", return_value=True), \
                patch.object(queue, "api", return_value={"commit": {"sha": "changed"}}), \
                patch.object(queue, "git") as git:
            with self.assertRaisesRegex(RuntimeError, "Stale base"):
                queue.candidate("base", [], "tip")
            git.assert_not_called()

    def test_newest_run_wins(self):
        runs = [dict(id=i, path=".github/workflows/ci.yml", status=status, conclusion="success")
                for i, status in [(2, "queued"), (1, "completed")]]
        with patch.object(queue, "api", return_value={"total_count": 2, "workflow_runs": runs}):
            self.assertEqual(queue.status("sha", set()), "wait")

    def test_paths(self):
        self.assertEqual(ci_paths.classify(["README.md", "docs/dev/a.md"]), {"docs"})
        self.assertNotEqual(ci_paths.classify(["README.md", "src/game/a.cpp"]), {"docs"})
        self.assertNotEqual(ci_paths.classify(["README.md", "docs/dev/data-reference.md"]), {"docs"})
        self.assertEqual(ci_paths.classify(["assets/a", "src/ui/b", "data/a", "src/core/b"]),
                         {"geometry", "graphics", "content", "simulation"})
        self.assertEqual(ci_paths.classify(["docs/dev/data-reference.md"]), {"schema"})
        for paths in ([], ["unknown"], ["tools/foo.py"]):
            self.assertEqual(ci_paths.classify(paths), {"full"})

    def test_performance_paths_cover_benchmark_helpers_and_cmake_modules(self):
        for path in ("tools/bench_parts.py", "tools/bench_compare.py", "cmake/LogicInputs.cmake"):
            with self.subTest(path=path):
                self.assertIsNotNone(queue.PERF.match(path))

    def test_metrics_exclude_envelope(self):
        start, end = "2026-12-12T00:00:00Z", "2026-12-12T00:10:00Z"
        runs = [dict(name="CI", event="pull_request", conclusion="success", run_attempt=2,
                     created_at=start, updated_at=end)]
        pulls = [dict(base={"ref": "main"}, head={"ref": ref}, created_at=start, merged_at=end)
                 for ref in ("test", "integration/batch-a")]
        result = metrics.report(runs, pulls, [])
        self.assertEqual(result["merged_source_pr_24h"], 1)
        self.assertEqual(result["additional_attempts"], 1)
        self.assertEqual(result["successful_pr_ci"]["median_min"], 10)
        self.assertEqual(result["full_matrix_wait"], {"n": 0})

    def test_real_git_conflict_and_overlap(self):
        old = os.getcwd()
        with tempfile.TemporaryDirectory() as root:
            try:
                os.chdir(root)
                git = queue.git
                git("init", "-q")
                git("config", "user.email", "test@example.invalid")
                git("config", "user.name", "Test")

                def commit(path, text):
                    Path(path).write_text(text)
                    git("add", path)
                    git("commit", "-qm", "test")
                    return git("rev-parse", "HEAD")

                start = commit("file", "base")
                base = commit("file", "main")
                entries = []
                for n, name in enumerate(["file", "one", "one", "two", "three", "four"]):
                    git("checkout", "-q", "--detach", start)
                    sha = commit(name, str(n))
                    entries.append(queue.Entry(n, sha, {name}, set()))
                selected, tip = queue.select(base, entries, 3)
                self.assertEqual([x.number for x in selected], [1, 3, 4])
                self.assertEqual(queue.files(base, tip), {"one", "two", "three"})
                self.assertEqual(git("show", tip + ":file"), "main")
            finally:
                os.chdir(old)
