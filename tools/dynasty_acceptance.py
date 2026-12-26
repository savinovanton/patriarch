"""Run the E7-T19 century acceptance sample and pool integer observations.

No seed is discarded after a failed subprocess or malformed measurement. Range gates
apply to pooled numerators/denominators; per-seed ratios describe sampling variation.
Life at birth uses the 80-year restricted mean, explicitly excluding the unobserved
80+ tail. Fertility completes at death or age 46 for ever-married women.
The plateau convention is an implementation assumption: the final two disjoint
decade means differ by at most 20%. The 5,000-person ceiling is checked per seed;
extinction independently rejects demographic collapse (20% hard limit, 15% context).
"""

import argparse
from concurrent.futures import ThreadPoolExecutor
from fractions import Fraction
import json
from pathlib import Path
import re
import subprocess
import sys


DEFAULT_SEEDS = tuple(range(1, 11))
CALIBRATION_DIR = Path(__file__).resolve().parents[1] / "data" / "balance"
CENTURY_DAYS = 36525
HORIZON_DAYS = 29220
YEAR_DAYS = Fraction(36525, 100)
MAX_LIVING = 5000
PLATEAU_TOLERANCE = Fraction(1, 5)


def integer(row, name):
    value = row.get(name, "")
    if not re.fullmatch(r"[0-9]+", value):
        raise ValueError(f"missing or invalid {name}")
    return int(value)


def ratio(numerator, denominator, scale=1):
    return Fraction(numerator, denominator) * scale if denominator else None


def parse_statistics(text):
    """Consume simcli's existing key=value records without rounding raw counts."""
    rows = {}
    population = []
    for line in text.splitlines():
        tokens = line.split()
        if not tokens or not tokens[0].startswith("dynasty_"):
            continue
        kind = tokens[0]
        if kind == "dynasty_statistics_note":
            continue
        fields = {}
        for token in tokens[1:]:
            if "=" not in token:
                raise ValueError(f"invalid {kind} field")
            key, value = token.split("=", 1)
            if key in fields:
                raise ValueError(f"duplicate {kind}.{key}")
            fields[key] = value
        if kind == "dynasty_population":
            population.append(fields)
        elif kind in rows:
            raise ValueError(f"duplicate {kind} record")
        else:
            rows[kind] = fields
    required = ("dynasty_statistics", "dynasty_births", "dynasty_early_cohort",
                "dynasty_fertility", "dynasty_extinction")
    if any(name not in rows for name in required):
        raise ValueError("missing dynasty statistics record")
    stats, births, early, fertility, extinction = (rows[name] for name in required)
    start = stats.get("start", "")
    end = stats.get("end", "")
    if (not re.fullmatch(r"[0-9]{4}-01-01", start)
            or not re.fullmatch(r"[0-9]{4}-01-01", end)
            or int(end[:4]) - int(start[:4]) != 100
            or integer(stats, "days") != CENTURY_DAYS
            or stats.get("calendar") != "Julian"):
        raise ValueError("acceptance requires exactly 100 Julian years from January 1")
    expected_dates = [f"{year:04}-01-01" for year in range(int(start[:4]), int(end[:4]) + 1)]
    if [row.get("date") for row in population] != expected_dates:
        raise ValueError("population series must contain each annual endpoint exactly once")
    living = [integer(row, "living") for row in population]
    for row in population:
        if integer(row, "extinct") > integer(row, "houses"):
            raise ValueError("extinct houses exceed houses")
    if not living[0]:
        raise ValueError("empty initial population")
    if births.get("interval") != f"({start},{end}]":
        raise ValueError("birth interval does not match century")
    early_end = f"{int(start[:4]) + 20:04}-01-01"
    if (early.get("birth_interval") != f"({start},{early_end}]"
            or integer(early, "minimum_followup_days") != HORIZON_DAYS
            or integer(early, "followup_horizon_days") != HORIZON_DAYS):
        raise ValueError("early birth cohort requires an 80-year observation horizon")
    if fertility.get("cohort") != "early_births" or fertility.get("completion") != "death_or_age_46":
        raise ValueError("early-birth fertility must complete at death or age 46")
    counts = {
        "live_births": integer(births, "live_births"),
        "boys": integer(births, "boys"),
        "cohort_births": integer(early, "births"),
        "cohort_deceased": integer(early, "deceased"),
        "cohort_living_censored": integer(early, "living_censored"),
        "observed_lifespan_days": integer(early, "lifespan_days"),
        "restricted_lifespan_days": integer(early, "restricted_lifespan_days"),
        "completed_ever_married_women": integer(fertility, "completed_ever_married_women"),
        "completed_liveborn_children": integer(fertility, "completed_liveborn_children"),
        "ever_married_deceased_women": integer(fertility, "ever_married_deceased_women"),
        "liveborn_children_of_deceased_women": integer(fertility, "liveborn_children"),
        "ever_married_living_incomplete": integer(fertility, "ever_married_living_incomplete"),
        "children_of_incomplete_women": integer(fertility, "children_of_incomplete_women"),
        "initially_nonempty_houses": integer(extinction, "initially_nonempty_houses"),
        "extinct": integer(extinction, "extinct"),
        "initially_twelve_houses": integer(extinction, "initially_twelve_houses"),
        "extinct_twelve": integer(extinction, "extinct_twelve"),
        "initial_total_houses": integer(population[0], "houses"),
        "initial_extinct_houses": integer(population[0], "extinct"),
        "final_total_houses": integer(population[-1], "houses"),
        "final_extinct_houses": integer(population[-1], "extinct"),
    }
    completed_living_women = counts["completed_ever_married_women"] - counts["ever_married_deceased_women"]
    children_of_completed_living_women = (
        counts["completed_liveborn_children"] - counts["liveborn_children_of_deceased_women"]
    )
    if (counts["boys"] > counts["live_births"]
            or counts["cohort_births"] > counts["live_births"]
            or counts["cohort_deceased"] + counts["cohort_living_censored"] != counts["cohort_births"]
            or counts["restricted_lifespan_days"] > counts["cohort_births"] * HORIZON_DAYS
            or counts["restricted_lifespan_days"] < counts["cohort_living_censored"] * HORIZON_DAYS
            or counts["observed_lifespan_days"] > counts["cohort_deceased"] * CENTURY_DAYS
            or counts["restricted_lifespan_days"] > (counts["observed_lifespan_days"]
                                                      + counts["cohort_living_censored"] * HORIZON_DAYS)
            or counts["ever_married_living_incomplete"]
            or counts["children_of_incomplete_women"]
            or counts["ever_married_deceased_women"] > counts["cohort_deceased"]
            or not 0 <= completed_living_women <= counts["cohort_living_censored"]
            or children_of_completed_living_women < 0
            or (not completed_living_women and children_of_completed_living_women)
            or (not counts["ever_married_deceased_women"] and counts["liveborn_children_of_deceased_women"])
            or counts["extinct"] > counts["initially_nonempty_houses"]
            or counts["extinct_twelve"] > counts["initially_twelve_houses"]
            or counts["initially_twelve_houses"] > counts["initially_nonempty_houses"]
            or counts["extinct_twelve"] > counts["extinct"]
            or counts["initially_nonempty_houses"] > counts["initial_total_houses"]
            or counts["extinct"] > counts["final_extinct_houses"]):
        raise ValueError("inconsistent demographic numerators/denominators")
    return {"counts": counts, "population": living, "start": start, "end": end}


