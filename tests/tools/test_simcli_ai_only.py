"""Reject invalid AI-only arguments, then run exactly one two-year campaign smoke."""

import json
import subprocess
import sys


def run(exe, args, exit_code):
    result = subprocess.run(
        [exe, *map(str, args)],
        capture_output=True,
        timeout=120,
    )
    assert result.returncode == exit_code, (args, result.returncode, result.stdout, result.stderr)
    return result


# Every command in this table must fail during parsing, before a campaign starts.
invalid = [
    ("--scenario", "demo"),
    ("--scenario", "dynasty"),
    ("--scenario", "m1_demo"),
    ("--ai-explain", "-1"),
    ("--ai-explain", "4294967295"),
    ("--ai-explain", "--ai-explain"),
    ("--ai-explain", "--from", "not-a-date"),
    ("--ai-explain", "--from", "1704-01-02", "--to", "1704-01-01"),
    ("--from", "1703-01-01"),
    ("--years", "0"),
    ("--years", "-1"),
    ("--years", "2733"),
    ("--years", "2x"),
    ("--years", "18446744073709551616"),
    ("--seeds", "0"),
    ("--seeds", "-1"),
    ("--seeds", "2147483648"),
    ("--seed", "-1"),
    ("--seed", "+1"),
    ("--seed", "18446744073709551616"),
    ("--seed", "18446744073709551615", "--seeds", "2"),
    ("--difficulty", "0"),
    ("--difficulty", "4"),
    ("--difficulty", "1.5"),
    ("--archetypes", "random"),
    ("--format", "xml"),
    ("--player", "sheremetev"),
    ("--house", "sheremetev"),
    ("--house-autopilot", "--player", "a", "--house", "b"),
    ("--scenario", "m1", "--scenario", "demo"),
    ("--years", "1", "--years", "2"),
    ("--seeds", "1", "--seeds", "2"),
    ("--seed", "1", "--seed", "2"),
    ("--difficulty", "1", "--difficulty", "2"),
    ("--format", "json", "--format", "csv"),
    ("--data", "a", "--data", "b"),
    ("--map", "a", "--map", "b"),
    ("--baseline", "a", "--baseline", "b"),
    ("--data", ""),
    ("--map", ""),
    ("--baseline", ""),
]
for option in ("--scenario", "--years", "--seeds", "--seed", "--difficulty", "--archetypes",
               "--format", "--data", "--map", "--player", "--baseline"):
    invalid.extend([(option,), (option, "--check-limits")])
for option in ("--days", "--campaign-years", "--speed", "--save", "--load", "--record", "--replay",
               "--found", "--goal", "--secondary", "--ai-difficulty", "--ai-log", "--from", "--to",
               "--dynasties", "--provinces", "--characters", "--telemetry-json", "--telemetry-csv"):
    invalid.append((option, "1"))
for option in ("--verify-determinism", "--verify-save-resume", "--dynasty-stats", "--telemetry",
               "--print-state-schema", "--quiet", "--hash-only", "--unknown"):
    invalid.append((option,))


def main():
    exe = sys.argv[1]
    data_args = ["--data", sys.argv[2]] if len(sys.argv) > 2 else []

    for args in invalid:
        rejected = run(exe, ["--ai-only", *args], 1)
        assert not rejected.stdout, (args, rejected.stdout)
        assert rejected.stderr.startswith(b"simcli: "), (args, rejected.stderr)

    # One valid invocation only; inspect the campaign output without another simulation.
    result = run(exe, ["--scenario", "m1", "--ai-only", "--seeds", "1", "--years", "2", "--ai-explain", *data_args], 0)
    assert b"ai decisions seed=1" in result.stderr, result.stderr
    assert b"global passes=" in result.stderr and b" reason=" in result.stderr, result.stderr
    report = json.loads(result.stdout)
    assert report["seeds"] == 1, report
    assert report["years"] == 2, report
    assert len(report["worlds"]) == 1, report
    assert report["worlds"][0]["commands"] > 0, report
    houses = report["worlds"][0]["houses"]
    assert len(houses) == 6, houses
    assert sum(house["scored"] for house in houses) == 6, houses
    assert sum(house["balance_cohort"] for house in houses) == 4, houses
    additional = [house for house in houses if not house["balance_cohort"]]
    assert len(additional) == 2, houses
    assert report["settings"]["balance_scope"] == "initially_landed_scored_houses", report
    assert report["settings"]["invariant_scope"] == "all_managed_houses", report
    assert report["aggregate"]["managed_houses"] == 6, report
    assert report["aggregate"]["calibration_houses"] == 4, report
    assert report["aggregate"]["additional_houses"] == 2, report
    assert report["aggregate"]["additional_commands"] == sum(house["commands"] for house in additional), report
    assert report["aggregate"]["additional_stalls"] == sum(house["stalled"] for house in additional), report
    assert report["aggregate"]["additional_longest_idle_days"] == max(
        house["longest_idle_days"] for house in additional
    ), report
    assert any(house["estate_slots_first_year"] > 0 for house in houses), houses
    assert any(house["estate_slots_last_year"] > 0 for house in houses), houses
    for house in houses:
        assert house["stalled"] >= 0 and house["longest_idle_days"] >= 0, house
        assert house["debt_peak_kop"] >= max(house["debt_start_kop"], house["debt_end_kop"]), house
        assert 0 <= house["riots_above_start_tax"] <= house["riots"], house
        assert 0 <= house["tax_days_above_start"] <= report["worlds"][0]["days"], house


if __name__ == "__main__":
    main()
