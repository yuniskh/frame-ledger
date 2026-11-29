# What changed on the test PC

## CPU descriptor and texture work

The renderer keeps a sorted index of live buffer views. Updating a view in place removes a second tree lookup when its backing copy changes. An unchanged span on the same backing copy also avoids a redundant membership lookup. In the house trace, 943,522 of 1,062,465 slots in 61 logged, slow, non-periodic passes went through serial handling. Those passes spent 1,727 of 2,451 ms in that phase. The detailed log covered a selection of slow passes and did not capture the mixture of backing changes in normal play. [Patch](patches/renderer.patch)

| Slots and workload | Prior median | Patched median | Pairs faster |
| --- | ---: | ---: | ---: |
| 2,500, light mixture | 0.351 ms | 0.314 ms | 9/10 |
| 13,000, unchanged records and ranges | 0.692 ms | 0.587 ms | 9/10 |
| 13,000, record changes only | 0.966 ms | 0.802 ms | 9/10 |
| 13,000, range changes on the same backing | 1.000 ms | 0.997 ms | 4/10 |
| 13,000, mixed backing changes | 2.846 ms | 1.719 ms | 10/10 |
| 13,000, heavy backing changes | 3.659 ms | 2.244 ms | 10/10 |
| 13,000, all eligible for rebinding | 3.019 ms | 1.923 ms | 9/10 |
| 32,000, heavy backing changes | 8.930 ms | 4.498 ms | 10/10 |

Each pair alternated which version ran first. Each sample used a fresh process, three warm-ups and 16 timed batches. The fixture started with 83,200 retained slots and 5,417 backing IDs. There were 32 passing unit-test executions across both versions, plus 468 matched snapshots or ordered plans across full and incremental scans, immediate and batched work, orphaning, reinsertion and dirty ranges. The range-only case has no clear speedup. [80 timing pairs](benchmarks/descriptors/Measurements.csv) · [Correctness output](benchmarks/descriptors/Correctness.txt)

The profile enables the upstream index of texture retries by deadline. With about 5% of entries rewritten and 32 deadline offsets, median CPU time fell from **3.10 to 1.69 µs** at 589 slots, **142.62 to 95.73 µs** at 5,002 slots, and **382.55 to 152.33 µs** at 13,299 slots. All 96 paired workloads agreed on mutations, ordered selections and checksums. In a small single-deadline case at full churn, time increased from 10.69 to 12.12 µs. The index added about 95 KB peak heap at 5,002 slots and saved about 92 KB at 13,299 in the measured allocation fixtures. [Queue timings](benchmarks/queue/queue-bench.csv) · [Allocations](benchmarks/queue/queue-memory.csv) · [Host tests](benchmarks/queue/Verified%20host%20checks.txt)

## The house-drive stalls

The longest displayed frame took **1,495.924 ms**. PresentMon attributed 47.49 ms of GPU activity to that interval and about 8.2 ms between render completion and display. Sampled CPU texture refresh was 43.49 ms at the median hitch and 27.96 ms at the median ordinary frame. Near another 998 ms interval, Windows had 336 MiB of available physical memory and 526 MiB of free commit. These samples span multiple frames. They show pressure and leave individual waits unresolved. [Frame intervals and GPU time](data/display-intervals.csv)

Two background memory diagnostics took **783 and 771 ms**. The second overlapped 412.4 ms of the longest interval and the entire following 339.252 ms interval. Three of the 78 spikes overlapped either diagnostic. The other 75, including the 998 ms hitch, have another explanation. Temporal overlap alone cannot assign the entire overlapping delay to the scan. [Diagnostic intervals](data/house-diagnostics.json)

- **Resident memory reporting.** Normal 1080p play sets `VICTORY_RESIDENT_CENSUS=0`. This skips the periodic address-space scan and the informational walk of texture entries. Budget monitoring, pressure-based eviction and periodic pool trimming continue. The original detailed behavior remains available. Two enabled 40,000-record fixtures took 0.317 and 0.335 ms per tally. With reporting disabled, the tests confirmed the walk was skipped. All 65 selected native test executions passed across the recorded release checks. [Native checks](checks/Updated%20renderer%20checks.txt) · [Pressure path verifier](tools/check-census.py)
- **Per-pipeline GPU timestamps.** The house capture logged 1,379 timing lines while sampling one frame in 16. The updated house profile turns this instrumentation off and keeps displayed-frame measurement available. On the physical RTX 5090, diagnostic timestamps added 0.437 ms of median GPU work and 0.075 ms of CPU recording at 1,000 transitions with 32-thread dispatches. At 3,000 transitions the increments were 1.598 and 0.225 ms. All 180 paired GPU measurements across both dispatch sizes were positive. All 432 submissions reached the expected fence and the output words matched. These are per-list synthetic costs. [Probe](benchmarks/timestamps/TimestampProbe.cpp) · [Recalculate paired measurements](benchmarks/timestamps/SummarizeTimestampProbe.cjs)
- **Optional F11 history.** Ordinary play skips a 1080p readback for the rolling visual report. Five paired hardware runs measured median incremental GPU time ranging from 0.146 to 0.176 ms per copy. The report previously took roughly one copy per second. [Probe](benchmarks/graphics/Test-FrameReadback.cpp) · [Five runs](benchmarks/graphics/Frame%20readback%20measurements.txt)

