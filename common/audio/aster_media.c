/* SPDX-License-Identifier: MIT */
#include "aster_media.h"
#include "prism_dma_planner.h"
#include "prism_dma_policy.h"
#include "prism_audio_task_policy.h"
#include "aster_audio_qos.h"
#include "aster_audio_decoder.h"
#include "aster_audio_output.h"
#include "aster_os.h"
#include "aster_power.h"
#include <string.h>
#include <errno.h>
#include <stdatomic.h>
#ifdef ASTER_S31_PCM_BUFFER
#include "aster_pcm_ring.h"
#endif
static aster_os_mutex_t lock;
static aster_os_task_t worker;
static aster_media_snapshot_t status;
static bool active, paused;
static uint32_t default_output = ASTER_AUDIO_OUTPUT_WIRED;
static bool follows_output, switch_pending;
static uint64_t seek_ms = UINT64_MAX;
static atomic_bool stopping;
static uint32_t session_sequence;

static void take(void)
{
    (void)aster_os_mutex_lock(&lock, ASTER_OS_WAIT_FOREVER);
}

static void give(void)
{
    (void)aster_os_mutex_unlock(&lock);
}

static bool cancelled(void *ctx)
{
    (void)ctx;
    return atomic_load(&stopping);
}

int aster_media_init(void)
{
    if (lock.handle)
        return 0;
    aster_audio_output_caps_t caps;
    int r = aster_audio_output_caps(ASTER_AUDIO_OUTPUT_WIRED, &caps);
    if (r)
        return r;
    r = aster_os_mutex_create(&lock);
    if (!r)
        status = (aster_media_snapshot_t){.size = sizeof(status), .version = 1};
    return r;
}

static int switch_output(uint32_t *current, bool *opened, uint32_t target,
                         const aster_audio_format_t *format)
{
    int close_error = 0;
    /* Open first. If the speaker disappears, the decoder and wired stream
     * can continue at exactly the same sample. */
    if (!aster_audio_output_open(target, format)) {
        if (*opened) {
            (void)aster_audio_output_drain(*current);
            close_error = aster_audio_output_close(*current);
        }
        if (!close_error) {
            *current = target;
            *opened = true;
            return 0;
        }
        (void)aster_audio_output_close(target);
    }
    take();
    status.endpoint = *current;
    give();
    return close_error;
}

#ifdef ASTER_S31_PCM_BUFFER
#ifndef ASTER_S31_PCM_BUFFER_KIB
#define ASTER_S31_PCM_BUFFER_KIB 384
#endif
#define PCM_TASK_STACK_BYTES 12288u
typedef struct {
    aster_pcm_ring_t ring;
    aster_os_task_t task;
    aster_audio_decoder_t *decoder;
    int32_t *data, *scratch;
    atomic_bool halt, pause;
    atomic_int terminal;
    bool enabled, waiting;
    uint32_t channels, prime, wait_start;
#ifdef ASTER_S31_AUDIO_TASK_PLACEMENT
    bool stack_trial;
#endif
} pcm_pipeline_t;

static void pcm_producer(void *arg)
{
    pcm_pipeline_t *p = arg;
    while (!atomic_load(&p->halt) && !atomic_load(&stopping)) {
        if (atomic_load(&p->pause) || aster_pcm_writable(&p->ring) < 512) {
            aster_os_sleep_ms(1);
            continue;
        }
        uint32_t begin = aster_os_cycle_us();
        int n = aster_audio_decoder_read(p->decoder, p->scratch, 512);
        uint32_t elapsed = aster_os_cycle_us() - begin;
        aster_audio_decoder_info_t info = {0};
        aster_audio_decoder_info(p->decoder, &info);
        take();
        status.decode_calls++;
        status.decode_us += elapsed;
        if (elapsed > status.decode_max_us) status.decode_max_us = elapsed;
        status.decoder_bytes = info.allocated;
        status.decoder_peak = info.peak_allocated;
        status.decoder_alloc_fail_reason = info.alloc_fail_reason;
        status.decoder_alloc_fail_bytes = info.alloc_fail_bytes;
        status.decoder_alloc_fail_live = info.alloc_fail_live;
        status.direct_reads = info.direct_reads;
        status.direct_us = info.direct_us;
        status.direct_max_us = info.direct_max_us;
        status.index_reads = info.index_reads;
        status.index_us = info.index_us;
        status.index_max_us = info.index_max_us;
        give();
        if (atomic_load(&p->halt) || atomic_load(&stopping)) break;
        if (n <= 0) {
            atomic_store(&p->terminal, n ? n : 1);
            break;
        }
        if (p->channels == 1)
            for (int i = n-1; i >= 0; --i)
                p->scratch[2*i+1] = p->scratch[2*i] = p->scratch[i];
        if (aster_pcm_push(&p->ring, p->scratch, (uint32_t)n) != (uint32_t)n) {
            atomic_store(&p->terminal, -EIO);
            break;
        }
    }
}