def measurements(counts, population):
    earlier = Fraction(sum(population[-20:-10]), 10)
    later = Fraction(sum(population[-10:]), 10)
    return {
        "restricted_life_at_birth_years": ratio(counts["restricted_lifespan_days"],
                                               counts["cohort_births"], 1 / YEAR_DAYS),
        "observed_death_mean_years": ratio(counts["observed_lifespan_days"],
                                           counts["cohort_deceased"], 1 / YEAR_DAYS),
        "completed_children_per_married_woman": ratio(counts["completed_liveborn_children"],
                                                     counts["completed_ever_married_women"]),
        "boys_percent": ratio(counts["boys"], counts["live_births"], 100),
        "extinct_initially_twelve_percent": ratio(counts["extinct_twelve"],
                                                  counts["initially_twelve_houses"], 100),
        "extinct_initially_nonempty_percent": ratio(counts["extinct"],
                                                    counts["initially_nonempty_houses"], 100),
        "initial_living": population[0],
        "final_living": population[-1],
        "final_to_initial_living_ratio": ratio(population[-1], population[0]),
        "maximum_living": max(population),
        "penultimate_decade_mean_living": earlier,
        "final_decade_mean_living": later,
        "plateau_relative_change": ratio(later - earlier, earlier),
    }


def report_metrics(metrics):
    return {name: float(value) if isinstance(value, Fraction) else value for name, value in metrics.items()}


