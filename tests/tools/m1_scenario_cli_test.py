"""Check M1 observer goldens, campaign startup, replay, saves and content validation through simcli."""
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

from provenance_cli_test import H, W, write_stage1


exe, mapgen, data, golden = sys.argv[1:5]
start_hash, run_hash = Path(golden).read_text(encoding="utf-8").split()[:2]
seed = 7
run_days = 45
save_days = 17


def run(*args, data_dir=data, exit_code=0, scenario="m1"):
    command = [exe, "--scenario", scenario, "--data", str(data_dir), "--hash-only", *map(str, args)]
    result = subprocess.run(command, encoding="utf-8", errors="replace", capture_output=True, timeout=120)
    assert result.returncode == exit_code, (args, result.returncode, result.stdout, result.stderr)
    return result


def expect_hash(expected, *args, **kwargs):
    actual = run(*args, **kwargs).stdout.strip()
    assert actual == expected, (args, expected, actual)


def write_unkeyed_map(map_file, count):
    subprocess.run(
        [mapgen, "--out", str(map_file), "--width", "512", "--height", "256",
         "--seed", "7", "--provinces", str(count), "--threads", "1"],
        check=True, capture_output=True, timeout=120,
    )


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


def expect_stale_content(data_dir, save, replay, reason="content hash"):
    stale_save = run("--load", save, "--days", 0, data_dir=data_dir, exit_code=4)
    assert reason in stale_save.stderr, stale_save.stderr
    stale_replay = run("--replay", replay, data_dir=data_dir, exit_code=1)
    assert "different scenario or M1 content" in stale_replay.stderr, stale_replay.stderr


def change_inactive_ai(changed_data):
    ai_rules = changed_data / "balance" / "ai.pd"
    original_ai = ai_rules.read_text(encoding="utf-8")
    inactive_ai, changed = re.subn(r"\bmatch_norm\s*=\s*\d+", "match_norm = 19", original_ai)
    assert changed == 1 and inactive_ai != original_ai
    ai_rules.write_text(inactive_ai, encoding="utf-8")


def change_relations(changed_data):
    relations = changed_data / "balance" / "relations.pd"
    original_relations = relations.read_text(encoding="utf-8")
    original_hysteresis = "hysteresis = 8"
    assert original_relations.count(original_hysteresis) == 1
    relations.write_text(original_relations.replace(original_hysteresis, "hysteresis = 9"),
                         encoding="utf-8")


def record_current(root):
    # Give this check a private pair so CTest can schedule the groups in any order.
    save = root / "current.psv"
    replay = root / "current.prp"
    run("--seed", seed, "--days", save_days, "--save", save, "--record", replay, "--checkpoint", 1)
    return save, replay


def check_profile(root, profile, legacy_data, changed_data, expected):
    save = root / f"{profile}.psv"
    replay = root / f"{profile}.prp"
    run("--seed", seed, "--days", save_days, "--save", save, data_dir=legacy_data)
    expect_hash(expected, "--seed", seed, "--days", run_days, "--record", replay,
                "--checkpoint", 1, data_dir=legacy_data)
    expect_hash(expected, "--load", save, "--days", run_days - save_days)
    expect_hash(expected, "--replay", replay)
    expect_stale_content(changed_data, save, replay)


def check_demo(root):
    # Existing saves and replays identify the economy-only observer without a new CLI switch.
    old_save = root / "old_m1.psv"
    old_replay = root / "old_m1.prp"
    old_run_hash = "51b57506af92bfd9"
    expect_hash("62b2e8a99b0da8ab", "--seed", seed, "--days", 0, scenario="m1_demo")
    run("--seed", seed, "--days", save_days, "--save", old_save, scenario="m1_demo")
    expect_hash(old_run_hash, "--seed", seed, "--days", run_days, "--record", old_replay, scenario="m1_demo")
    expect_hash(old_run_hash, "--load", old_save, "--days", run_days - save_days)
    expect_hash(old_run_hash, "--replay", old_replay)


def civilian_data(root):
    # Recreate the previous profiles from their actual declarations. Their dormant
    # planner values can differ from the installed content without altering the match.
    legacy_data = root / "legacy-data"
    shutil.copytree(data, legacy_data)
    original_m1 = legacy_data / "scenarios" / "m1"
    change_inactive_ai(legacy_data)
    changed_data = root / "changed-relations"
    shutil.copytree(data, changed_data)
    change_relations(changed_data)
    military = original_m1 / "military.pd"
    marker = 'scenario_war "m1" { front = war }'
    text = military.read_text(encoding="utf-8")
    assert text.count(marker) == 1
    military.write_text(text.replace(marker, ""), encoding="utf-8")
    return legacy_data, changed_data