static void pcm_join(pcm_pipeline_t *p)
{
    if (!p->enabled) return;
    atomic_store(&p->halt, true);
    if (p->task.handle) {
        PRISM_DMA_POINT("pcm_join_before", 0, 0);
        while (p->task.handle && aster_os_task_join(&p->task, ASTER_OS_WAIT_FOREVER))
            aster_os_sleep_ms(1);
        PRISM_DMA_POINT("pcm_join_after", 0, 0);
#ifdef ASTER_S31_AUDIO_TASK_PLACEMENT
        if (p->stack_trial && p->task.stack_min_bytes != UINT32_MAX)
            PRISM_DMA_POINT("pcm_stack_min", 0, p->task.stack_min_bytes);
#endif
    }
    p->waiting = false;
}

static void pcm_release(pcm_pipeline_t *p)
{
    PRISM_DMA_POINT("pcm_release_before", 0, 0);
    pcm_join(p);
    aster_os_free_external(p->data);
    aster_os_free_external(p->scratch);
    p->data = p->scratch = NULL;
    p->enabled = false;
#ifdef ASTER_S31_AUDIO_QOS
    aster_audio_qos_publish(false,0,0);
#endif
    take();
    status.pcm_active = status.pcm_live_bytes = status.pcm_buffered_frames = 0;
    give();
    PRISM_DMA_POINT("pcm_release_after", 0, 0);
}

static void pcm_allocate(pcm_pipeline_t *p, aster_audio_decoder_t *decoder,
                         const aster_audio_decoder_info_t *info)
{
    const uint32_t bytes = ASTER_S31_PCM_BUFFER_KIB * 1024u;
    PRISM_DMA_POINT("pcm_ring_before", 0, bytes);
    p->data = aster_os_alloc_external(bytes);
    p->scratch = aster_os_alloc_external(512 * 2 * sizeof(int32_t));
    PRISM_DMA_POINT("pcm_ring_after", (!p->data || !p->scratch) ? -ENOMEM : 0, bytes);
    if (!p->data || !p->scratch) {
        pcm_release(p);
        take(); status.pcm_fallback = 1; status.pcm_fallback_reason=1; give();
        return;
    }
    p->decoder = decoder;
    p->channels = info->channels;
#ifdef ASTER_S31_AUDIO_TASK_PLACEMENT
    p->stack_trial = prism_pcm_stack_eligible(status.path, info->codec, info->rate);
#endif
    aster_pcm_ring_init(&p->ring, p->data, bytes/8);
    /* Start at 75%: ~384 ms at 96 kHz for the default ring. */
    p->prime = (bytes/8)*3/4;
    atomic_init(&p->halt, false);
    atomic_init(&p->pause, false);
    atomic_init(&p->terminal, 0);
    p->enabled = true;
#ifdef ASTER_S31_AUDIO_QOS
    aster_audio_qos_publish(true,0,p->ring.capacity);
#endif
    take();
    status.pcm_active = 1;
    status.pcm_capacity_frames = status.pcm_min_frames = bytes/8;
    status.pcm_prime_frames = p->prime;
    status.pcm_live_bytes = bytes + 512*2*sizeof(int32_t);
    give();
}

