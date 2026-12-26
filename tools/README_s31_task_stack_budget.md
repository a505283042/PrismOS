# P1.3.3.5c.2b.1c.4b.2 — Task Stack Budget & APP Memory Lifecycle

Base: Memory Profiler, 29dc1ab. This revision conservatively targets the
measured S31 workload; it does not resize PCM decoder, media, render, audio
prefetch, watchdog, LCD DMA or I2S DMA stacks/buffers.

## Changes and rollback

The board Kconfig option `ASTER_S31_TASK_STACK_BUDGET` defaults on:

* APP/UI native VM worker: 24 -> 20 KiB.
* Firmware automatic-next worker: 12 -> 10 KiB.
* HIF2 CRC uses a temporary 4096-byte external allocation per verification
  (normal 4 KiB reads retained; shared file adapter provides the internal
  DMA bounce). On allocation failure, read using a 512-byte native stack
  buffer. The scratch is freed on success, CRC mismatch and read failure.
  No permanent PSRAM allocation or internal heap fallback is added.
* On menuconfig disable the budget option to restore previous stack sizes
  and CRC path. This does not change the guest WASM/AOT stack budget.
* `ASTER_S31_CONSOLE_HISTORY_LEN` defaults to 8 entries, independently
  configurable (4..64). Command size and REPL stack stay unchanged. This
  bounds REPL history; it is not proof the reported 44 B per capture was
  caused by the REPL. Compare repeated idle measurements before/after.

The theoretical resident native stack reduction is 6 KiB; CRC temporary
stack saving (3.5 KiB) is not another resident saving. Verify actual
internal/DMA free space and continuous blocks with the existing profiler.

## Opt-in lifecycle diagnostics

S31 replaces its unconditional APP HEAP TRACE output with opt-in structured
APP MEM records from the existing APP/UI owner. Normal APP entry/exit
performs no lifecycle heap scans or printing when trace is off. Existing
non-S31 legacy trace stays unchanged. The lifecycle feature is included in
the existing `ASTER_S31_MEMORY_PROFILER` board option.

Device console:
```
aster ui memory lifecycle on
aster ui memory lifecycle off
```
The flag is latched at the beginning of each APP cycle. Turning it off
mid-cycle allows that cycle to finish. Cycle IDs correlate APP entry, hide,
return from guest, APP manager transition, exit result, remount request and
first launcher idle pump. Immediate handoff explicitly records
`remount_skipped` rather than inventing a fully remounted launcher. All
heap pools are sequential snapshots; DMA overlaps internal. Audio-owned
playback is independent of guest APP lifetime. This change does not forcibly
release audio resources or a running asynchronous cover worker.

For manual capture, start on the FLUX home page and close other COM3 users:
```powershell
py -3.13 tools/s31_app_memory_lifecycle.py --port COM3 --cycles 3 --timeout 180 --label flux-app-cycle --output artifacts/memory-profiler/flux-app-cycle.json
```
After READY, open and exit the music APP on the device three times, with
several seconds of idle between cycles, either with playback stopped or a
single ongoing track. Do not mix the two states in one run. The tool enables
trace and requests OFF at the end, confirms the response and writes JSON
and raw log. It never launches/stops the APP or changes audio. If OFF cannot
be verified, run the device console command above manually. Use `--log`
for offline parsing. CAPTURED denotes complete cycles with successful app
results; it is not a memory leak pass. Use a stable later heap capture for
settled remount. Skipped remounts and nonzero guest result require review.

## Acceptance on hardware

1. Verify generated SDK config has both ASTER_S31_TASK_STACK_BUDGET and
   ASTER_S31_CONSOLE_HISTORY_LEN=8; build and flash from the prior build dir.
2. While idle, collect e.g. 16 heap samples at 3-second intervals to see
   whether the earlier 44 B/sample drift plateaus.
3. Run a single stopped-state task scan and one separate live scan after
   manually exercising next/previous and automatic EOF transitions.
   A live scan may perturb audio. Do not assess audio while it is running.
4. Repeat ongoing 96 kHz FLAC with the same APP foreground configuration
   and use s31_fairy_baseline.py for independent Audio QoS/historical PCM
   comparison; leave lifecycle tracing off during that acceptance.
5. Use the three-cycle lifecycle capture to compare before/after and then
   a heap-only capture after final exit. Repeat later with Fairy/MP3 only
   as necessary; avoid interpreting a first-pump snapshot as fully settled.

The previous 31 KiB largest block while playing is not enough evidence to
change the allocation order or lower I2S DMA. Instrumentation should first
identify the retained pools. Future budget changes require more varied APP,
codec, graphics, watchdog and auto-next paths.

Host regression commands:
```sh
python -m unittest discover -s tests -p test_hifi_playlist.py -v
python -m unittest discover -s tests -p test_s31_memory_profiler.py -v
python -m unittest discover -s tests -p test_s31_app_memory_lifecycle.py -v
```
These exercise actual C CRC and profiler source against mocks, not an
ESP-IDF target link or S31 real-time test.
