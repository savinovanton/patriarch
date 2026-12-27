"""Check M1 observer goldens, campaign startup, replay, saves and content validation through simcli."""
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

from provenance_cli_test import H, W, write_stage1


exe, mapgen, data, start_hash, run_hash = sys.argv[1:]
seed = 7
run_days = 45
save_days = 17


def run(*args, data_dir=data, exit_code=0):
    command = [exe, "--scenario", "m1", "--data", str(data_dir), "--hash-only", *map(str, args)]
    result = subprocess.run(command, encoding="utf-8", errors="replace", capture_output=True, timeout=120)
    assert result.returncode == exit_code, (args, result.returncode, result.stdout, result.stderr)
    return result


def expect_hash(expected, *args):
    actual = run(*args).stdout.strip()
    assert actual == expected, (args, expected, actual)


def write_keyed_map(directory):
    stage1 = directory / "stage1"
    write_stage1(stage1)
    definitions = (Path(data) / "provinces" / "m1.pd").read_text(encoding="utf-8")
    keys = [key.replace("_", "-") for key in re.findall(r'^province "([^"]+)"', definitions, re.M)]
    assert len(keys) == 324
    # Scramble PMD IDs and add a region outside the scenario: ordinal binding cannot pass.
    keys = ["test-background", *reversed(keys)]
    points = [(x, y) for y in range(H) for x in range(8, W) if not (30 <= x <= 33 and 10 <= y <= 12)]
    (stage1 / "zones.u16").write_bytes(b"\x01\x00" * (W * H))
    zones = {
        "format": "patriarch-geo-zones", "format_version": 1, "projection_id": "lcc",
        "width": W, "height": H, "raster": {"path": "zones.u16", "type": "uint16le"},
        "zones": [{"id": 1, "key": "test", "color_rgb": 0xDDEEFF}],
        "seeds": [{"key": key, "zone": 1, "x": x, "y": y} for key, (x, y) in zip(keys, points)],
    }
    zones_path = stage1 / "zones.json"
    zones_path.write_text(json.dumps(zones), encoding="utf-8")
    output = directory / "keyed"
    subprocess.run(
        [mapgen, "--import", str(stage1), str(output), "--zones", str(zones_path), "--threads", "1"],
        check=True, capture_output=True, timeout=120,
    )
    return output


def expect_stale_content(data_dir, save, replay):
    stale_save = run("--load", save, "--days", 0, data_dir=data_dir, exit_code=4)
    assert "content hash" in stale_save.stderr, stale_save.stderr
    stale_replay = run("--replay", replay, data_dir=data_dir, exit_code=1)
    assert "different scenario or M1 content" in stale_replay.stderr, stale_replay.stderr


