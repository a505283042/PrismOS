# P1.3.3.5c.2b.1c.4b.2d — S31 DMA Memory Planner

Diagnostic first: preserve the accepted audio configuration and allocation order.
Enable with `-DPRISM_ENABLE_S31_DMA_PLANNER=ON` (default OFF). Does not reserve
DMA or modify I2S clocks, PCM prime, DMA descriptors, task stack budgets or
audio resource priority. The 128-record temporary table is PSRAM-only and
released by clear. No heap scans in the steady write/decode loops or ISR.
Heap scans at lifecycle boundaries can perturb startup timing; do not treat
this as audio QoS acceptance.

## Real hardware

From the PrismOS Windows PowerShell (not the device shell), close any serial
monitor and stop music. Start in FLUX, run:

```powershell
py -3.13 tools/s31_dma_planner.py --port COM3 --seconds 45 --expect-rate 96000 --label flux-flac96-dma --output artifacts/dma-planner/flux-flac96.json
```

Start the same 96 kHz/24-bit FLAC after "Recording", let it play, then stop
at least five seconds before the end. Do not swap themes or songs during
this first capture. Repeat separately on Fairy if desired. The script stops
and dumps the recorder, writes the raw serial log and JSON and clears the
capture. It does not operate the player. If cleanup fails, use the commands
below. A 45-second capture normally fits a single playback lifecycle;
avoid repeated seek/pause/switch operations, which can exceed 128 records.

Device shell commands (close the Python serial tool first):

```text
aster ui dma-plan status
aster ui dma-plan start
aster ui dma-plan stop
aster ui dma-plan dump
aster ui dma-plan clear
```

Start refuses an existing retained capture; dump requires a stopped capture;
clear refuses active capture. Offline parse:
`py -3.13 tools/s31_dma_planner.py --log capture.serial.txt --label replay --output replay.json`.

## Interpretation

- internal = INTERNAL|8BIT; dma = INTERNAL|DMA|8BIT; psram = SPIRAM|8BIT.
  These capability pools overlap, not additive. Largest/free is contiguity,
  not a true percent fragmentation.
- `value` is requested stack or buffer bytes for task/ring stages, configured
  payload bytes for I2S driver channel/std/shutdown, sample rate in Hz for
  output/open stages, otherwise zero. Driver result is raw esp_err_t for
  I2S calls and common errno elsewhere.
- Before/after media task, decoder, compressed prefetch, PCM ring and decode
  task, native I2S new channel/std initialization and teardown identify
  possible allocation windows. Task join does not prove idle-task reclaim
  is finished. Stop snapshot after settling is useful.
- The report includes paired phase intervals, minimum observed headroom and start-to-stop net deltas. These intervals may contain nested operations and concurrent allocations; do not sum them.
- Samples across pools and across cores are not atomic; publication order
  can differ from start timestamp. Adjacent non-overlap deltas are clues,
  not exact per-allocation accounting. A large negative delta is not proof
  of fragmentation or allocation failure. Use repeatable A/B evidence
  before proposing order changes.
- CAPTURED means an intact trace with a successful recorded wired playback
  lifecycle. REVIEW means overflow, missing lifecycle, or nonzero result.
  Neither is a QoS certification. Check normal audio acceptance separately.
- Rebuild with `-DPRISM_ENABLE_S31_DMA_PLANNER=OFF` for uninstrumented timing.

Host regression: `python -m unittest discover -s tests -p test_s31_dma_planner.py`.