static int pcm_start(pcm_pipeline_t *p)
{
    if (p->task.handle) return 0;
    atomic_store(&p->halt, false);
    /* Below the existing priority-18 output worker. */
    aster_os_task_config_t cfg = {
        .name = "aster_pcm_decode", .stack_bytes = PCM_TASK_STACK_BYTES, .priority = 17, .core = -1};
#ifdef ASTER_S31_AUDIO_TASK_PLACEMENT
    if (p->stack_trial) {
        cfg.measure_stack = true;
#ifdef ASTER_S31_PCM_STACK_PSRAM
        cfg.stack_preference = ASTER_OS_STACK_PSRAM;
#else
        cfg.stack_bytes = 8u * 1024u;
#endif
        PRISM_DMA_POINT("pcm_stack_requested", 0, cfg.stack_bytes);
    }
#endif
    PRISM_DMA_POINT("pcm_task_before", 0, cfg.stack_bytes);
    int rc = aster_os_task_start(&p->task, &cfg, pcm_producer, p);
    PRISM_DMA_POINT("pcm_task_after", rc, cfg.stack_bytes);
#ifdef ASTER_S31_AUDIO_TASK_PLACEMENT
    if (!rc && p->stack_trial) {
        if (p->task.stack_actual == ASTER_OS_STACK_PSRAM)
            PRISM_DMA_POINT("pcm_stack_psram", 0, cfg.stack_bytes);
        else
            PRISM_DMA_POINT("pcm_stack_internal", 0, cfg.stack_bytes);
    }
#endif
    return rc;
}

static void pcm_sample(pcm_pipeline_t *p, bool empty)
{
    uint32_t fill = aster_pcm_readable(&p->ring);
#ifdef ASTER_S31_AUDIO_QOS
    aster_audio_qos_publish(true,fill,p->ring.capacity);
#endif
    uint32_t now = aster_os_cycle_us();
    take();
    status.pcm_buffered_frames = fill;
    if (fill < status.pcm_min_frames) status.pcm_min_frames = fill;
    if (empty && !p->waiting) {
        p->waiting = true;
        p->wait_start = now;
        status.pcm_empty_events++;
    }
    if (p->waiting) {
        uint32_t elapsed = now - p->wait_start;
        if (elapsed > status.pcm_empty_max_us) status.pcm_empty_max_us = elapsed;
        if (!empty) p->waiting = false;
    }
    give();
}
#endif

