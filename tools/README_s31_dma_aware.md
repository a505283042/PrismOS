# P1.3.3.5c.2b.1c.4b.2d.1 — DMA-aware allocation experiment

Base: P1.3.3.5c.2b.1c.4b.2d. The two submitted traces measured ~31 KiB
largest DMA block while playing. I2S STD initialization used ~32 KiB, and
the three audio task stacks were allocated from DMA-capable internal RAM.
Neither trace contained full media task cleanup, so neither establishes an
audio memory leak.

## Design

`-DPRISM_ENABLE_S31_DMA_AWARE_ALLOC=ON` (default OFF) enables on S31:
- At new high-rate native wired PCM producer startup, compare DMA free and
  largest block with configured I2S payload + 12 KiB PCM task + 4 KiB margin.
  Require another 24 KiB free after the estimated allocations. This is an
  advisory snapshot, not an allocation guarantee or hard audio admission rule.
- When admitted, open wired output before creating PCM producer, then keep
  a separate PCM prime gate even though output ownership is established.
  The S31 native driver does not start TX until native_write preloads DMA.
  Codec setup can occur earlier; validate startup/stop/pause sound on device.
- If admission fails or early open fails, keep the legacy producer-first order.
  If producer creation fails after early open, close the output and retry the
  producer once in legacy order before existing synchronous fallback.
- Hardware JPEG cover decode is optional: when internal DMA free <48 KiB or
  largest <16 KiB, return existing unsupported result (software fallback).
  Check before starting and again before JPEG engine initialization. This is
  not a hard reservation; the software fallback can still use resources.
- Same PCM 384 KiB, I2S 16 descriptors ×256 frames, task stack sizes, APLL and
  PCM watermark QoS. No external task stacks, no permanent DMA reservation.
  ESP-IDF 6.1 warns external stack memory is inaccessible with disabled cache;
  CPU-only stack migration needs a separate audited experiment.
- Ordering can improve layout, but cannot directly reclaim the 28 KiB task
  stacks. No automatic claim of free-RAM increase. The 24/48/16 KiB thresholds
  are initial test policy, not measured platform guarantees.

## True stop test

Build with both `PRISM_ENABLE_S31_DMA_AWARE_ALLOC=ON` and
`PRISM_ENABLE_S31_DMA_PLANNER=ON`. Close serial monitor. Use FLUX, local wired
mode, then run (PowerShell):

```powershell
py -3.13 tools/s31_dma_planner.py --port COM3 --seconds 45 --auto-stop --expect-rate 96000 --label flux-dma-aware --output artifacts/dma-planner/flux-dma-aware.json
```

The explicit --auto-stop option stops local playback before capture, waits for
idle, starts recording, then stops playback ~5 seconds before the end.
Start the same 96 kHz FLAC manually after Recording; do not pause or switch
tracks during capture. Script polls player state and gives the idle task
five seconds to reclaim dynamic FreeRTOS stacks, then dumps the report.
It refuses Bluetooth playback. Auto-stop uses the public player service so
that autoplay intent is canceled; manual stop/legacy script remain available.
Repeat for Fairy in a separate capture. Rebuild with allocator OFF and planner
ON for a controlled baseline if comparing complete start-to-stop traces.
Rebuild planner OFF for real audio QoS timing.

New report fields early_open_sessions and early_primed_sessions indicate
successful early opening and prime gate entry; compare i2s_std_after vs
pcm_task_before and captured peak/lowest headroom. Auto-stop requires a
completed session with media_task_joined. Review raw trace for any operation
failure, cancellation or multiple sessions. Compare like-for-like APP state;
free RAM after APP opening can differ from the desktop baseline.

## Tests

Host policy boundaries, existing planner tests, PCM lifecycle with early
opening (including real FLAC decode), prime gate, early task failure retry,
pause/seek/route/stop and legacy configuration regression. ESP32-S31 firmware
build, actual driver timing, hardware audio and memory gains require device
verification. No 100-cycle pressure test required.
