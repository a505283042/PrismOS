/* SPDX-License-Identifier: MIT */
#include "files.h"
#include "imgdec.h"
#include "aster_idf_runtime.h"
#include "esp_timer.h"
#include "sdkconfig.h" /* target CONFIG_IDF_TARGET_* must precede accelerator header */
#include "hifi_cover_accel.h"
#include <aster/aster.h>
#include <string.h>
#ifdef PRISM_ASYNC_COVER
#include "prism_cover_mailbox.h"
#include "aster_audio_io_qos.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#endif

static void *guest(wasm_exec_env_t env, uint32_t offset, uint32_t size)
{
    wasm_module_inst_t instance = wasm_runtime_get_module_inst(env);
    uint64_t end;
    if (!offset || !size || !wasm_runtime_get_app_addr_range(instance, offset, NULL, &end) ||
        (uint64_t)offset + size > end)
        return NULL;
    return wasm_runtime_addr_app_to_native(instance, offset);
}

#ifdef PRISM_ASYNC_COVER
/* One system-wide, bounded, low-priority native job. No guest pointer,
 * module instance, file handle or exec_env is retained by the worker. */
static atomic_int cover_state;
static atomic_flag cover_api = ATOMIC_FLAG_INIT;
static struct {
    char path[256];
    uint32_t token, offset, length, cw, ch, flags, w, h, result_flags;
    int result;
    uint16_t *pair;
} cover_job;

static void cover_free(void)
{
    heap_caps_free(cover_job.pair);
    cover_job.pair = NULL;
    atomic_store(&cover_state, PR_COVER_IDLE);
}

static bool cover_gate(bool storage, void *context)
{
    (void)context;
    uint32_t start = aster_os_uptime32();
    while (atomic_load(&cover_state) == PR_COVER_RUNNING) {
        bool allowed = storage ?
            aster_resource_io_try(ASTER_RESOURCE_BACKGROUND_IO, 8192).allowed :
            aster_resource_schedule(ASTER_RESOURCE_OPTIONAL_DECODE, 0).allowed;
        if (allowed) return true;
        if (aster_os_uptime32() - start >= ASTER_AUDIO_QOS_TIMEOUT_MS) return false;
        vTaskDelay(pdMS_TO_TICKS(5) ? pdMS_TO_TICKS(5) : 1);
    }
    return false;
}

static void cover_worker(void *context)
{
    (void)context;
    cover_job.result = ASTER_ECANCELLED;
    if (cover_gate(false, NULL)) {
        size_t plane = (size_t)cover_job.cw * cover_job.ch;
        cover_job.pair = heap_caps_malloc(plane * 2u * sizeof(uint16_t),
                                          MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!cover_job.pair) cover_job.result = ASTER_ENOMEM;
        else cover_job.result = aster_hifi_cover_render_controlled(
            cover_job.path, cover_job.offset, cover_job.length,
            cover_job.pair, cover_job.pair + plane, cover_job.cw, cover_job.ch,
            (cover_job.flags & ASTER_IMG_F_NEAREST) != 0,
            &cover_job.w, &cover_job.h, &cover_job.result_flags, cover_gate, NULL);
    }
    /* If cancellation won, only the worker releases these native buffers.
     * After successful publication it must never access cover_job again. */
    if (!prism_cover_publish(&cover_state)) cover_free();
    vTaskDelete(NULL);
}

static void cancel_job(void)
{
    if (prism_cover_cancel(&cover_state) == PR_COVER_DONE) cover_free();
}

/* Called by the VM owner even after a trap/watchdog exit. Outstanding
 * hardware work may finish, but it cannot write to a destroyed guest. */
void aster_idf_image_cancel_all(void)
{
    while (atomic_flag_test_and_set(&cover_api)) vTaskDelay(1);
    cancel_job();
    atomic_flag_clear(&cover_api);
}

static bool overlap(uint32_t a, uint32_t an, uint32_t b, uint32_t bn)
{
    return (uint64_t)a + an > b && (uint64_t)b + bn > a;
}