static void media_worker(void *ctx)
{
    (void)ctx;
    aster_audio_decoder_t *decoder = NULL;
    int32_t *pcm = NULL;
    bool opened = false;
    aster_audio_format_t format = {.size = sizeof(format),
                                   .version = 1,
                                   .channels = 2,
                                   .format = ASTER_AUDIO_PCM_S32LE,
                                   .flags = ASTER_AUDIO_OUTPUT_EXCLUSIVE};
    aster_audio_decoder_info_t info = {0};
    uint64_t position = 0;
#ifdef ASTER_S31_PCM_BUFFER
    pcm_pipeline_t pipe = {0};
#ifdef ASTER_S31_DMA_AWARE_ALLOC
    /* Open can reserve DMA before the producer exists, but never bypass
     * the PCM watermark. Native TX starts only after first-write preload. */
    bool dma_early_open = false;
#endif
#endif
    /* The path is fixed for this decoder. Only this worker changes the
     * current endpoint or performs output I/O. */
    uint32_t endpoint = status.endpoint;
    PRISM_DMA_POINT("decoder_open_before", 0, 0);
    int r = aster_audio_decoder_open(status.path, cancelled, NULL, &decoder);
    PRISM_DMA_POINT("decoder_open_after", r, 0);
    unsigned error_stage = r ? ASTER_MEDIA_ERR_DECODER_OPEN : ASTER_MEDIA_ERR_NONE;
    if (!r) {
        aster_audio_decoder_info(decoder, &info);
        format.rate = info.rate;
        PRISM_DMA_POINT("media_scratch_before", 0, 512 * 2 * sizeof(*pcm));
        pcm = aster_os_alloc_external(512 * 2 * sizeof(*pcm));
        PRISM_DMA_POINT("media_scratch_after", pcm ? 0 : -ENOMEM, 512 * 2 * sizeof(*pcm));
        if (!pcm) { r = -ENOMEM; error_stage = ASTER_MEDIA_ERR_SCRATCH; }
    }
    if (!r) {
        take();
        status.rate = info.rate;
        status.channels = info.channels;
        status.bits = info.bits;
        status.codec = info.codec;
        status.total_frames = info.frames;
        status.decoder_bytes = info.allocated;
        status.decoder_peak = info.peak_allocated;
        give();
    }
    #ifdef ASTER_S31_PCM_BUFFER
    if (!r && info.rate >= 88200 && endpoint == ASTER_AUDIO_OUTPUT_WIRED)
        pcm_allocate(&pipe, decoder, &info);
    #endif
    bool ended = false;
    while (!r && !atomic_load(&stopping)) {
        take();
        bool pause = paused;
        uint64_t seek = seek_ms;
        seek_ms = UINT64_MAX;
        uint32_t target = endpoint;
        if (switch_pending && !pause && seek == UINT64_MAX) {
            target = default_output;
            switch_pending = false;
            /* Reserve the destination so Bluetooth shutdown waits for an
             * in-flight open before releasing its audio queue. */
            status.endpoint = target;
        }
        give();
        if (target != endpoint) {
            r = switch_output(&endpoint, &opened, target, &format);
            if (r) { error_stage = ASTER_MEDIA_ERR_ROUTE; break; }
        }
        if (seek != UINT64_MAX) {
#if defined(ASTER_S31_PCM_BUFFER) && defined(ASTER_S31_DMA_AWARE_ALLOC)
            dma_early_open = false;
#endif
#ifdef ASTER_S31_PCM_BUFFER
            if (pipe.enabled) {
                #ifdef ASTER_S31_AUDIO_QOS
                aster_audio_qos_publish(true,0,pipe.ring.capacity);
                #endif
                pcm_join(&pipe);
                aster_pcm_ring_init(&pipe.ring, pipe.data, pipe.ring.capacity);
                atomic_store(&pipe.terminal, 0);
                take(); status.pcm_buffered_frames = 0; give();
            }
#endif
            if (opened) {
                r = aster_audio_output_close(endpoint);
                opened = false;
                if (r) { error_stage = ASTER_MEDIA_ERR_CLOSE; break; }
            }
            uint64_t frame = seek * info.rate / 1000;
            if (info.frames && frame > info.frames)
                frame = info.frames;
            r = aster_audio_decoder_seek(decoder, frame);
            if (r) { error_stage = ASTER_MEDIA_ERR_SEEK; break; }
            position = frame;
            take();
            status.frame = position;
            status.seeks++;
            give();
        }
        if (pause) {
#if defined(ASTER_S31_PCM_BUFFER) && defined(ASTER_S31_DMA_AWARE_ALLOC)
            dma_early_open = false;
#endif
#ifdef ASTER_S31_PCM_BUFFER
            if (pipe.enabled) { atomic_store(&pipe.pause, true); pipe.waiting = false; }
#ifdef ASTER_S31_AUDIO_QOS
            aster_audio_qos_publish(false,0,0);
#endif
#endif
            if (opened) {
                r = aster_audio_output_drain(endpoint);
                int closed = aster_audio_output_close(endpoint);
                opened = false;
                if (r) error_stage = ASTER_MEDIA_ERR_DRAIN;
                else if (closed) { r = closed; error_stage = ASTER_MEDIA_ERR_CLOSE; }
                if (r) break;
            }
            take();
            if (status.state != ASTER_MEDIA_STOPPING)
                status.state = ASTER_MEDIA_PAUSED;
            give();
            aster_os_sleep_ms(10);
            continue;
        }
#ifdef ASTER_S31_PCM_BUFFER
        if (pipe.enabled) {
            atomic_store(&pipe.pause, false);
#ifdef ASTER_S31_DMA_AWARE_ALLOC
            /* Attempt once per new producer, only for S31 native wired high
             * rate. A rejected budget or early open error uses legacy order. */
            if (!opened && !pipe.task.handle && endpoint == ASTER_AUDIO_OUTPUT_WIRED &&
                !atomic_load(&stopping) && prism_dma_early_admit(format.rate, PCM_TASK_STACK_BYTES)) {
                PRISM_DMA_POINT("dma_early_open_before", 0, format.rate);
                PRISM_DMA_POINT("output_open_before", 0, format.rate);
                int early = aster_audio_output_open(endpoint, &format);
                PRISM_DMA_POINT("output_open_after", early, format.rate);
                PRISM_DMA_POINT("dma_early_open_after", early, format.rate);
                if (!early) { opened = true; dma_early_open = true; }
            }
#endif
            if (pcm_start(&pipe)) {
#ifdef ASTER_S31_DMA_AWARE_ALLOC
                /* An early DMA reservation must not turn a working buffered
                 * path into synchronous fallback. Release and retry once. */
                if (dma_early_open) {
                    int closed = aster_audio_output_close(endpoint);
                    if (closed) { r = closed; error_stage = ASTER_MEDIA_ERR_CLOSE; break; }
                    opened = dma_early_open = false;
                    PRISM_DMA_POINT("dma_early_retry", 0, format.rate);
                    if (!pcm_start(&pipe)) continue;
                }
#endif
                pcm_release(&pipe);
                take(); status.pcm_fallback = 1; status.pcm_fallback_reason=2; give();
            }
        }
        if (pipe.enabled && (!opened
#ifdef ASTER_S31_DMA_AWARE_ALLOC
                             || dma_early_open
#endif
                             )) {
            int terminal = atomic_load(&pipe.terminal);
            uint32_t fill = aster_pcm_readable(&pipe.ring);
#ifdef ASTER_S31_AUDIO_QOS
            aster_audio_qos_publish(!terminal,fill,pipe.ring.capacity);
#endif
            take(); status.pcm_buffered_frames = fill; give();
            if (!terminal && fill < pipe.prime) {
                aster_os_sleep_ms(1);
                continue;
            }
            if (terminal && !fill) { r = terminal < 0 ? terminal : 0; if(r) error_stage=ASTER_MEDIA_ERR_DECODE; ended = terminal == 1; break; }
#ifdef ASTER_S31_DMA_AWARE_ALLOC
            if (dma_early_open) {
                PRISM_DMA_POINT("dma_early_primed", 0, fill);
                dma_early_open = false;
            }
#endif
        }
#endif
        if (!opened) {
            PRISM_DMA_POINT("output_open_before", 0, format.rate);
            r = aster_audio_output_open(endpoint, &format);
            PRISM_DMA_POINT("output_open_after", r, format.rate);
            if (r) { error_stage = ASTER_MEDIA_ERR_OUTPUT_OPEN; break; }
            opened = true;
        }
        take();
        if (status.state != ASTER_MEDIA_STOPPING)
            status.state = ASTER_MEDIA_PLAYING;
        give();
#ifdef ASTER_S31_AUDIO_PREFETCH
        uint32_t decode_begin = aster_os_cycle_us();
#endif
        bool buffered = false;
        int n;
#ifdef ASTER_S31_PCM_BUFFER
        buffered = pipe.enabled;
        if (buffered) {
            n = (int)aster_pcm_pop(&pipe.ring, pcm, 512);
            int terminal = atomic_load(&pipe.terminal);
            if (!n && terminal) n = (int)aster_pcm_pop(&pipe.ring, pcm, 512);
            if (!n && !terminal) {
                pcm_sample(&pipe, true);
                aster_os_sleep_ms(1);
                continue;
            }
            if (!n && terminal < 0) n = terminal;
            if (!terminal) pcm_sample(&pipe, false);
            else {
#ifdef ASTER_S31_AUDIO_QOS
                aster_audio_qos_publish(false,0,0);
#endif
                take(); status.pcm_buffered_frames = aster_pcm_readable(&pipe.ring); give();
            }
        } else
#endif
            n = aster_audio_decoder_read(decoder, pcm, 512);
#ifdef ASTER_S31_AUDIO_PREFETCH
        uint32_t decode_elapsed = aster_os_cycle_us() - decode_begin;
        uint32_t write_calls = 0, write_max = 0, write_retries = 0;
        uint64_t write_us = 0;
#endif
        if (n < 0) {
            r = n;
            error_stage = ASTER_MEDIA_ERR_DECODE;
            break;
        }
        if (!n) {
            ended = true;
            break;
        }
        if (!buffered && info.channels == 1)
            for (int i = n - 1; i >= 0; i--) {
                pcm[i * 2] = pcm[i];
                pcm[i * 2 + 1] = pcm[i];
            }
        unsigned sent = 0;
        while (sent < (unsigned)n && !atomic_load(&stopping)) {
#ifdef ASTER_S31_AUDIO_PREFETCH
            uint32_t write_begin = aster_os_cycle_us();
#endif
            int accepted =
                aster_audio_output_write(endpoint, pcm + sent * 2, (unsigned)n - sent);
#ifdef ASTER_S31_AUDIO_PREFETCH
            uint32_t write_elapsed = aster_os_cycle_us() - write_begin;
            write_calls++;
            write_us += write_elapsed;
            if (write_elapsed > write_max) write_max = write_elapsed;
            if (accepted == -EAGAIN) write_retries++;
#endif
            if (accepted == -EAGAIN) {
                aster_os_sleep_ms(1);
                continue;
            }
            if (accepted < 0) {
                r = accepted;
                error_stage = ASTER_MEDIA_ERR_WRITE;
                break;
            }
            sent += (unsigned)accepted;
        }
        position += sent;
        if (!buffered) aster_audio_decoder_info(decoder, &info);
        take();
        status.frame = position;
        if (!buffered) {
        status.decoder_bytes = info.allocated;
        status.decoder_peak = info.peak_allocated;
        }
#ifdef ASTER_S31_AUDIO_PREFETCH
        if (!buffered) {
        status.decode_calls++;
        status.decode_us += decode_elapsed;
        if (decode_elapsed > status.decode_max_us) status.decode_max_us = decode_elapsed;
        status.direct_reads = info.direct_reads;
        status.direct_us = info.direct_us;
        status.direct_max_us = info.direct_max_us;
        status.index_reads = info.index_reads;
        status.index_us = info.index_us;
        status.index_max_us = info.index_max_us;
        }
        status.write_calls += write_calls;
        status.write_us += write_us;
        if (write_max > status.write_max_us) status.write_max_us = write_max;
        status.write_eagain += write_retries;
#endif
        give();
    }
    PRISM_DMA_POINT("media_cleanup_before", r, 0);
    if (opened) {
        if (ended && !r) {
            int drained = aster_audio_output_drain(endpoint);
            if (drained) { r = drained; error_stage=ASTER_MEDIA_ERR_DRAIN; }
        }
        int closed = aster_audio_output_close(endpoint);
        if (!r && closed) { r = closed; error_stage=ASTER_MEDIA_ERR_CLOSE; }
    }
#ifdef ASTER_S31_PCM_BUFFER
    if (pipe.enabled) pcm_release(&pipe);
#endif
    /* Producer joined above: decoder info can now be sampled safely. */
    if (decoder) aster_audio_decoder_info(decoder,&info);
    PRISM_DMA_POINT("decoder_close_before", 0, 0);
    int closed = aster_audio_decoder_close(decoder);
    PRISM_DMA_POINT("decoder_close_after", closed, 0);
    if (!r && closed) { r = closed; error_stage=ASTER_MEDIA_ERR_CLOSE; }
    aster_os_free_external(pcm);
    PRISM_DMA_POINT("media_cleanup_after",
                    atomic_load(&stopping) && (r == -ECANCELED || r == -ENOTCONN) ? 0 : r, 0);
    take();
    if (atomic_load(&stopping) && (r == 0 || r == -ECANCELED || r == -ENOTCONN)) {
        status.state = ASTER_MEDIA_IDLE;
        status.error = 0;
    } else {
        status.state = r ? ASTER_MEDIA_ERROR : ASTER_MEDIA_ENDED;
        status.error = r;
        status.error_stage = r ? error_stage : ASTER_MEDIA_ERR_NONE;
    }
    if (info.alloc_fail_reason) {
        status.decoder_alloc_fail_reason=info.alloc_fail_reason;
        status.decoder_alloc_fail_bytes=info.alloc_fail_bytes;
        status.decoder_alloc_fail_live=info.alloc_fail_live;
    }
    status.decoder_bytes = 0;
    active = false;
    give();
}

