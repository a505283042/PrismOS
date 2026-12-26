# P1.3.3.5c.2b.1c.4b.2d.2 — Audio Task Memory Placement

Base 2d.1: both 96 kHz FLAC captures completed full media teardown and
restored the 82 KiB largest DMA block; user confirmed no audible stutter.
Keep I2S DMA-first admission, 384 KiB PCM ring, 16 DMA descriptors, APLL,
watermark QoS, playback priority and all other stack sizes unchanged.

## Build modes

S31-only CMake cache variable `PRISM_S31_PCM_STACK_MODE`:
- `internal` (default): existing 12 KiB PCM task stack, no experiment.
- `psram-prefer`: same 12 KiB stack, explicit PSRAM WithCaps allocation
  when supported and budgeted. If external allocation is refused, fails,
  or the ESP-IDF configuration lacks support, create the same 12 KiB
  stack internally instead. No global external stack setting is enabled.
- `internal-8k`: independent conservative 8 KiB internal stack A/B;
  do not combine with PSRAM migration. A previous local FLAC watermark
  of 10,236 bytes free on a 12 KiB PCM task suggests headroom, but does
  not establish a worst-case bound. Validate this separately.

Only the PCM producer for 88.2/96 kHz native FLAC under /SD:/music/ or
/SD/music/ may request experimental placement. Reject empty/traversal
components and other file mounts/codecs. Media/output, compressed prefetch,
WiFi, app, NVS/flash and other task stacks keep normal placement. The backend
also checks the exact PCM task name; no global heap override. The strict
PSRAM stack request uses explicit capabilities, a 512 KiB free PSRAM reserve
and a 256-byte contiguous-block margin. Free/contiguous tests are advisory.

ESP-IDF 6.1 external RAM guide:
https://docs.espressif.com/projects/esp-idf/en/release-v6.1/esp32s31/api-guides/external-ram.html
Flash cache-disabled execution cannot access PSRAM. The PCM path uses
decoder arithmetic, normal task synchronization, SD filesystem I/O (SD
DMA bounce buffer), and optional compressed prefetch lifecycle; it does not
intentionally call flash/NVS/OTA operations. This is an audit of PrismOS
code paths, **not a certification of all ESP-IDF/SD driver paths or cache
interactions**. Test only the known local FLAC first; avoid settings writes,
OTA, USB storage transitions or stress while testing. A runtime panic cannot
be recovered by allocation fallback. Reflash the internal profile if needed.

The WithCaps task gives its completion semaphore only after the decoder
entry returns and then parks; its internal-stack owner suspends it, waits
until neither core runs it, and calls vTaskDeleteWithCaps. A timed-out join
keeps the record. The old dynamic task path retains regular vTaskDelete.
No self-deletion or permanent PSRAM stack pool. TCB remains internal.
Support requires non-SMP ESP-IDF FreeRTOS static allocation and
CONFIG_FREERTOS_TASK_CREATE_ALLOW_EXT_MEM. If unavailable, fallback is
observable and not a successful PSRAM experiment.

## Device acceptance

Build with DMA planner ON, DMA-aware allocator ON, and
`-DPRISM_S31_PCM_STACK_MODE=psram-prefer`. Same 96 kHz FLAC under the music
mount, local wired output, close serial monitor. Example:

```powershell
py -3.13 tools/s31_dma_planner.py --port COM3 --seconds 45 --auto-stop --expect-rate 96000 --expect-stack psram --label flux-pcm-psram --output artifacts/dma-planner/flux-pcm-psram.json
```

When Recording appears start the song manually. Tool stops before capture
ends and checks task join. Repeat on Fairy. Inspect:
- `pcm_stack_placements`: actual backend-selected placement and bytes, not
  inferred merely from a heap delta.
- `pcm_stack_watermarks`: exit-time lowest unused stack bytes, if provided.
  A missing mark or <1 KiB reserve flags REVIEW with --expect-stack.
- `minimum_observed`, `phase_intervals`, teardown, `capture_net_delta`.
  APP state must match for comparisons. A 12 KiB requested stack relocation
  is not a guarantee of 12 KiB net DMA improvement.
- No glitches, slow starts, unexpected stop/panic. Actual audio timing must
  be verified separately with the planner OFF. Brief manual pause/seek/
  resume and stop after initial clean capture; no 100-cycle stress required.

Fallback profile: build with `-DPRISM_S31_PCM_STACK_MODE=internal`.
Optional separate 8 KiB experiment: `-DPRISM_S31_PCM_STACK_MODE=internal-8k`,
then `--expect-stack internal-8k`. Do not reduce the stack if watermarks
or decode behavior regress.

## Host validation

`python -m unittest discover -s tests -p test_s31_audio_task_placement.py`
mocks ESP-IDF API calls and checks task eligibility, DMA-independent stack
budget, fallback, delayed cross-core reap, timeout ownership, and report
validation. PCM suite additionally verifies requested placement for real
FLAC using pthread host stubs. Host simulation cannot validate ESP-IDF
cache behavior, S31 scheduling or actual PSRAM stack residence; only a
successful target build and real hardware capture can.
