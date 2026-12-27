# RD03 performance and verification

The host benchmarks compare baseline commit `93ca3e4` with [v0.15.18](https://github.com/halfmanbear/S3-Radar-360/releases/tag/v0.15.18) at commit `4d2f468`. The separate hardware check below covers an OTA upgrade from v0.15.17.

## RD03 hardware verification

The v0.15.17 updater let the first confirmation window expire. A physical tap authorised a second request. The radar accepted the local PRU1 package, restarted and reported v0.15.18. The published package matches the tested file, with SHA-256 `b485fbb4ead3de0d6a6b55aaa541d2c6c3cb2d3bef8089ae544126881bfabd6a`.

| Observation | Result after restart |
|---|---|
| Running app size | 2,643,968 bytes, matching the release app |
| Boot health | Safe mode off, zero consecutive abnormal restarts |
| Aircraft feed | One successful fetch by seven seconds of uptime |
| Display | Retained DMA, about 13 FPS at 22 seconds of uptime |
| Visual check | Owner reported the display looked good |

These readings confirm that the radar resumed operation. The FPS sample is too short for a sustained performance comparison. The upgrade exercised the previous firmware’s tap prompt. The new release notification and confirmation flow still needs an end-to-end test on a device running v0.15.18.

## Weather and display

Each row covers 10,200 locations, every two degrees of latitude from −84° to 84° and every three degrees of longitude starting at −180°. Counts use the actual projected raster dimensions. They exclude timeline requests, cache hits and retries. Locations are equally weighted, so the means do not represent a particular user's traffic.

| Range | Mean tiles before | Mean tiles after | Peak before → after | Cached draw before (µs) | Cached draw after (µs) |
|---:|---:|---:|---:|---:|---:|
| 5 km | 1.258 | 1.258 | 4 → 4 | 266.63 | 115.51 |
| 10 km | 1.438 | 1.438 | 4 → 4 | 252.85 | 110.05 |
| 15 km | 1.751 | 1.751 | 6 → 6 | 243.08 | 101.06 |
| 25 km | 2.235 | 2.235 | 9 → 9 | 238.61 | 101.46 |
| 50 km | 3.407 | 1.958 | 9 → 4 | 261.40 | 111.58 |
| 100 km | 5.495 | 2.751 | 9 → 4 | 264.25 | 109.54 |
| 200 km | 5.393 | 2.747 | 9 → 4 | 273.76 | 108.73 |

The mean number of tiles fell by 42.5%, 49.9% and 49.1% at the three wide ranges. The seven-frame maximum dropped from 63 to 28 tiles. At the unchanged 650 ms minimum spacing, the first and last request starts in those maximum-size passes are at least 40.30 s and 17.55 s apart respectively. These are spacing calculations. **The 40% wall-clock loading target remains unverified.** HTTPS latency, server keep-alive, PNG content and concurrent requests affect actual loading.

The display comparison uses the same LovyanGFX host renderer with retained display enabled, a fixed six-aircraft Heathrow feed, synthetic weather, clock and sweep disabled. Each value is the median of three runs of 200 warm draws. The simulated clock advances 5 ms per draw. The baseline received the same timing loop. Host timing includes the preview's synthetic weather sampling. Physical SPI, DMA, network and PNG transfers are outside this measurement.

Run from a built checkout with the compiler and preview dependencies in the README.

```sh
tools/host_tests/run.sh
python3 tools/host_tests/display.py
python3 tools/host_tests/benchmark.py
python3 scripts/update_readme_images.py --check
```

For the old tile counts, compile `tools/host_tests/weather_bench.cpp` with `-std=c++17 -O2 -DBASELINE` and the original checkout's include directory. For the old drawing numbers, add the C3_BENCH timing block and chrono include to the original host_main.cpp, build that preview with `RD03_FAST_DISPLAY=1` and pass its executable to benchmark.py with `--baseline`.

## Memory and size

| Metric in bytes | Original | v0.15.18 |
|---|---:|---:|
| PlatformIO flash usage | 2,634,481 | 2,643,597 |
| PlatformIO static RAM | 113,872 | 115,800 |
| Fixed weather PSRAM allocation | 521,344 | 390,272 |
| Wide map mask in PSRAM | 0 | 16,200 |

The weather allocation holds nine 120 × 120 RGB565 rasters and a 128 KiB response buffer. The removed full-tile buffer saved 131,072 bytes. The new two-axis sample lookup uses 1,024 bytes of static RAM, included above. The map allocates its bit mask once on first use. These numbers exclude dynamic TLS, decoder and JSON allocations. Peak live memory and long-run heap stability require a board.

The actual app file is 2,643,968 bytes, leaving 501,760 bytes in a 3 MiB slot. The app bytes match the merged image at 0x10000 and the PRU1 payload at offset 88. The package digest and declared length were checked. The [release checksums](https://github.com/halfmanbear/S3-Radar-360/releases/download/v0.15.18/s3-radar-360-v0.15.18.sha256) cover the published serial image and OTA package. Rebuilding can change image hashes.

## Hardware checks still required

For paired measurements, compare the baseline and v0.15.18 on the same RD03 with identical settings, Wi-Fi and location. Preserve a full verified backup and use the existing OTA layout.

1. Check cold start, panel alignment at 0°, backlight, normal button gestures, Wi-Fi recovery and settings persistence. Verify serial recovery separately.
2. Time first visible rain and the start of playback for cold and warm loads at each range. Compare at least five paired trials per range. Test range changes and panning during requests, stale frames, reconnection and snow/hail colours. Check the 750 ms frame interval and 1,500 ms final hold.
3. Compare dense traffic, labels, trails, map changes, sweep, daylight switching and weather while viewing the web page. Record FPS, updated pixels, preparation, rendering and transfer time. Compare the [15 host views](images/wide.png) with the panel.
4. Sample `GET /api/state?profile=1` under load and over a 24-hour soak. Each `health.profile` row gives call count, last and peak elapsed microseconds, then sampled task stack high-water free bytes. Feed parsing includes stream reads. Selection covers filtering and ranking. Tile includes timeline HTTP requests. Frame includes spacing and decoding. State reports the preceding completed request. Compare with free internal RAM, largest block, PSRAM, heap minimum and idle percentages. Do not shrink task stacks without worst-case observations.
5. Verify HTTPS release checks and certificate validation, retry backoff, the daily interval and continued aircraft refresh during checks. Confirm no asset request occurs before approval. Test expiration, a changed file, an older PRU1 package, a missing asset and interrupted uploads. Verify successful boot confirmation and rollback on a controlled failed boot.
