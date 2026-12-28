"""Collect paired M1 campaign samples. Preserve every seed, including failures.

The CLI owns the calendar and the simulation. The driver validates the observations,
retains the raw counts and reports the range of first-passage times only among runs
that reached the phase. It never substitutes a terminal date for a censored run.
"""

import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
from pathlib import Path
import re
import statistics
import subprocess
import sys


SEEDS = range(1, 101)
CRISIS_YEARS = 50
CRISIS = {"observer": ()}
START_YEARS = 25
READY = ("golitsyn", "sheremetev", "menshikov")
CUSTOM = ("family", "alone")
TOLERANCE_PP = 10
MIN_TEN_YEAR_PERCENT = 90


def start_variants(directory, create):
    """The two founder orders differ only in the family flag."""
    variants = {name: ("--player", name) for name in READY}
    for name in CUSTOM:
        order = directory / f"{name}.pd"
        text = f"""format_version = 1
founder "main" {{
    surname = "Соколин"
    house_genitive = "Соколиных"
    name = given_name:ivan
    father = petr
    province = province:ru_tver
    family = {"yes" if name == "family" else "no"}
    faith = orthodox
}}
"""
        if create:
            if order.exists():
                require(order.read_text(encoding="utf-8") == text, f"changed founder order {name}")
            else:
                order.write_text(text, encoding="utf-8")
        variants[name] = ("--found", str(order))
    return variants


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def number(value, lower=0, upper=None):
    return type(value) is int and value >= lower and (upper is None or value <= upper)


def record(text, tag):
    lines = [line[len(tag) + 1:] for line in text.splitlines() if line.startswith(tag + " ")]
    require(len(lines) == 1, f"expected one {tag} record")
    value = json.loads(lines[0])
    require(isinstance(value, dict), f"invalid {tag} record")
    return value


def validate(row, seed, years):
    require(isinstance(row, dict) and row.get("seed") == seed and row.get("start") == 1703
            and row.get("years") == years, "wrong campaign or seed")
    require(re.fullmatch(r"[a-f0-9]{16}", str(row.get("content", ""))), "missing content hash")
    days = row.get("days")
    require(number(days, years * 365, years * 366), "incomplete calendar")
    for key in ("first_plots", "first_window"):
        require(number(row.get(key), -1, days), f"invalid {key}")
    phases = row.get("phase_days")
    require(isinstance(phases, list) and len(phases) == 4 and all(map(number, phases))
            and sum(phases) == days + 1, "incomplete daily phase coverage")
    require(not phases[2] or row["first_plots"] >= 0, "missing phase two")
    require(not phases[3] or row["first_window"] >= 0, "missing phase three")
    require(row["first_window"] < 0 or 0 <= row["first_plots"] <= row["first_window"],
            "out-of-order phases")
    for key in ("vacant_days", "occupied_window_days", "plots", "reports", "attempts", "success",
                "partial", "failed", "exposed"):
        require(number(row.get(key)), f"invalid {key}")
    require(row["vacant_days"] + row["occupied_window_days"] == phases[3], "bad window split")
    require(row["attempts"] >= row["success"] + row["partial"] + row["failed"],
            "missing accepted launch")
    require(number(row.get("low"), 0, 10000) and number(row.get("high"), row["low"], 10000),
            "invalid stability range")
    for key, reached in (("zero", row["low"] == 0), ("full", row["high"] == 10000)):
        values = row.get(key)
        require(isinstance(values, list) and len(values) == 3 and all(map(number, values)),
                f"invalid {key} counters")
        total, longest, tail = values
        require(0 <= tail <= longest <= total <= days + 1 and bool(total) == bool(longest) == reached,
                f"inconsistent {key} runs")
    require(row["zero"][0] + row["full"][0] <= days + 1, "overlapping boundaries")


def distribution(values):
    return {"n": len(values), "min": min(values), "max": max(values),
            "mean": statistics.mean(values), "median": statistics.median(values),
            "sd": statistics.pstdev(values)} if values else {"n": 0}


