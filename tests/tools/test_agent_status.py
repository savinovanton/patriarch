import importlib.util
import unittest
from unittest.mock import patch
from pathlib import Path

SCRIPT = Path(__file__).resolve().parents[2] / "tools" / "agent" / "agent_status.py"
spec = importlib.util.spec_from_file_location("agent_status", SCRIPT)
agent_status = importlib.util.module_from_spec(spec)
spec.loader.exec_module(agent_status)


def issue(labels=(), title="E13-T04: SaveCatalog", state="OPEN", number=376):
    return {"number": number, "title": title, "state": state, "labels": [{"name": n} for n in labels]}


class ClaimCliTest(unittest.TestCase):
    def test_default_agent_is_codex(self):
        with patch.object(agent_status, "cmd_claim", return_value=0) as claim:
            self.assertEqual(agent_status.main(["claim", "701"]), 0)
        self.assertEqual(claim.call_args.args[0].agent, "codex")


class TaskIdTest(unittest.TestCase):
    def test_ids(self):
        self.assertEqual(agent_status.task_id("E13-T04: SaveCatalog"), "E13-T04")
        self.assertEqual(agent_status.task_id("UI-D08: states"), "UI-D08")
        self.assertEqual(agent_status.task_id("Geo-4: stage 1"), "Geo-4")
        self.assertIsNone(agent_status.task_id("Аудит расхода лимитов агентов"))


class ClaimTest(unittest.TestCase):
    def test_free(self):
        self.assertEqual(agent_status.claim_reasons(issue(["status:ready", "agent:claude"]), [], ["main"], "claude"), [])

    def test_own_claim_is_not_busy(self):
        labels = ["agent:claude", "status:in-progress"]
        self.assertEqual(agent_status.claim_reasons(issue(labels), [], [], "claude"), [])
        self.assertEqual(agent_status.claim_reasons(issue(labels), [], [], "codex"),
                         ["label agent:claude", "label status:in-progress"])

    def test_busy_by_labels_pr_and_branch(self):
        prs = [{"number": 9, "title": "E13-T04: catalog", "headRefName": "codex/E13-T04-x", "body": ""}]
        reasons = agent_status.claim_reasons(
            issue(["agent:codex", "status:in-progress"]), prs, ["main", "codex/E13-T04-x"], "claude")
        self.assertIn("label agent:codex", reasons)
        self.assertIn("label status:in-progress", reasons)
        self.assertTrue(any(r.startswith("open PR #9") for r in reasons))
        self.assertIn("remote branch codex/E13-T04-x", reasons)

    def test_closed_and_pr_by_number(self):
        prs = [{"number": 5, "title": "Docs", "headRefName": "claude/usage", "body": "Closes #376"}]
        reasons = agent_status.claim_reasons(issue(state="CLOSED"), prs, [], "claude")
        self.assertIn("issue #376 is closed", reasons)
        self.assertTrue(any(r.startswith("open PR #5") for r in reasons))

    def test_parse_ls_remote(self):
        text = "abc\trefs/heads/main\ndef\trefs/heads/claude/E1-T01-x\nbad line\n"
        self.assertEqual(agent_status.parse_ls_remote(text), ["main", "claude/E1-T01-x"])