with tempfile.TemporaryDirectory(prefix="patriarch-m1-") as directory:
    root = Path(directory)
    replay = root / "m1.prp"
    save = root / "m1.psv"
    map_file = root / "m1.pmd"

    expect_hash(start_hash, "--seed", seed, "--days", 0)

    campaign_save = root / "campaign.psv"
    campaign_replay = root / "campaign.prp"
    goals = ("--goal", "survive", "--secondary", "office")
    opening_hash = run("--seed", seed, "--player", "golitsyn", *goals, "--days", 0,
                       "--save", campaign_save).stdout.strip()
    assert opening_hash != start_hash, opening_hash
    primary_only = run("--seed", seed, "--player", "golitsyn", "--goal", "survive", "--days", 0)
    assert primary_only.stdout.strip() != opening_hash, primary_only.stdout
    continued_hash = run("--seed", seed, "--load", campaign_save, "--days", 1).stdout.strip()
    expect_hash(continued_hash, "--seed", seed, "--house", "golitsyn", *goals, "--days", 1,
                "--record", campaign_replay, "--checkpoint", 1)
    expect_hash(continued_hash, "--replay", campaign_replay)
    unplayable = run("--player", "romanov", "--days", 0, exit_code=1)
    assert "playable" in unplayable.stderr, unplayable.stderr

    subprocess.run(
        [mapgen, "--out", str(map_file), "--width", "512", "--height", "256",
         "--seed", "7", "--provinces", "324", "--threads", "1"],
        check=True, capture_output=True, timeout=120,
    )
    expect_hash(start_hash, "--map", map_file, "--seed", seed, "--days", 0)
    keyed = write_keyed_map(root)
    expect_hash(opening_hash, "--map", keyed / "physical.pmd", "--seed", seed,
                "--player", "golitsyn", *goals, "--days", 0)
    expect_hash(start_hash, "--map", keyed / "physical.pmd", "--seed", seed, "--days", 0)
    unkeyed = root / "procedural-pmd2"
    subprocess.run([mapgen, "--migrate", str(map_file), str(unkeyed)], check=True,
                   capture_output=True, timeout=120)
    invalid_keys = run("--map", unkeyed / "provinces.pmd", "--days", 0, exit_code=1)
    assert "has no map province" in invalid_keys.stderr, invalid_keys.stderr
    expect_hash(run_hash, "--map", keyed / "provinces.pmd", "--seed", seed, "--days", run_days,
                "--record", replay)
    expect_hash(run_hash, "--map", keyed / "physical.pmd", "--replay", replay)
    expect_hash(run_hash, "--seed", seed, "--days", run_days, "--verify-determinism", "--quiet")
    saved_hash = run("--seed", seed, "--days", save_days, "--save", save).stdout.strip()
    expect_hash(run_hash, "--map", keyed / "provinces.pmd", "--load", save, "--days", run_days - save_days)
    (keyed / "physical.pmd").rename(keyed / "physical.pmd.hidden")
    missing_pair = run("--map", keyed / "provinces.pmd", "--days", 0, exit_code=1)
    assert "physical.pmd next to the file" in missing_pair.stderr, missing_pair.stderr
    demo_load = [exe, "--load", str(save), "--hash-only"]
    inspect = subprocess.run(
        [*demo_load, "--days", "0", "--speed", "5"],
        encoding="utf-8", errors="replace", capture_output=True, timeout=120,
    )
    assert inspect.returncode == 0 and inspect.stdout.strip() == saved_hash, inspect
    wrong_scenario = subprocess.run(
        [*demo_load, "--days", "1"], encoding="utf-8", errors="replace", capture_output=True, timeout=120,
    )
    assert wrong_scenario.returncode == 4, wrong_scenario
    assert "--scenario m1" in wrong_scenario.stderr, wrong_scenario.stderr

    changed_data = root / "data"
    shutil.copytree(data, changed_data)
    # Changing a dormant planner must not invalidate an ordinary M1 save or replay.
    ai_rules = changed_data / "balance" / "ai.pd"
    original_ai = ai_rules.read_text(encoding="utf-8")
    inactive_ai, changed = re.subn(r"\bmatch_norm\s*=\s*\d+", "match_norm = 19", original_ai)
    assert changed == 1 and inactive_ai != original_ai
    ai_rules.write_text(inactive_ai, encoding="utf-8")
    for args in (("--load", campaign_save, "--days", 1), ("--replay", campaign_replay)):
        result = run(*args, data_dir=changed_data)
        assert result.stdout.strip() == continued_hash, result.stdout
    ai_rules.write_text(original_ai, encoding="utf-8")

    provinces = changed_data / "provinces" / "m1.pd"
    original = provinces.read_text(encoding="utf-8")

    # One definition more than the generated map has provinces: map id i is the i-th definition (#824).
    extra = 'province "ru_zzz" { name_key = "province.ru_achinsk.name" kind = province_kind:rural }\n'
    provinces.write_text(original + extra, encoding="utf-8")
    holdings = changed_data / "scenarios" / "m1" / "holdings.pd"
    original_holdings = holdings.read_text(encoding="utf-8")
    invalid_map = run("--seed", seed, "--days", 0, data_dir=changed_data, exit_code=1)
    assert "324 provinces, 325 definitions" in invalid_map.stderr, invalid_map.stderr

    # Start with a valid change, then require loading the old save to fail on the content hash.
    provinces.write_text(original, encoding="utf-8")
    old_control = "control = 80"
    assert old_control in original_holdings
    holdings.write_text(original_holdings.replace(old_control, "control = 79", 1), encoding="utf-8")
    changed = run("--seed", seed, "--days", 0, data_dir=changed_data)
    assert changed.stdout.strip() != start_hash, changed.stdout
    expect_stale_content(changed_data, save, replay)

    # Relations participate in compatibility before their simulation systems are installed.
    holdings.write_text(original_holdings, encoding="utf-8")
    relations = changed_data / "balance" / "relations.pd"
    original_relations = relations.read_text(encoding="utf-8")
    original_hysteresis = "hysteresis = 8"
    assert original_relations.count(original_hysteresis) == 1
    relations.write_text(original_relations.replace(original_hysteresis, "hysteresis = 9"),
                         encoding="utf-8")
    changed = run("--seed", seed, "--days", 0, data_dir=changed_data)
    assert changed.stdout.strip() == start_hash, changed.stdout
    expect_stale_content(changed_data, save, replay)
