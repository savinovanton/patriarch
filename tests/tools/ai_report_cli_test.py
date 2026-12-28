"""Read an existing decision journal through simcli without advancing its saved snapshot."""

from pathlib import Path
import re
import subprocess
import sys
import tempfile


exe = sys.argv[1]
CSV_HEADER = (
    "date,house,seq,goal,goal_key,outcome,outcome_name,reason,reason_key,command,"
    "command_name,object,utility,top1_code,top1_value,top2_code,top2_value,top3_code,"
    "top3_value,ap,wu\n"
)


def run(*args, exit_code=0):
    result = subprocess.run(
        [exe, *map(str, args)],
        capture_output=True,
        encoding="utf-8",
        errors="replace",
        timeout=30,
    )
    assert result.returncode == exit_code, (args, result.returncode, result.stdout, result.stderr)
    return result.stdout


def summary_date(output):
    match = re.search(r"^date\s+(\d{4}-\d{2}-\d{2}) \(Julian\)", output, re.MULTILINE)
    assert match, output
    return match.group(1)


with tempfile.TemporaryDirectory(prefix="patriarch-ai-report-") as directory:
    root = Path(directory)
    saved = root / "snapshot.psv"
    report = root / "journal.csv"
    initial = run("--scenario", "demo", "--days", 1, "--save", saved)
    original = saved.read_bytes()
    assert original
    load = ("--scenario", "demo", "--load", saved)

    # No agents: text is empty, while stdout CSV contains exactly its header and no run summary.
    assert run(*load, "--ai-explain") == ""
    assert run(*load, "--ai-explain", 0) == ""
    assert run(*load, "--ai-log") == CSV_HEADER
    assert run(*load, "--ai-log", "-") == CSV_HEADER

    # A file report leaves the ordinary summary available. Omitted --days must not advance the save.
    restored = run(*load, "--ai-log", report)
    assert summary_date(restored) == summary_date(initial), (initial, restored)
    assert report.read_text(encoding="utf-8") == CSV_HEADER

    # The explicit house form, combined reports and Julian leap dates share the same read-only path.
    assert run(*load, "--ai-explain", "--house", 0, "--ai-log", report,
               "--from", "1700-02-29", "--to", summary_date(initial)) == ""
    assert report.read_text(encoding="utf-8") == CSV_HEADER

    # Rejected path collisions must preserve a pre-existing save, including the --save destination.
    for args in [
        ("--ai-log", saved),
        ("--ai-log", "--telemetry-json", saved),
        ("--ai-explain", "--telemetry-csv", saved),
        ("--ai-explain", "--save", saved),
        ("--ai-log", report, "--telemetry-json", report),
        ("--ai-log", "--telemetry-json", report, "--telemetry-csv", report),
    ]:
        run(*load, *args, exit_code=1)
        assert saved.read_bytes() == original
        assert report.read_text(encoding="utf-8") == CSV_HEADER
    run("--scenario", "demo", "--days", 1, "--save", saved, "--ai-log", saved, exit_code=1)
    assert saved.read_bytes() == original

    bad_args = [
        ("--ai-explain", 999999),                         # house outside the world
        ("--ai-explain", "not-a-number"),
        ("--ai-explain", "--house", -1),
        ("--ai-explain", "--house", "4294967296"),       # uint32 overflow
        ("--ai-explain", "--from", "1703-02-29"),        # not a Julian leap year
        ("--ai-explain", "--to", "1703.01.01"),          # wrong date syntax
        ("--ai-explain", "--from", "1703-01-02", "--to", "1703-01-01"),
        ("--from", "1703-01-01"),                        # filters require a report
        ("--house", 0),
        ("--ai-explain", "--ai-log"),                    # two reports in stdout
        ("--ai-explain", "--hash-only"),
        ("--ai-log", "--hash-only"),
    ]
    for args in bad_args:
        run(*load, "--days", 0, *args, exit_code=1)

    assert saved.read_bytes() == original