def aggregate(records):
    if len(records) < 10 or len({record["seed"] for record in records}) != len(records):
        raise ValueError("acceptance requires at least 10 distinct fixed seeds")
    if len({(record["start"], record["end"]) for record in records}) != 1:
        raise ValueError("seed observation intervals differ")
    counts = {key: sum(record["counts"][key] for record in records) for key in records[0]["counts"]}
    population = [sum(record["population"][index] for record in records) for index in range(101)]
    pooled = measurements(counts, population)
    ranges = {
        "restricted_life_at_birth_years": (38, 48),
        "completed_children_per_married_woman": (5, 8),
        "boys_percent": (51, 52),
        "extinct_initially_twelve_percent": (0, 20),
    }
    checks = {name: pooled[name] is not None and low <= pooled[name] <= high
              for name, (low, high) in ranges.items()}
    checks["population_plateau"] = (pooled["plateau_relative_change"] is not None
                                    and pooled["final_decade_mean_living"] > 0
                                    and abs(pooled["plateau_relative_change"]) <= PLATEAU_TOLERANCE)
    checks["population_ceiling_each_seed"] = all(max(record["population"]) <= MAX_LIVING
                                                 for record in records)
    for record in records:
        record["metrics"] = report_metrics(measurements(record["counts"], record["population"]))
    return {
        "schema": 1,
        "passed": all(checks.values()),
        "checks": checks,
        "assumptions": {
            "gates": "pooled integer numerators/denominators; per-seed ratios are descriptive",
            "lifespan": "80-year restricted mean at birth; unobserved 80+ tail excluded",
            "followup_horizon_days": HORIZON_DAYS,
            "fertility": "early-born ever-married women completed at death or age 46",
            "extinction_hard_upper_percent": 20,
            "extinction_owner_context_percent": 15,
            "plateau": "last two disjoint 10-year means, inclusive annual endpoints; implementation assumption",
            "plateau_max_relative_change": float(PLATEAU_TOLERANCE),
            "population_ceiling_per_seed": MAX_LIVING,
        },
        "seeds": records,
        "pooled": {"counts": counts, "metrics": report_metrics(pooled), "population": population},
    }


def run_seed(executable, seed, timeout):
    command = [str(executable), "--scenario", "dynasty", "--dynasty-stats",
               "--dynasty-calibration", str(CALIBRATION_DIR),
               "--seed", str(seed), "--days", str(CENTURY_DAYS)]
    try:
        result = subprocess.run(command, capture_output=True, encoding="utf-8",
                                errors="replace", timeout=timeout, check=False)
    except (OSError, subprocess.TimeoutExpired) as error:
        raise ValueError(f"seed {seed}: simcli failed: {error}") from error
    if result.returncode:
        detail = (result.stderr or result.stdout)[-2000:].strip()
        raise ValueError(f"seed {seed}: simcli exited {result.returncode}: {detail}")
    settings = "dynasty_settings matchmaking=monthly succession=enabled"
    if settings not in result.stdout.splitlines():
        raise ValueError(f"seed {seed}: simcli output is missing required settings line '{settings}'")
    try:
        record = parse_statistics(result.stdout)
    except ValueError as error:
        raise ValueError(f"seed {seed}: {error}") from error
    return {"seed": seed, **record}


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--simcli", required=True, type=Path)
    parser.add_argument("--seeds", nargs="+", type=int, default=DEFAULT_SEEDS)
    parser.add_argument("--timeout", type=int, default=300, help="per-seed timeout in seconds")
    parser.add_argument("--jobs", type=int, default=1, help="maximum concurrent simcli processes")
    parser.add_argument("--output", type=Path, help="write JSON report; otherwise print it")
    args = parser.parse_args(argv)
    if (len(args.seeds) < 10 or len(set(args.seeds)) != len(args.seeds)
            or any(seed < 0 or seed > 2**64 - 1 for seed in args.seeds)
            or args.timeout <= 0 or args.jobs <= 0):
        parser.error("need >=10 distinct uint64 seeds, a positive timeout and at least one job")
    records = []
    errors = []
    with ThreadPoolExecutor(max_workers=min(args.jobs, len(args.seeds))) as workers:
        results = [workers.submit(run_seed, args.simcli, seed, args.timeout) for seed in args.seeds]
        for seed, result in zip(args.seeds, results):
            try:
                records.append(result.result())
                print(f"dynasty acceptance seed {seed} completed", file=sys.stderr, flush=True)
            except ValueError as error:
                errors.append(str(error))
                print(str(error), file=sys.stderr, flush=True)
    if not errors:
        try:
            report = aggregate(records)
        except ValueError as error:
            errors.append(str(error))
    if errors:
        report = {
            "schema": 1, "passed": False, "errors": errors, "seeds": records,
            "note": "failed seeds are not discarded; pooled acceptance unavailable",
        }
    output = json.dumps(report, ensure_ascii=False, indent=2, allow_nan=False) + "\n"
    if args.output:
        args.output.write_text(output, encoding="utf-8")
    else:
        print(output, end="")
    return 0 if report["passed"] else 1


if __name__ == "__main__":
    sys.exit(main())
