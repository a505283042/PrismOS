# P1.3.3.5c.2b.1a — S31 native I2S clock / DMA tiers

Base: 7e743e2 (PRAP sequential reads). Reference: FakePod_S31 main
7537e5a3a09c7b6ffe0e57d62b5aba7d872841d8,
`src/audio/audio_rate_profile.h` and `src/drivers/audio/i2s_output.c`.
The reference uses APLL for high-rate output and a 26 x 256 tier at 96 kHz.
PrismOS starts conservatively at 16 x 256; no code is imported from the
reference. The existing 32-bit stereo physical TX format is unchanged.

| Rate | Default clock configuration | Descriptors x frames | PCM payload |
| --- | --- | --- | --- |
| 32 / 44.1 / 48 kHz | existing wiring default, 256x | 8 x 128 | 8 KiB |
| 88.2 / 96 kHz | APLL, 256x | 16 x 256 | 32 KiB |

High-rate A/B knobs (independent):
- `PRISM_ENABLE_S31_HIRES_APLL=ON/OFF`: APLL+256x or original default+128x.
- `PRISM_S31_HIRES_DMA_DESC=8/12/16/26`: respectively 8x128, 12x256,
  16x256, 26x256. At 96 kHz these are 10.67/32/42.67/69.33 ms of nominal
  PCM capacity and 8/24/32/52 KiB, excluding descriptor/driver overhead.
- Startup primes 75% of nominal capacity (rounded by actual write size,
  or earlier if DMA preload fills); short files enable TX at drain.
  Drain uses selected capacity and rate plus the existing 2 ms margin.
- On allocation/initialization failure the normal error path releases
  resources, rather than silently falling back to another profile.
- Only native wired S31 output is changed; low-rate, legacy TX/RX,
  Bluetooth and PRAP/SD prefetch are not retuned in this stage.

`aster ui fairy stats` includes optional FAIRY I2S fields (zero rate when
native TX is closed). Snapshot comes from a single atomic published rate,
without taking the audio hardware lock; the selected profile is immutable
per successfully opened native stream. Firmware configuration does not
measure clock frequency, DMA fill, or underruns. The capture script accepts
old logs; use `--expect-i2s-clock apll --expect-i2s-dma-desc 16
--expect-i2s-dma-frames 256` to reject missing or incorrect profiles.

Acceptance (pending actual device): same local 96 kHz/24-bit FLAC, same
volume/output, no seeks/track changes; wait until playing before sampling.
First FLUX only, then Fairy, then 44.1 kHz MP3 regression with
`--expect-i2s-clock default --expect-i2s-dma-desc 8
--expect-i2s-dma-frames 128`. Use the same observation window (60 seconds),
compare software PCM progress, compressed prefetch, audible glitches and
internal heap (including memory after stop). Target absolute software
progress gap <= 150 ms, no audible glitches, no playback errors.
If needed compare (OFF,8), (ON,8), (OFF,16), (ON,16) separately.
26 descriptors are optional and require confirming sufficient internal
DMA-capable heap; output-open failure is a failed test, not a pass.
Repeat play/stop and switching sample rates to check resource cleanup.
