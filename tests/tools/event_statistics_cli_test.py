"""Prove complete history, fail-closed overflow, and real GameSetup queue pacing through simcli."""

from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile


exe, data = sys.argv[1:]


def run(root, *args, exit_code=0):
    result = subprocess.run(
        [exe, "events", "run", "--data", str(root), "--years", "1", "--seed", "7", *args],
        capture_output=True,
        encoding="utf-8",
        errors="replace",
        timeout=120,
    )
    assert result.returncode == exit_code, (args, result.returncode, result.stdout, result.stderr)
    return result


def event(name, scope, trigger="", options=0, extra=""):
    opts = "".join(f'option "opt{i}" {{ neutral = yes }}\n' for i in range(options))
    config = f"on = {trigger}" if trigger else ""
    kind = "personal" if options else "hidden"
    return f'event "{name}" {{ scope = {scope}\n type = {kind}\n category = general\n {config}\n {extra}\n {opts}}}\n'


def fixture(root, rules, keys):
    folder = root / "events"
    folder.mkdir(exist_ok=True)
    (folder / "test_statistics.pd").write_text("format_version = 1\n" + rules, encoding="utf-8")
    loc = ["format_version = 1\n"]
    for key, options in keys:
        loc.extend(f'evt.{key}.{part} = "Test"\n' for part in ("title", "desc"))
        loc.extend(f'evt.{key}.opt.opt{i} = "Test"\n' for i in range(options))
    (root / "loc" / "ru" / "test_statistics.pd").write_text("".join(loc), encoding="utf-8")


def by_name(report, name):
    return next(row for row in report.splitlines() if row.startswith(f"| {name} |"))


with tempfile.TemporaryDirectory(prefix="patriarch-events-statistics-") as directory:
    root = Path(directory) / "data"
    shutil.copytree(data, root)

    early = event("stat.early", "realm", "on_game_start")
    later = event("stat.daily1", "realm", "daily_pulse", extra="window = { from = 1703.01.03 to = 1704.01.01 }")
    later += event("stat.daily2", "realm", "daily_pulse", extra="window = { from = 1703.01.03 to = 1704.01.01 }")
    fixture(root, 'event_settings "main" { fire_cap_per_pulse = 2 }\n' + early + later + event("stat.dead", "realm"),
            [("stat.early", 0), ("stat.daily1", 0), ("stat.daily2", 0), ("stat.dead", 0)])
    report = run(root, "--ai-only", "--samples", "2").stdout
    assert report == run(root, "--ai-only", "--samples", "2").stdout
    assert "| stat.early | 2 | 100.00 | 100.00 | 100.00 |" in report, report
    assert by_name(report, "stat.dead").endswith("| dead in sample |"), report
    frequent = [by_name(report, name) for name in ("stat.daily1", "stat.daily2")]
    assert sum(int(row.split("|")[2]) for row in frequent) > 1024, report
    assert all(row.endswith("| spam |") for row in frequent), report

    fixture(
        root,
        'event_settings "main" { fire_cap_per_pulse = 2 }\n'
        + event("stat.modal", "dynasty", "monthly_pulse", options=2, extra="urgency = critical")
        + event("stat.notice", "dynasty", "monthly_pulse", options=2, extra="display = notification"),
        [("stat.modal", 2), ("stat.notice", 2)],
    )
    roster = root / "scenarios" / "stat_roster"
    roster.mkdir()
    (roster / "scenario.pd").write_text(
        """format_version = 1
scenario "stat_roster" {
    name_key = "scen.stat_roster.name"
    desc_key = "scen.stat_roster.desc"
    start_date = 1703.01.01
    crown = dynasty:naryshkin
    emperor = person:naryshkin.petr
    playable = [ dynasty:golitsyn ]
    custom_house = no
    foundable_provinces = []
    goal_presets = [ goal:survive ]
    default_goal = goal:survive
    scored = [ dynasty:golitsyn ]
    includes = [ "houses.pd" "goals.pd" "holdings.pd" "trade_nodes.pd" ]
}
""",
        encoding="utf-8",
    )
    shutil.copyfile(root / "scenarios" / "m1_demo" / "goals.pd", roster / "goals.pd")
    economy = root / "scenarios" / "m1"
    holdings = (economy / "holdings.pd").read_text(encoding="utf-8")
    (roster / "holdings.pd").write_text(
        re.sub(r"owner_kind = dynasty owner = dynasty:[a-z]+", "owner_kind = crown", holdings),
        encoding="utf-8",
    )
    shutil.copyfile(economy / "trade_nodes.pd", roster / "trade_nodes.pd")
    (roster / "houses.pd").write_text(
        """format_version = 1
house "naryshkin" {
    dynasty = dynasty:naryshkin
    people { p "petr" { born = 1672.05.30 name = name:petr father_name = name:ivan head = yes } }
}
house "golitsyn" {
    dynasty = dynasty:golitsyn
    people { p "head" { born = 1680.01.01 name = name:ivan father_name = name:vasily head = yes } }
}
""",
        encoding="utf-8",
    )
    player = run(root, "--roster", "stat_roster", "--player-house", "golitsyn").stdout
    assert "| 7 | 365 | 12 | 12 | 12 | 1.00 | below target |" in player, player
    assert sum(row.startswith("| 7 | 170") for row in player.splitlines()) == 12, player
    assert "no living playable house" in run(
        root, "--roster", "stat_roster", "--player-house", "missing", exit_code=1
    ).stderr
    assert "needs --roster" in run(root, "--player-house", "golitsyn", exit_code=1).stderr
    assert "exactly one" in run(root, "--ai-only", "--player-house", "golitsyn", exit_code=1).stderr

    keys = [(f"stat.burst{i:03}", 0) for i in range(520)]
    fixture(root, "".join(event(name, "realm", "on_game_start") for name, _ in keys), keys)
    gap = run(root, "--ai-only", exit_code=1)
    assert "statistics would be incomplete" in gap.stderr, gap.stderr
    assert not gap.stdout, gap.stdout
