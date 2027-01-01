# Benchmarks

Frame rates measured by players, and what the options cost. What each option costs in detail: [frame-times.md](frame-times.md).

## Community performance

Share a 60-second run from **Lookout Landing** so players on similar GPUs and handhelds can see real measured frame rates:

1. Fast-travel to **Lookout Landing** and stand on the central stone plaza facing **north toward Hyrule Castle** (Skyview Tower behind you, main gate ahead).
2. Wait **30 seconds** after loading so shaders finish warming up.
3. Press **Ctrl+F11** (or **F1 → Graphics → Frame rate → Community benchmark**) and stay still for **60 seconds**.
4. Open **TotK Companion → Benchmarks**. Choose **Refresh** if the page was already open. Select a run to compare it with an earlier one on the same PC. If shader warm-up was active, let the scene settle and record again.
5. Choose **Review and share**. Check the location, title and exact report for private information. Open the pre-filled [Performance report](https://github.com/EmperorRK/TOTK-Unbound/issues/new?template=6-performance-report.yml) and submit on GitHub, or copy the report for Discord `#performance-reports`. Use your GPU and resolution as the title and tag the post `Lookout Landing` or `Other scene`.

The recorder checks whether you stayed near the centre of the plaza. It cannot verify the camera angle. If the location is missing, choose it in the preview. Only the scene label goes in the report. The original `totk-bench-<date>.txt` beside `totk.exe` stays unchanged.

<!-- BENCH_TABLE_START -->
| GPU | Resolution | CPU | Build / Game | Preset & scale | FG | Mods | Avg FPS | 1% / 0.1% low |
|---|---|---|---|---|---|---|---:|---:|
| AMD Radeon RX 7800 XT (RADV NAVI32) | 1920x1080 | AMD Ryzen 7 5800X3D 8-Core Processor (16 threads) | 2.0.1-custom+f1d77dd5 / 1.2.1 | Mid-range desktop (game) | off | none | 143.3 | 100.0 / 88.9 |
| AMD Radeon RX 9060 XT | 3840x2160 | AMD Ryzen 7 3700X 8-Core Processor (16 threads) | 2.0.1+f1d77dd5f / 1.2.1 | Mid-range desktop (game) | off | 6 active (includes ZGW) | 49.6 | 35.4 / 31.2 |
| AMD Radeon RX 9060 XT | 1920x1080 | AMD Ryzen 7 3700X 8-Core Processor (16 threads) | 2.0.0-custom+119c26a49 / 1.2.1 | Mid-range desktop (game) | off | 8 active (includes ZGW) | 58.4 | 48.8 / 44.9 |
| Intel(R) Graphics (LNL) | 1920x1080 | Intel(R) Core(TM) Ultra 7 258V (8 threads) | 2.0.1-custom+f1d77dd5 / 1.2.1 | Entry desktop (game) | off | none | 62.0 | 28.0 / 24.8 |
| NVIDIA GeForce GTX 1650 Ti | 1920x1080 | AMD Ryzen 5 4600H with Radeon Graphics (12 threads) | 1.4.5-custom+68a006ef / 1.2.1 | Entry desktop (100) | off | 1 active (includes ZGW) | 59.8 | 44.4 / 41.2 |
| NVIDIA GeForce GTX 1650 Ti | 1920x1080 | AMD Ryzen 5 4600H with Radeon Graphics (12 threads) | 1.7.0-custom+e13192f7 / 1.2.1 | Entry desktop (100) | off | 1 active (includes ZGW) | 60.0 | 50.0 / 47.1 |
| NVIDIA GeForce GTX 1650 Ti | 1920x1080 | AMD Ryzen 5 4600H with Radeon Graphics (12 threads) | 2.0.1+f1d77dd5f / 1.2.1 | Entry desktop (100) | off | 5 active (includes ZGW) | 55.4 | 45.5 / 38.1 |
| NVIDIA GeForce GTX 1650 Ti | 1920x1080 | AMD Ryzen 5 4600H with Radeon Graphics (12 threads) | 2.0.3-custom+8b96302c2 / 1.2.1 | Entry desktop (100) | off | 4 active (includes ZGW) | 59.0 | 44.9 / 39.6 |
| NVIDIA GeForce RTX 3050 | 1920x1080 | AMD Ryzen 5 4500 6-Core Processor (12 threads) | 1.4.5-custom+68a006ef / 1.2.1 | Entry desktop (game) | off | 2 active (includes ZGW) | 55.3 | 38.5 / 30.3 |
| NVIDIA GeForce RTX 3050 | 1920x1080 | AMD Ryzen 5 4500 6-Core Processor (12 threads) | 1.7.0-custom+e13192f7 / 1.2.1 | Entry desktop (game) | off | 2 active (includes ZGW) | 51.0 | 35.7 / 26.3 |
| NVIDIA GeForce RTX 3060 Ti | 2560x1440 | 12th Gen Intel(R) Core(TM) i5-12600KF (16 threads) | 1.4.5-custom+68a006ef / 1.4.3 | Mid-range desktop (100) | off | 2 active (includes ZGW) | 60.0 | 57.1 / 54.8 |
| NVIDIA GeForce RTX 4060 Ti | 1920x1080 | AMD Ryzen 7 5800X 8-Core Processor (16 threads) | 2.0.1+f1d77dd5f / 1.4.3 | Mid-range desktop (100) | off | 2 active (includes ZGW) | 73.2 | 55.6 / 47.1 |
| NVIDIA GeForce RTX 4060 Ti | 1920x1080 | AMD Ryzen 7 5800X 8-Core Processor (16 threads) | 2.0.1+f1d77dd5f / 1.4.3 | Mid-range desktop (75) | off | 2 active (includes ZGW) | 63.4 | 49.4 / 43.0 |
| NVIDIA GeForce RTX 4060 Ti | 1920x1080 | AMD Ryzen 7 5800X 8-Core Processor (16 threads) | 2.0.1+f1d77dd5f / 1.4.3 | Mid-range desktop (100) | off | 2 active (includes ZGW) | 54.9 | 33.1 / 30.1 |
| NVIDIA GeForce RTX 4090 | 3840x2160 | AMD Ryzen 9 9900X 12-Core Processor (24 threads) | 1.4.5-custom+68a006ef / 1.2.1 | High-end desktop (100) | off | 3 active (includes ZGW) | 95.4 | 60.6 / 53.3 |
| NVIDIA GeForce RTX 5060 Ti | 1920x1080 | AMD Ryzen 7 7700X 8-Core Processor (16 threads) | 2.0.0-custom+119c26a4 / 1.2.1 | Mid-range desktop (100) | off | 9 active (includes ZGW) | 100.0 | 76.9 / 70.2 |

<details>
<summary>Nonstandard, frame-generation, or shader-warmup runs</summary>

| GPU | Resolution | CPU | Build / Game | Preset & scale | FG | Mods | Avg FPS | 1% / 0.1% low | Note |
|---|---|---|---|---|---|---|---:|---:|---|
| NVIDIA GeForce RTX 3060 Ti | 2560x1440 | 12th Gen Intel(R) Core(TM) i5-12600KF (16 threads) | 1.4.5-custom+68a006ef / 1.4.3 | Mid-range desktop (100) | off | 2 active (includes ZGW) | 60.0 | 52.6 / 50.0 | shader warm-up |
| NVIDIA GeForce RTX 4070 SUPER | 1920x1080 | 12th Gen Intel(R) Core(TM) i7-12700K (20 threads) | 2.0.0-custom+119c26a49 / 1.4.3 | Mid-range desktop (100) | off | 3 active (includes ZGW) | 85.0 | 75.5 / 66.7 | scene: location unconfirmed |
| NVIDIA GeForce RTX 4070 Ti SUPER | 2560x1440 | AMD Ryzen 7 9800X3D 8-Core Processor (16 threads) | 1.4.7-custom+d5a9c59d / 1.2.1 | Mid-range desktop (100) | off | 4 active (includes ZGW) | 119.9 | 85.1 / 74.1 | scene: location unconfirmed |
| NVIDIA GeForce RTX 5060 Ti | 2560x1440 | Intel(R) Core(TM) i7-8700K CPU @ 3.70GHz (12 threads) | 1.7.0-custom+e13192f7 / 1.2.1 | Mid-range desktop (100) | off | 3 active (includes ZGW) | 58.7 | 47.6 / 41.7 | scene: location unconfirmed |
| NVIDIA GeForce RTX 5090 D v2 | 3840x2160 | AMD Ryzen 7 9700X 8-Core Processor (16 threads) | 2.0.0-custom+119c26a49 / 1.4.3 | High-end desktop (100) | off | 5 active (includes ZGW) | 89.7 | 75.5 / 71.4 | scene: location unconfirmed |

</details>
<!-- BENCH_TABLE_END -->

## Our own measurements

Players' own measurements on real hardware are in [Community performance](#community-performance) below; add yours
with **Ctrl+F11**.

**ZGW speed profile.** With ZGW on game 1.2.1, frame times fell by 6–14% in repeated tests. Lower
numbers mean faster frames. Game 1.4.3 kept its earlier profile.

| Scene | Release 1.4.2 | Release 1.4.3 |
|---|---:|---:|
| Lookout Landing | 7.3 ms | 6.9 ms |
| Hyrule Field | 6.2 ms | 5.7 ms |
| Tall grass | 5.8 ms | 5.0 ms |

[Release notes and test details](../CHANGELOG.md#143--2026-12-13)

<details>
<summary>Measurements and test conditions</summary>

GPU time of one frame of the cave test scene on an RTX 4090 at native 3840×2160, from the in-game profiler:

| Scenario | GPU ms at 4K | What it adds |
|---|---:|---|
| **Every added option off** | **5.30** | — |
| **+ SSR/SSGI, XeGTAO, SMAA and colour grading** | **10.51** | +5.21 ms |

MSAA is left out on purpose: 4x costs 8.52 ms, more than the screen-space techniques combined. These are GPU times only;
the profiled frame was 20.7 ms of GPU work inside a 39.5 ms frame.

`python tools/perf_estimate.py --table` prints estimates for 14 cards at any resolution (1440p costs about 0.44× the 4K
figure, 1080p 0.25×). How the numbers were measured and how to replace them with your own:
[docs/frame-times.md](frame-times.md).

</details>