/* Caller holds the session lock; new work is published in one operation. */
static int start_locked(const char *path, uint32_t endpoint, uint64_t initial_seek)
{
    if (aster_power_activity_closing() || active)
        return -EBUSY;
    int r = 0;
    if (worker.handle) {
        r = aster_os_task_join(&worker, 0);
        if (r)
            return -EBUSY;
        PRISM_DMA_POINT("media_task_joined", 0, 0);
    }
    follows_output = endpoint == ASTER_MEDIA_OUTPUT_SYSTEM;
    switch_pending = false;
    if (follows_output)
        endpoint = default_output;
    status = (aster_media_snapshot_t){
        .size = sizeof(status), .version = 1, .state = ASTER_MEDIA_OPENING, .endpoint = endpoint,
        .session = ++session_sequence};
    PRISM_DMA_SESSION(status.session);
    memcpy(status.path, path, strlen(path) + 1);
    paused = false;
    seek_ms = initial_seek;
    atomic_store(&stopping, false);
    active = true;
    const aster_os_task_config_t config = {
        .name = "aster_media", .stack_bytes = 12288, .priority = 18, .core = -1};
    PRISM_DMA_POINT("media_task_before", 0, config.stack_bytes);
    r = aster_os_task_start(&worker, &config, media_worker, NULL);
    PRISM_DMA_POINT("media_task_after", r, config.stack_bytes);
    if (r) {
        active = false;
        status.state = ASTER_MEDIA_ERROR;
        status.error = r;
        status.error_stage=ASTER_MEDIA_ERR_TASK;
    }
    return r;
}

