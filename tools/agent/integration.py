"""Owner-operated batch queue. Run from a trusted clone, never from PR code."""
from __future__ import annotations

import argparse
import json
import re
import subprocess
import time
import hashlib
from dataclasses import dataclass

from agent_status import CI_JOBS

REPO = "savinovanton/patriarch"
REMOTE = f"https://github.com/{REPO}.git"
PERFORMANCE_JOBS = frozenset({
    "Performance regression",
    "Build benchmark (baseline 1/2)",
    "Build benchmark (baseline 2/2)",
    "Build benchmark (candidate 1/2)",
    "Build benchmark (candidate 2/2)",
})
PERF = re.compile(r"^(src/(core|sim)/|bench/|cmake/|CMakeLists\.txt$|CMakePresets\.json$|"
                  r"vcpkg\.json$|tools/bench_[^/]*\.py$|\.github/workflows/performance\.yml$|"
                  r"\.github/actions/setup-vcpkg/)")


def api(path, **fields):
    args = ["gh", "api", f"repos/{REPO}/{path}"]
    for key, value in fields.items():
        args.extend(["-f", f"{key}={value}"])
    return json.loads(subprocess.check_output(args))


def git(*args):
    return subprocess.check_output(["git", *args], encoding="utf-8", errors="surrogateescape").strip()


def require(condition, reason):
    if not condition:
        raise RuntimeError(reason)


@dataclass
class Entry:
    number: int
    sha: str
    paths: set[str]
    dependencies: set[int]


def approval(value):
    if not re.fullmatch(r"[1-9]\d*@[a-f0-9]{40}", value):
        raise argparse.ArgumentTypeError("Use NUMBER@APPROVED_FULL_SHA")
    number, sha = value.split("@")
    return int(number), sha


def dependencies(body):
    result = set()
    for line in (body or "").splitlines():
        if re.match(r"(?i)^\s*depends[- ]on\b", line):
            require(re.fullmatch(r"(?i)\s*depends[- ]on:\s*#\d+(?:[, ]+\s*#\d+)*\s*", line),
                    "Ambiguous Depends-On directive")
            result.update(map(int, re.findall(r"#(\d+)", line)))
    return result


def eligible(pr, sha):
    return (pr["state"] == "open" and not pr["draft"] and pr["base"]["ref"] == "main"
            and pr["head"]["sha"] == sha and pr["head"]["repo"]["full_name"] == REPO
            and not pr["head"]["ref"].startswith("integration/")
            and not any(l["name"] == "needs:owner" for l in pr["labels"]))


def strong(protection):
    checks = protection.get("required_status_checks") or {}
    return (protection.get("enforce_admins", {}).get("enabled") and checks.get("strict")
            and CI_JOBS <= set(checks.get("contexts", []))
            and not protection.get("allow_force_pushes", {}).get("enabled"))


def files(base, head):
    raw = subprocess.check_output(["git", "diff", "--no-renames", "--name-only", "-z", base, head])
    return set(raw.decode("utf-8", "surrogateescape").split("\0")[:-1])


def merged_to_main(number):
    pr = api(f"pulls/{number}")
    return pr["merged"] and pr["base"]["ref"] == "main"


def prepare(base, approvals):
    entries = []
    for n, sha in approvals:
        pr = api(f"pulls/{n}")
        if not eligible(pr, sha) or pr["mergeable"] is False:
            print("Hold: stale, blocked or ineligible", n)
            continue
        deps = dependencies(pr["body"])
        if any(not merged_to_main(dep) for dep in sorted(deps)):
            print("Hold: unmet dependency", n)
            continue
        git("fetch", "--no-tags", REMOTE, f"refs/pull/{n}/head")
        require(git("rev-parse", "FETCH_HEAD") == sha, "Head changed while fetching")
        paths = files(git("merge-base", base, sha), sha)
        if (not paths or all(p.endswith(".md") and p != "docs/dev/data-reference.md" for p in paths)
                or any(p.startswith((".github/", "tools/agent/")) for p in paths)):
            print("Use individual review", n)
            continue
        if status(sha, paths) != "green":
            print("Hold: source checks", n)
            continue
        entries.append(Entry(n, sha, paths, deps))
    return entries