## Water, lighting and texture quality

With hardware ray tracing off, the tested graphics profile uses one output slot per water-light tile on a wave32 GPU, keeps raster shadow coverage for hybrid tiles, and asks the title for 1024 × 512 reflections in place of 512 × 256. The title's actual reflection-target dimensions were unavailable in the traces. Each comparison used a fresh copy of the same cinematic save and matched camera landmarks. The three settings changed together. [Scene measurements](data/boat-scenes.json) · [Graphics profile](profiles/native-1080p.json)

| Matched shot | Average FPS before → after | 95th-percentile frame before → after | Frames over 100 ms |
| --- | ---: | ---: | ---: |
| Stern, 5 s | 27.8 → 27.8 | 51.9 → 52.6 ms | 0 → 0 |
| Bridge approach, 5 s | 23.8 → 26.0 | 75.1 → 51.5 ms | 0 → 0 |
| Open water, 10 s | 23.1 → 25.1 | 62.5 → 55.1 ms | 3 → 0 |

Both runs showed a wake, bridge reflections and sun glitter. The strongest matched post-bridge sample changed water hue by 0.27° and saturation by −0.78 percentage points. Dark wake marks persisted. A broad improvement in water color or flatness remains unconfirmed. A separate 20% reduction to fallback sky reflection received shader validation only and was left out of the play profile. Across the full subsequent 212.59-second in-world cinematic there were 5,459 displayed intervals, 25.68 FPS on average and 50 intervals above 100 ms, including 27 during the chapter montage.

The patch also includes the BC7 index ordering correction with separate corrected texture cache entries, 16× anisotropic filtering for eligible samplers, and an optional SDR scene-shadow adjustment before UI composition. The hardware mip fixture matched 17 of 17 samples within one 8-bit step per channel. The sRGB fixture matched all 32 channels within 0.001. Hardware texture layout conversion matched the CPU reference. The separate full sparse mapping test ran on the software adapter. In-game hair and skin rendering still need scene-specific validation. [Mip samples](benchmarks/graphics/RTX%205090%20samples.txt) · [sRGB samples](benchmarks/graphics/sRGB%20GPU%20readings.txt) · [GPU texture layout](benchmarks/graphics/GPU%20texture%20layout%20checks.txt)

Across the final performance rebuild, all **25,762** accepted shader translations matched the previous accepted bytes and all **1,734** submitted compute pipelines built. The same **28** translations remained unsupported. The earlier, separate water-and-shadow change intentionally altered three translated shaders. [Final shader comparison](checks/shader-comparison.json)

## Displayed-frame method

All road results came from the player's driving. For the earlier road pair the measurement starts five seconds after world entry. The house minute starts at the first observed held accelerator input. Each window is 60 seconds. PresentMon rows are restricted to the renderer process and its dominant swapchain. Dropped presents and intervals crossing either window boundary are excluded. Frame time is the time between consecutive displayed changes. A hitch exceeds 100 ms strictly. FPS equals interval count divided by the sum of the complete interval durations. Percentiles use linear interpolation. The coverage was 59.984, 59.937 and 59.935 seconds respectively. These are display intervals. End-to-end input latency requires a separate measurement. [Full timing table](data/drive-summary.json) · [Independent calculation](tools/check-results.py)

Two earlier trials help narrow the next experiment. A more aggressive texture retry and heap drain took 21 spikes to 17 over two comparable 42-second windows, but average FPS was 15.73 versus 15.75, the 95th percentile rose from 90.25 to 90.91 ms, and the worst frame rose from 184.81 to 215.23 ms. The player opened the pause menu afterward. The normal profile retains the existing streaming policy. A synthetic 30 FPS timer comparison measured 33.68 versus 33.66 ms at the 95th percentile, and both variants had 12 intervals above 100 ms in 96 variable-load intervals. [Timer samples](benchmarks/graphics/Cap%20timer%20measurements.csv)

The next live comparison needs the same copied house checkpoint, comparable driving, the same 60-second accelerator-triggered window, and displayed-frame capture enabled. The main outcomes are the number of intervals over 100 ms, the 95th and 99th percentiles, and the longest interval. Several runs per build would help separate route variation from a renderer improvement.