static int32_t async_cover(wasm_exec_env_t env, uint32_t path, uint32_t length,
                           uint32_t offset, uint32_t size)
{
    aster_img_cover_render_args_t a;
    if (size < sizeof(a)) return ASTER_EINVAL;
    void *address = guest(env, offset, sizeof(a));
    if (!address) return ASTER_EINVAL;
    memcpy(&a, address, sizeof(a));
    if (a.size != sizeof(a) || !a.reserved ||
        a.reserved2 < ASTER_IMG_COVER_START || a.reserved2 > ASTER_IMG_COVER_CANCEL)
        return ASTER_EINVAL;
    if (atomic_flag_test_and_set(&cover_api)) return ASTER_EBUSY;
    int result = ASTER_EINVAL;
    int state = atomic_load(&cover_state);
    do {
        if (a.reserved2 == ASTER_IMG_COVER_CANCEL) {
            if (state != PR_COVER_IDLE && cover_job.token == a.reserved) cancel_job();
            result = ASTER_OK;
            break;
        }
        if (!a.cap_w || !a.cap_h || a.cap_w > 480 || a.cap_h > 480 ||
            (a.flags & ~ASTER_IMG_F_NEAREST) || (a.src_offset && !a.src_length))
            break;
        uint32_t bytes = a.cap_w * a.cap_h * 2u;
        if (a.dst_span < bytes || a.dim_span < bytes || (a.dst_off & 1u) ||
            (a.dim_off & 1u) || overlap(a.dst_off, bytes, a.dim_off, bytes) ||
            overlap(a.dst_off, bytes, offset, sizeof(a)) ||
            overlap(a.dim_off, bytes, offset, sizeof(a))) break;
        uint16_t *original = guest(env, a.dst_off, bytes);
        uint16_t *dim = guest(env, a.dim_off, bytes);
        if (!original || !dim) break;
        if (a.reserved2 == ASTER_IMG_COVER_START) {
            if (state != PR_COVER_IDLE) { result = ASTER_EBUSY; break; }
            char real[256];
            result = aster_idf_resolve_path(env, path, length, false, real);
            if (result) break;
            memcpy(cover_job.path, real, strlen(real) + 1);
            cover_job.token = a.reserved;
            cover_job.offset = a.src_offset; cover_job.length = a.src_length;
            cover_job.cw = a.cap_w; cover_job.ch = a.cap_h;
            cover_job.flags = a.flags;
            cover_job.w = cover_job.h = cover_job.result_flags = 0;
            cover_job.pair = NULL;
            atomic_store(&cover_state, PR_COVER_RUNNING);
            if (xTaskCreate(cover_worker, "prism_cover", 4096, NULL, 2, NULL) != pdPASS) {
                cover_free(); result = ASTER_ENOMEM; break;
            }
            result = ASTER_EAGAIN; /* accepted, not yet delivered */
        } else {
            if (state == PR_COVER_IDLE || cover_job.token != a.reserved ||
                cover_job.cw != a.cap_w || cover_job.ch != a.cap_h) {
                result = ASTER_ESTATE; break;
            }
            if (state == PR_COVER_RUNNING) { result = ASTER_EAGAIN; break; }
            if (state == PR_COVER_CANCELLED) { result = ASTER_ECANCELLED; break; }
            result = cover_job.result;
            if (result == ASTER_OK) {
                if (!aster_resource_schedule(ASTER_RESOURCE_OPTIONAL_DECODE,0).allowed) {
                    result = ASTER_EAGAIN; break; /* keep pair until PCM recovers */
                }
                a.out_w = cover_job.w; a.out_h = cover_job.h;
                a.result_flags = cover_job.result_flags;
                size_t used = (size_t)a.out_w * a.out_h * 2u;
                if (!a.out_w || !a.out_h || a.out_w > a.cap_w ||
                    a.out_h > a.cap_h || !cover_job.pair) result = ASTER_EIO;
                else {
                    memcpy(original, cover_job.pair, used);
                    memcpy(dim, cover_job.pair + (size_t)a.cap_w * a.cap_h, used);
                    memcpy(address, &a, sizeof(a));
                }
            }
            cover_free();
        }
    } while (0);
    atomic_flag_clear(&cover_api);
    return result;
}
#endif

static int32_t probe(wasm_exec_env_t env, uint32_t path, uint32_t length, uint32_t output,
                     uint32_t size)
{
    if (size < 8)
        return ASTER_EINVAL;
    size_t count = size < sizeof(aster_img_info_t) ? size : sizeof(aster_img_info_t);
    void *destination = guest(env, output, count);
    if (!destination)
        return ASTER_EINVAL;
    char real[256];
    int r = aster_idf_resolve_path(env, path, length, false, real);
    if (r)
        return r;
    aster_imgdec_info_t info = {0};
    r = aster_imgdec_probe(real, &info, 480, 480);
    aster_img_info_t value = {.size = sizeof(value),
                              .version = 1,
                              .fmt = info.fmt,
                              .src_w = info.src_w,
                              .src_h = info.src_h,
                              .file_size = info.file_size,
                              .out_w = info.out_w,
                              .out_h = info.out_h,
                              .flags = (info.unsupported ? 1u : 0u) | (info.too_big ? 2u : 0u)};
    memcpy(value.why, info.why, sizeof(value.why));
    value.why[sizeof(value.why) - 1] = 0;
    memcpy(destination, &value, count);
    return r;
}