def combine(parent, item):
    # No checkout, hooks, candidate scripts or manual conflict resolutions.
    merge = subprocess.run(["git", "merge-tree", "--write-tree", parent, item.sha],
                           stdout=subprocess.PIPE, check=False)
    if merge.returncode == 1:
        return None
    merge.check_returncode()
    tree = merge.stdout.splitlines()[0].decode()
    if tree == git("rev-parse", parent + "^{tree}"):
        return None
    return git("commit-tree", tree, "-p", parent, "-p", item.sha, "-m", f"Integrate #{item.number}")


def select(base, entries, limit):
    tip, chosen, touched = base, [], set()
    for item in entries:
        paths = {p.casefold() for p in item.paths}
        if paths & touched or len(paths | touched) > 299:
            print("Hold: overlap or path budget", item.number)
            continue
        candidate = combine(tip, item)
        if not candidate:
            print("Hold: conflict or no change", item.number)
            continue
        chosen.append(item)
        touched.update(paths)
        tip = candidate
        if len(chosen) == limit:
            break
    return chosen, tip


def check_state(jobs, perf):
    expected = CI_JOBS | (PERFORMANCE_JOBS if perf else set())
    if any(j["status"] != "completed" for j in jobs):
        return "wait"
    if any(j["conclusion"] == "failure" for j in jobs):
        return "failed"
    if any(j["conclusion"] != "success" for j in jobs):
        return "blocked"
    return "green" if expected <= {j["name"] for j in jobs} else "wait"


def status(sha, paths):
    runs = api(f"actions/runs?event=pull_request&head_sha={sha}&per_page=100")
    require(runs["total_count"] <= 100, "Too many runs")
    latest = {}
    for run in sorted(runs["workflow_runs"], key=lambda r: r["id"]):
        latest[run["path"]] = run
    if ".github/workflows/ci.yml" not in latest:
        return "wait"
    jobs = []
    for path in (".github/workflows/ci.yml", ".github/workflows/performance.yml"):
        run = latest.get(path)
        if not run:
            continue
        if run["status"] != "completed":
            return "wait"
        if run["conclusion"] == "failure":
            return "failed"
        if run["conclusion"] != "success":
            return "blocked"
        data = api(f"actions/runs/{run['id']}/jobs?per_page=100")
        require(data["total_count"] == len(data["jobs"]), "Incomplete job list")
        expected = CI_JOBS if path.endswith("/ci.yml") else PERFORMANCE_JOBS
        if not expected <= {j["name"] for j in data["jobs"]}:
            return "blocked"
        jobs.extend(data["jobs"])
    return check_state(jobs, any(PERF.match(p) for p in paths))


def main_green(base):
    # A docs-only push may have no workflow. Only accept it on top of a verified tree.
    runs = api("actions/workflows/ci.yml/runs?branch=main&event=push&per_page=1")["workflow_runs"]
    if not runs or runs[0]["conclusion"] != "success":
        return False
    sha = runs[0]["head_sha"]
    return sha == base or (git("merge-base", sha, base) == sha and
                           all(p.endswith(".md") and p != "docs/dev/data-reference.md"
                               for p in files(sha, base)))


def validate(base, items):
    require(main_green(base), "Main CI missing, pending or failed")
    require(api("branches/main")["commit"]["sha"] == base, "Stale base")
    for item in items:
        pr = api(f"pulls/{item.number}")
        require(eligible(pr, item.sha) and dependencies(pr["body"]) == item.dependencies,
                f"Approval changed for #{item.number}")
        decision = json.loads(subprocess.check_output(
            ["gh", "pr", "view", str(item.number), "--repo", REPO, "--json", "reviewDecision"]))
        require(decision["reviewDecision"] in ("", None, "APPROVED"), "Review outstanding")
        require(status(item.sha, item.paths) == "green", f"Source CI not green: #{item.number}")


def diagnose(items, test):
    if len(items) == 1:
        print("Reproduced in isolation, inspect failure logs:", items[0].number)
        return
    mid = len(items) // 2
    reproduced = False
    for part in (items[:mid], items[mid:]):
        if test(part) == "failed":
            reproduced = True
            diagnose(part, test)
    if not reproduced:
        print("Interaction or intermittent failure:", [x.number for x in items])