class ChecksTest(unittest.TestCase):
    def test_none(self):
        line, code, runs = agent_status.summarize_checks([])
        self.assertEqual(code, 2)
        self.assertEqual(runs, [])
        self.assertIn("none", line)

    def test_failed_and_pending(self):
        checks = [
            {"name": "linux", "bucket": "pass", "link": "https://x/actions/runs/1/job/2"},
            {"name": "windows", "bucket": "fail", "link": "https://x/actions/runs/7/job/3"},
            {"name": "asan", "bucket": "fail", "link": "https://x/actions/runs/7/job/4"},
            {"name": "perf", "bucket": "pending", "link": ""},
        ]
        line, code, runs = agent_status.summarize_checks(checks)
        self.assertEqual(code, 1)
        self.assertEqual(runs, ["7"])
        self.assertIn("pass=1 fail=2 pending=1", line)
        self.assertIn("failed: asan, windows", line)

    def test_pending_only(self):
        _, code, _ = agent_status.summarize_checks([{"name": "a", "bucket": "pending"}])
        self.assertEqual(code, 2)

    def test_skipped_is_not_green(self):
        for bucket in ("skipping", "skipped", "neutral"):
            with self.subTest(bucket=bucket):
                _, code, _ = agent_status.summarize_checks([
                    {"name": "format", "bucket": "pass"},
                    {"name": "MSVC debug (logic)", "bucket": bucket},
                ])
                self.assertEqual(code, 2)

    def check_row(self, name, run_id=7):
        return {"name": name, "workflow": "CI", "bucket": "pass", "state": "SUCCESS",
                "link": f"https://github.com/example/project/actions/runs/{run_id}/job/2"}

    def full_checks(self):
        return [self.check_row(name) for name in sorted(agent_status.CI_JOBS)]

    def pr_status(self, checks, draft=False):
        with patch.object(agent_status, "gh_json", side_effect=[
            {"state": "OPEN", "isDraft": draft},
            checks,
        ]), patch("builtins.print"):
            return agent_status.main(["pr", "1"])

    def test_unavailable_or_partial_checks_are_not_green(self):
        for checks in (None, {}, [], [None], [self.check_row("clang-format")]):
            with self.subTest(checks=checks):
                self.assertEqual(self.pr_status(checks), 2)

    def test_all_expected_jobs_from_one_run(self):
        rows = self.full_checks()
        self.assertEqual(len(rows), 23)
        self.assertEqual(self.pr_status(rows), 0)
        self.assertEqual(self.pr_status(rows, draft=True), 2)
        self.assertEqual(self.pr_status(rows[:-1] + [self.check_row(rows[-1]["name"], 8)]), 2)

    def test_newest_ci_run_must_be_complete(self):
        old_rows = self.full_checks()
        self.assertEqual(self.pr_status(old_rows + [self.check_row("clang-format", 8)]), 2)
        self.assertEqual(self.pr_status(old_rows + [
            self.check_row(name, 8) for name in sorted(agent_status.CI_JOBS)
        ]), 0)

    def test_optimized_msvc_jobs_are_required_from_one_run(self):
        for name in ("MSVC relwithdebinfo", "MSVC relwithdebinfo (logic)",
                     "MSVC relwithdebinfo (logic libraries)",
                     "MSVC relwithdebinfo (logic 1/3)", "MSVC relwithdebinfo (logic 2/3)",
                     "MSVC relwithdebinfo (logic 3/3)"):
            with self.subTest(name=name):
                self.assertIn(name, agent_status.CI_JOBS)
                remaining = [row for row in self.full_checks() if row["name"] != name]
                self.assertEqual(self.pr_status(remaining), 2)
                self.assertEqual(self.pr_status(remaining + [self.check_row(name, 8)]), 2)

        remaining = [row for row in self.full_checks()
                     if not row["name"].startswith("MSVC relwithdebinfo (logic ")]
        old_shards = [self.check_row(f"MSVC relwithdebinfo (logic {shard}/2)") for shard in (1, 2)]
        self.assertEqual(self.pr_status(remaining + old_shards), 2)

    def test_four_asan_shards_are_required(self):
        asan_jobs = {name for name in agent_status.CI_JOBS if name.startswith("MSVC AddressSanitizer")}
        self.assertEqual(asan_jobs, {
            "MSVC AddressSanitizer (shard 1/4)",
            "MSVC AddressSanitizer (shard 2/4)",
            "MSVC AddressSanitizer (shard 3/4)",
            "MSVC AddressSanitizer (shard 4/4)",
        })
        remaining = [row for row in self.full_checks() if row["name"] not in asan_jobs]
        old_shards = [self.check_row(f"MSVC AddressSanitizer (shard {shard}/2)") for shard in (1, 2)]
        self.assertEqual(self.pr_status(remaining + old_shards), 2)
        old_shards = [self.check_row(f"MSVC AddressSanitizer (shard {shard}/3)") for shard in (1, 2, 3)]
        self.assertEqual(self.pr_status(remaining + old_shards), 2)
        missing_third = [row for row in self.full_checks()
                         if row["name"] != "MSVC AddressSanitizer (shard 3/4)"]
        self.assertEqual(self.pr_status(missing_third), 2)

    def test_debug_msvc_aggregate_and_shards_are_required_from_one_run(self):
        for name in ("MSVC debug", "MSVC debug (logic)", "MSVC debug (interface and other checks)"):
            with self.subTest(name=name):
                self.assertIn(name, agent_status.CI_JOBS)
                remaining = [row for row in self.full_checks() if row["name"] != name]
                self.assertEqual(self.pr_status(remaining), 2)
                self.assertEqual(self.pr_status(remaining + [self.check_row(name, 8)]), 2)
                if name != "MSVC debug":
                    self.assertEqual(self.pr_status(remaining + [self.check_row("MSVC debug")]), 2)

        aggregate_only = [row for row in self.full_checks()
                          if row["name"] not in ("MSVC debug (logic)", "MSVC debug (interface and other checks)")]
        self.assertEqual(self.pr_status(aggregate_only), 2)

    def test_success_bucket_is_not_proof_of_a_finished_job(self):
        rows = self.full_checks()
        rows[-1]["state"] = "SKIPPED"
        self.assertEqual(self.pr_status(rows), 2)

    def test_missing_draft_state_is_not_green(self):
        with patch.object(agent_status, "gh_json", return_value=None), patch("builtins.print"):
            self.assertEqual(agent_status.main(["pr", "1"]), 2)

    def test_error_lines(self):
        log = ("build\tcompile\t2026-11-17T10:00:00.0Z foo.cpp(3): error C2065: x\n"
               "build\tcompile\t2026-11-17T10:00:01.0Z ok line\n"
               "build\tcompile\t2026-11-17T10:00:02.0Z foo.cpp(3): error C2065: x\n"
               "test\trun\t2026-11-17T10:00:03.0Z 1 test FAILED\n")
        self.assertEqual(agent_status.error_lines(log, 30), ["foo.cpp(3): error C2065: x", "1 test FAILED"])
        self.assertEqual(len(agent_status.error_lines(log, 1)), 1)


if __name__ == "__main__":
    unittest.main()
