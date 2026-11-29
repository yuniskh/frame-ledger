"""Verify file integrity and recompute the published drive and workload results."""
import csv
import hashlib
import json
import math
from collections import defaultdict
from pathlib import Path
from statistics import median

ROOT = Path(__file__).resolve().parents[1]


def rows(path):
    with (ROOT / path).open(encoding="utf-8-sig", newline="") as source:
        return list(csv.DictReader(source))


def require(ok, message):
    if not ok:
        raise ValueError(message)


def verify_files():
    inventory = (ROOT / "SHA256SUMS").read_text(encoding="utf-8").splitlines()
    for record in inventory:
        expected, name = record.split("  ", 1)
        actual = hashlib.sha256((ROOT / name).read_bytes()).hexdigest()
        require(actual == expected, f"SHA-256 mismatch in {name}")
    print(f"Verified {len(inventory)} file digests.")


def percentile(ordered, fraction):
    pos = (len(ordered) - 1) * fraction
    lo = math.floor(pos)
    return ordered[lo] + (pos - lo) * (ordered[math.ceil(pos)] - ordered[lo])


def verify_drives():
    groups = defaultdict(list)
    for record in rows("data/display-intervals.csv"):
        groups[record["trial"]].append(record)
    reference = json.loads((ROOT / "data/drive-summary.json").read_text())
    require(set(groups) == set(reference), "Drive labels differ")
    for key, expected in reference.items():
        frame_ms = sorted(float(r["frame_ms"]) for r in groups[key])
        ends = [float(r["display_end_ms"]) for r in groups[key]]
        require(ends == sorted(ends) and ends[-1] <= 60000, f"Window order differs for {key}")
        require(ends[0] - float(groups[key][0]["frame_ms"]) >= 0, f"Incomplete first frame for {key}")
        sec = sum(frame_ms) / 1000
        fps = len(frame_ms) / sec
        spikes = sum(ms > 100 for ms in frame_ms)
        require(len(frame_ms) == expected["frames"] and spikes == expected["hitches"], f"Count differs for {key}")
        require(abs(sec - expected["seconds"]) < .00051 and round(fps, 2) == expected["fps"], f"Coverage differs for {key}")
        for q in (.5, .95, .99):
            name = f"p{round(100 * q)}"
            require(abs(percentile(frame_ms, q) - expected[name]) < .00051, f"{name} differs for {key}")
        require(frame_ms[-1] == expected["max_ms"], f"Maximum differs for {key}")
        print(f"{key:14} {fps:5.2f} FPS | {spikes:2} intervals >100 ms | worst {frame_ms[-1]:8.3f} ms")

    scans = json.loads((ROOT / "data/house-diagnostics.json").read_text())["scans"]
    for scan in scans:
        a, b = scan["start_ms_into_window"], scan["end_ms_into_window"]
        require(abs(b - a - scan["diagnosticWallMs"]) < 1, "Scan duration differs")
        hits = []
        for frame in groups["house-1080p"]:
            end, ms = float(frame["display_end_ms"]), float(frame["frame_ms"])
            overlap = min(end, b) - max(end - ms, a)
            if ms > 100 and overlap > 0:
                hits.append((ms, overlap))
        recorded = scan["overlappingHitches"]
        require(len(hits) == len(recorded), "Scan overlap count differs")
        for (ms, overlap), logged in zip(hits, recorded):
            require(abs(ms - logged["intervalMs"]) < .001 and abs(overlap - logged["overlapMs"]) < 1, "Scan overlap differs")


def verify_workloads():
    cases = defaultdict(list)
    for r in rows("benchmarks/descriptors/Measurements.csv"):
        cases[(int(r["count"]), r["mix"])].append(r)
    require(len(cases) == 8 and all(len(v) == 10 for v in cases.values()), "Descriptor pair count differs")
    for key, records in cases.items():
        old, new = [median(int(r[k]) / int(r["repetitions"]) / 1e6 for r in records) for k in ("old_ns", "new_ns")]
        print(f"Descriptors {key[0]:5d} {key[1]:7} {old:.3f} -> {new:.3f} ms per batch")
    bench = rows("benchmarks/queue/queue-bench.csv")
    require(len(bench) == 192, "Expected 96 paired queue samples")
    for a, b in zip(bench[::2], bench[1::2]):
        require({a["indexed"], b["indexed"]} == {"true", "false"}, "Queue pair lacks a variant")
        require(all(a[k] == b[k] for k in a if k not in {"indexed", "write_ns", "query_ns"}), "Queue outputs differ")
    checks = json.loads((ROOT / "checks/shader-comparison.json").read_text())
    require(checks["passed"] and checks["sameCoverage"] and checks["sameRefusals"], "Shader checks failed")
    require(not (checks["missing"] or checks["extra"] or checks["changed"]), "Shader inventory differs")
    print("Verified queue equivalence across 96 timing pairs and the recorded shader inventory.")


if __name__ == "__main__":
    verify_files()
    verify_drives()
    verify_workloads()
