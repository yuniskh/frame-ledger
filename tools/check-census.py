"""Check the resident-map diagnostic and independent pool-pressure tick."""

import argparse
from datetime import datetime
from pathlib import Path
import re




def rust_function(path, signature):
    source = path.read_text(encoding="utf-8")
    start = source.index(signature)
    return source[start:source.index("\n}", start)]


def check_pressure_path(gpu):
    ram = rust_function(gpu / "ramline.rs", "pub(crate) fn log() {")
    commit = rust_function(gpu / "commitline.rs", "pub(crate) fn log(card:")
    tally = rust_function(gpu / "resource.rs", "fn account(idle_ms:")
    eviction = rust_function(gpu / "resource.rs", "pub(crate) fn let_go_idle()")
    assert ram.index("\n    let _ = sampler();") < ram.index("\n    crate::working_set_floor::tick(")
    assert "\n    crate::commitline::log(" in ram
    assert "\n    crate::poolslack::tick();" in commit
    assert "VICTORY_RESIDENT_CENSUS" not in ram + commit
    assert tally.index("if !crate::ramline::detailed_census()") < tally.index("for &at in textures().iter()")
    assert eviction.index("\n    account(idle_ms);") < eviction.index("\n    let pressed = pressure_victims(video);")
    assert "detailed_census" not in eviction


def check_log(path, expected, require_pressure):
    first_commit = last_commit = None
    last_trims = -1
    resident_reports = 0
    summary_lines = detailed_texture_lines = 0
    launch_mode = None
    with path.open(encoding="utf-8-sig") as lines:
        for line in lines:
            if "frame times: switches:" in line:
                value = re.search(r"\bVICTORY_RESIDENT_CENSUS=(\S+)", line)
                launch_mode = "off" if value and value[1] == "0" else "on"
            if "victory_gpu::ramline: resident line:" in line:
                resident_reports += 1
            if "victory_gpu::ramline: ram line: process working set" in line:
                summary_lines += 1
                detailed_texture_lines += int("host texture VRAM by kind:" in line)
                assert "evicted under pressure" in line and " MB budget, shared " in line
            if "victory_gpu::commitline: commit:" not in line:
                continue
            trims = re.search(r"VICTORY_POOL_SLACK_MB \d+ \(pressed now (?:true|false), trims (\d+)", line)
            if trims:
                now = datetime.fromisoformat(line.split()[0].replace("Z", "+00:00"))
                first_commit = first_commit or now
                last_commit = now
                assert int(trims[1]) >= last_trims, "Pool trim counter moved backwards"
                last_trims = int(trims[1])
    assert launch_mode == expected, f"Capture switch was {launch_mode}, expected {expected}"
    assert first_commit and (last_commit - first_commit).total_seconds() >= 65, "Need at least 65 s of commit and pool counters"
    assert (resident_reports > 0) == (expected == "on"), f"Observed {resident_reports} resident reports"
    assert summary_lines > 0
    assert detailed_texture_lines == (summary_lines if expected == "on" else 0)
    if require_pressure:
        assert last_trims > 0, "Capture did not exercise a pool pressure sweep"
    print(f"{expected}: {resident_reports} detailed resident reports, {detailed_texture_lines} texture breakdowns and {last_trims} pool pressure sweeps")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--el1xr", type=Path, required=True)
    parser.add_argument("--log", type=Path)
    parser.add_argument("--expect", choices=("on", "off"))
    parser.add_argument("--require-pressure", action="store_true")
    args = parser.parse_args()
    if bool(args.log) != bool(args.expect):
        parser.error("Supply --log and --expect together")
    check_pressure_path(args.el1xr / "third_party/victory/crates/victory-gpu/src")
    print("Verified the five-second working-set and commit paths still call their pressure controls")
    if args.log:
        check_log(args.log, args.expect, args.require_pressure)
