/* SPDX-License-Identifier: MIT */
#ifndef ASTER_MEDIA_H
#define ASTER_MEDIA_H
#include <stdint.h>
#include <stddef.h>
#define ASTER_MEDIA_OUTPUT_SYSTEM 0u
#define ASTER_MEDIA_IDLE 0u
#define ASTER_MEDIA_OPENING 1u
#define ASTER_MEDIA_PLAYING 2u
#define ASTER_MEDIA_PAUSED 3u
#define ASTER_MEDIA_ENDED 4u
#define ASTER_MEDIA_ERROR 5u
#define ASTER_MEDIA_STOPPING 6u
#define ASTER_MEDIA_PATH_MAX 256u
/* Internal terminal error origin; zero = none. */
enum { ASTER_MEDIA_ERR_NONE, ASTER_MEDIA_ERR_DECODER_OPEN, ASTER_MEDIA_ERR_SCRATCH,
 ASTER_MEDIA_ERR_SEEK, ASTER_MEDIA_ERR_OUTPUT_OPEN, ASTER_MEDIA_ERR_DECODE,
 ASTER_MEDIA_ERR_WRITE, ASTER_MEDIA_ERR_DRAIN, ASTER_MEDIA_ERR_CLOSE, ASTER_MEDIA_ERR_ROUTE,
 ASTER_MEDIA_ERR_TASK };
typedef struct {
 uint32_t size,version,state,rate,channels,bits,codec,endpoint;
 int32_t error;
 uint64_t frame,total_frames;
 size_t decoder_bytes,decoder_peak;
 char path[ASTER_MEDIA_PATH_MAX];
 /* Internal telemetry; no guest ABI. Scoped to session, not DMA underruns. */
 uint32_t session, seeks, decode_calls, decode_max_us, write_calls, write_max_us, write_eagain;
 uint32_t direct_reads, direct_max_us, index_reads, index_max_us;
 uint64_t decode_us, write_us, direct_us, index_us;
 uint32_t pcm_active, pcm_capacity_frames, pcm_prime_frames, pcm_buffered_frames;
 uint32_t pcm_min_frames, pcm_empty_events, pcm_empty_max_us, pcm_fallback, pcm_live_bytes;
 uint32_t error_stage, pcm_fallback_reason, decoder_alloc_fail_reason;
 size_t decoder_alloc_fail_bytes, decoder_alloc_fail_live;
} aster_media_snapshot_t;
/* Internal system-owned session: survives a VM/UI exit. Boot init is optional
 * and creates no task. Start/control never perform file I/O on the caller.
 * Native negative errno, not public APP ABI. */
int aster_media_init(void);
/* Endpoint zero follows the system output. A newly available output takes
 * over at a PCM block boundary. Explicitly addressed sessions stay pinned. */
int aster_media_play(const char *path,uint32_t endpoint);
void aster_media_set_default_output(uint32_t endpoint);
int aster_media_pause(void);
int aster_media_resume(void);
int aster_media_seek(uint32_t milliseconds);
int aster_media_stop(void);
int aster_media_stop_output(uint32_t endpoint);
int aster_media_snapshot(aster_media_snapshot_t *out);
#endif