int aster_media_play(const char *path, uint32_t endpoint)
{
    if (!lock.handle)
        return -ENOTSUP;
    if (!path || !*path || strlen(path) >= ASTER_MEDIA_PATH_MAX)
        return -EINVAL;
    take();
    aster_audio_output_caps_t caps;
    int r = aster_audio_output_caps(endpoint ? endpoint : default_output, &caps);
    if (!r)
        r = start_locked(path, endpoint, UINT64_MAX);
    give();
    return r;
}

void aster_media_set_default_output(uint32_t endpoint)
{
    if (!lock.handle || !endpoint || endpoint >= ASTER_AUDIO_OUTPUT_COUNT)
        return;
    take();
    if (default_output != endpoint) {
        default_output = endpoint;
        /* Disconnect retains the existing stop-on-speaker-loss behaviour. */
        switch_pending = active && follows_output && !atomic_load(&stopping) &&
                         endpoint != ASTER_AUDIO_OUTPUT_WIRED && endpoint != status.endpoint;
    }
    give();
}

int aster_media_snapshot(aster_media_snapshot_t *out)
{
    if (!out)
        return -EINVAL;
    if (!lock.handle)
        return -ENOTSUP;
    take();
    if (!active && worker.handle) {
        if (!aster_os_task_join(&worker, 0))
            PRISM_DMA_POINT("media_task_joined", 0, 0);
    }
    *out = status;
    give();
    return 0;
}