static int32_t render(wasm_exec_env_t env, uint32_t path, uint32_t length, uint32_t offset,
                      uint32_t size)
{
    if (size < sizeof(aster_img_render_args_t))
        return ASTER_EINVAL;
    void *source = guest(env, offset, sizeof(aster_img_render_args_t));
    if (!source)
        return ASTER_EINVAL;
    aster_img_render_args_t args;
    memcpy(&args, source, sizeof(args));

#ifdef PRISM_ASYNC_COVER
    if (args.version == ASTER_IMG_COVER_ASYNC_VERSION)
        return async_cover(env, path, length, offset, size);
#endif

    /* Cover V2 is strictly opt-in. It keeps the V1 function import and
     * prefix, so old firmware returns EINVAL and the APP can fall back. */
    if (args.version == ASTER_IMG_COVER_VERSION) {
        if (size < sizeof(aster_img_cover_render_args_t) ||
            args.size != sizeof(aster_img_cover_render_args_t))
            return ASTER_EINVAL;
        aster_img_cover_render_args_t v2;
        void *v2_addr = guest(env, offset, sizeof(v2));
        if (!v2_addr)
            return ASTER_EINVAL;
        memcpy(&v2, v2_addr, sizeof(v2));
        if (v2.reserved || v2.reserved2 || v2.flags & ~ASTER_IMG_F_NEAREST ||
            !v2.cap_w || !v2.cap_h || v2.cap_w > 480 || v2.cap_h > 480 ||
            (v2.src_offset && !v2.src_length))
            return ASTER_EINVAL;
        const uint64_t required = (uint64_t)v2.cap_w * v2.cap_h * 2u;
        if (v2.dst_span < required || v2.dim_span < required ||
            (v2.dst_off & 1u) || (v2.dim_off & 1u) ||
            !((uint64_t)v2.dst_off + required <= v2.dim_off ||
              (uint64_t)v2.dim_off + required <= v2.dst_off))
            return ASTER_EINVAL;
        uint16_t *original = guest(env, v2.dst_off, (uint32_t)required);
        uint16_t *dim = guest(env, v2.dim_off, (uint32_t)required);
        if (!original || !dim)
            return ASTER_EINVAL;
        char real[256];
        int r = aster_idf_resolve_path(env, path, length, false, real);
        if (r)
            return r;
        v2.out_w = v2.out_h = v2.result_flags = 0;
#ifdef PRISM_ASYNC_COVER
        /* Never overlap synchronous use of the same JPEG/PPA accelerator. */
        if (atomic_flag_test_and_set(&cover_api)) return ASTER_EBUSY;
        if (atomic_load(&cover_state) != PR_COVER_IDLE) {
            atomic_flag_clear(&cover_api);
            return ASTER_EBUSY;
        }
#endif
        r = aster_hifi_cover_render(real, v2.src_offset, v2.src_length,
                                    original, dim, v2.cap_w, v2.cap_h,
                                    (v2.flags & ASTER_IMG_F_NEAREST) != 0,
                                    &v2.out_w, &v2.out_h, &v2.result_flags);
#ifdef PRISM_ASYNC_COVER
        atomic_flag_clear(&cover_api);
#endif
        memcpy(v2_addr, &v2, sizeof(v2));
        return r;
    }

    /* Byte-for-byte legacy V1 path (BMP, PNG and software TJpgDec). */
    if (args.size < sizeof(args) || args.version != 1 || args.reserved ||
        args.flags & ~ASTER_IMG_F_NEAREST || !args.cap_w || !args.cap_h)
        return ASTER_EINVAL;
    uint64_t required = (uint64_t)args.cap_w * args.cap_h * 2;
    if (required > UINT32_MAX || (args.dst_span && args.dst_span < required))
        return ASTER_EINVAL;
    void *destination = guest(env, args.dst_off, (uint32_t)required);
    if (!destination)
        return ASTER_EINVAL;
    char real[256];
    int r = aster_idf_resolve_path(env, path, length, false, real);
    if (r)
        return r;
    args.dst_span = required;
    args.out_w = args.out_h = 0;
    uint32_t previous_ms = (uint32_t)(esp_timer_get_time() / 1000);
    r = aster_imgdec_render_monitored(real, destination, args.cap_w, args.cap_h, &args.out_w,
                                      &args.out_h, (args.flags & ASTER_IMG_F_NEAREST) != 0,
                                      aster_idf_image_progress, &previous_ms);
    memcpy(source, &args, sizeof(args));
    return r;
}

static NativeSymbol symbols[] = {{"aster_img_probe", (void *)probe, "(iiii)i", NULL},
                                 {"aster_img_render", (void *)render, "(iiii)i", NULL}};

NativeSymbol *aster_idf_image_symbols(uint32_t *count)
{
    *count = 2;
    return symbols;
}