def candidate(base, items, tip, diagnostic=False):
    validate(base, items)
    key = hashlib.sha256((base + "".join(sorted(i.sha for i in items))).encode()).hexdigest()[:24]
    branch = "integration/" + ("probe-" if diagnostic else "batch-") + key
    require(not git("ls-remote", REMOTE, "refs/heads/" + branch), "Candidate already submitted")
    git("push", f"--force-with-lease=refs/heads/{branch}:", REMOTE, f"{tip}:refs/heads/{branch}")
    refs = ", ".join(f"#{i.number} @ {i.sha}" for i in items)
    pr = api("pulls", head=branch, base="main", title=f"{branch.split('/')[1]} ({len(items)} PRs)",
             body=f"Base {base}\n{refs}\nControlled by integration.py. Do not merge manually.")
    print(pr["html_url"], flush=True)
    number = pr["number"]
    paths = files(base, tip)
    deadline = time.monotonic() + 6 * 3600
    while time.monotonic() < deadline:
        live = api(f"pulls/{number}")
        require(live["head"]["sha"] == tip and live["base"]["sha"] == base
                and live["state"] == "open" and not live["draft"], "Stale batch")
        for item in items:
            source = api(f"pulls/{item.number}")
            if not eligible(source, item.sha) or dependencies(source["body"]) != item.dependencies:
                close(number)
                raise RuntimeError(f"Stale source #{item.number}")
        result = status(tip, paths)
        if result != "wait":
            break
        time.sleep(90)
    else:
        raise RuntimeError("Timed out, inspect batch")
    if diagnostic or result == "failed":
        close(number)
    require(result in ("green", "failed"), "Cancelled or incomplete checks")
    return result, number


def close(number):
    subprocess.run(["gh", "pr", "close", str(number), "--repo", REPO], check=True)


def integrate(base, items, tip, merge):
    result, number = candidate(base, items, tip)
    if result == "failed":
        def probe(part):
            chosen, head = select(base, part, len(part))
            require(chosen == part, "Invalid diagnostic subset")
            return candidate(base, part, head, True)[0]
        diagnose(items, probe)
        return 1
    if merge:
        validate(base, items)
        require(strong(api("branches/main/protection")), "Strict checks and admin enforcement required")
        pr = api(f"pulls/{number}")
        require(pr["head"]["sha"] == tip and pr["base"]["sha"] == base and not pr["draft"]
                and pr["state"] == "open" and pr["mergeable_state"] == "clean"
                and not any(l["name"] == "needs:owner" for l in pr["labels"]), "Batch blocked")
        require(status(tip, files(base, tip)) == "green", "Checks changed")
        subprocess.run(["gh", "api", "--method", "PUT", f"repos/{REPO}/pulls/{number}/merge",
                        "-f", "merge_method=merge", "-f", f"sha={tip}"], check=True)
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("approved", nargs="+", type=approval)
    parser.add_argument("--size", type=int, choices=range(3, 7), default=6)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--stage", action="store_true")
    mode.add_argument("--merge", action="store_true")
    args = parser.parse_args()
    require(len(dict(args.approved)) == len(args.approved), "Duplicate PR")
    if args.stage or args.merge:
        user = json.loads(subprocess.check_output(["gh", "api", "user"]))
        require(user["login"] == "savinovanton", "Owner credentials required")
    if args.merge:
        require(strong(api("branches/main/protection")), "Strict protection required")
    pending = args.approved
    previous = None
    while pending:
        git("fetch", "--no-tags", REMOTE, "refs/heads/main")
        base = git("rev-parse", "FETCH_HEAD")
        if previous:
            require(git("merge-base", previous, base) == previous, "Previous batch not on main")
            deadline = time.monotonic() + 6 * 3600
            while not main_green(base):
                runs = api(f"actions/workflows/ci.yml/runs?event=push&head_sha={base}")["workflow_runs"]
                require(not runs or runs[0]["status"] != "completed", "Main CI failed")
                require(time.monotonic() < deadline, "Main CI timeout")
                time.sleep(90)
        entries = prepare(base, pending)
        items, tip = select(base, entries, args.size)
        print("Selected", [i.number for i in items], "on", base)
        if len(items) < 3 or not (args.stage or args.merge):
            return 0
        if integrate(base, items, tip, args.merge):
            return 1
        if not args.merge:
            return 0
        previous = tip
        pending = [(n, sha) for n, sha in pending if n not in {i.number for i in items}]
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
