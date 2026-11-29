# Frame Ledger

**Renderer patches and benchmarks for El1xr.** Frame Ledger pairs each change with its source, the workload that exercised it, and the timings that measured it. It includes a native 1080p raster profile, repeatable CPU and GPU tests, and 2,533 displayed-frame intervals from three player-driven runs.

The clearest improvement was in CPU descriptor updates. A 13,000-slot mixed batch fell from **2.846 to 1.719 ms**. A heavily rewritten 32,000-slot batch fell from **8.930 to 4.498 ms**. All 468 comparisons of resulting state and update order matched. The final rebuild also skips two diagnostics during play. Its effect on driving FPS and hitches still needs a new drive. [Results and limitations](RESULTS.md)

## Road measurements

The test PC used a Ryzen 9 9950X3D and a GeForce RTX 5090 on Windows. The three runs used native resolution, DLAA, hardware ray tracing off, frame generation off and a 30 FPS cap.

| Player-driven one-minute window | Average FPS | Median frame | 95th percentile | Worst frame | Frames over 100 ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| Earlier road, native 4K | 14.04 | 72.15 ms | 103.13 ms | 174.81 ms | 51 |
| Earlier road, native 1080p | 15.27 | 64.39 ms | 94.41 ms | 184.81 ms | 35 |
| House save, native 1080p, before the final rebuild | 12.95 | 74.72 ms | 112.87 ms | 1,495.92 ms | 78 |

These were manual drives. The earlier pair used the same starting save and different driving inputs. The house drive used a different save and route. Every interval and its GPU activity are available with times relative to the start of its measured minute. [Frame timings](data/display-intervals.csv) · [Method](RESULTS.md#displayed-frame-method)

## Try the measurements

Cloning this repository and running the commands below reproduces the published road counts, frame percentiles, diagnostic overlaps and descriptor medians. The first check uses Python 3's standard library and reads only the included measurements. The second summarizes the archived GPU runs and uses Node.js 20 or later.

```powershell
git clone https://github.com/yuniskh/frame-ledger.git
cd frame-ledger
python tools/check-results.py
node benchmarks/timestamps/SummarizeTimestampProbe.cjs
```

## Build the patched renderer

Run these commands in PowerShell from the Frame Ledger directory, with Git, the upstream Rust toolchain and the Windows C++ build tools installed. They use a fresh checkout of the measured El1xr revision and build the renderer executable. [Patch](patches/renderer.patch)

```powershell
$patch = (Resolve-Path './patches/renderer.patch').Path
git clone https://github.com/kylepelham/El1xr.git ../El1xr-check
git -C ../El1xr-check checkout --detach 0080268d932a04ac2a400bc59f8f05fb4ffb2532
git -C ../El1xr-check apply --check --index $patch
git -C ../El1xr-check apply --index $patch
Push-Location ../El1xr-check/third_party/victory
cargo check --locked --release -p victory
cargo build --locked --release -p victory --bin victory
Pop-Location
```

The default Cargo target directory places the executable at `../El1xr-check/third_party/victory/target/release/victory.exe`. To run the descriptor, memory-policy and queue checks against those build outputs, use the following commands from Frame Ledger.

```powershell
python tools/check-census.py --el1xr ../El1xr-check
python benchmarks/descriptors/check.py --el1xr ../El1xr-check --checks-only
./benchmarks/queue/Test-TextureQueue.ps1 -El1xr ../El1xr-check -Rounds 6
```

Run the descriptor check with `--rounds 10` to time all eight workloads. The Rust fixtures accept an explicit release dependency directory for a custom Cargo target. The queue runner also accepts `-MeasureMemory`. Fresh results go to a new temporary directory by default. The original D3D12 timestamp probe checks for the physical RTX 5090 used in the study. On that card, its Visual Studio 2022 Build Tools script prints the folder containing three independent runs. Pass that folder to the Node summary. [Descriptor harness](benchmarks/descriptors/check.py) · [Queue harness](benchmarks/queue/Test-TextureQueue.ps1) · [D3D12 probe](benchmarks/timestamps/BuildTimestampProbe.cmd)

## Use the 1080p profile

The profile records 47 graphics, memory and pacing switches verified against the local house launcher. The pinned renderer already defaults to a 30 FPS gameplay request. To set these variables for a single PowerShell session, read the profile into the current process. The optional settings helper accepts a path to a separately supplied copy of the title's graphics settings. [Profile](profiles/native-1080p.json) · [Raster and water settings helper](profiles/Set-RasterShadows.ps1)

```powershell
$settings = Get-Content ./profiles/native-1080p.json -Raw | ConvertFrom-Json
foreach ($setting in $settings.PSObject.Properties) {
    [Environment]::SetEnvironmentVariable($setting.Name, $setting.Value, 'Process')
}
```

The publication check applied the patch to a clean pinned checkout, ran the offline release compiler check for the renderer, reran the descriptor differential suite and the 16 queue workloads, and compared the patched performance modules with the sources used for the measured local build. The local build identities also cover other changes on the test PC. [Source and measurement credits](PROVENANCE.md) · [Build fingerprints](checks/Build%20identities.txt)

## Share a result or a fix

Open a GitHub issue for questions or comparisons, or send a pull request with a patch. For a performance report, include the GPU and driver, renderer revision, resolution, ray-tracing setting, cap and workload. A small timing table with the median, 95th percentile, and count of frames over 100 ms makes runs easier to compare. Maintainer **@yuniskh** welcomes replies in those threads. [Issues](https://github.com/yuniskh/frame-ledger/issues) · [Pull requests](https://github.com/yuniskh/frame-ledger/pulls)

## License and credits

You can use, modify and redistribute Frame Ledger under the GNU General Public License, version 3 or later. El1xr and VIctory contributors are credited alongside the changes and measurements collected here. [License](LICENSE) · [Credits and upstream revisions](PROVENANCE.md)
