# P1.3.3.5c.2b.1c.4b.1 — PrismOS Memory Profiler

## Scope

FakePod S31 diagnostic-only feature, independent of the Fairy theme. No new
worker, periodic timer, heap tracing hook, task stack resizing or changes to
audio/animation scheduling. The board Kconfig option
`ASTER_S31_MEMORY_PROFILER` defaults on and selects FreeRTOS trace-facility
support (small task-control-block bookkeeping overhead). It can be disabled in
menuconfig to remove the profiler. Existing S31 build directory and audio
CMake settings may be reused; verify that generated sdkconfig.h contains both
`CONFIG_ASTER_S31_MEMORY_PROFILER 1` and
`CONFIG_FREERTOS_USE_TRACE_FACILITY 1`.

## Console commands (device shell)

* `aster ui memory heap`: captures three capability pools and returns; safe
  default for playback diagnostics. Heap calls can still briefly take allocator
  locks; no real-time performance guarantee.
* `aster ui memory tasks`: one task stack snapshot, refuses if the native
  local/BT player state is not IDLE or cannot be verified. Stop music and
  avoid changing routes/APPS concurrently.
* `aster ui memory tasks-live`: explicit single-shot snapshot even while
  playing. WARNING: FreeRTOS's task enumeration can briefly delay scheduling
  and cause audio disturbance. Do not run in a QoS acceptance capture.
* `aster ui memory tasks aster_vm`: optional known task-name hint.
  The live variant also accepts the hint. FreeRTOS names are limited by
  configMAX_TASK_NAME_LEN; common longer configured names are resolved using
  their truncated runtime name.

Task enumeration uses bounded, temporary PSRAM storage, not a permanent
table or internal-heap fallback. It returns an explicit failure if task count
changes beyond available capacity or allocation fails. All available task
records are emitted with IDs and byte watermarks. On SMP a TaskStatus_t name
pointer can become invalid after the scheduler releases its locks, so the
profiler never dereferences those pointers. Known name lookups are hints;
unknown tasks are still listed by ID. More aliases can be added as verified.

## PC capture (PowerShell, not device shell)

Close the serial monitor before using COM3. Python 3.13 with pyserial:

```powershell
py -3.13 tools/s31_memory_profiler.py --port COM3 --mode heap --samples 15 --interval 3 --label flux-flac96 --output artifacts/memory-profiler/flux-flac96.json
py -3.13 tools/s31_memory_profiler.py --port COM3 --mode tasks --label flux-idle-stacks --output artifacts/memory-profiler/flux-idle-stacks.json
```

Optional, after the regular playback acceptance has finished:

```powershell
py -3.13 tools/s31_memory_profiler.py --port COM3 --mode tasks-live --label flac96-live-stacks --output artifacts/memory-profiler/flac96-live-stacks.json
```

A task snapshot is always single-shot; repeat only heap mode. The PC tool saves
raw serial logs alongside JSON. Use `--log path.log` instead of `--port COM3`
for offline parsing; optional `--baseline earlier.json` reports heap deltas.
A complete capture is CAPTURED, a firmware refusal is REVIEW, and a corrupt,
missing or incomplete response is INCOMPLETE. The stack thresholds of 512 and
1024 bytes are review hints, not automatic failure/resize thresholds.

## Interpretation / acceptance

* Compare ordinary internal and internal DMA separately. They overlap: never
  add their totals together. PSRAM is a separate eligible pool.
* `largest_permille` is 1000 x largest/free (0 when no bytes are free).
  It is a contiguity indicator, not a fragmentation percentage: eligible heap
  regions may be physically separate. The minimum-free counter is allocator
  history, not an instantaneous system-wide minimum.
* Heaps are sampled before temporary task storage; capability-pool samples
  are sequential rather than atomic. `scratch_bytes` is the requested task
  array bytes, not total profiler overhead. `scan_us` measures task enumeration
  only, not formatting, alias lookups or serial transport.
* `stack_min_bytes` is the historical minimum remaining stack for a currently
  observed task. No configured stack capacity is inferred from it. A stopped
  media session may have destroyed some audio tasks; a single explicit live
  snapshot is useful when necessary.
* Measure with the same music, theme and APP state; do not assume numeric task
  IDs survive boots. Avoid resizing task stacks from one observation.
* Review the audio baseline separately (PCM empty events, software playback
  progress, subjective listening). Memory profiler captures do not measure DAC
  underruns or UI responsiveness.

Host tests:

```sh
python -m unittest discover -s tests -p test_s31_memory_profiler.py -v
```

The tests compile actual profiler C against a mock IDF, including trace off,
busy playback refusal, explicit live mode, inadequate PSRAM, task count change,
unsafe task-name pointers, and parser validation. Actual ESP-IDF build/link
and S31 stress/latency still require hardware validation.