def check_civilian(root):
    legacy_data, changed_data = civilian_data(root)
    check_profile(root, "civilian", legacy_data, changed_data, "9e2b304f9a8ef183")


def regional_data(root):
    legacy_data, changed_data = civilian_data(root)
    original_m1 = legacy_data / "scenarios" / "m1"

    for house in ("golitsyn", "sheremetev", "menshikov", "naryshkin", "tikhorechensky", "klyuchegorsky"):
        family = original_m1 / f"{house}.pd"
        baseline, marker, _ = family.read_text(encoding="utf-8").partition(f'scenario_branch "{house}"')
        assert marker
        family.write_text(baseline, encoding="utf-8")
    return legacy_data, changed_data


def check_regional(root):
    legacy_data, changed_data = regional_data(root)
    check_profile(root, "regional", legacy_data, changed_data, "26666c3a28439420")


def check_original(root):
    legacy_data, changed_data = regional_data(root)
    economy_start = legacy_data / "scenarios" / "m1" / "economy_start.pd"
    revenue_rule = 'scenario_revenue "m1" { owner_share_permille = 10 }'
    original_economy_start = economy_start.read_text(encoding="utf-8")
    assert original_economy_start.count(revenue_rule) == 1
    economy_start.write_text(original_economy_start.replace(revenue_rule, ""), encoding="utf-8")
    check_profile(root, "original", legacy_data, changed_data, "3420dc9d9f1c1551")
    expect_stale_content(legacy_data, *record_current(root))


def check_campaign(root):
    campaign_save = root / "campaign.psv"
    campaign_replay = root / "campaign.prp"
    goals = ("--goal", "survive", "--secondary", "office")
    opening_hash = run("--seed", seed, "--player", "golitsyn", *goals, "--days", 0,
                       "--save", campaign_save).stdout.strip()
    assert opening_hash != start_hash, opening_hash
    # E30-T19: the canonical key and the M1 alias must go through the same opening orders.
    start_rows = Path(golden).with_name("start_m1_golden.txt").read_text(encoding="utf-8").splitlines()
    expected_opening = {key: first for key, first, _ in (line.split() for line in start_rows)}
    assert expected_opening["golitsyn"] != opening_hash
    expect_hash(expected_opening["golitsyn"], "--seed", seed, "--player", "golitsyn",
                "--goal", "survive", "--days", 0, scenario="boyar_plot")
    continued_hash = run("--seed", seed, "--load", campaign_save, "--days", 1).stdout.strip()
    expect_hash(continued_hash, "--seed", seed, "--house", "golitsyn", *goals, "--days", 1,
                "--record", campaign_replay, "--checkpoint", 1)
    expect_hash(continued_hash, "--replay", campaign_replay)
    unplayable = run("--player", "romanov", "--days", 0, exit_code=1)
    assert "playable" in unplayable.stderr, unplayable.stderr
    keyed = write_keyed_map(root)
    expect_hash(opening_hash, "--map", keyed / "physical.pmd", "--seed", seed,
                "--player", "golitsyn", *goals, "--days", 0)

    changed_data = root / "data"
    shutil.copytree(data, changed_data)
    # Changing a dormant planner must not invalidate an ordinary M1 save or replay.
    change_inactive_ai(changed_data)
    for args in (("--load", campaign_save, "--days", 1), ("--replay", campaign_replay)):
        result = run(*args, data_dir=changed_data)
        assert result.stdout.strip() == continued_hash, result.stdout


def check_maps(root):
    replay = root / "m1.prp"
    save = root / "m1.psv"
    map_file = root / "m1.pmd"

    expect_hash(start_hash, "--seed", seed, "--days", 0)
    write_unkeyed_map(map_file, 324)
    expect_hash(start_hash, "--map", map_file, "--seed", seed, "--days", 0)
    keyed = write_keyed_map(root)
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
    inspected_copy = root / "inspected.psv"
    copied = subprocess.run(
        [*demo_load, "--days", "0", "--save", str(inspected_copy)],
        encoding="utf-8", errors="replace", capture_output=True, timeout=120,
    )
    assert copied.returncode == 0 and copied.stdout.strip() == saved_hash, copied
    # Inspection has no bound rules: retain the original checked metadata and payload exactly.
    assert inspected_copy.read_bytes() == save.read_bytes()
    expect_hash(run_hash, "--load", inspected_copy, "--days", run_days - save_days)
    bound_copy = root / "bound.psv"
    expect_hash(saved_hash, "--load", save, "--days", 0, "--save", bound_copy)
    expect_hash(run_hash, "--load", bound_copy, "--days", run_days - save_days)
    wrong_scenario = subprocess.run(
        [*demo_load, "--days", "1"], encoding="utf-8", errors="replace", capture_output=True, timeout=120,
    )
    assert wrong_scenario.returncode == 4, wrong_scenario
    assert "--scenario m1" in wrong_scenario.stderr, wrong_scenario.stderr