def crisis_summary(rows):
    samples = list(rows)
    windows = sum(r["first_window"] >= 0 for r in samples)
    result = {
        "runs": len(samples),
        "reached_window": windows,
        "phase3_target": 30 * len(samples) <= 100 * windows <= 60 * len(samples),
        "occupied_window": sum(r["occupied_window_days"] > 0 for r in samples),
        "vacant_throne": sum(r["vacant_days"] > 0 for r in samples),
        "first_phase_2_or_higher_days": distribution(
            [r["first_plots"] for r in samples if r["first_plots"] >= 0]),
        "first_phase_3_days": distribution(
            [r["first_window"] for r in samples if r["first_window"] >= 0]),
        "attempted": sum(r["attempts"] > 0 for r in samples),
        "won": sum(r["success"] > 0 for r in samples),
        "totals": {key: sum(r[key] for r in samples)
                   for key in ("plots", "reports", "attempts", "success", "partial", "failed", "exposed")},
        "phase_days": [sum(col) for col in zip(*(r["phase_days"] for r in samples))],
        "low": min(r["low"] for r in samples),
        "high": max(r["high"] for r in samples),
    }
    for key in ("zero", "full"):
        result[key] = {"runs": sum(r[key][0] > 0 for r in samples),
                       "days": sum(r[key][0] for r in samples),
                       "longest_days": max(r[key][1] for r in samples),
                       "tail_days": max(r[key][2] for r in samples)}
    return result


def validate_house(row, name, years):
    result = row.get("house")
    require(isinstance(result, dict), f"{name}: missing house measurements")
    for key in ("first_wedding", "extinct"):
        require(number(result.get(key), -1, row["days"]), f"{name}: invalid {key}")
    annual = result.get("annual")
    require(isinstance(annual, list) and len(annual) == years + 1, f"{name}: incomplete years")
    for i, point in enumerate(annual):
        require(isinstance(point, list) and len(point) == 4 and number(point[0]) and number(point[1])
                and type(point[2]) is int and type(point[3]) is int, f"{name}: invalid house counters")
        require((point[0] == 0 if i == 0 else point[0] - annual[i-1][0] in (365, 366)),
                f"{name}: wrong anniversary")
        if point[1] == 0:
            require(0 <= result["extinct"] <= point[0], f"{name}: missing extinction")
    require(annual[-1][0] == row["days"], f"{name}: missing final anniversary")
    if name in CUSTOM:
        require((annual[0][1] > 1 if name == "family" else annual[0][1] == 1),
                f"{name}: wrong founder family")


def alive(row, year):
    return row["extinct"] < 0 or row["extinct"] > row["annual"][year][0]


def start_summary(records):
    """All runs count toward survival. Finances describe surviving houses only."""
    result = {}
    ready_survived = 0
    for name in READY + CUSTOM:
        houses = [records[(name, seed)]["house"] for seed in SEEDS]
        timeline = []
        for year in range(START_YEARS + 1):
            survivors = [h["annual"][year] for h in houses if alive(h, year)]
            timeline.append({"year": 1703 + year, "survived": len(survivors),
                             "population_all": sum(s[1] for s in survivors),
                             "honor": distribution([s[2] for s in survivors]),
                             "treasury_kop": distribution([s[3] for s in survivors])})
        first = [h["first_wedding"] for h in houses if h["first_wedding"] >= 0]
        result[name] = {"annual": timeline, "first_wedding_days": distribution(first),
                        "no_wedding": len(houses) - len(first),
                        "ten_year_target": 100 * timeline[10]["survived"] >= MIN_TEN_YEAR_PERCENT * len(houses)}
        if name in READY:
            ready_survived += timeline[20]["survived"]
    denominator = len(READY) * len(SEEDS)
    for name in CUSTOM:
        difference = ready_survived - len(READY) * result[name]["annual"][20]["survived"]
        result[name]["gap_pp"] = 100 * difference / denominator
        result[name]["within_tolerance"] = 100 * difference <= TOLERANCE_PP * denominator
    return {"runs": len(records), "ready_pct_1723": 100 * ready_survived / denominator,
            "tolerance_pp": TOLERANCE_PP, "starts": result}


