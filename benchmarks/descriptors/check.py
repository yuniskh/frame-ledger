"""Build the two versions privately with the installed release dependencies and time batch intake."""

import argparse
import csv
import hashlib
import os
from pathlib import Path
import statistics
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
PIN = "0080268d932a04ac2a400bc59f8f05fb4ffb2532"
MODULE = "third_party/victory/crates/victory-gpu/src/heap_pass.rs"
BASELINE_HASH = "bfd85f378908619f9f8966c6725ebbdea1510cf720b180044edef7ad0c2512d6"
CANDIDATE_HASH = "ed50dd25de59b6c4916e644ffd4511b3401e1fb57a8c3d1d17b4135d8c5c7791"


def output(args, **kwargs):
    return subprocess.check_output(args, text=True, encoding="utf-8", **kwargs)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--rounds", type=int, default=6)
    parser.add_argument("--el1xr", type=Path, required=True, help="Pinned checkout with renderer.patch applied")
    parser.add_argument("--dependencies", type=Path, help="Release deps from the same Rust toolchain")
    parser.add_argument("--rustc", default=os.environ.get("RUSTC", "rustc"))
    parser.add_argument("--out", type=Path, help="New directory for test output")
    parser.add_argument("--checks-only", action="store_true")
    opts = parser.parse_args()
    if opts.rounds < 1:
        parser.error("--rounds must be positive")
    result = opts.out or Path(tempfile.mkdtemp(prefix="descriptor-results-"))
    result.mkdir(parents=True, exist_ok=True)
    if any(result.iterdir()):
        parser.error("--out must be empty")
    print(f"Results directory: {result}", flush=True)
    def upstream(name):
        return subprocess.check_output(["git", "-C", str(opts.el1xr), "show", f"{PIN}:{name}"])
    baseline_bytes = upstream(MODULE)
    batch_bytes = upstream(MODULE.replace("heap_pass.rs", "heap_pass_batch.rs"))
    candidate_bytes = (opts.el1xr / MODULE).read_bytes().replace(b"\r\n", b"\n")
    for actual, expected in ((baseline_bytes, BASELINE_HASH),(candidate_bytes, CANDIDATE_HASH),
                             (batch_bytes, "f686de765c8ea8661b1408f58e4d1b7ee9c3e412d06c34a410ceb87c067cbb05")):
        if hashlib.sha256(actual).hexdigest() != expected:
            raise ValueError("Source differs from the recorded benchmark")
    baseline = baseline_bytes.decode()
    candidate = candidate_bytes.decode()
    deps = opts.dependencies or opts.el1xr / "third_party/victory/target/release/deps"
    core = max(deps.glob("libvictory_core-*.rlib"), key=lambda p: p.stat().st_mtime)
    rustc = opts.rustc
    root = Path(tempfile.mkdtemp(prefix="intake-"))
    for name, source in (("baseline", baseline), ("candidate", candidate)):
        dest = root / name
        dest.mkdir()
        (dest / "heap.rs").write_text(source + '\n#[path=r"' + (HERE / "IntakeWorkload.rs").as_posix() + '"] pub mod workload;\n', encoding="utf-8")
        (dest / "heap_pass_batch.rs").write_bytes(batch_bytes)
    driver = root / "driver.rs"
    driver.write_text('''#![allow(dead_code)]
#[path="baseline/heap.rs"] mod before;
#[path="candidate/heap.rs"] mod after;
fn compare() {
    for full in [false, true] {
        for batch in [false, true] {
            let a = before::workload::audit(full, batch);
            let b = after::workload::audit(full, batch);
            assert_eq!(a.len(), b.len());
            for (i, (old, new)) in a.iter().zip(&b).enumerate() {
                assert!(old == new, "different state full={full} batch={batch} step={i}");
            }
            println!("full={full} batch={batch}: {} complete states or ordered plans equal", a.len());
        }
    }
}
fn main() {
    let args: Vec<_> = std::env::args().skip(1).collect();
    if args.is_empty() {compare(); return;}
    let f = if args[0] == "old" {before::workload::time} else {after::workload::time};
    println!("{}", f(args[1].parse().unwrap(), &args[2], args[3].parse().unwrap()));
}
''', encoding="utf-8")
    flags = [str(rustc), "--edition", "2024", "-C", "opt-level=3", "-L", "dependency="+str(deps), "--extern", "victory_core="+str(core), str(driver)]
    tests, bench = root / "checks.exe", root / "bench.exe"
    subprocess.run([*flags, "--test", "-o", str(tests)], check=True)
    subprocess.run([*flags, "-o", str(bench)], check=True)
    checked = output([str(tests), "--test-threads=1"]) + output([str(bench)])
    print(checked.split("test result:")[-1].strip(), flush=True)
    (result / "Correctness.txt").write_text(checked, encoding="utf-8")
    if opts.checks_only:
        return
    cases = [(2500,"light"),(13000,"same"),(13000,"record"),(13000,"span"),(13000,"mixed"),(13000,"heavy"),(13000,"rebind"),(32000,"heavy")]
    timings = {case: [] for case in cases}
    with (result / "Measurements.csv").open("w", newline="", encoding="utf-8") as dst:
        writer = csv.writer(dst)
        writer.writerow(["round","count","mix","repetitions","old_ns","new_ns"])
        for i in range(opts.rounds):
            for count, mix in cases:
                values = {}
                for mode in (("old","new") if i % 2 == 0 else ("new","old")):
                    values[mode] = int(output([str(bench), mode, str(count), mix, "16"]))
                timings[(count,mix)].append(values)
                writer.writerow([i+1,count,mix,16,values["old"],values["new"]])
            dst.flush()
            print(f"Finished pair {i+1}/{opts.rounds}", flush=True)
    for case, rows in timings.items():
        medians = [statistics.median(r[k]/16e6 for r in rows) for k in ("old","new")]
        print(f"{case}: {medians[0]:.3f} -> {medians[1]:.3f} ms per intake, {sum(r['new'] < r['old'] for r in rows)}/{len(rows)} pairs faster")
if __name__ == "__main__":
    main()