def check_content(root):
    save, replay = record_current(root)
    changed_data = root / "data"
    shutil.copytree(data, changed_data)
    provinces = changed_data / "provinces" / "m1.pd"
    original = provinces.read_text(encoding="utf-8")

    # Full M1 validates its holdings before binding the map.
    extra = 'province "ru_zzz" { name_key = "province.ru_achinsk.name" kind = province_kind:rural }\n'
    provinces.write_text(original + extra, encoding="utf-8")
    holdings = changed_data / "scenarios" / "m1" / "holdings.pd"
    original_holdings = holdings.read_text(encoding="utf-8")
    missing_holding = run("--seed", seed, "--days", 0, data_dir=changed_data, exit_code=1)
    assert "province 'ru_zzz' has no holding in 'm1'" in missing_holding.stderr, missing_holding.stderr

    # Keep the scenario valid while testing the independent map bound (#824).
    # Unkeyed PMD maps must have one province per registered definition.
    wrong_size = root / "wrong-size.pmd"
    write_unkeyed_map(wrong_size, 323)
    invalid_map = run("--map", wrong_size, "--seed", seed, "--days", 0, exit_code=1)
    assert "323 provinces, 324 definitions" in invalid_map.stderr, invalid_map.stderr

    # Start with a valid change, then require loading the old save to fail on the content hash.
    provinces.write_text(original, encoding="utf-8")
    old_control = "control = 80"
    assert old_control in original_holdings
    holdings.write_text(original_holdings.replace(old_control, "control = 79", 1), encoding="utf-8")
    changed = run("--seed", seed, "--days", 0, data_dir=changed_data)
    assert changed.stdout.strip() != start_hash, changed.stdout
    expect_stale_content(changed_data, save, replay)

    # A specific explanation takes precedence over a generic content mismatch.
    holdings.write_text(original_holdings, encoding="utf-8")
    crisis = changed_data / "balance" / "crisis.pd"
    original_crisis = crisis.read_text(encoding="utf-8")
    assert "step_cap_x100 = 500" in original_crisis
    crisis.write_text(original_crisis.replace("step_cap_x100 = 500", "step_cap_x100 = 499", 1),
                      encoding="utf-8")
    incompatible = run("--load", save, "--days", 0, data_dir=changed_data, exit_code=4)
    assert "crisis rules hash mismatch" in incompatible.stderr, incompatible.stderr
    crisis.write_text(original_crisis, encoding="utf-8")

    # The military balance has its own save diagnostic and is part of replay identity.
    army = changed_data / "balance" / "army.pd"
    original_army = army.read_text(encoding="utf-8")
    assert original_army.count("morale_winner = 5") == 1
    army.write_text(original_army.replace("morale_winner = 5", "morale_winner = 4"), encoding="utf-8")
    expect_stale_content(changed_data, save, replay, "army rules hash mismatch")
    army.write_text(original_army, encoding="utf-8")

    # A change in relations also invalidates a recorded campaign, even before its first tick.
    change_relations(changed_data)
    changed = run("--seed", seed, "--days", 0, data_dir=changed_data)
    assert changed.stdout.strip() == start_hash, changed.stdout
    expect_stale_content(changed_data, save, replay)


archives = {
    "archive_demo": check_demo,
    "archive_civilian": check_civilian,
    "archive_regional": check_regional,
    "archive_original": check_original,
}
checks = {"maps": check_maps, "campaign": check_campaign, **archives, "content": check_content}

# Keep the original CLI group for developers, with the same isolation as the individual CTest entries.
for group in sys.argv[5:] or checks:
    for name in (archives if group == "archives" else (group,)):
        with tempfile.TemporaryDirectory(prefix=f"patriarch-m1-{name}-") as directory:
            checks[name](Path(directory))