def summarize(records, variants, years):
    expected = {(name, seed) for name in variants for seed in SEEDS}
    require(set(records) == expected, "campaign matrix is incomplete")
    for (name, seed), row in records.items():
        validate(row, seed, years)
        if name != "observer":
            validate_house(row, name, years)
    require(len({(r["content"], r["days"]) for r in records.values()}) == 1,
            "inconsistent calendar or content across runs")
    if set(variants) == set(READY + CUSTOM):
        return start_summary(records)
    require(variants == CRISIS, "unknown campaign suite")
    return crisis_summary(records.values())


def write_json(path, value):
    out = path.with_suffix(".partial")
    out.write_text(json.dumps(value, ensure_ascii=False, indent=2, allow_nan=False) + "\n", encoding="utf-8")
    out.replace(path)


def observe(executable, directory, name, extra, seed, years):
    target = directory / f"{name}-{seed:03d}.json"
    if target.exists():
        row = json.loads(target.read_text(encoding="utf-8"))
    else:
        require(executable is not None, f"missing {target.name}")
        # A failed or interrupted launch must be reviewed, never retried as another observation.
        marker = target.with_suffix(".started")
        marker.touch(exist_ok=False)
        command = [str(executable), "--scenario", "m1", "--seed", str(seed),
                   "--campaign-years", str(years), *extra]
        run = subprocess.run(command, capture_output=True, encoding="utf-8", errors="replace", check=False)
        if run.returncode:
            raise ValueError(f"{target.name}: simcli exit {run.returncode}: {(run.stderr or run.stdout)[-1200:]}")
        row = record(run.stdout, "campaign_stats")
        validate(row, seed, years)
        if name != "observer":
            row["house"] = record(run.stdout, "campaign_house")
            validate_house(row, name, years)
        write_json(target, row)
        marker.unlink()
    return row


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--simcli", type=Path, help="Omit to summarize previously recorded campaigns only")
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--jobs", default=1, type=int)
    parser.add_argument("--suite", choices=["crisis", "starts"], default="crisis")
    args = parser.parse_args(argv)
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    path = args.output
    variants, years = ((CRISIS, CRISIS_YEARS) if args.suite == "crisis"
                       else (start_variants(path, False), START_YEARS))
    try:
        if args.simcli is not None:
            args.simcli = args.simcli.resolve(strict=True)
            path.mkdir(parents=True, exist_ok=True)
            identity = {"build": hashlib.sha256(args.simcli.read_bytes()).hexdigest(),
                        "years": years, "variants": list(variants), "seeds": list(SEEDS)}
            manifest = path / "manifest.json"
            if manifest.exists():
                require(json.loads(manifest.read_text(encoding="utf-8")) == identity,
                        "output belongs to a different campaign sample")
            else:
                require(not any(path.iterdir()), "use an empty directory for a new sample")
                write_json(manifest, identity)

        if args.suite == "starts" and args.simcli is not None:
            variants = start_variants(path, True)

        def collect(key):
            name, seed = key
            return key, observe(args.simcli, path, name, variants[name], seed, years)

        keys = [(name, seed) for seed in SEEDS for name in variants]
        records = {}
        with ThreadPoolExecutor(max_workers=args.jobs) as pool:
            # Bound in-flight work. A rejected launch cannot fan out to the other 99 seeds.
            for index in range(0, len(keys), args.jobs):
                records.update(pool.map(collect, keys[index:index + args.jobs]))
        result = summarize(records, variants, years)
        result["content"] = next(iter(records.values()))["content"]
        write_json(path / "summary.json", result)
        print(json.dumps({k: v for k, v in result.items() if k != "starts"}, ensure_ascii=False, indent=2))
    except (OSError, ValueError, TypeError) as error:
        print(f"campaign_acceptance: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
