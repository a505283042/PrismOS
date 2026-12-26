# P1.3.3.5c.2b.1b — audio-priority theme and APP loading

Base: 94ea9bf. APLL + 16x256 is unchanged. S31 opt-out:
`-DPRISM_ENABLE_AUDIO_PRIORITY_LOAD=OFF`.

- Optional theme prepare/cancel hooks run on the UI owner. FLUX stays onscreen
  while a single lower-priority worker prepares Fairy config, visible images,
  persistent pack handles and both first actor frames. Worker owns detached
  resources exclusively until a successful nonblocking join. Only the UI
  owner creates/publishes LVGL objects. Cancellation or preparation failure
  keeps old theme and closes/frees unpublished resources. No force-delete.
- Shared audio QoS policy checks the compressed prefetch window before each
  non-audio chunk (8 KiB; 75% watermark when active; 10-second bounded wait).
  Never wait for audio while holding the shared file lock. A single SD
  command or stat/open can still block; this is advisory, not an arbiter.
- APP runtime previously used one fread for the whole image. The same
  existing APP/UI owner now reads at most 8 KiB per iteration with audio
  yielding and cancellation. WAMR validation/instantiation and guest UI
  init remain on their existing owner; this is not a fully asynchronous APP
  view transition, nor a guest/player-specific change.
- Direct Fairy remount (after exiting APP) and paused day/night update still
  use the existing synchronous owner, with chunked/QoS reads. Active
  day/night behavior remains unchanged. Steady-state PRAP read is unchanged.
- FAIRY THEME preparing/prepare_us/commit_us/prepare_elapsed_us are optional.
  During detached preparation the Fairy bitmap/pack diagnostic represents
  the last stable owner snapshot (not the worker's in-progress allocations).
  APP LOAD logs file read duration separately. No DMA-occupancy proof.
- Baseline tool supports --min-switches, --require-app-entry and
  --max-interval-progress-gap-ms; report per interval and transition counts.
  Do not pass --expect-theme or --require-pack for mixed-theme captures.
  Keep each APP open across one sample. Final capture must be out of staging.
  Compare audible results too, as sampled PCM progress can miss short stalls.

Hardware acceptance pending: same 96/24 FLAC, alternate FLUX/Fairy 20 times
with full transitions, then enter and exit the player from FLUX repeatedly,
44.1 MP3 regression, cancel while loading and remove unavailable resources.
Check internal heap after returning FLUX and close handles after cancellation.
