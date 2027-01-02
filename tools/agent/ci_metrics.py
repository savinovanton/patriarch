"""One rolling day of integration, including wait before each job starts."""
import json
import math
import os
import statistics
import subprocess
from collections import Counter
from datetime import datetime, timedelta, timezone

from agent_status import (ASAN_JOBS, CI_JOBS, OPTIMIZED_LOGIC_LIBRARY_JOB,
                          OPTIMIZED_LOGIC_SHARDS, asan_jobs, optimized_logic_jobs)

# Only the rolling report accepts past matrices. Merge checks require all current CI_JOBS.
THREE_SHARD_ASAN_JOBS = asan_jobs(3)
THREE_SHARD_LOGIC_CI_JOBS = CI_JOBS - {OPTIMIZED_LOGIC_LIBRARY_JOB}
TWO_SHARD_LOGIC_CI_JOBS = (THREE_SHARD_LOGIC_CI_JOBS - OPTIMIZED_LOGIC_SHARDS) | optimized_logic_jobs(2)
THREE_SHARD_ASAN_CI_JOBS = (TWO_SHARD_LOGIC_CI_JOBS - ASAN_JOBS) | THREE_SHARD_ASAN_JOBS
DEBUG_SHARD_JOBS = frozenset({"MSVC debug (logic)", "MSVC debug (interface and other checks)"})
SPLIT_DEBUG_CI_JOBS = (THREE_SHARD_LOGIC_CI_JOBS - ASAN_JOBS - OPTIMIZED_LOGIC_SHARDS) | asan_jobs(2)
PREVIOUS_CI_JOBS = SPLIT_DEBUG_CI_JOBS - DEBUG_SHARD_JOBS
HISTORICAL_CI_JOBS = PREVIOUS_CI_JOBS - {"MSVC relwithdebinfo (logic)"}
METRICS_CI_MATRICES = (CI_JOBS, THREE_SHARD_LOGIC_CI_JOBS, TWO_SHARD_LOGIC_CI_JOBS,
                      THREE_SHARD_ASAN_CI_JOBS, SPLIT_DEBUG_CI_JOBS, PREVIOUS_CI_JOBS,
                      HISTORICAL_CI_JOBS)
KNOWN_CI_JOBS = frozenset().union(*METRICS_CI_MATRICES)


def minutes(start, end):
    return (datetime.fromisoformat(end.replace("Z", "+00:00")) -
            datetime.fromisoformat(start.replace("Z", "+00:00"))).total_seconds() / 60


def distribution(values):
    if not values:
        return {"n": 0}
    return {"n": len(values), "median_min": round(statistics.median(values), 2),
            "p90_min": round(sorted(values)[math.ceil(.9 * len(values)) - 1], 2)}


def report(runs, pulls, jobs):
    ci = [r for r in runs if r["name"] == "CI" and r["event"] == "pull_request"]
    merged = [p for p in pulls if p["base"]["ref"] == "main"]
    batches = [p for p in merged if p["head"]["ref"].startswith("integration/batch-")]
    return {
        "merged_source_pr_24h": len(merged) - len(batches),
        "merged_batches_24h": len(batches),
        "pr_open_to_merge": distribution([minutes(p["created_at"], p["merged_at"]) for p in merged
                                          if p not in batches]),
        "pr_ci": dict(Counter(r["conclusion"] or "pending" for r in ci)),
        "additional_attempts": sum(r["run_attempt"] - 1 for r in runs),
        "successful_pr_ci": distribution([minutes(r["created_at"], r["updated_at"])
                                          for r in ci if r["conclusion"] == "success"]),
        "full_matrix_wait": distribution([minutes(r["created_at"], j["started_at"]) for r, j in jobs]),
        "job_runtime": distribution([minutes(j["started_at"], j["completed_at"]) for _, j in jobs]),
    }


def pages(endpoint):
    repo = os.environ["GITHUB_REPOSITORY"]
    data = subprocess.check_output(["gh", "api", "--paginate", "--slurp", f"repos/{repo}/{endpoint}"])
    return json.loads(data)


def collect():
    end = datetime.now(timezone.utc).replace(microsecond=0)
    start = end - timedelta(days=1)
    since, until = [t.strftime("%Y-%m-%dT%H:%M:%SZ") for t in (start, end)]
    runs = [r for page in pages(f"actions/runs?per_page=100&created={since}..{until}")
            for r in page["workflow_runs"] if r["name"] in ("CI", "Performance")]
    if len(runs) >= 1000:
        raise RuntimeError("Split the date range before reporting")
    pulls = [p for page in pages("pulls?state=closed&base=main&per_page=100") for p in page
             if since < (p["merged_at"] or "") <= until]
    sample = [r for r in runs if r["name"] == "CI" and r["event"] == "pull_request"
              and r["conclusion"] in ("success", "failure")][:16]
    jobs = []
    for r in sample:
        entries = pages(f"actions/runs/{r['id']}/jobs?per_page=100")[0]["jobs"]
        names = {j["name"] for j in entries}
        # A partial rollout can contain a whole older matrix and some new shards.
        if ((names & KNOWN_CI_JOBS) in METRICS_CI_MATRICES
                and all(j["started_at"] and j["completed_at"] for j in entries)):
            jobs.extend((r, j) for j in entries)
    return {"since": since, "until": until, **report(runs, pulls, jobs)}


if __name__ == "__main__":
    print(json.dumps(collect(), indent=2))