int aster_media_stop_output(uint32_t endpoint)
{
    if (!lock.handle)
        return -ENOTSUP;
    take();
    if (active && (!endpoint || endpoint == status.endpoint)) {
        atomic_store(&stopping, true);
        status.state = ASTER_MEDIA_STOPPING;
    }
    give();
    return 0;
}

int aster_media_stop(void)
{
    return aster_media_stop_output(0);
}

static int set_pause(bool pause)
{
    if (!lock.handle)
        return -ENOTSUP;
    take();
    int r = active && !atomic_load(&stopping) ? 0 : -EBADF;
    if (!r)
        paused = pause;
    give();
    return r;
}

int aster_media_pause(void)
{
    return set_pause(true);
}

int aster_media_resume(void)
{
    return set_pause(false);
}

int aster_media_seek(uint32_t milliseconds)
{
    if (!lock.handle)
        return -ENOTSUP;
    take();
    int r = -EBADF;
    if (active && status.rate && !atomic_load(&stopping)) {
        seek_ms = milliseconds;
        r = 0;
    } else if (!active && status.state == ASTER_MEDIA_ENDED && status.path[0]) {
        /* The system session retains its resolved path/endpoint. Reopen at the
   * requested position without briefly starting from zero before a second
   * seek request; the UI caller never performs decoder/SD work here. */
        char path[ASTER_MEDIA_PATH_MAX];
        memcpy(path, status.path, sizeof(path));
        uint32_t endpoint = follows_output ? ASTER_MEDIA_OUTPUT_SYSTEM : status.endpoint;
        r = start_locked(path, endpoint, milliseconds);
    }
    give();
    return r;
}

