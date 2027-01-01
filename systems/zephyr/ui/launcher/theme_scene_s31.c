/* SPDX-License-Identifier: MIT */
/* S31 experiment: single worker, two detached canvases, UI-owner publication.
 * Never enable the native synchronous adapter on this board. */
#include "ui_theme.h"
#include "ui_shell.h"
#include "ui_shell_input.h"
#include "ui_shell_lifecycle.h"
#include "ui_shell_settings.h"
#include "ui_shell_state.h"
#include "ui_lvgl.h"
#include "ui_font.h"
#include "gesture.h"
#include "aster_device.h"
#include "aster_player_service.h"
#include "aster_audio_io_qos.h"
#include "prism_scene_board.h"
#include "prism_asset_codec.h"
#include "prism_scene_perf.h"
#include "prism_scene_page_cache.h"
#include "prism_scene_stream_cache.h"
#include "prism_anim_governor.h"
#define PRISM_ENV_ART_PIXELS
#include "prism_env_art.h"
#include <src/misc/cache/instance/lv_image_cache.h>
#ifdef PRISM_SCENE_HOST_BACKEND
#include "prism_scene_host.h"
#else
#include <esp_heap_caps.h>
#include <esp_timer.h>
#endif
#include <stdio.h>
#include <string.h>
#include <stdatomic.h>

#define SCENE_ROOT "/SD:/aster/themes/prism.fairy/"
enum { MAX_ROWS=6, ROW_H=48, NAV_H=40, GAP=8 };
enum { JOB_IDLE, JOB_REQUEST, JOB_READY, JOB_UNCHANGED, JOB_ROLLED_BACK, JOB_FAILED };
typedef struct {
    aster_os_file_t file;
    char path[PRISM_SCENE_PATH_BYTES];
    uint32_t total, offset;
} stream_t;
typedef struct {
    stream_t streams[2]; /* bounded handles, worker exclusive */
    unsigned victim;
    struct {char path[PRISM_SCENE_PATH_BYTES];uint32_t logical,physical,id;pzc_meta_t meta;} codecs[8];
    unsigned codec_victim;
    uint32_t codec_id,stream_stamp,last_yield_us;
    uint8_t *stream_cache;
    bool stream_attempted;
    prism_stream_key_t block_keys[PRISM_STREAM_BLOCKS],index_keys[PRISM_STREAM_INDEX_SLOTS];
    atomic_uint stream_bytes,index_hits,index_loads,block_hits,block_loads,stream_reuse_bytes;
    atomic_uint qos_checks,qos_yields,qos_wait_us,io_seeks;
    uint8_t *codec_scratch;
    char codec_cached_path[PRISM_SCENE_PATH_BYTES];
    uint32_t codec_cached_page,codec_cached_total;
    atomic_uint codec_pages,codec_hits,codec_bytes;
    uint8_t *page_cache;
    prism_scene_page_key_t page_keys[SCENE_PAGE_CACHE_MAX_SLOTS];
    unsigned page_slots;
    uint32_t cache_retry_ms,stream_retry_ms;
    uint32_t cache_stamp;
    bool cache_attempted;
    atomic_uint cache_bytes,cache_reuse,cache_base_hits,decode_ms,decode_count,worker_ms,worker_count;
    atomic_uint io_us,io_calls,io_bytes,decode_cpu_us,resource_peak;
    prism_scene_manifest_t manifest;
    prism_board_scene_t renderer;
    unsigned minute, bank, background_choice;
    prism_scene_weather_t weather,last_weather;
    prism_environment_t environment;
    prism_cloud_mask_t cloud_mask;
    uint8_t *cloud_pixel_mask,*cloud_tiles;
    prism_cloud_plane_t cloud_planes[2];
    unsigned cloud_capacity,cloud_mask_version,cloud_bytes;
    prism_motion_scene_t motion;
    bool motion_valid;
    uint8_t *overlay_pixels[2];
    uint32_t overlay_bytes;
    bool playing, selecting, dynamic, prefetching;
    int prefetch_phase;
    unsigned warm_turn;
    atomic_uint warm_blocks,warm_attempts,prefetch_cancels,cache_evictions;
    uint32_t publish_due;
    uint32_t library_counts[2];
    uint32_t elapsed, choices[2], previous[2];
    prism_action_catalog_t actions[2];
    prism_action_state_t behavior[2];
    bool peer[2], context_valid, last_night, last_playing;
    uint32_t action_starts[2],action_fallbacks,peer_starts[2],signal_starts[2],tap_starts[2];
    uint8_t action_file[PRISM_ACTION_FILE_MAX];
} scene_job_t;
static scene_job_t *job;
static atomic_int phase;
static atomic_uint behavior_taps;
/* Serial validation mailbox: console never accesses LVGL or live renderer.
 * One bounded request, consumed only by the visible UI owner. */
static atomic_uint lifecycle_request;
static uint32_t lifecycle_accepted,lifecycle_rejected;
static uint32_t lifecycle_actions[2],lifecycle_starts[2],lifecycle_peers[2],lifecycle_signals[2],lifecycle_taps[2],lifecycle_clips[2],lifecycle_fallbacks;
static uint32_t lifecycle_frame_bytes[2];
static atomic_uint prefetch_preferred,prefetch_deadline;
static atomic_bool stop, allow_prefetch;
static aster_os_task_t worker;
static bool ready,want_show,launch_queued,quarantined;
static unsigned front;
static uint32_t last_request, started, live, frames;
static lv_obj_t *root,*image,*clock_label,*date_label,*status_label,*brand,*catalog,*notice;
static lv_image_dsc_t desc[2], layer_desc[3][2];
static lv_obj_t *layer_image[3];
static uint8_t layer_front[3];
static prism_motion_value_t motion_values[PRISM_MOTION_TARGETS];
static uint16_t layer_x[3],layer_y[3];
static uint32_t motion_elapsed,motion_last;
static lv_image_dsc_t env_sprite_desc,overlay_desc[2];
static lv_image_dsc_t env_art_desc[PRISM_ENV_KINDS][3];
/* Largest intrinsic cloud is 80x24 A8; custom 16x16 RGB565A8 also fits. */
#define CLOUD_TILE_BYTES (80u*24u)
static lv_image_dsc_t cloud_tile_desc[PRISM_ENV_MAX];
static int cloud_mask_phase=-1,cloud_dx,cloud_dy;
static unsigned cloud_zoom=256;
static bool env_art_initialized;
static lv_obj_t *overlay_image[2];
static prism_anim_governor_t governor;
static unsigned stagger, shown_period, target_fps;
/* Test overrides are RAM only; zero is real weather + automatic period. */
static atomic_uint scene_test_override;
static unsigned env_applied_weather,env_applied_night;
static atomic_uint system_weather;
static unsigned shown_weather;
static lv_obj_t *environment_layer,*cloud_layer;
static prism_env_particle_t env_particles[PRISM_ENV_MAX],env_next[PRISM_ENV_MAX];
static unsigned env_count;
static uint32_t env_last,env_elapsed,env_updates,env_skips;
static uint32_t actor_presented[2],actor_requests[2];
static prism_scene_slot_t actor_slots[2];
static uint32_t actor_offers[2],actor_coalesced[2],actor_unchanged[2];
static uint32_t stable_resumed_frames,stable_resumed_pixels,stable_converted_pixels;
static uint32_t publish_us,publish_count,publish_pixels,publish_late_ms,publish_max_late_ms;
static unsigned scheduled_fps;
static uint32_t env_skip_covered,env_skip_qos,env_skip_drain,env_skip_capacity,env_cloud_updates,env_cloud_reuse;
static uint32_t damage_rects,damage_pixels,damage_merges,drain_ms,drain_count,drain_errors,cloud_ms,cloud_count;
static bool tick_drained;
static prism_env_particle_t clouds[PRISM_ENV_MAX],cloud_next[PRISM_ENV_MAX];
static unsigned cloud_count_live;
static uint32_t stable_peak,stable_hits,stable_reads,stable_slot_reads[2],stable_slot_hits[2],stable_slot_attempts[2];
static bool stable_layered;
static unsigned pressure(void)
{
    aster_audio_qos_snapshot_t q;aster_audio_qos_snapshot(&q);
    return q.active?prism_anim_mode(q.mode):PR_ANIM_NORMAL;
}
/* UI-owned, remembered for this boot; no KV write or theme-ID change. */
static uint32_t selected[2], actor_counts[2], queued_variant;
static int queued_slot=-1;
static bool selection_active, selection_failed;
static lv_obj_t *actor_panel,*actor_labels[2],*actor_message;
static struct { uint32_t bg,fg,surface,accent; } layout;
static char row_ids[MAX_ROWS][64],pending_id[64];
static int page,page_delta,list_width,list_height;
static uint32_t clock_updated,music_updated,device_updated;
static lv_obj_t *widget_objects[PRISM_WIDGET_COUNT];
static lv_obj_t *music_card,*music_track,*music_artist,*music_progress,*music_elapsed,*music_duration;
static lv_obj_t *music_controls[3],*music_glyphs[3][2];
static bool music_known;
static unsigned music_state;
#ifdef PRISM_SCENE_HOST_BACKEND
static int host_minute=-1,host_playing=-1,host_weather=-1;
static int host_temperature=-999,host_city_configured=0;
static uint32_t host_peak,host_period,host_actions[2],host_starts[2],host_fallbacks;
#endif

static void psram_free(void *ctx,void *p);
static void page_cache_drop(scene_job_t *j)
{
    if(!j->page_cache)return;
    psram_free(NULL,j->page_cache);j->page_cache=NULL;
    memset(j->page_keys,0,sizeof(j->page_keys));
    j->page_slots=0;j->cache_retry_ms=aster_os_uptime32()+2000u;
    atomic_store(&j->cache_bytes,0);
}
static void stream_cache_drop(scene_job_t *j)
{
    if(!j->stream_cache)return;
    psram_free(NULL,j->stream_cache);j->stream_cache=NULL;
    memset(j->block_keys,0,sizeof(j->block_keys));memset(j->index_keys,0,sizeof(j->index_keys));
    j->stream_retry_ms=aster_os_uptime32()+2000u;
    atomic_store(&j->stream_bytes,0);
}
static uint32_t scene_cache_bytes(scene_job_t *j)
{ return atomic_load(&j->cache_bytes)+atomic_load(&j->stream_bytes); }
/* S31 has a microsecond timer; the portable host clock is millisecond
 * granularity. Unsigned deltas remain valid across timer wrap. */
static uint32_t scene_perf_us(void)
{
#ifdef PRISM_SCENE_HOST_BACKEND
    return aster_os_uptime32()*1000u;
#else
    return (uint32_t)esp_timer_get_time();
#endif
}
static void note_resource_peak(scene_job_t *j,uint32_t bytes)
{
    unsigned old=atomic_load(&j->resource_peak);
    while(bytes>old&&!atomic_compare_exchange_weak(&j->resource_peak,&old,bytes)){}
}
static void *psram_alloc(void *ctx,size_t n)
{
    scene_job_t *j=ctx;
    if(j){
        uint64_t need=(uint64_t)j->renderer.live+j->overlay_bytes+n+(j->codec_scratch?PZC_SCRATCH:0);
        if(need+scene_cache_bytes(j)>PRISM_BOARD_SCENE_LIMIT&&j->page_cache){
            page_cache_drop(j);atomic_fetch_add(&j->cache_evictions,1);
        }
        if(need+scene_cache_bytes(j)>PRISM_BOARD_SCENE_LIMIT&&j->stream_cache){
            stream_cache_drop(j);atomic_fetch_add(&j->cache_evictions,1);
        }
        if(need>PRISM_BOARD_SCENE_LIMIT)return NULL;
    }
#ifdef PRISM_SCENE_HOST_BACKEND
    void *p=aster_os_alloc_external(n);
#else
    void *p=heap_caps_malloc(n,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
#endif
    if(p&&j)note_resource_peak(j,j->renderer.live+j->overlay_bytes+(uint32_t)n+
        (j->codec_scratch?PZC_SCRATCH:0)+scene_cache_bytes(j));
    return p;
}
static void psram_free(void *ctx,void *p) {
    (void)ctx;
#ifdef PRISM_SCENE_HOST_BACKEND
    aster_os_free_external(p);
#else
    heap_caps_free(p);
#endif
}
static bool checkpoint(void *ctx)
{
    scene_job_t *j=ctx;
    if(j && j->prefetching) {
        /* Background IO gate already checks compressed and PCM watermarks. */
        return !atomic_load(&stop) && atomic_load(&phase)==j->prefetch_phase &&
            pressure()==PR_ANIM_NORMAL && atomic_load(&allow_prefetch) &&
            aster_audio_qos_permit_kind(ASTER_QOS_ANIMATION) &&
            aster_resource_io_try(ASTER_RESOURCE_BACKGROUND_IO,0).allowed;
    }
    uint32_t began=scene_perf_us();
    if(j)atomic_fetch_add(&j->qos_checks,1);
    if (!aster_audio_io_qos_wait(&stop)) return false;
    if(j)atomic_fetch_add(&j->qos_wait_us,scene_perf_us()-began);
    /* Recheck compressed watermark/PCM on every checkpoint. At normal
     * pressure avoid sleeping for every 24-byte index/cache hit. Yield at
     * most once per 2ms of normal-pressure work; pressure uses the original eager policy. */
    if(!j||pressure()!=PR_ANIM_NORMAL||scene_perf_us()-j->last_yield_us>=2000u){
        aster_audio_io_qos_yield();
        if(j){j->last_yield_us=scene_perf_us();atomic_fetch_add(&j->qos_yields,1);}
    }
    return !atomic_load(&stop);
}
static bool path_for(char out[128],const char *relative)
{
    int n=snprintf(out,128,SCENE_ROOT "%s",relative);
    return n>0 && n<128;
}
static bool stat_size(const char *relative,uint64_t *size)
{
    char path[128]; aster_os_entry_t entry={0};
    if (!path_for(path,relative) || !checkpoint(NULL)) return false;
    aster_service_files_lock();
    int rc=aster_os_stat(path,&entry);
    aster_service_files_unlock();
    if (rc || entry.type!=ASTER_OS_FILE) return false;
    *size=entry.size; return true;
}
static void close_stream(stream_t *stream)
{
    if (stream->file.handle) {
        aster_service_files_lock();
        (void)aster_os_file_close(&stream->file);
        aster_service_files_unlock();
    }
    memset(stream,0,sizeof(*stream));
}
static bool read_physical(void *ctx,const char *relative,uint32_t total,uint32_t offset,
                       uint8_t *pixels,size_t n)
{
    scene_job_t *j=ctx;
    char path[128]; aster_os_entry_t entry={0}; stream_t local={0}, *stream=&local;
    if (!pixels || !n || offset>total || n>total-offset ||
        !path_for(path,relative) || !checkpoint(j)) return false;
    if (j && total>n && (!strncmp(relative,"layers/",7)||!strncmp(relative,"backgrounds/",12))) {
        /* Keep at most two streamed actor/layer files open. Alternating
         * person/pet frames do not repeatedly traverse the FAT directory. */
        for (unsigned i=0;i<2;i++)
            if (j->streams[i].file.handle && j->streams[i].total==total &&
                !strcmp(j->streams[i].path,relative)) { stream=&j->streams[i]; break; }
        if (stream==&local) {
            stream=&j->streams[j->victim++%2u];
            close_stream(stream);
        }
    }
    uint32_t io_began=scene_perf_us();
    bool ok=true;
    if (!stream->file.handle) {
        aster_service_files_lock();
        ok=!aster_os_stat(path,&entry) && entry.type==ASTER_OS_FILE &&
            entry.size==total && !aster_os_file_open(&stream->file,path,ASTER_OS_READ);
        aster_service_files_unlock();
        if (ok) { snprintf(stream->path,sizeof(stream->path),"%s",relative); stream->total=total; }
    }
    if (ok && stream->offset!=offset) {
        if(j)atomic_fetch_add(&j->io_seeks,1);
        aster_service_files_lock();
        ok=!aster_os_file_seek(&stream->file,offset,ASTER_OS_SEEK_SET);
        aster_service_files_unlock();
        if (ok) stream->offset=offset;
    }
    size_t done=0;
    while(ok && done<n) {
        if (!checkpoint(j)) { ok=false; break; }
#ifdef PRISM_SCENE_HOST_BACKEND
        if (!prism_scene_host_read_delay(&stop) || !checkpoint(j)) { ok=false; break; }
#endif
        size_t chunk=n-done;
        if (chunk>ASTER_AUDIO_QOS_CHUNK) chunk=ASTER_AUDIO_QOS_CHUNK;
        aster_service_files_lock();
        int got=aster_os_file_read(&stream->file,pixels+done,chunk);
        aster_service_files_unlock();
        if (got<=0 || (size_t)got>chunk) { ok=false; break; }
        done+=(size_t)got; stream->offset+=(uint32_t)got;
    }
    if (stream==&local || !ok || atomic_load(&stop)) close_stream(stream);
    if(j){atomic_fetch_add(&j->io_us,scene_perf_us()-io_began);
        atomic_fetch_add(&j->io_calls,1);atomic_fetch_add(&j->io_bytes,(uint32_t)done);}
    return ok && done==n && !atomic_load(&stop);
}
/* Only pixel resources may use PZC1. Raw descriptors and old assets
 * retain their exact length contract. Each page is verified before copying. */
static bool pixel_path(const char *p)
{
    return !strncmp(p,"layers/",7)||!strncmp(p,"backgrounds/",12);
}
static bool inspect_pixel(scene_job_t *j,const char *p,uint32_t raw,uint32_t *physical,pzc_meta_t *meta)
{
    uint64_t actual;uint8_t h[PZC_HEAD];memset(meta,0,sizeof(*meta));
    if(!stat_size(p,&actual)||actual>UINT32_MAX)return false;
    *physical=(uint32_t)actual;
    if(actual==raw)return true;
    return pixel_path(p)&&actual>=PZC_HEAD&&actual<raw&&
        read_physical(j,p,*physical,0,h,sizeof(h))&&pzc_header(h,raw,*physical,meta);
}
static bool asset_check(void *ctx,const char *p,uint32_t raw)
{
    uint32_t physical;pzc_meta_t meta;
    return inspect_pixel(ctx,p,raw,&physical,&meta);
}
/* One bounded PSRAM arena: four index windows (up to a full small
 * action index) and 96 demand-filled compressed blocks. No allocation
 * on each read; larger actions stream through the same LRU. */
static bool stream_cache_ready(scene_job_t *j)
{
    if(j->stream_cache)return true;
    if(j->prefetching||!j->renderer.valid||(j->stream_attempted&&!prism_scene_due(aster_os_uptime32(),j->stream_retry_ms)))return false;
    j->stream_attempted=true;j->stream_retry_ms=aster_os_uptime32()+2000u;
    uint64_t need=(uint64_t)j->renderer.live+j->overlay_bytes+PZC_SCRATCH+
        scene_cache_bytes(j)+PRISM_STREAM_CACHE_BYTES;
    if(need>PRISM_BOARD_SCENE_LIMIT)return false;
    j->stream_cache=psram_alloc(NULL,PRISM_STREAM_CACHE_BYTES);
    if(!j->stream_cache)return false;
    atomic_store(&j->stream_bytes,PRISM_STREAM_CACHE_BYTES);
    note_resource_peak(j,(uint32_t)need);return true;
}
static uint32_t codec_file_id(scene_job_t *j,const pzc_meta_t *m)
{
    for(unsigned k=0;k<8;k++)if(&j->codecs[k].meta==m)return j->codecs[k].id;
    return 0;
}
static bool codec_entry(scene_job_t *j,const char *p,const pzc_meta_t *m,uint32_t i,pzc_entry_t *e)
{
    if(i>=m->count)return false;
    uint32_t file=codec_file_id(j,m);
    uint32_t off=PZC_HEAD+i*PZC_ENTRY;
    if(file&&stream_cache_ready(j)){
        unsigned k=prism_stream_find(j->index_keys,PRISM_STREAM_INDEX_SLOTS,&j->stream_stamp,file,off,PZC_ENTRY);
        if(k==PRISM_STREAM_INDEX_SLOTS){
            k=prism_stream_victim(j->index_keys,PRISM_STREAM_INDEX_SLOTS,j->stream_stamp);
            uint32_t first=i/PRISM_STREAM_INDEX_ENTRIES*PRISM_STREAM_INDEX_ENTRIES;
            uint32_t count=m->count-first;
            if(count>PRISM_STREAM_INDEX_ENTRIES)count=PRISM_STREAM_INDEX_ENTRIES;
            uint32_t start=PZC_HEAD+first*PZC_ENTRY,bytes=count*PZC_ENTRY;
            uint8_t *dst=j->stream_cache+PRISM_STREAM_DATA_BYTES+k*PRISM_STREAM_INDEX_BYTES;
            j->index_keys[k].bytes=0;
            if(!read_physical(j,p,m->physical,start,dst,bytes))return false;
            prism_stream_commit(&j->index_keys[k],&j->stream_stamp,file,start,bytes);
            atomic_fetch_add(&j->index_loads,1);
        }else atomic_fetch_add(&j->index_hits,1);
        return pzc_entry(m,i,j->stream_cache+PRISM_STREAM_DATA_BYTES+k*PRISM_STREAM_INDEX_BYTES+
            off-j->index_keys[k].offset,e);
    }
    uint8_t data[PZC_ENTRY];
    return read_physical(j,p,m->physical,off,data,sizeof(data))&&pzc_entry(m,i,data,e);
}
static bool codec_payload(scene_job_t *j,const char *p,const pzc_meta_t *m,uint32_t off,uint8_t *dst,uint32_t bytes)
{
    uint32_t file=codec_file_id(j,m);
    if(!file||strncmp(p,"layers/",7)||!stream_cache_ready(j))
        return read_physical(j,p,m->physical,off,dst,bytes);
    if(off>m->physical||bytes>m->physical-off)return false;
    while(bytes){
        if(!checkpoint(j))return false;
        uint32_t start=off/PRISM_STREAM_BLOCK*PRISM_STREAM_BLOCK;
        uint32_t n=PRISM_STREAM_BLOCK-off%PRISM_STREAM_BLOCK;
        if(n>bytes)n=bytes;
        unsigned k=prism_stream_find(j->block_keys,PRISM_STREAM_BLOCKS,&j->stream_stamp,file,off,n);
        if(k==PRISM_STREAM_BLOCKS){
            k=prism_stream_victim(j->block_keys,PRISM_STREAM_BLOCKS,j->stream_stamp);
            uint32_t len=m->physical-start;if(len>PRISM_STREAM_BLOCK)len=PRISM_STREAM_BLOCK;
            j->block_keys[k].bytes=0;
            if(!read_physical(j,p,m->physical,start,j->stream_cache+k*PRISM_STREAM_BLOCK,len))return false;
            prism_stream_commit(&j->block_keys[k],&j->stream_stamp,file,start,len);
            atomic_fetch_add(&j->block_loads,1);
        }else{
            atomic_fetch_add(&j->block_hits,1);atomic_fetch_add(&j->stream_reuse_bytes,n);
        }
        memcpy(dst,j->stream_cache+k*PRISM_STREAM_BLOCK+off-j->block_keys[k].offset,n);
        dst+=n;off+=n;bytes-=n;
    }
    return true;
}
/* Worker-only validated decoded-page cache. Identity includes path, raw and
 * physical sizes; dedup payload aliases are accepted only for non-delta pages. */
static bool page_cache_get(scene_job_t *j,const char *p,const pzc_meta_t *m,uint32_t page,
                           const pzc_entry_t *entry,uint8_t *out)
{
    if(!prism_scene_page_get_slots(j->page_cache,j->page_keys,j->page_slots,&j->cache_stamp,p,m,page,entry,out))return false;
    atomic_fetch_add(&j->codec_hits,1);atomic_fetch_add(&j->cache_reuse,1);return true;
}
static void page_cache_put(scene_job_t *j,const char *p,const pzc_meta_t *m,uint32_t page,
                           const pzc_entry_t *entry,const uint8_t *src)
{
    prism_scene_page_put_slots(j->page_cache,j->page_keys,j->page_slots,&j->cache_stamp,p,m,page,entry,src);
}
static bool codec_decode(scene_job_t *j,const char *p,const pzc_meta_t *m,uint32_t page)
{
    if(j->codec_cached_total==m->raw&&j->codec_cached_page==page&&!strcmp(j->codec_cached_path,p)){atomic_fetch_add(&j->codec_hits,1);return true;}
    j->codec_cached_total=0;
    if(!j->codec_scratch){
        if((uint64_t)j->renderer.live+j->overlay_bytes+PZC_SCRATCH>PRISM_BOARD_SCENE_LIMIT)return false;
        j->codec_scratch=psram_alloc(NULL,PZC_SCRATCH);if(!j->codec_scratch)return false;
        note_resource_peak(j,j->renderer.live+j->overlay_bytes+PZC_SCRATCH+scene_cache_bytes(j));
    }
    bool actor=!strncmp(p,"layers/",7);
    /* Optional allocation only after initial surfaces are valid. Preserve
     * scene allocation priority; a later larger actor can evict it. */
    if(actor&&j->renderer.valid&&!j->prefetching&&!j->page_cache&&
       (!j->cache_attempted||prism_scene_due(aster_os_uptime32(),j->cache_retry_ms))){
        j->cache_attempted=true;j->cache_retry_ms=aster_os_uptime32()+2000u;
        /* Reserve full compressed arena and headroom for larger standby banks.
         * Prioritize SD avoidance over decoded pages; allocate once, not per frame. */
        uint64_t fixed=(uint64_t)j->renderer.live+j->overlay_bytes+PZC_SCRATCH+
            PRISM_STREAM_CACHE_BYTES+128u*1024u;
        unsigned slots=fixed<PRISM_BOARD_SCENE_LIMIT?(unsigned)((PRISM_BOARD_SCENE_LIMIT-fixed)/PZC_PAGE):0;
        if(slots>SCENE_PAGE_CACHE_MAX_SLOTS)slots=SCENE_PAGE_CACHE_MAX_SLOTS;
        if(slots>=16){
            j->page_cache=psram_alloc(NULL,slots*PZC_PAGE);
            if(j->page_cache){
                j->page_slots=slots;
                atomic_store(&j->cache_bytes,slots*PZC_PAGE);
                note_resource_peak(j,j->renderer.live+j->overlay_bytes+PZC_SCRATCH+scene_cache_bytes(j));
            }
        }
    }
    uint8_t *input=j->codec_scratch,*out=input+PZC_PAGE,*base=out+PZC_PAGE;
    pzc_entry_t e,ref;
    uint32_t began=aster_os_uptime32();
    if(actor&&page_cache_get(j,p,m,page,NULL,out))goto done;
    if(!codec_entry(j,p,m,page,&e)||!checkpoint(j))return false;
    if(actor&&e.mode!=5&&page_cache_get(j,p,m,page,&e,out))goto done;
    if(e.mode==5){
        if(!codec_entry(j,p,m,e.ref,&ref)||ref.mode==5||ref.raw!=e.raw)return false;
        if(actor&&page_cache_get(j,p,m,e.ref,&ref,base))atomic_fetch_add(&j->cache_base_hits,1);
        else {
            if(!codec_payload(j,p,m,ref.offset,input,ref.stored))return false;
            uint32_t cpu=scene_perf_us();
            if(!pzc_decode(ref.mode,input,ref.stored,base,ref.raw)||pzc_crc(base,ref.raw)!=ref.crc)return false;
            atomic_fetch_add(&j->decode_cpu_us,scene_perf_us()-cpu);
            atomic_fetch_add(&j->codec_bytes,ref.stored+PZC_ENTRY);
            if(actor)page_cache_put(j,p,m,e.ref,&ref,base);
        }
    }
    if(!codec_payload(j,p,m,e.offset,input,e.stored)||!checkpoint(j))return false;
    uint32_t cpu=scene_perf_us();
    if(!pzc_decode(e.mode,input,e.stored,out,e.raw))return false;
    if(e.mode==5)for(uint32_t i=0;i<e.raw;i++)out[i]^=base[i];
    if(pzc_crc(out,e.raw)!=e.crc)return false;
    atomic_fetch_add(&j->decode_cpu_us,scene_perf_us()-cpu);
    if(actor)page_cache_put(j,p,m,page,&e,out);
    atomic_fetch_add(&j->codec_pages,1);atomic_fetch_add(&j->codec_bytes,e.stored+PZC_ENTRY);
done:
    atomic_fetch_add(&j->decode_count,1);atomic_fetch_add(&j->decode_ms,aster_os_uptime32()-began);
    snprintf(j->codec_cached_path,sizeof(j->codec_cached_path),"%s",p);
    j->codec_cached_total=m->raw;j->codec_cached_page=page;return true;
}
static bool read_range(void *ctx,const char *p,uint32_t total,uint32_t offset,uint8_t *pixels,size_t n)
{
    scene_job_t *j=ctx;
    if(!j||!pixel_path(p))return read_physical(ctx,p,total,offset,pixels,n);
    if(!pixels||!n||offset>total||n>total-offset)return false;
    unsigned k;
    for(k=0;k<8;k++)if(j->codecs[k].logical==total&&!strcmp(j->codecs[k].path,p))break;
    if(k==8){
        uint32_t physical;pzc_meta_t meta;
        if(!inspect_pixel(j,p,total,&physical,&meta))return false;
        k=j->codec_victim++%8;snprintf(j->codecs[k].path,sizeof(j->codecs[k].path),"%s",p);
        j->codecs[k].logical=total;j->codecs[k].physical=physical;j->codecs[k].meta=meta;
        j->codecs[k].id=++j->codec_id;
    }
    const pzc_meta_t *m=&j->codecs[k].meta;
    if(!m->count)return read_physical(j,p,total,offset,pixels,n);
    while(n){
        if(!checkpoint(j))return false;
        uint32_t f=offset/m->frame,within=offset%m->frame;
        uint32_t page=f*pzc_per_frame(m)+within/PZC_PAGE,at=within%PZC_PAGE;
        size_t take=pzc_page_bytes(m,page)-at;if(take>n)take=n;
        if(!codec_decode(j,p,m,page))return false;
        memcpy(pixels,j->codec_scratch+PZC_PAGE+at,take);pixels+=take;offset+=(uint32_t)take;n-=take;
    }
    return true;
}
/* Worker-only, bounded fixed descriptor and asset length preflight. */
static bool load_actor(scene_job_t *j,unsigned slot,unsigned id,prism_scene_sprite_t candidate[3])
{
    char path[48];
    uint8_t bytes[PRISM_BOARD_ACTOR_BYTES];
    if (slot<1 || slot>2 || !id || id>j->library_counts[slot-1]) return false;
    snprintf(path,sizeof(path),"actors/a-%u-%u.pac",slot,id);
    if (!read_range(NULL,path,sizeof(bytes),0,bytes,sizeof(bytes)) ||
        !prism_board_library_actor(bytes,sizeof(bytes),slot,id,candidate)) return false;
    for (unsigned i=0;i<3;i++) {
        if (!asset_check(NULL,candidate[i].path,candidate[i].bytes)) return false;
        candidate[i].fps=prism_board_runtime_fps(candidate[i].frames,candidate[i].fps);
    }
    return true;
}

/* Sidecars are optional, read only by the resource worker. No action
 * catalogue or frame is pinned globally. A damaged optional file falls
 * back to the ordinary PAL idle/music/sleep clips. */
static void load_actions(scene_job_t *j,unsigned slot,unsigned id)
{
    unsigned k=slot-1;char path[48];uint64_t n;
    memset(&j->actions[k],0,sizeof(j->actions[k]));
    prism_action_reset(&j->behavior[k],aster_os_uptime32()^(id*65537u+slot));
    j->peer[k]=false;
    snprintf(path,sizeof(path),"actors/a-%u-%u.pad",slot,id);
    if (!stat_size(path,&n)) return;
    if (n>sizeof(j->action_file) || n<PRISM_ACTION_HEADER ||
        !read_range(NULL,path,(uint32_t)n,0,j->action_file,(size_t)n) ||
        !prism_action_parse(j->action_file,(size_t)n,slot,id,&j->actions[k])) {
        aster_service_logf(3,"scene-action: optional catalog invalid slot=%u actor=%u",slot,id);
        return;
    }
    prism_action_upgrade_default(&j->actions[k]);
    for (unsigned i=0;i<j->actions[k].count;i++) {
        prism_action_clip_t *a=&j->actions[k].clips[i];
        a->fps=prism_board_runtime_fps(a->frames,a->fps);
    }
    aster_service_logf(3,"scene-action: catalog slot=%u actor=%u clips=%u",
        slot,id,(unsigned)j->actions[k].count);
}
static void reset_behavior(scene_job_t *j)
{
    j->context_valid=false;atomic_store(&behavior_taps,0);
    for (unsigned k=0;k<2;k++) {
        prism_board_scene_action(&j->renderer,k+1,0,NULL,0);
        prism_action_reset(&j->behavior[k],aster_os_uptime32()^(j->choices[k]*65537u+k+1u));
        j->peer[k]=false;
    }
}
static int render_behavior(scene_job_t *j)
{
    const uint32_t active[2]={1,1};
    prism_scene_plan_t plan;
    if (!prism_scene_plan_selected(&j->manifest,j->minute,j->weather,j->playing,active,&plan)) return -1;
    bool night=(j->manifest.night_mask & (1u<<plan.period))!=0;
    bool idle=!j->playing && !night;
    unsigned events=0,taps=atomic_exchange(&behavior_taps,0);
    if(j->context_valid) {
        if(j->last_playing!=j->playing) events|=j->playing?PRISM_EV_PLAY:PRISM_EV_STOP;
        if(j->last_night!=night) events|=night?PRISM_EV_NIGHT:PRISM_EV_DAWN;
        if(j->last_weather!=j->weather) {
            events|=PRISM_EV_WEATHER;
            if(j->weather==PRISM_WEATHER_RAIN)events|=PRISM_EV_RAIN;
            if(j->weather==PRISM_WEATHER_SNOW)events|=PRISM_EV_SNOW;
        }
    }
    j->context_valid=true;j->last_night=night;j->last_playing=j->playing;j->last_weather=j->weather;
    bool permit=aster_audio_qos_permit_kind(ASTER_QOS_ANIMATION);
    if (!permit && idle) aster_audio_qos_note_defer();
    bool signals[2]={false,false};
    for (unsigned k=0;k<2;k++) {
        unsigned old=j->renderer.action_id[k];
        unsigned input=events | (j->peer[k]?PRISM_EV_PEER:0) | ((taps&(1u<<k))?PRISM_EV_TAP:0);
        unsigned id=prism_behavior_tick(&j->behavior[k],&j->actions[k],j->elapsed,night,j->playing,permit,input,&signals[k]);
        prism_scene_sprite_t sprite;
        j->peer[k]=false;
        if (!permit && idle) continue;
        if (id && (!prism_action_sprite(&j->actions[k],id,&sprite) ||
            (id!=old && !asset_check(NULL,sprite.path,sprite.bytes)))) {
            j->behavior[k].active=0;j->behavior[k].elapsed_ms=0;
            j->behavior[k].wait_ms=(uint32_t)j->actions[k].interval*1000u;
            signals[k]=false;id=0;j->action_fallbacks++;
            aster_service_logf(3,"scene-action: missing clip slot=%u",k+1);
        }
        if (!prism_board_scene_action(&j->renderer,k+1,id,id?&sprite:NULL,j->behavior[k].elapsed_ms)) return -1;
        if (id && id!=old) {
            j->action_starts[k]++;
            unsigned mask=j->actions[k].clips[id-1].events;
            if((input&mask)&PRISM_EV_PEER)j->peer_starts[k]++;
            if((input&mask)&PRISM_EV_TAP)j->tap_starts[k]++;
            if(signals[k])j->signal_starts[k]++;
        }
        if (id!=old) aster_service_logf(3,"scene-action: slot=%u clip=%u peer=%u",k+1,id,(unsigned)signals[k]);
    }
    /* Deliver one hop on the next permitted tick, no reciprocal response loop. */
    if (!permit && idle) return 0;
    j->peer[0]=signals[1];j->peer[1]=signals[0];
    bool optional=j->renderer.action_id[0] || j->renderer.action_id[1];
    int rc=prism_board_scene_render(&j->renderer,j->bank,j->minute,
                    j->weather,j->playing,active,j->elapsed);
    if (rc<0 && optional && !atomic_load(&stop)) {
        aster_service_logf(3,"scene-action: optional frame rollback");
        j->action_fallbacks++;reset_behavior(j);prism_board_scene_action_recover(&j->renderer);
        rc=prism_board_scene_render(&j->renderer,j->bank,j->minute,
                    j->weather,j->playing,active,j->elapsed);
    }
    return rc;
}

static bool load_library(scene_job_t *j)
{
    uint64_t n;
    if (!stat_size("actors/library.pal",&n)) return !atomic_load(&stop);
    uint8_t bytes[PRISM_BOARD_LIBRARY_HEADER];
    if (n!=sizeof(bytes) || !read_range(NULL,"actors/library.pal",sizeof(bytes),0,bytes,sizeof(bytes)) ||
        !prism_board_library_header(bytes,sizeof(bytes),j->library_counts) ||
        !prism_board_library_base(&j->manifest)) return false;
    j->dynamic=true;
    for (unsigned slot=1;slot<=2;slot++) {
        prism_scene_sprite_t candidate[3];
        uint32_t id=j->choices[slot-1];
        if (!id || id>j->library_counts[slot-1]) id=1;
        if (!load_actor(j,slot,id,candidate)) {
            id=1;
            if (!load_actor(j,slot,id,candidate)) return false;
        }
        memcpy(&j->manifest.sprites[(slot-1)*3],candidate,sizeof(candidate));
        j->choices[slot-1]=id;
        load_actions(j,slot,id);
    }
    return true;
}

static bool load_manifest(scene_job_t *j)
{
    uint64_t n;
    if (!stat_size("manifest.json",&n) || !n || n>PRISM_SCENE_MAX_BYTES) return false;
    uint8_t *bytes=psram_alloc(NULL,(size_t)n);
    prism_scene_manifest_t *scratch=psram_alloc(NULL,sizeof(*scratch));
    bool ok=bytes && scratch && read_range(NULL,"manifest.json",(uint32_t)n,0,bytes,(size_t)n) &&
        prism_scene_parse_scratch(bytes,(size_t)n,&j->manifest,scratch) &&
        !strcmp(j->manifest.id,"prism.fairy");
    psram_free(NULL,bytes); psram_free(NULL,scratch);
    if (!ok || !load_library(j) || !prism_scene_check_assets(&j->manifest,asset_check,NULL)) return false;
    bool env_ok=false;
    if(stat_size("environment.pen",&n)) {
        uint8_t *env_data=n>=PRISM_ENV_HEADER && n<=PRISM_ENV_FILE_MAX?psram_alloc(NULL,(size_t)n):NULL;
        env_ok=env_data && read_range(NULL,"environment.pen",(uint32_t)n,0,env_data,(size_t)n) &&
            prism_environment_parse(env_data,(size_t)n,&j->environment);
        psram_free(NULL,env_data);
        if(!env_ok)aster_service_logf(3,"scene-env: invalid optional PEN; use automatic defaults");
    }
    if(!env_ok)prism_environment_default(&j->environment);
    prism_cloud_mask_default(&j->cloud_mask);
    uint8_t cloud_data[PRISM_CLOUD_FILE_MAX];
    uint64_t cloud_size=0;
    bool pixel=false;
    if(stat_size("cloud.pcl",&cloud_size)){
        if(cloud_size>=8u&&cloud_size<=PRISM_CLOUD_PIXEL_MAX&&
           read_range(NULL,"cloud.pcl",(uint32_t)cloud_size,0,cloud_data,4)){
            pixel=!memcmp(cloud_data,"PCL2",4)||!memcmp(cloud_data,"PCL3",4);
            if(!pixel&&!(cloud_size<=sizeof(cloud_data)&&read_range(NULL,"cloud.pcl",(uint32_t)cloud_size,0,cloud_data,(size_t)cloud_size)&&
                         prism_cloud_mask_parse(cloud_data,(size_t)cloud_size,&j->cloud_mask)))
                aster_service_logf(3,"scene-env: invalid cloud mask; use default");
        }
    }
    /* Optional PMO metadata is read once during resource preparation. */
    if(j->dynamic && stat_size("motion.pmo",&n) && n>=16u && n<=PRISM_MOTION_FILE_MAX){
        uint8_t *buf=psram_alloc(NULL,(size_t)n);
        j->motion_valid=buf && read_range(NULL,"motion.pmo",(uint32_t)n,0,buf,(size_t)n) &&
            prism_motion_parse(buf,(size_t)n,&j->motion);
        psram_free(NULL,buf);
        if(j->motion_valid)for(unsigned i=0;i<2;i++){
            const uint16_t *r=j->motion.overlay[i];uint32_t bytes=(uint32_t)r[2]*r[3]*3u;
            if(!bytes)continue;
            j->overlay_pixels[i]=psram_alloc(j,bytes);
            if(!j->overlay_pixels[i]||!read_range(NULL,i?"motion/foreground.rgb565a8":"motion/rear.rgb565a8",bytes,0,j->overlay_pixels[i],bytes)){
                j->motion_valid=false;break;
            }
            j->overlay_bytes+=bytes;
        }
        if(!j->motion_valid){
            for(unsigned i=0;i<2;i++){psram_free(NULL,j->overlay_pixels[i]);j->overlay_pixels[i]=NULL;}
            j->overlay_bytes=0;
            aster_service_logf(3,"scene-motion: invalid optional PMO; use static layout");
        }
    }
    j->cloud_capacity=prism_environment_cloud_budget(&j->environment);
    if(pixel&&j->cloud_capacity){
        const size_t aligned=((size_t)cloud_size+3u)&~(size_t)3u;
        const size_t bytes=aligned+j->cloud_capacity*CLOUD_TILE_BYTES;
        uint8_t *storage=psram_alloc(j,bytes);
        if(storage&&read_range(NULL,"cloud.pcl",(uint32_t)cloud_size,0,storage,(size_t)cloud_size)&&prism_cloud_pixel_parse(storage,(size_t)cloud_size,j->cloud_planes)){
            j->cloud_pixel_mask=storage;j->cloud_tiles=storage+aligned;
            j->cloud_mask_version=storage[3]-'0';j->cloud_bytes=(unsigned)bytes;
            j->overlay_bytes+=(uint32_t)bytes;
            aster_service_logf(3,"scene-env: PCL%u mask mounted bytes=%u slots=%u",j->cloud_mask_version,(unsigned)bytes,j->cloud_capacity);
        }else{
            psram_free(NULL,storage);
            aster_service_logf(3,"scene-env: pixel cloud mask unavailable; use rectangular fallback");
        }
    }
    for (unsigned i=0;i<2;i++) {
        uint32_t n=j->dynamic?j->library_counts[i]:j->manifest.actor_count[i];
        j->choices[i]=!n?0u:j->choices[i] && j->choices[i]<=n?j->choices[i]:1u;
    }
    const prism_board_scene_io_t io={j,psram_alloc,psram_free,read_range,checkpoint};
    return j->dynamic?prism_board_scene_init_layered(&j->renderer,&j->manifest,&io):
        prism_board_scene_init(&j->renderer,&j->manifest,&io);
}
/* Use the actual manifest's night mask, not a hard-coded night start. */
static void apply_test_period(scene_job_t *j)
{
    if(!j->background_choice || !j->manifest.period_count)return;
    bool night=j->background_choice==2u;
    for(unsigned i=0;i<j->manifest.period_count;i++){
        if(((j->manifest.night_mask&(1u<<i))!=0)==night){
            j->minute=j->manifest.period_start[i];return;
        }
    }
}
/* During JOB_READY UI may still be rendering the previous bank. Only
 * warm one compressed block, never touch frame surfaces or descriptors. */
static bool warm_next_block(scene_job_t *j)
{
    if(!j->stream_cache||!j->renderer.valid)return false;
    for(unsigned i=0;i<2;i++){
        unsigned k=1u+((j->warm_turn+i)&1u);
        const prism_board_surface_t *a=&j->renderer.surfaces[k][j->renderer.shown[k]];
        if(!a->valid||a->frames<2)continue;
        unsigned c;
        for(c=0;c<8;c++)if(j->codecs[c].logical==a->total&&!strcmp(j->codecs[c].path,a->path))break;
        if(c==8||!j->codecs[c].meta.count)continue;
        const pzc_meta_t *m=&j->codecs[c].meta;
        uint32_t file=j->codecs[c].id,page=((a->frame+1u)%a->frames)*pzc_per_frame(m);
        uint32_t off=PZC_HEAD+page*PZC_ENTRY;
        unsigned ix=prism_stream_find(j->index_keys,PRISM_STREAM_INDEX_SLOTS,&j->stream_stamp,file,off,PZC_ENTRY);
        if(ix==PRISM_STREAM_INDEX_SLOTS)continue; /* don't load a new table speculatively */
        pzc_entry_t e;
        if(!pzc_entry(m,page,j->stream_cache+PRISM_STREAM_DATA_BYTES+ix*PRISM_STREAM_INDEX_BYTES+
            off-j->index_keys[ix].offset,&e))continue;
        uint32_t start=e.offset/PRISM_STREAM_BLOCK*PRISM_STREAM_BLOCK;
        uint32_t bytes=m->physical-start;
        if(bytes>PRISM_STREAM_BLOCK)bytes=PRISM_STREAM_BLOCK;
        if(prism_stream_find(j->block_keys,PRISM_STREAM_BLOCKS,&j->stream_stamp,file,start,bytes)!=PRISM_STREAM_BLOCKS)continue;
        unsigned b=prism_stream_victim(j->block_keys,PRISM_STREAM_BLOCKS,j->stream_stamp);
        j->block_keys[b].bytes=0;j->warm_turn=k&1u;
        atomic_fetch_add(&j->warm_attempts,1);
        if(!read_physical(j,a->path,m->physical,start,j->stream_cache+b*PRISM_STREAM_BLOCK,bytes))return false;
        prism_stream_commit(&j->block_keys[b],&j->stream_stamp,file,start,bytes);
        atomic_fetch_add(&j->block_loads,1);atomic_fetch_add(&j->warm_blocks,1);return true;
    }
    return false;
}
static void worker_main(void *context)
{
    scene_job_t *j=context;
    bool loaded=load_manifest(j);
    if (!loaded) { atomic_store(&phase,JOB_FAILED); return; }
    apply_test_period(j);
    bool warmed=false;
    while(!atomic_load(&stop)) {
        int p=atomic_load(&phase);
        if (p!=JOB_REQUEST) {
            bool work=false;
            if (((p==JOB_IDLE&&(int32_t)(atomic_load(&prefetch_deadline)-aster_os_uptime32())>8)||(p==JOB_READY&&!warmed)) && j->dynamic && atomic_load(&allow_prefetch) &&
                pressure()==PR_ANIM_NORMAL && aster_audio_qos_permit_kind(ASTER_QOS_ANIMATION) &&
                aster_resource_io_try(ASTER_RESOURCE_BACKGROUND_IO,0).allowed) {
                j->prefetching=true;j->prefetch_phase=p;
                if(p==JOB_READY){warmed=true;work=warm_next_block(j);}
                else{
                    unsigned preferred=atomic_load(&prefetch_preferred);
                    int result=prism_board_scene_prefetch_one(&j->renderer,preferred<2u?preferred:j->renderer.prefetch_turn);
                    if(result<0)atomic_fetch_add(&j->prefetch_cancels,1);
                    work=result>0;
                }
                j->prefetching=false;
            }
            /* Successful prefetch can immediately try the other actor;
             * idle/canceled work backs off instead of spinning. */
            if(!work)aster_os_sleep_ms(2);
            continue;
        }
        warmed=false;
        uint32_t worker_began=aster_os_uptime32();
        int rc;
        if (j->dynamic) {
            if (j->selecting) {
                unsigned slot=j->choices[0]!=j->previous[0]?1u:2u;
                reset_behavior(j);
                prism_scene_sprite_t candidate[3];
                bool ok=load_actor(j,slot,j->choices[slot-1],candidate);
                rc=prism_board_scene_replace_actor(&j->renderer,&j->manifest,slot,
                    ok?candidate:NULL,j->bank,j->minute,j->weather,j->playing,j->elapsed);
                if (rc==1) load_actions(j,slot,j->choices[slot-1]);
            } else rc=render_behavior(j);
        } else rc=j->selecting?
            prism_board_scene_select(&j->renderer,j->bank,j->minute,j->weather,
                                     j->playing,j->previous,j->choices,j->elapsed):
            prism_board_scene_render(&j->renderer,j->bank,j->minute,j->weather,
                                     j->playing,j->choices,j->elapsed);
        atomic_fetch_add(&j->worker_count,1);atomic_fetch_add(&j->worker_ms,aster_os_uptime32()-worker_began);
        if (rc==2) memcpy(j->choices,j->previous,sizeof(j->choices));
        atomic_store(&phase,rc<0?JOB_FAILED:rc==2?JOB_ROLLED_BACK:rc?JOB_READY:JOB_UNCHANGED);
        if (rc<0) break;
    }
    for (unsigned i=0;i<2;i++) close_stream(&j->streams[i]);
}
static bool reap(void)
{
    if (worker.handle && aster_os_task_join(&worker,0)) return false;
    if (job) {
        prism_board_scene_drop(&job->renderer);for(unsigned i=0;i<2;i++)psram_free(NULL,job->overlay_pixels[i]);psram_free(NULL,job->cloud_pixel_mask);if(job->codec_scratch)psram_free(NULL,job->codec_scratch);page_cache_drop(job);stream_cache_drop(job);psram_free(NULL,job);job=NULL;
        stable_peak=stable_hits=stable_reads=0;stable_layered=false;
        memset(stable_slot_reads,0,sizeof(stable_slot_reads));memset(stable_slot_hits,0,sizeof(stable_slot_hits));
        memset(stable_slot_attempts,0,sizeof(stable_slot_attempts));
        stable_resumed_frames=stable_resumed_pixels=stable_converted_pixels=0;
        aster_service_logf(3,"scene-stable: released worker and pixel buffers");
    }
    atomic_store(&phase,JOB_IDLE);
    return true;
}
static void stop_worker(void)
{
    atomic_store(&stop,true);
    if (!quarantined) (void)reap();
}
static void sample(scene_job_t *j,unsigned bank,uint32_t elapsed)
{
    aster_time_info_t t={.size=sizeof(t),.version=1};
    j->minute=(!aster_ui_shell_wall_clock(&t) && t.hour<24 && t.minute<60)?t.hour*60u+t.minute:480u;
    aster_player_info_t player={.size=sizeof(player),.version=1};
    j->playing=!aster_player_service_info(&player) && player.state==ASTER_PLAYER_PLAYING;
    j->weather=(prism_scene_weather_t)atomic_load(&system_weather);
#ifdef PRISM_SCENE_HOST_BACKEND
    if(host_minute>=0) j->minute=(unsigned)host_minute;
    if(host_playing>=0) j->playing=host_playing!=0;
    if(host_weather>=0){j->weather=(prism_scene_weather_t)host_weather;}
#endif
    unsigned test=atomic_load(&scene_test_override);
    if(test&255u)j->weather=(prism_scene_weather_t)((test&255u)-1u);
    j->background_choice=test>>8;
    apply_test_period(j);
    j->bank=bank; j->elapsed=elapsed;
}
static int prepare(void)
{
    if (quarantined || !aster_ui_shell_storage_mounted()) return -1;
    if (atomic_load(&stop) && !reap()) return 0;
    if (job) {
        int p=atomic_load(&phase);
        return p==JOB_READY?1:p==JOB_FAILED?-1:0;
    }
    job=psram_alloc(NULL,sizeof(*job));
    if (!job) return -1;
    memset(job,0,sizeof(*job));
    atomic_init(&job->codec_pages,0);atomic_init(&job->codec_hits,0);atomic_init(&job->codec_bytes,0);
    atomic_init(&job->cache_bytes,0);atomic_init(&job->cache_reuse,0);atomic_init(&job->cache_base_hits,0);
    atomic_init(&job->decode_ms,0);atomic_init(&job->decode_count,0);
    atomic_init(&job->worker_ms,0);atomic_init(&job->worker_count,0);
    atomic_init(&job->io_us,0);atomic_init(&job->io_calls,0);atomic_init(&job->io_bytes,0);atomic_init(&job->decode_cpu_us,0);atomic_init(&job->resource_peak,0);
    atomic_init(&job->stream_bytes,0);atomic_init(&job->index_hits,0);atomic_init(&job->index_loads,0);
    atomic_init(&job->block_hits,0);atomic_init(&job->block_loads,0);atomic_init(&job->stream_reuse_bytes,0);
    atomic_init(&job->qos_checks,0);atomic_init(&job->qos_yields,0);atomic_init(&job->qos_wait_us,0);atomic_init(&job->io_seeks,0);
    atomic_init(&job->warm_blocks,0);atomic_init(&job->warm_attempts,0);atomic_init(&job->prefetch_cancels,0);atomic_init(&job->cache_evictions,0);
    atomic_store(&prefetch_preferred,2);atomic_store(&prefetch_deadline,0);
    atomic_store(&behavior_taps,0);
    started=aster_os_uptime32(); sample(job,0,0);
    memcpy(job->choices,selected,sizeof(selected));
    atomic_store(&allow_prefetch,false);
    atomic_store(&stop,false); atomic_store(&phase,JOB_REQUEST);
    const aster_os_task_config_t cfg={.name="prism_scene",.stack_bytes=6144,
        .priority=14,.core=-1};
    if (aster_os_task_start(&worker,&cfg,worker_main,job)) { stop_worker(); return -1; }
    return 0;
}
static void cancel_prepare(void)
{
    /* Shell polls this on inactive routes, including during regular ticks.
     * Do not cancel the active route's own remount / animation worker. */
    if (!ready && !want_show && !quarantined && job) stop_worker();
}
static bool drain(void)
{
    uint32_t began=aster_os_uptime32();bool ok=true;
    if (aster_device_has(ASTER_DEVICE_METHOD_display_flush_drain_checked))
        ok=aster_device_display_flush_drain_checked()==0;
    else aster_device_display_flush_drain();
    drain_count++;drain_ms+=aster_os_uptime32()-began;if(!ok)drain_errors++;
    return ok;
}
/* Nothing pumps LVGL between publication and environment preparation.
 * Reuse the same successful fence inside one UI tick only. */
static bool drain_tick(void)
{
    if(!tick_drained)tick_drained=drain();
    return tick_drained;
}
static lv_obj_t *label(lv_obj_t *parent, const char *text, unsigned px, int width)
{
    lv_obj_t *obj = lv_label_create(parent);
    if (!obj) return NULL;
    aster_ui_font_warm(px, text);
    lv_obj_set_style_text_font(obj, aster_ui_font(px), 0);
    lv_obj_set_style_text_color(obj, lv_color_hex(layout.fg), 0);
    lv_obj_set_width(obj, width);
    lv_obj_set_style_text_align(obj, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(obj, LV_LABEL_LONG_MODE_DOTS);
    lv_label_set_text(obj, text);
    return obj;
}

static void media_control(uint32_t command){
    aster_player_request_t q={.size=sizeof(q),.version=1,.command=command};
    if(music_known)(void)aster_player_service_control(&q);
}
static void on_prev(lv_event_t *e){(void)e;media_control(ASTER_PLAYER_PREVIOUS);}
static void on_next(lv_event_t *e){(void)e;media_control(ASTER_PLAYER_NEXT);}
static void on_play(lv_event_t *e){
    (void)e;
    aster_player_info_t info={.size=sizeof(info),.version=1};
    if(!music_known || aster_player_service_info(&info))return;
    if(info.state==ASTER_PLAYER_PLAYING)media_control(ASTER_PLAYER_PAUSE);
    else if(info.state==ASTER_PLAYER_PAUSED)media_control(ASTER_PLAYER_RESUME);
}
/* Vector line icons, independent of cpfont symbol coverage. */
static const lv_point_precise_t prev_arrow[]={{16,9},{5,17},{16,25}};
static const lv_point_precise_t next_arrow[]={{5,9},{16,17},{5,25}};
static const lv_point_precise_t play_arrow[]={{9,8},{23,17},{9,26},{9,8}};
static const lv_point_precise_t prev_bar[]={{3,8},{3,26}};
static const lv_point_precise_t next_bar[]={{23,8},{23,26}};
static const lv_point_precise_t pause_left[]={{11,8},{11,26}};
static const lv_point_precise_t pause_right[]={{21,8},{21,26}};
static lv_obj_t *line_icon(lv_obj_t *parent,const lv_point_precise_t *p,uint32_t count){
    lv_obj_t *o=lv_line_create(parent);if(!o)return NULL;
    lv_line_set_points(o,p,count);lv_obj_set_size(o,30,34);lv_obj_center(o);
    lv_obj_set_style_line_width(o,3,0);lv_obj_set_style_line_rounded(o,true,0);
    lv_obj_clear_flag(o,LV_OBJ_FLAG_CLICKABLE);return o;
}
static const prism_widget_t *widget(unsigned kind){return &job->manifest.widgets[kind];}
static int music_x(int n){return (int)(widget(PRISM_WIDGET_MUSIC)->rect.width*(unsigned)n/226u);}
static int music_y(int n){return (int)(widget(PRISM_WIDGET_MUSIC)->rect.height*(unsigned)n/164u);}
static unsigned music_font(unsigned old){
    unsigned f=widget(PRISM_WIDGET_MUSIC)->font;
    return old==20?f:old==16?f-4:f-6u<12u?12u:f-6u;
}
static bool music_button(unsigned idx,int x,lv_event_cb_t cb){
    lv_obj_t *b=lv_button_create(music_card);if(!b)return false;music_controls[idx]=b;
    lv_obj_set_size(b,music_x(58),music_y(40));lv_obj_set_pos(b,music_x(x),music_y(112));lv_obj_set_style_pad_all(b,0,0);
    lv_obj_set_style_radius(b,14,0);lv_obj_set_style_shadow_width(b,0,0);
    music_glyphs[idx][0]=line_icon(b,idx==0?prev_arrow:idx==1?play_arrow:next_arrow,idx==1?4:3);
    music_glyphs[idx][1]=line_icon(b,idx==0?prev_bar:idx==1?pause_right:next_bar,2);
    if(!music_glyphs[idx][0]||!music_glyphs[idx][1])return false;
    if(idx==1)lv_obj_add_flag(music_glyphs[idx][1],LV_OBJ_FLAG_HIDDEN);
    if(widget(PRISM_WIDGET_MUSIC)->action==PRISM_WIDGET_TRANSPORT)lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,NULL);
    else lv_obj_clear_flag(b,LV_OBJ_FLAG_CLICKABLE);
    return true;
}
static void set_play_icon(bool active){
    lv_line_set_points(music_glyphs[1][0],active?pause_left:play_arrow,active?2:4);
    if(active)lv_obj_remove_flag(music_glyphs[1][1],LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(music_glyphs[1][1],LV_OBJ_FLAG_HIDDEN);
}
static void music_colors(bool night){
    if(!music_card)return;
    const prism_widget_t *w=widget(PRISM_WIDGET_MUSIC);
    bool custom=job->manifest.widget_mask&(1u<<PRISM_WIDGET_MUSIC);
    uint32_t fg=night?w->night_fg:w->day_fg,sub=custom?fg:night?0xb8cbd8:0x647e50;
    uint32_t accent=night?w->night_accent:w->day_accent;
    lv_obj_set_style_bg_color(music_card,lv_color_hex(night?w->night_bg:w->day_bg),0);
    lv_obj_set_style_border_color(music_card,lv_color_hex(custom?accent:night?0x8da9bb:0xe5e8c6),0);
    lv_obj_set_style_text_color(music_track,lv_color_hex(fg),0);
    lv_obj_set_style_text_color(music_artist,lv_color_hex(sub),0);
    lv_obj_set_style_text_color(music_elapsed,lv_color_hex(sub),0);
    lv_obj_set_style_text_color(music_duration,lv_color_hex(sub),0);
    lv_obj_set_style_bg_color(music_progress,lv_color_hex(custom?(night?w->night_bg:w->day_bg):night?0x53677a:0xd7dfbd),LV_PART_MAIN);
    lv_obj_set_style_bg_color(music_progress,lv_color_hex(custom?accent:night?0xd8dfa4:0x74954c),LV_PART_INDICATOR);
    for(unsigned k=0;k<3;k++){
        lv_obj_set_style_bg_color(music_controls[k],lv_color_hex(accent),0);
        for(unsigned j=0;j<2;j++)lv_obj_set_style_line_color(music_glyphs[k][j],lv_color_hex(0xffffee),0);
    }
}
static void label_change(lv_obj_t *o,const char *s,unsigned px){
    if(strcmp(lv_label_get_text(o),s)){aster_ui_font_warm(px,s);lv_label_set_text(o,s);}
}
static void fmt_duration(char *out,size_t n,uint32_t ms){
    uint32_t sec=ms/1000;snprintf(out,n,"%u:%02u",(unsigned)(sec/60),(unsigned)(sec%60));
}
static void poll_media(void){
    if(!music_card&&!widget_objects[PRISM_WIDGET_AUDIO])return;
    aster_player_info_t info={.size=sizeof(info),.version=1};
    music_known=aster_player_service_info(&info)==0;
    if(widget_objects[PRISM_WIDGET_AUDIO]){
        char value[48];
        if(music_known&&info.rate)snprintf(value,sizeof(value),"%lu Hz · %u bit",(unsigned long)info.rate,(unsigned)info.bits);
        else snprintf(value,sizeof(value),"音频 --");
        label_change(widget_objects[PRISM_WIDGET_AUDIO],value,widget(PRISM_WIDGET_AUDIO)->font);
    }
    if(!music_card)return;
    unsigned previous=music_state;music_state=music_known?info.state:ASTER_PLAYER_IDLE;
    info.title[sizeof(info.title)-1]=0;info.artist[sizeof(info.artist)-1]=0;
    const char *s=music_known&&info.title[0]?info.title:"音乐";
    const char *a=music_known&&info.artist[0]?info.artist:music_state==ASTER_PLAYER_OPENING?"正在打开":music_state==ASTER_PLAYER_ERROR?"播放失败":info.title[0]?"":"尚未播放";
    label_change(music_track,s,music_font(20));
    label_change(music_artist,a,music_font(16));
    bool valid=music_known&&info.duration_ms&&(info.mode!=ASTER_PLAYER_BLUETOOTH||(info.flags&ASTER_PLAYER_F_POSITION));
    uint32_t pos=valid?(info.position_ms>info.duration_ms?info.duration_ms:info.position_ms):0;
    int value=valid?(int)((uint64_t)pos*1000/info.duration_ms):0;
    if(lv_bar_get_value(music_progress)!=value)lv_bar_set_value(music_progress,value,LV_ANIM_OFF);
    char t[24];if(valid)fmt_duration(t,sizeof(t),pos);else strcpy(t,"--:--");label_change(music_elapsed,t,music_font(14));
    if(music_known&&info.duration_ms)fmt_duration(t,sizeof(t),info.duration_ms);else strcpy(t,"--:--");label_change(music_duration,t,music_font(14));
    if(previous!=music_state)set_play_icon(music_state==ASTER_PLAYER_PLAYING);
    for(unsigned i=0;i<3;i++){
        bool enabled=widget(PRISM_WIDGET_MUSIC)->action==PRISM_WIDGET_TRANSPORT&&music_known&&(i!=1||music_state==ASTER_PLAYER_PLAYING||music_state==ASTER_PLAYER_PAUSED);
        if(enabled && lv_obj_has_state(music_controls[i],LV_STATE_DISABLED))lv_obj_remove_state(music_controls[i],LV_STATE_DISABLED);
        else if(!enabled && !lv_obj_has_state(music_controls[i],LV_STATE_DISABLED))lv_obj_add_state(music_controls[i],LV_STATE_DISABLED);
    }
}
/* Live player UI; no album art, new asset stream, decoder or timer. */
static lv_obj_t *music_label(const char *text,int x,int y,int w,unsigned px)
{
    lv_obj_t *o=label(music_card,text,music_font(px),music_x(w));
    if(o){lv_obj_set_pos(o,music_x(x),music_y(y));lv_obj_set_style_text_align(o,LV_TEXT_ALIGN_LEFT,0);}
    return o;
}
static bool music_create(void)
{
    const prism_widget_t *w=widget(PRISM_WIDGET_MUSIC);
    if(!w->visible)return true;
    music_card=lv_obj_create(root);
    if(!music_card)return false;
    widget_objects[PRISM_WIDGET_MUSIC]=music_card;
    lv_obj_remove_style_all(music_card);
    lv_obj_set_size(music_card,w->rect.width,w->rect.height);lv_obj_set_pos(music_card,w->rect.x,w->rect.y);
    lv_obj_set_style_pad_all(music_card,0,0);
    lv_obj_set_style_bg_opa(music_card,w->opacity,0);
    lv_obj_set_style_radius(music_card,w->radius,0);lv_obj_set_style_border_width(music_card,1,0);
    lv_obj_clear_flag(music_card,LV_OBJ_FLAG_SCROLLABLE);
    music_track=music_label("音乐",14,10,196,20);
    music_artist=music_label("尚未播放",14,41,196,16);
    music_progress=lv_bar_create(music_card);
    music_elapsed=music_label("--:--",14,82,94,14);
    music_duration=music_label("--:--",115,82,95,14);
    if(!music_track||!music_artist||!music_progress||!music_elapsed||!music_duration)return false;
    lv_obj_set_pos(music_progress,music_x(14),music_y(70));lv_obj_set_size(music_progress,music_x(196),music_y(6));
    lv_bar_set_range(music_progress,0,1000);
    lv_obj_set_style_text_align(music_duration,LV_TEXT_ALIGN_RIGHT,0);
    if(!music_button(0,14,on_prev)||!music_button(1,83,on_play)||!music_button(2,152,on_next))return false;
    music_known=false;music_state=ASTER_PLAYER_IDLE;
    music_updated=aster_os_uptime32();
    return true;
}
static void music_reset(void)
{
    music_card=music_track=music_artist=music_progress=music_elapsed=music_duration=NULL;
    memset(music_controls,0,sizeof(music_controls));memset(music_glyphs,0,sizeof(music_glyphs));
    music_known=false;music_state=ASTER_PLAYER_IDLE;music_updated=0;
}

static void on_flux(lv_event_t *event)
{
    (void)event;
    (void)aster_ui_shell_theme_request_id("flux");
}

static void close_actor_panel(void)
{
    if (actor_panel) lv_obj_add_flag(actor_panel,LV_OBJ_FLAG_HIDDEN);
}
static void on_settings(lv_event_t *event)
{
    (void)event;
    if (ready && !pending_id[0] && !launch_queued) {
        close_actor_panel();
        aster_qpanel_open_settings();
    }
}

static void on_launch(lv_event_t *event)
{
    const char *id = lv_event_get_user_data(event);
    if (!launch_queued && !pending_id[0] && id && id[0])
        snprintf(pending_id, sizeof(pending_id), "%s", id);
}

static void on_page(lv_event_t *event)
{
    if (!launch_queued && !pending_id[0])
        page_delta = (int)(intptr_t)lv_event_get_user_data(event);
}

static bool button(lv_obj_t *parent, const char *text, int x, int y, int w, int h,
                   lv_event_cb_t cb, void *data)
{
    lv_obj_t *obj = lv_button_create(parent);
    if (!obj) return false;
    lv_obj_remove_style_all(obj);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_size(obj, w, h);
    lv_obj_set_style_bg_color(obj, lv_color_hex(layout.surface), 0);
    lv_obj_set_style_bg_color(obj, lv_color_hex(layout.accent), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(obj, 10, 0);
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *caption = label(obj, text, 16, w - 12);
    if (!caption) return false;
    lv_obj_center(caption);
    lv_obj_add_event_cb(obj, cb, LV_EVENT_CLICKED, data);
    return true;
}

/* Only a bounded window of the live catalogue is instantiated. Each row
 * owns its ID; we never launch a stale index or accept an ID from JSON. */
static bool render_catalog(void)
{
    if (!catalog) return false;
    lv_obj_clean(catalog);
    notice = NULL;
    memset(row_ids, 0, sizeof(row_ids));
    int rows = (list_height - NAV_H) / ROW_H;
    if (rows < 1) return false;
    if (rows > MAX_ROWS) rows = MAX_ROWS;
    int count = aster_ui_shell_catalog_count();
    if (count < 0) count = 0;
    if (count > ASTER_SERVICE_MAX_APPS) count = ASTER_SERVICE_MAX_APPS;
    int pages = count ? (count + rows - 1) / rows : 1;
    if (page < 0) page = 0;
    if (page >= pages) page = pages - 1;
    if (!count) {
        lv_obj_t *empty = label(catalog, "No installed apps", 16, list_width);
        if (!empty) return false;
        lv_obj_set_pos(empty, 0, 6);
    }
    for (int i = 0; i < rows && page * rows + i < count; ++i) {
        aster_service_app_t app = {0};
        if (!aster_ui_shell_catalog_snapshot(page * rows + i, &app)) continue;
        app.id[sizeof(app.id) - 1] = 0;
        app.name[sizeof(app.name) - 1] = 0;
        if (!app.id[0]) continue;
        snprintf(row_ids[i], sizeof(row_ids[i]), "%s", app.id);
        if (!button(catalog, app.name[0] ? app.name : app.id, 0, i * ROW_H,
                    list_width, ROW_H - GAP, on_launch, row_ids[i]))
            return false;
    }
    int y = list_height - NAV_H;
    char caption[32];
    snprintf(caption, sizeof(caption), "%d / %d", page + 1, pages);
    notice = label(catalog, caption, 16, list_width - 128);
    if (!notice) return false;
    lv_obj_set_pos(notice, 64, y + 10);
    if (page > 0 && !button(catalog, "<", 0, y, 56, NAV_H - 4,
                            on_page, (void *)(intptr_t)-1))
        return false;
    if (page + 1 < pages &&
        !button(catalog, ">", list_width - 56, y, 56, NAV_H - 4,
                on_page, (void *)(intptr_t)1))
        return false;
    aster_ui_shell_catalog_ack();
    return true;
}

static void on_apps(lv_event_t *event)
{
    (void)event;
    if (!catalog || launch_queued || pending_id[0]) return;
    close_actor_panel();
    if (lv_obj_has_flag(catalog, LV_OBJ_FLAG_HIDDEN))
        lv_obj_remove_flag(catalog, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(catalog, LV_OBJ_FLAG_HIDDEN);
}

static const char *weather_label(unsigned weather)
{
    const char *names[]={"未知","晴朗","多云","阴天","下雨","下雪","雾"};
    return weather<=PRISM_WEATHER_FOG?names[weather]:names[0];
}
static void update_actor_panel(void)
{
    if (!actor_panel) return;
    for (unsigned slot=0;slot<2;slot++) {
        char text[64];
        const char *name=slot==0?"人物":"宠物";
        if (!actor_counts[slot]) snprintf(text,sizeof(text),"%s  无资源",name);
        else snprintf(text,sizeof(text),"%s  %u / %u",name,(unsigned)selected[slot],
                      (unsigned)actor_counts[slot]);
        aster_ui_font_warm(16,text);
        lv_label_set_text(actor_labels[slot],text);
    }
    unsigned test=atomic_load(&scene_test_override);
    unsigned background_mode=test>>8;
    const char *message=selection_failed?"资源加载失败，已保留原搭档":
        selection_active?"正在加载，音频优先":
        queued_slot>=0?"等待资源调度":background_mode==1?"白天 · 选择搭档":
        background_mode==2?"夜晚 · 选择搭档":"自动昼夜 · 选择搭档";
    char status[100];
    if(job && job->environment.count && !selection_failed && !selection_active && queued_slot<0)
        snprintf(status,sizeof(status),"%s · %s%s",message,(test&255u)?"测试":"",weather_label((test&255u)?(test&255u)-1u:shown_weather));
    else snprintf(status,sizeof(status),"%s",message);
    aster_ui_font_warm(16,status);
    lv_label_set_text(actor_message,status);
}
static void on_actor_close(lv_event_t *e)
{
    (void)e; close_actor_panel();
}
static void on_actor_step(lv_event_t *e)
{
    if (!ready || launch_queued || queued_slot>=0 || selection_active) return;
    intptr_t action=(intptr_t)lv_event_get_user_data(e);
    if (action!=1 && action!=-1 && action!=2 && action!=-2) return;
    unsigned slot=(unsigned)(action<0?-action:action)-1u;
    uint32_t count=actor_counts[slot], current=selected[slot];
    if (count<2 || !current || current>count) return;
    queued_slot=(int)slot;
    queued_variant=action>0?(current%count)+1u:current>1u?current-1u:count;
    selection_failed=false; update_actor_panel();
}
static void on_background(lv_event_t *e)
{
    if(!ready || !job || !job->dynamic)return;
    unsigned mode=(unsigned)(uintptr_t)lv_event_get_user_data(e);
    unsigned old=atomic_load(&scene_test_override);
    while(!atomic_compare_exchange_weak(&scene_test_override,&old,(old&255u)|(mode<<8))){}
    update_actor_panel();
}
static void on_weather_test(lv_event_t *e)
{
    unsigned code=(unsigned)(uintptr_t)lv_event_get_user_data(e);
    unsigned old=atomic_load(&scene_test_override);
    while(!atomic_compare_exchange_weak(&scene_test_override,&old,(old&~255u)|code)){}
    update_actor_panel();
}
static void on_actor_panel(lv_event_t *e)
{
    (void)e;
    if (!ready || launch_queued || pending_id[0] || aster_qpanel_is_open()) return;
    if (!actor_panel) {
        /* Bounded, lazy overlay; does not add bottom navigation or load
         * a thumbnail/asset on the UI owner. */
        actor_panel=lv_obj_create(root);
        if (!actor_panel) return;
        lv_obj_remove_style_all(actor_panel);
        lv_obj_set_pos(actor_panel,20,25); lv_obj_set_size(actor_panel,420,405);
        lv_obj_clear_flag(actor_panel,LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_bg_color(actor_panel,lv_color_hex(layout.bg),0);
        lv_obj_set_style_bg_opa(actor_panel,LV_OPA_COVER,0);
        for (unsigned slot=0;slot<2;slot++) {
            int y=48+(int)slot*55;
            intptr_t action=(intptr_t)slot+1;
            actor_labels[slot]=label(actor_panel,"",16,250);
            if (!actor_labels[slot]) goto fail;
            lv_obj_set_pos(actor_labels[slot],85,y+12);
            if (!button(actor_panel,"<",10,y,64,44,on_actor_step,(void *)(intptr_t)-action) ||
                !button(actor_panel,">",346,y,64,44,on_actor_step,(void *)(intptr_t)action)) goto fail;
        }
        actor_message=label(actor_panel,"",16,400);
        if (!actor_message) goto fail;
        lv_obj_set_pos(actor_message,10,8);
        if(job->dynamic && (!button(actor_panel,"自动",10,163,126,40,on_background,(void *)(uintptr_t)0) ||
            !button(actor_panel,"白天",147,163,126,40,on_background,(void *)(uintptr_t)1) ||
            !button(actor_panel,"夜晚",284,163,126,40,on_background,(void *)(uintptr_t)2)))goto fail;
        if(job->dynamic){
            const char *names[]={"真实天气","晴朗","多云","阴天","下雨","下雪","雾"};
            const unsigned codes[]={0,2,3,4,5,6,7};
            for(unsigned i=0;i<7;i++)
                if(!button(actor_panel,names[i],10+(int)(i%4)*102,218+(int)(i/4)*48,96,40,on_weather_test,(void *)(uintptr_t)codes[i]))goto fail;
        }
        if (!button(actor_panel,"关闭",150,329,120,40,on_actor_close,NULL)) goto fail;
    }
    if (catalog) lv_obj_add_flag(catalog,LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(actor_panel,LV_OBJ_FLAG_HIDDEN);
    update_actor_panel(); return;
fail:
    lv_obj_delete(actor_panel); actor_panel=actor_message=NULL;
    memset(actor_labels,0,sizeof(actor_labels));
}
static lv_obj_t *scene_label(const char *value,unsigned px,prism_scene_ui_slot_t slot)
{
    const prism_scene_rect_t *r=&job->manifest.ui[slot];
    lv_obj_t *obj=label(root,value,px,r->width);
    if (!obj) return NULL;
    lv_obj_set_pos(obj,r->x,r->y); lv_obj_set_size(obj,r->width,r->height);
    lv_label_set_long_mode(obj,LV_LABEL_LONG_MODE_CLIP);
    lv_obj_set_style_text_align(obj,LV_TEXT_ALIGN_LEFT,0);
    return obj;
}
static lv_obj_t *widget_label(unsigned kind,const char *text)
{
    const prism_widget_t *w=widget(kind);
    if(!w->visible)return NULL;
    lv_obj_t *o=label(root,text,w->font,w->rect.width);
    if(!o)return NULL;
    lv_obj_set_pos(o,w->rect.x,w->rect.y);lv_obj_set_size(o,w->rect.width,w->rect.height);
    lv_obj_set_style_text_align(o,LV_TEXT_ALIGN_LEFT,0);
    lv_label_set_long_mode(o,LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_bg_opa(o,w->opacity,0);
    lv_obj_set_style_radius(o,w->radius,0);
    lv_obj_clear_flag(o,LV_OBJ_FLAG_CLICKABLE);
    if(w->action==PRISM_WIDGET_SETTINGS||w->action==PRISM_WIDGET_SELECT){
        lv_obj_add_flag(o,LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(o,w->action==PRISM_WIDGET_SELECT?on_actor_panel:on_settings,LV_EVENT_CLICKED,NULL);
    }
    return o;
}
static bool widgets_create(void)
{
    static const char *const text[PRISM_WIDGET_COUNT]={"--:--","","搭档",NULL,"电量 --","音量 --","音频 --","天气 --"};
    memset(widget_objects,0,sizeof(widget_objects));
    for(unsigned k=0;k<PRISM_WIDGET_COUNT;k++){
        if(k==PRISM_WIDGET_MUSIC){if(!music_create())return false;continue;}
        if(!widget(k)->visible)continue;
        widget_objects[k]=widget_label(k,text[k]);
        if(!widget_objects[k])return false;
    }
    clock_label=widget_objects[PRISM_WIDGET_CLOCK];date_label=widget_objects[PRISM_WIDGET_DATE];
    status_label=widget_objects[PRISM_WIDGET_PARTNER];
    for(unsigned z=0;z<=15u;z++)for(unsigned k=0;k<PRISM_WIDGET_COUNT;k++)
        if(widget_objects[k]&&widget(k)->z==z)lv_obj_move_foreground(widget_objects[k]);
    device_updated=aster_os_uptime32()-2000u;
    poll_media();
    return true;
}
static void device_widgets_update(uint32_t now)
{
    if(now-device_updated<2000u)return;
    device_updated=now;
    char value[48];
    if(widget_objects[PRISM_WIDGET_WEATHER]){
        const unsigned weather=shown_weather;
#ifdef PRISM_SCENE_HOST_BACKEND
        if(!weather&&!host_city_configured)
            snprintf(value,sizeof(value),"天气 · 设置城市");
        else if(weather && host_weather==(int)weather && host_temperature!=-999)
            snprintf(value,sizeof(value),"%s %d°C",weather_label(weather),host_temperature);
        else
#endif
            snprintf(value,sizeof(value),"%s %s",(atomic_load(&scene_test_override)&255u)?"测试":"天气",weather_label(weather));
        label_change(widget_objects[PRISM_WIDGET_WEATHER],value,widget(PRISM_WIDGET_WEATHER)->font);
    }
    if(widget_objects[PRISM_WIDGET_BATTERY]){
        aster_power_battery_t battery={0};
        if(!aster_ui_shell_battery(&battery)&&(battery.flags&ASTER_POWER_PERCENT_VALID))
            snprintf(value,sizeof(value),"电量 %u%%",(unsigned)battery.percent);
        else snprintf(value,sizeof(value),"电量 --");
        label_change(widget_objects[PRISM_WIDGET_BATTERY],value,widget(PRISM_WIDGET_BATTERY)->font);
    }
    if(widget_objects[PRISM_WIDGET_VOLUME]){
        int v=aster_ui_shell_volume_display();
        if(v>=0&&v<=100)snprintf(value,sizeof(value),"音量 %d%%",v);
        else snprintf(value,sizeof(value),"音量 --");
        label_change(widget_objects[PRISM_WIDGET_VOLUME],value,widget(PRISM_WIDGET_VOLUME)->font);
    }
}
static void colors(void)
{
    uint32_t c=(job->manifest.night_mask & (1u<<job->renderer.period))?
        job->manifest.night_text:job->manifest.day_text;
    bool night=(job->manifest.night_mask & (1u<<job->renderer.period))!=0;
    lv_obj_set_style_text_color(brand,lv_color_hex(c),0);
    for(unsigned k=0;k<PRISM_WIDGET_COUNT;k++){
        lv_obj_t *o=widget_objects[k];
        if(!o||k==PRISM_WIDGET_MUSIC)continue;
        const prism_widget_t *w=widget(k);
        lv_obj_set_style_text_color(o,lv_color_hex(night?w->night_fg:w->day_fg),0);
        lv_obj_set_style_bg_color(o,lv_color_hex(night?w->night_bg:w->day_bg),0);
    }
    music_colors(night);
}
static void update_clock(void)
{
    uint32_t now=aster_os_uptime32();
    if ((!clock_label&&!date_label)||now-clock_updated<500u) return;
    clock_updated=now;
    aster_time_info_t t={.size=sizeof(t),.version=1};
    if (!aster_ui_shell_wall_clock(&t) && t.hour<24 && t.minute<60) {
#ifdef PRISM_SCENE_HOST_BACKEND
        if(host_minute>=0) { t.hour=host_minute/60; t.minute=host_minute%60; }
#endif
        char text[32]; snprintf(text,sizeof(text),"%02u:%02u",(unsigned)t.hour,(unsigned)t.minute);
        if (clock_label && strcmp(lv_label_get_text(clock_label),text)) lv_label_set_text(clock_label,text);
        snprintf(text,sizeof(text),"%04d-%02u-%02u",(int)t.year,(unsigned)t.month,(unsigned)t.day);
        if (date_label && strcmp(lv_label_get_text(date_label),text)) lv_label_set_text(date_label,text);
    }
}
/* Exactly the original Fairy display model: immutable background image and
 * independent actor image objects. No full-screen software canvas on PAL. */
static void behavior_tap(lv_event_t *e)
{
    unsigned slot=(unsigned)(uintptr_t)lv_event_get_user_data(e);
    if(ready && slot>=1 && slot<=2) atomic_fetch_or(&behavior_taps,1u<<(slot-1));
}
static void motion_image(unsigned k)
{
    lv_obj_t *o=k<3?layer_image[k]:overlay_image[k-11];
    if(!o)return;
    const prism_motion_value_t *v=&motion_values[k];
    int32_t x=k<3?layer_x[k]:job->motion.overlay[k-11][0];
    int32_t y=k<3?layer_y[k]:job->motion.overlay[k-11][1];
    lv_obj_set_pos(o,x+v->dx,y+v->dy);
    lv_image_set_scale(o,(uint32_t)v->scale*256u/1000u);
    lv_image_set_rotation(o,v->angle);
    lv_obj_set_style_image_opa(o,(lv_opa_t)v->opacity,0);
}
/* Only the UI owner changes the geometry; the worker is unaware of the
 * display transform and retains the original frame cache keys. */
static void motion_tick(uint32_t now,bool covered)
{
    if(!job->dynamic||!job->motion_valid||now-motion_last<100u)return;
    motion_last=now;
    if(covered||governor.mode!=PR_ANIM_NORMAL||!aster_audio_qos_permit_kind(ASTER_QOS_ANIMATION))return;
    motion_elapsed+=100;
    bool night=(job->manifest.night_mask&(1u<<shown_period))!=0;
    for(unsigned k=0;k<PRISM_MOTION_TARGETS;k++){
        if(k==0 && (motion_elapsed%200u || (job->cloud_pixel_mask && now-env_last<200u)))continue;
        prism_motion_value_t v;
        prism_motion_sample(&job->motion,k,night,motion_elapsed,&v);
        const prism_motion_value_t *prev=&motion_values[k];
        if(v.dx==prev->dx&&v.dy==prev->dy&&v.scale==prev->scale&&v.angle==prev->angle&&v.opacity==prev->opacity)continue;
        motion_values[k]=v;
        if(k<3||k>=11)motion_image(k);
        else{
            unsigned id=k-3;
            lv_obj_t *o=widget_objects[id];const prism_widget_t *w=widget(id);
            if(!o)continue;
            /* Interactive controls keep their original hit boxes and
             * do not fade away. Motion is for noninteractive widgets. */
            if(w->action!=PRISM_WIDGET_NONE)continue;
            int x=(int)w->rect.x+v.dx,y=(int)w->rect.y+v.dy;
            if(x<0)x=0;
            if(y<0)y=0;
            if(x>460-(int)w->rect.width)x=460-(int)w->rect.width;
            if(y>460-(int)w->rect.height)y=460-(int)w->rect.height;
            lv_obj_set_pos(o,x,y);
            lv_obj_set_style_opa(o,(lv_opa_t)v.opacity,0);
        }
    }
    unsigned strength=job->motion.strength[night];
    if(!(motion_elapsed%200u) && (strength||job->motion.strength[!night])){
        unsigned phase=motion_elapsed%8000u;
        if(phase>4000u)phase=8000u-phase;
        unsigned opa=strength-strength/4u+(strength/4u)*phase/4000u;
        for(unsigned k=1;k<3;k++){
            lv_obj_set_style_image_recolor(layer_image[k],lv_color_hex(job->motion.tint[night]),0);
            lv_obj_set_style_image_recolor_opa(layer_image[k],(lv_opa_t)opa,0);
        }
    }
}
static bool motion_overlay_create(unsigned i)
{
    if(!job->motion_valid||!job->overlay_pixels[i])return true;
    const uint16_t *r=job->motion.overlay[i];
    overlay_image[i]=lv_image_create(root);
    if(!overlay_image[i])return false;
    lv_obj_clear_flag(overlay_image[i],LV_OBJ_FLAG_CLICKABLE);
    overlay_desc[i]=(lv_image_dsc_t){.header={.magic=LV_IMAGE_HEADER_MAGIC,.cf=LV_COLOR_FORMAT_RGB565A8,
        .w=r[2],.h=r[3],.stride=r[2]*2u},.data_size=(uint32_t)r[2]*r[3]*3u,.data=job->overlay_pixels[i]};
    lv_image_set_src(overlay_image[i],&overlay_desc[i]);lv_image_set_pivot(overlay_image[i],r[2]/2,r[3]/2);
    motion_image(i+11u);return true;
}
static bool publish_layers(bool initial)
{
    prism_board_scene_t *r=&job->renderer;
    uint32_t began=scene_perf_us();
    for(unsigned k=0;k<3;k++) {
        unsigned bank=r->shown[k];
        prism_board_surface_t *b=&r->surfaces[k][bank];
        if(!b->valid)return false;
        if(initial) {
            layer_image[k]=lv_image_create(root);
            if(!layer_image[k])return false;
            if(k) {
                lv_obj_add_flag(layer_image[k],LV_OBJ_FLAG_CLICKABLE);
                lv_obj_add_event_cb(layer_image[k],behavior_tap,LV_EVENT_CLICKED,(void *)(uintptr_t)k);
            } else lv_obj_clear_flag(layer_image[k],LV_OBJ_FLAG_CLICKABLE);
        } else if(!(r->published_mask&(1u<<k))||layer_front[k]==bank)continue;
        if(!initial)lv_image_cache_drop(&layer_desc[k][layer_front[k]]);
        lv_image_dsc_t *d=&layer_desc[k][bank];
        *d=(lv_image_dsc_t){.header={.magic=LV_IMAGE_HEADER_MAGIC,
             .cf=k?LV_COLOR_FORMAT_RGB565A8:LV_COLOR_FORMAT_RGB565,
             .w=b->w,.h=b->h,.stride=b->w*2u},.data_size=b->bytes,.data=b->pixels};
        lv_image_set_src(layer_image[k],d);
        bool moved=initial||layer_x[k]!=b->x||layer_y[k]!=b->y;
        layer_x[k]=(uint16_t)b->x;layer_y[k]=(uint16_t)b->y;
        if(job->motion_valid){
            lv_image_set_pivot(layer_image[k],b->w/2,b->h/2);
            motion_image(k);
        }else if(moved)lv_obj_set_pos(layer_image[k],b->x,b->y);
        layer_front[k]=(uint8_t)bank;
        if(k){actor_presented[k-1]++;publish_pixels+=b->w*b->h;}
        if(initial&&k==0&&!motion_overlay_create(0))return false;
        if(initial&&k==2&&!motion_overlay_create(1))return false;
    }
    publish_count++;publish_us+=scene_perf_us()-began;
    return true;
}
static lv_area_t env_area(const prism_env_particle_t *p)
{
    unsigned x=p->x,y=p->y,w=p->w,h=p->h;
    if(job && job->motion_valid && job->motion.sprite_kind==p->kind){w=16;h=16;if(x>444)x=444;if(y>444)y=444;}
    return (lv_area_t){x,y,x+w-1,y+h-1};
}
static void environment_draw_particle(lv_layer_t *layer,const prism_env_particle_t *p)
{
        lv_area_t a=env_area(p);
        if(job->motion_valid && job->motion.sprite_kind==p->kind){
            lv_draw_image_dsc_t sprite;lv_draw_image_dsc_init(&sprite);
            sprite.src=&env_sprite_desc;sprite.opa=(lv_opa_t)p->opacity;
            lv_draw_image(layer,&sprite,&a);return;
        }
        if(p->kind<PRISM_ENV_KINDS && p->variant<3 &&
           p->w==prism_env_art_size[p->kind][p->variant][0] && p->h==prism_env_art_size[p->kind][p->variant][1]){
            lv_draw_image_dsc_t sprite;lv_draw_image_dsc_init(&sprite);
            sprite.src=&env_art_desc[p->kind][p->variant];sprite.opa=(lv_opa_t)p->opacity;
            sprite.recolor=lv_color_hex(p->color);sprite.recolor_opa=LV_OPA_COVER;
            lv_draw_image(layer,&sprite,&a);return;
        }
        lv_draw_rect_dsc_t d;lv_draw_rect_dsc_init(&d);
        d.bg_color=lv_color_hex(p->color);d.bg_opa=(lv_opa_t)p->opacity;
        d.radius=p->kind==PRISM_ENV_RAIN?1:LV_RADIUS_CIRCLE;
        lv_draw_rect(layer,&d,&a);
        if(p->kind==PRISM_ENV_HALO || p->kind==PRISM_ENV_FIREFLY) {
            int inset=p->kind==PRISM_ENV_HALO?7:1;
            a.x1+=inset;a.y1+=inset;a.x2-=inset;a.y2-=inset;
            if(a.x1<=a.x2 && a.y1<=a.y2){d.bg_opa=(lv_opa_t)(p->opacity/2);lv_draw_rect(layer,&d,&a);}
        }
 }
/* LVGL versions expose area intersection under different names. Keep the
 * inclusive clipping math local, including when out aliases either input. */
static bool scene_area_intersect(lv_area_t *out,const lv_area_t *a,const lv_area_t *b)
{
    const lv_area_t r={
        .x1=a->x1>b->x1?a->x1:b->x1,
        .y1=a->y1>b->y1?a->y1:b->y1,
        .x2=a->x2<b->x2?a->x2:b->x2,
        .y2=a->y2<b->y2?a->y2:b->y2
    };
    *out=r;
    return r.x1<=r.x2&&r.y1<=r.y2;
}
static void environment_draw(lv_event_t *e)
{
    lv_layer_t *layer=lv_event_get_layer(e);
    if(!layer||!job)return;
    if(!env_art_initialized){
        for(unsigned k=0;k<PRISM_ENV_KINDS;k++)for(unsigned v=0;v<3;v++){
            unsigned w=prism_env_art_size[k][v][0],h=prism_env_art_size[k][v][1];
            env_art_desc[k][v]=(lv_image_dsc_t){.header={.magic=LV_IMAGE_HEADER_MAGIC,
                .cf=LV_COLOR_FORMAT_A8,.w=w,.h=h,.stride=w},.data_size=w*h,.data=prism_env_art_pixels[k][v]};
        }
        env_art_initialized=true;
    }
    const bool cloud=lv_event_get_user_data(e)!=NULL;
    const unsigned night=(job->manifest.night_mask&(1u<<shown_period))!=0;
    lv_area_t saved=layer->_clip_area;
    unsigned count=cloud?cloud_count_live:env_count;
    for(unsigned i=0;i<count;i++){
        const prism_env_particle_t *p=cloud?&clouds[i]:&env_particles[i];
        lv_area_t a=env_area(p),visible;
        if(!scene_area_intersect(&visible,&saved,&a))continue;
        if(!cloud){environment_draw_particle(layer,p);continue;}
        if(job->cloud_pixel_mask){
            if(cloud_mask_phase==(int)night&&cloud_dx==motion_values[0].dx&&cloud_dy==motion_values[0].dy&&
               cloud_zoom==(unsigned)motion_values[0].scale*256u/1000u&&cloud_tile_desc[i].data){
                lv_draw_image_dsc_t d;lv_draw_image_dsc_init(&d);
                d.src=&cloud_tile_desc[i];d.opa=(lv_opa_t)p->opacity;
                d.recolor=lv_color_hex(p->color);
                if(cloud_tile_desc[i].header.cf==LV_COLOR_FORMAT_A8)d.recolor_opa=LV_OPA_COVER;
                lv_draw_image(layer,&d,&a);
            }
            continue;
        }
        for(unsigned j=0;j<job->cloud_mask.count[night];j++){
            const prism_scene_rect_t *r=&job->cloud_mask.rect[night][j];
            lv_area_t allowed={r->x,r->y,r->x+r->width-1,r->y+r->height-1},clip;
            if(scene_area_intersect(&clip,&saved,&allowed)&&scene_area_intersect(&clip,&clip,&a)){
                layer->_clip_area=clip;environment_draw_particle(layer,p);
            }
        }
        layer->_clip_area=saved;
    }
}
static lv_obj_t *env_layer_create(bool cloud)
{
    lv_obj_t *o=lv_obj_create(root);
    if(o){
        lv_obj_remove_style_all(o);lv_obj_set_pos(o,0,0);lv_obj_set_size(o,460,460);
        lv_obj_clear_flag(o,LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_event_cb(o,environment_draw,LV_EVENT_DRAW_MAIN,cloud?(void *)(uintptr_t)1:NULL);
        /* Child zero is the background; cloud goes below rear, actors, foreground. */
        if(cloud&&job->dynamic)lv_obj_move_to_index(o,1);
    }
    return o;
}
/* Mapping is separable: compute inverse transform once per column/row,
 * then sample exact 2-bit alpha. Intrinsic max tile is 80x24. */
static void cloud_mapped_tile(uint8_t *dst,const uint8_t *src,unsigned sw,unsigned sh,
    unsigned w,unsigned h,const prism_cloud_plane_t *plane,unsigned x,unsigned y,int dx,int dy,unsigned zoom)
{
    static int sx[80];
    for(unsigned i=0;i<w;i++)sx[i]=230+((int)(x+i)-dx-230)*256/(int)zoom;
    for(unsigned j=0;j<h;j++){
        unsigned sy=(unsigned)(230+((int)(y+j)-dy-230)*256/(int)zoom);
        const uint8_t *row=src+(j*sh/h)*sw;
        for(unsigned i=0;i<w;i++){
            unsigned level=prism_cloud_plane_alpha(plane,(unsigned)sx[i],sy)/85u;
            dst[j*w+i]=(uint8_t)((unsigned)row[i*sw/w]*level/3u);
        }
    }
}
/* Opacity and recolor are draw descriptor properties, not mask pixels. */
static bool cloud_same_geometry(const prism_env_particle_t *a,const prism_env_particle_t *b)
{
    return a->kind==b->kind&&a->variant==b->variant&&a->x==b->x&&a->y==b->y&&a->w==b->w&&a->h==b->h;
}
static bool cloud_tiles_prepare(unsigned n,bool night)
{
    int dx=motion_values[0].dx,dy=motion_values[0].dy;
    unsigned zoom=(unsigned)motion_values[0].scale*256u/1000u;
    if(!job->cloud_pixel_mask){cloud_mask_phase=(int)night;cloud_dx=dx;cloud_dy=dy;cloud_zoom=zoom;return true;}
    bool phase_changed=cloud_mask_phase!=(int)night||cloud_dx!=dx||cloud_dy!=dy||cloud_zoom!=zoom,changed=false;
    unsigned ordinal=0;
    for(unsigned i=0;i<PRISM_ENV_MAX;i++){
        bool live=i<n&&cloud_next[i].kind==PRISM_ENV_CLOUD;
        const uint8_t *dst=NULL;
        if(live){
            if(ordinal>=job->cloud_capacity){env_skip_capacity++;return false;}
            dst=job->cloud_tiles+ordinal++*CLOUD_TILE_BYTES;
        }
        if((live&&(phase_changed||i>=cloud_count_live||!cloud_same_geometry(&cloud_next[i],&clouds[i])||cloud_tile_desc[i].data!=dst))||
           (!live&&cloud_tile_desc[i].data))changed=true;
    }
    if(!changed){env_cloud_reuse+=n;cloud_mask_phase=(int)night;cloud_dx=dx;cloud_dy=dy;cloud_zoom=zoom;return true;}
    if(!drain_tick()){env_skip_drain++;return false;}
    const prism_cloud_plane_t *plane=&job->cloud_planes[night?1:0];
    ordinal=0;
    /* Drop all obsolete descriptors before reusing dense tile storage. */
    for(unsigned i=0;i<PRISM_ENV_MAX;i++){
        bool live=i<n&&cloud_next[i].kind==PRISM_ENV_CLOUD;
        uint8_t *dst=live?job->cloud_tiles+ordinal++*CLOUD_TILE_BYTES:NULL;
        if(live&&!phase_changed&&i<cloud_count_live&&cloud_same_geometry(&cloud_next[i],&clouds[i])&&cloud_tile_desc[i].data==dst)continue;
        if(cloud_tile_desc[i].data)lv_image_cache_drop(&cloud_tile_desc[i]);
        memset(&cloud_tile_desc[i],0,sizeof(cloud_tile_desc[i]));
    }
    ordinal=0;
    for(unsigned i=0;i<n;i++){
        if(cloud_next[i].kind!=PRISM_ENV_CLOUD)continue;
        uint8_t *dst=job->cloud_tiles+ordinal++*CLOUD_TILE_BYTES;
        if(cloud_tile_desc[i].data==dst){env_cloud_reuse++;continue;}
        const prism_env_particle_t *p=&cloud_next[i];
        lv_area_t a=env_area(p);unsigned x=a.x1,y=a.y1,w=a.x2-a.x1+1,h=a.y2-a.y1+1;
        bool custom=job->motion_valid&&job->motion.sprite_kind==PRISM_ENV_CLOUD;
        if(custom){
            memcpy(dst,job->motion.sprite,512u);
            if(!dx&&!dy&&zoom==256u)prism_cloud_plane_tile(dst+512u,job->motion.sprite+512u,16,16,plane,x,y);
            else cloud_mapped_tile(dst+512u,job->motion.sprite+512u,16,16,16,16,plane,x,y,dx,dy,zoom);
        }else{
            unsigned sw=prism_env_art_size[PRISM_ENV_CLOUD][p->variant][0],sh=prism_env_art_size[PRISM_ENV_CLOUD][p->variant][1];
            const uint8_t *src=prism_env_art_pixels[PRISM_ENV_CLOUD][p->variant];
            if(w==sw&&h==sh&&!dx&&!dy&&zoom==256u)prism_cloud_plane_tile(dst,src,w,h,plane,x,y);
            else cloud_mapped_tile(dst,src,sw,sh,w,h,plane,x,y,dx,dy,zoom);
        }
        cloud_tile_desc[i]=(lv_image_dsc_t){.header={.magic=LV_IMAGE_HEADER_MAGIC,
            .cf=custom?LV_COLOR_FORMAT_RGB565A8:LV_COLOR_FORMAT_A8,.w=w,.h=h,.stride=custom?w*2u:w},
            .data_size=w*h*(custom?3u:1u),.data=dst};
    }
    cloud_mask_phase=(int)night;cloud_dx=dx;cloud_dy=dy;cloud_zoom=zoom;
    return true;
}
/* Merge a bounded damage list per plane, never union distant particles.
 * Persistent UI-owned storage avoids increasing the UI task stack. */
static prism_scene_damage_t damage[PRISM_ENV_MAX*2u];
static unsigned damage_n;
static void damage_add(lv_area_t a)
{
    if(a.x1<0)a.x1=0;
    if(a.y1<0)a.y1=0;
    if(a.x2>459)a.x2=459;
    if(a.y2>459)a.y2=459;
    if(a.x1>a.x2||a.y1>a.y2)return;
    prism_scene_damage_t r={a.x1,a.y1,a.x2,a.y2};
    for(unsigned i=0;i<damage_n;){
        if(prism_scene_damage_merge(&r,damage[i])){
            damage[i]=damage[--damage_n];damage_merges++;i=0;
        }else i++;
    }
    if(damage_n<PRISM_ENV_MAX*2u)damage[damage_n++]=r;
}
static void env_publish(lv_obj_t *plane,prism_env_particle_t *current,unsigned *count,
                        const prism_env_particle_t *next,unsigned n,bool force)
{
    damage_n=0;
    for(unsigned i=0;i<*count||i<n;i++){
        if(!force&&i<*count&&i<n&&!memcmp(&current[i],&next[i],sizeof(next[i])))continue;
        if(i<*count)damage_add(env_area(&current[i]));
        if(i<n)damage_add(env_area(&next[i]));
    }
    if(plane!=cloud_layer||shown_weather==PRISM_WEATHER_RAIN){
        unsigned old=damage_n;
        damage_n=prism_scene_damage_compact(damage,damage_n,plane==cloud_layer?6u:12u);
        damage_merges+=old-damage_n;
    }
    for(unsigned i=0;i<damage_n;i++){
        prism_scene_damage_t r=damage[i];lv_area_t a={r.x1,r.y1,r.x2,r.y2};
        lv_obj_invalidate_area(plane,&a);damage_rects++;damage_pixels+=prism_scene_damage_area(r);
    }
    memcpy(current,next,n*sizeof(*current));*count=n;
}
static void environment_tick(uint32_t now,bool covered)
{
    if(!environment_layer || !cloud_layer || !job)return;
    if(now-env_last<200)return;
    env_last+=((now-env_last)/200u)*200u;
    if(covered){env_skips++;env_skip_covered++;return;}
    if(governor.mode!=PR_ANIM_NORMAL || !aster_audio_qos_permit_kind(ASTER_QOS_ANIMATION)){
        env_skips++;env_skip_qos++;return;
    }
    env_elapsed+=200;
    bool night=(job->manifest.night_mask&(1u<<shown_period))!=0;
    unsigned n=prism_environment_frame(&job->environment,night,(prism_scene_weather_t)shown_weather,
                            env_elapsed,env_next);
    /* Separate planes: a cloud resource fence must not freeze rain, snow,
     * fog, flowers or fireflies. Cloud descriptors index only cloud slots. */
    unsigned nc=0,np=0;
    for(unsigned i=0;i<n;i++)if(env_next[i].kind==PRISM_ENV_CLOUD)cloud_next[nc++]=env_next[i];
    else env_next[np++]=env_next[i];
    bool force=cloud_mask_phase!=(int)night||cloud_dx!=motion_values[0].dx||
        cloud_dy!=motion_values[0].dy||cloud_zoom!=(unsigned)motion_values[0].scale*256u/1000u;
    uint32_t began=aster_os_uptime32();
    bool ok=cloud_tiles_prepare(nc,night);
    cloud_count++;cloud_ms+=aster_os_uptime32()-began;
    unsigned reserved=ok?nc:cloud_count_live;
    unsigned allowed=PRISM_ENV_MAX-reserved;
    env_publish(environment_layer,env_particles,&env_count,env_next,np<allowed?np:allowed,false);
    env_updates++;
    if(!ok){env_skips++;return;}
    env_publish(cloud_layer,clouds,&cloud_count_live,cloud_next,nc,force);
    env_cloud_updates++;
    env_applied_weather=shown_weather;env_applied_night=(unsigned)night;
}
static void lifecycle_snapshot(void)
{
    if(!job||!job->dynamic)return;
    for(unsigned k=0;k<2;k++){
        lifecycle_actions[k]=job->renderer.action_id[k];
        lifecycle_starts[k]=job->action_starts[k];
        lifecycle_peers[k]=job->peer_starts[k];
        lifecycle_signals[k]=job->signal_starts[k];
        lifecycle_taps[k]=job->tap_starts[k];
        lifecycle_clips[k]=job->actions[k].count;
        lifecycle_frame_bytes[k]=job->renderer.surfaces[k+1][job->renderer.shown[k+1]].bytes;
    }
    lifecycle_fallbacks=job->action_fallbacks;
}
static bool show(void)
{
    if (ready) return true;
    int p=prepare();
    if (p<0) return false;
    if (!p) { want_show=true; return true; }
    if (aster_ui_lvgl_width()!=460 || aster_ui_lvgl_height()!=460) return false;
    const prism_scene_manifest_t *m=&job->manifest;
    layout.bg=m->panel_bg; layout.fg=m->panel_fg; layout.surface=m->panel_surface; layout.accent=m->panel_accent;
    aster_ui_shell_input_prepare_show();
    aster_ui_fonts_prepare(460,460,"Scene");
    aster_ui_shell_clear_for_show();
    root=lv_obj_create(aster_ui_lvgl_screen());
    if (!root) return false;
    lv_obj_remove_style_all(root); lv_obj_set_size(root,460,460); lv_obj_set_pos(root,0,0);
    lv_obj_clear_flag(root,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(root,lv_color_hex(layout.bg),0);
    lv_obj_set_style_bg_opa(root,LV_OPA_COVER,0);
    front=job->bank;
    motion_elapsed=0;motion_last=aster_os_uptime32();
    for(unsigned k=0;k<PRISM_MOTION_TARGETS;k++)motion_values[k]=(prism_motion_value_t){0,0,1000,0,255};
    if(job->motion_valid && job->motion.sprite_kind!=255){
        env_sprite_desc=(lv_image_dsc_t){.header={.magic=LV_IMAGE_HEADER_MAGIC,
            .cf=LV_COLOR_FORMAT_RGB565A8,.w=16,.h=16,.stride=32},
            .data_size=PRISM_MOTION_SPRITE_BYTES,.data=job->motion.sprite};
    }
    actor_presented[0]=actor_presented[1]=0;target_fps=0;publish_count=publish_us=publish_pixels=0;
    if(job->dynamic) {
        if(!publish_layers(true))return false;
    } else {
        image=lv_image_create(root); if (!image) return false;
        lv_obj_set_pos(image,0,0); lv_obj_clear_flag(image,LV_OBJ_FLAG_CLICKABLE);
        for (unsigned i=0;i<2;i++)
            desc[i]=(lv_image_dsc_t){.header={.magic=LV_IMAGE_HEADER_MAGIC,.cf=LV_COLOR_FORMAT_RGB565,
               .w=460,.h=460,.stride=920},.data_size=PRISM_SCENE_BG_BYTES,.data=job->renderer.canvas[i]};
        lv_image_set_src(image,&desc[front]);
    }
    if(job->environment.count){
        cloud_layer=env_layer_create(true);
        environment_layer=env_layer_create(false);
        if(!cloud_layer||!environment_layer)return false;
    }
    cloud_mask_phase=-1;cloud_count_live=env_count=env_elapsed=env_updates=env_skips=0;
    env_skip_covered=env_skip_qos=env_skip_drain=env_skip_capacity=env_cloud_updates=env_cloud_reuse=0;
    damage_rects=damage_pixels=damage_merges=cloud_ms=cloud_count=0;
    drain_ms=drain_count=drain_errors=0;env_applied_weather=env_applied_night=255u;env_last=aster_os_uptime32();
    shown_weather=job->weather;
    brand=scene_label("FakePod",24,PRISM_UI_BRAND);
    if(!brand||!widgets_create())return false;
    memcpy(selected,job->choices,sizeof(selected));
    memcpy(actor_counts,job->dynamic?job->library_counts:m->actor_count,sizeof(actor_counts));
    queued_slot=-1; selection_active=selection_failed=false;
    const prism_scene_rect_t *panel=&m->ui[PRISM_UI_CATALOG];
    list_width=panel->width; list_height=panel->height;
    catalog=lv_obj_create(root); if (!catalog) return false;
    lv_obj_remove_style_all(catalog); lv_obj_clear_flag(catalog,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(catalog,panel->x,panel->y); lv_obj_set_size(catalog,list_width,list_height);
    lv_obj_set_style_bg_color(catalog,lv_color_hex(layout.bg),0);
    lv_obj_set_style_bg_opa(catalog,LV_OPA_COVER,0);
    if (!render_catalog()) return false;
    lv_obj_add_flag(catalog,LV_OBJ_FLAG_HIDDEN);
    const prism_scene_rect_t *apps=&m->ui[PRISM_UI_APPS],*settings=&m->ui[PRISM_UI_SETTINGS],
        *rescue=&m->ui[PRISM_UI_RESCUE];
    if (!button(root,"APP",apps->x,apps->y,apps->width,apps->height,on_apps,NULL) ||
        !button(root,"设置",settings->x,settings->y,settings->width,settings->height,on_settings,NULL) ||
        !button(root,"FLUX",rescue->x,rescue->y,rescue->width,rescue->height,on_flux,NULL)) return false;
    colors();shown_period=job->renderer.period;update_clock();ready=true;want_show=false;
    live=job->renderer.live+job->overlay_bytes+scene_cache_bytes(job)+(job->codec_scratch?PZC_SCRATCH:0);frames=1;last_request=aster_os_uptime32();
    stable_layered=job->dynamic;stable_peak=atomic_load(&job->resource_peak);
    if(live>stable_peak)stable_peak=live;
    stable_reads=job->renderer.prefetch_reads;stable_hits=job->renderer.prefetch_hits;
        memcpy(stable_slot_reads,job->renderer.prefetch_slot_reads,sizeof(stable_slot_reads));
        memcpy(stable_slot_hits,job->renderer.prefetch_slot_hits,sizeof(stable_slot_hits));
        memcpy(stable_slot_attempts,job->renderer.prefetch_slot_attempts,sizeof(stable_slot_attempts));
        stable_resumed_frames=job->renderer.resumed_frames;stable_resumed_pixels=job->renderer.resumed_pixels;
        stable_converted_pixels=job->renderer.converted_pixels;
    actor_slots[0]=(prism_scene_slot_t){.due=last_request+100u};
    actor_slots[1]=(prism_scene_slot_t){.due=last_request+100u};
    atomic_store(&prefetch_deadline,last_request+65u);
    memset(actor_offers,0,sizeof(actor_offers));memset(actor_coalesced,0,sizeof(actor_coalesced));
    memset(actor_unchanged,0,sizeof(actor_unchanged));
    publish_late_ms=publish_max_late_ms=0;
    actor_requests[0]=actor_requests[1]=0;scheduled_fps=10;
    stagger=0;prism_anim_begin(&governor,pressure(),aster_os_uptime_ms());
#ifdef PRISM_SCENE_HOST_BACKEND
    host_peak=stable_peak; host_period=job->renderer.period;
    memcpy(host_actions,job->renderer.action_id,sizeof(host_actions));memcpy(host_starts,job->action_starts,sizeof(host_starts));host_fallbacks=job->action_fallbacks;
#endif
    atomic_store(&lifecycle_request,0);
    lifecycle_accepted=lifecycle_rejected=0;lifecycle_snapshot();
    atomic_store(&phase,JOB_IDLE);
    aster_ui_shell_settings_on_show(); aster_ui_shell_volume_discard_pending();
    aster_service_logf(3,"scene-s31: mounted bytes=%u prepare_ms=%u", (unsigned)live,
                       (unsigned)(last_request-started));
    return true;
}
static void hide(aster_ui_hide_reason_t reason)
{
    (void)reason;
    ready=want_show=launch_queued=false;
    atomic_store(&lifecycle_request,0);
    atomic_store(&behavior_taps,0);
    atomic_store(&allow_prefetch,false);
    prism_anim_end(&governor,aster_os_uptime_ms());
    atomic_store(&stop,true);
    if (root && !drain()) {
        quarantined=true; aster_ui_shell_theme_report_display_error(); return;
    }
    if (root) { aster_ui_shell_input_prepare_hide(); aster_ui_shell_clear_for_hide(); }
    for (unsigned i=0;i<2;i++) if(desc[i].data) lv_image_cache_drop(&desc[i]);
    memset(desc,0,sizeof(desc));
    for(unsigned k=0;k<3;k++)for(unsigned b=0;b<2;b++)
        if(layer_desc[k][b].data)lv_image_cache_drop(&layer_desc[k][b]);
    memset(layer_desc,0,sizeof(layer_desc));memset(layer_image,0,sizeof(layer_image));
    if(env_sprite_desc.data)lv_image_cache_drop(&env_sprite_desc);
    if(env_art_initialized)for(unsigned k=0;k<PRISM_ENV_KINDS;k++)for(unsigned v=0;v<3;v++)lv_image_cache_drop(&env_art_desc[k][v]);
    for(unsigned i=0;i<PRISM_ENV_MAX;i++)if(cloud_tile_desc[i].data)lv_image_cache_drop(&cloud_tile_desc[i]);
    memset(cloud_tile_desc,0,sizeof(cloud_tile_desc));cloud_mask_phase=-1;
    memset(&env_sprite_desc,0,sizeof(env_sprite_desc));
    for(unsigned i=0;i<2;i++)if(overlay_desc[i].data)lv_image_cache_drop(&overlay_desc[i]);
    memset(overlay_desc,0,sizeof(overlay_desc));memset(overlay_image,0,sizeof(overlay_image));
    root=image=clock_label=date_label=status_label=brand=catalog=notice=environment_layer=cloud_layer=NULL;
    cloud_count_live=env_count=0;env_updates=env_skips=0;env_applied_weather=env_applied_night=255u;shown_weather=0;motion_elapsed=0;
    music_reset();
    memset(widget_objects,0,sizeof(widget_objects));device_updated=0;
    actor_panel=actor_message=NULL; memset(actor_labels,0,sizeof(actor_labels));
    queued_slot=-1; selection_active=selection_failed=false;
    pending_id[0]=0; page=page_delta=0; frames=live=0;
    actor_presented[0]=actor_presented[1]=0;target_fps=0;
    stop_worker(); /* nonblocking: reap after the worker exits, never free live storage */
}
static void touch(const aster_touch_evt_t *e)
{
    bool down=e->action!=ASTER_TOUCH_UP;
    aster_gest_t g=aster_gesture_feed(e->x,e->y,down,aster_qpanel_allow(true),aster_ui_lvgl_height());
    aster_ui_lvgl_pointer(e->x,e->y,down);
    if(aster_qpanel_on_gesture(g,ASTER_QPANEL_OVER_LAUNCHER))
        lv_indev_wait_release(aster_ui_lvgl_indev());
}
static void reset_drag(void) {}
static int init(void) { return 0; }
static void request_show(void) { want_show=true; }
static void show_page(int dir) { (void)dir; close_actor_panel(); if(catalog) lv_obj_add_flag(catalog,LV_OBJ_FLAG_HIDDEN); }
static void step_page(int dir) { if(dir) page_delta=dir>0?1:-1; }
static bool visible(void) { return ready; }
static bool can_switch(void) { return ready && !pending_id[0] && !launch_queued && !quarantined; }
static uint32_t idle_wait(void) {
    int p=atomic_load(&phase);
    return ready&&governor.mode==PR_ANIM_NORMAL&&(p==JOB_REQUEST||p==JOB_READY)?5u:20u;
}
static void palette(aster_qpanel_palette_t *out)
{ *out=(aster_qpanel_palette_t){.bg=layout.bg,.fg=layout.fg,.dim=layout.fg,.surface=layout.surface,.accent=layout.accent}; }
static void stats(uint32_t *bakes,uint32_t *hits,uint32_t *bytes)
{ *bakes=frames; *hits=0; *bytes=live; }
static void power_error(void) { if(notice) lv_label_set_text(notice,"Power error"); }
static void tick(void)
{
    if (quarantined || aster_ui_shell_boot_frame_consumed(ready)) return;
    if (!ready && want_show) {
        if (!show()) { hide(ASTER_UI_HIDE_REFRESH); aster_ui_shell_theme_report_mount_failure(); }
        return;
    }
    if (!ready) return;
    tick_drained=false;
    if (!aster_ui_shell_storage_mounted() || atomic_load(&phase)==JOB_FAILED) {
        aster_ui_shell_theme_report_mount_failure(); return;
    }
    aster_ui_shell_input_poll(touch,reset_drag);
    aster_launcher_power_tick();
    if (aster_ui_shell_power_is_off()) {atomic_store(&allow_prefetch,false);target_fps=0;return;}
    if (aster_ui_fonts_poll()) lv_obj_invalidate(aster_ui_lvgl_screen());
    if (!launch_queued && !pending_id[0] && !aster_qpanel_is_open() &&
        !aster_ui_shell_settings_pages_open() && !aster_ui_shell_input_contacts_down() &&
        (page_delta || aster_ui_shell_catalog_dirty())) {
        page+=page_delta; page_delta=0;
        if (!render_catalog()) { aster_ui_shell_theme_report_mount_failure(); return; }
    }
    if (pending_id[0]) {
        aster_service_app_t record;
        if (!aster_qpanel_is_open() && !aster_ui_shell_settings_pages_open() &&
            aster_ui_shell_catalog_find(pending_id,&record))
            launch_queued=aster_ui_shell_app_start(pending_id)==0;
        pending_id[0]=0;
    }
    bool covered=launch_queued || aster_qpanel_is_open() || aster_ui_shell_settings_pages_open() ||
        aster_ui_shell_input_contacts_down() || !lv_obj_has_flag(catalog,LV_OBJ_FLAG_HIDDEN);
    if(!covered&&(!actor_panel||lv_obj_has_flag(actor_panel,LV_OBJ_FLAG_HIDDEN))&&
       job->dynamic&&!selection_active&&queued_slot<0&&atomic_load(&phase)==JOB_IDLE){
        unsigned request=atomic_exchange(&lifecycle_request,0);
        if(request){
            unsigned slot=(request>>8)&3u,variant=request&255u;
            if(slot<1||slot>2)lifecycle_rejected++;
            else if(request&0x10000u){
                atomic_fetch_or(&behavior_taps,1u<<(slot-1));lifecycle_accepted++;
            }else if(!variant||variant>actor_counts[slot-1]||variant==selected[slot-1])lifecycle_rejected++;
            else{
                queued_slot=(int)slot-1;queued_variant=variant;
                selection_failed=false;lifecycle_accepted++;update_actor_panel();
            }
        }
    }
    prism_anim_update(&governor,pressure(),aster_os_uptime_ms());
    atomic_store(&allow_prefetch,!covered && governor.mode==PR_ANIM_NORMAL);
    int p=atomic_load(&phase);
    if (!covered && !prism_anim_hold(governor.mode) && (p==JOB_READY || p==JOB_ROLLED_BACK) &&
        prism_scene_due(aster_os_uptime32(),job->publish_due)) {
        uint32_t late=aster_os_uptime32()-job->publish_due;
        publish_late_ms+=late;if(late>publish_max_late_ms)publish_max_late_ms=late;
        if(job->dynamic)for(unsigned k=0;k<2;k++)
            if((job->renderer.actor_mask&(1u<<k))&&!(job->renderer.published_mask&(2u<<k)))actor_unchanged[k]++;
        if (!drain_tick()) { quarantined=true; atomic_store(&stop,true); aster_ui_shell_theme_report_display_error(); return; }
        if(job->dynamic) {
            if(!publish_layers(false)){aster_ui_shell_theme_report_mount_failure();return;}
        } else {
            lv_image_cache_drop(&desc[front]);
            front=job->bank;lv_image_set_src(image,&desc[front]);
        }
        if(shown_period!=job->renderer.period){colors();shown_period=job->renderer.period;}
        shown_weather=job->weather;
        frames++;live=job->renderer.live+job->overlay_bytes+scene_cache_bytes(job)+(job->codec_scratch?PZC_SCRATCH:0);
        stable_peak=atomic_load(&job->resource_peak);
        if(live>stable_peak)stable_peak=live;
        stable_reads=job->renderer.prefetch_reads;stable_hits=job->renderer.prefetch_hits;
        memcpy(stable_slot_reads,job->renderer.prefetch_slot_reads,sizeof(stable_slot_reads));
        memcpy(stable_slot_hits,job->renderer.prefetch_slot_hits,sizeof(stable_slot_hits));
        memcpy(stable_slot_attempts,job->renderer.prefetch_slot_attempts,sizeof(stable_slot_attempts));
        stable_resumed_frames=job->renderer.resumed_frames;stable_resumed_pixels=job->renderer.resumed_pixels;
        stable_converted_pixels=job->renderer.converted_pixels;
#ifdef PRISM_SCENE_HOST_BACKEND
        host_peak=stable_peak; host_period=job->renderer.period;
    memcpy(host_actions,job->renderer.action_id,sizeof(host_actions));memcpy(host_starts,job->action_starts,sizeof(host_starts));host_fallbacks=job->action_fallbacks;
#endif
        if (selection_active) {
            memcpy(selected,job->choices,sizeof(selected));
            selection_failed=p==JOB_ROLLED_BACK;
            selection_active=false;
            aster_service_logf(3,"scene-s31: actors person=%u pet=%u rollback=%u",
                (unsigned)selected[0],(unsigned)selected[1],(unsigned)selection_failed);
            update_actor_panel();
        }
        lifecycle_snapshot();
        atomic_store(&phase,JOB_IDLE);
    } else if(p==JOB_UNCHANGED) {
        if(job->dynamic){
            for(unsigned k=0;k<2;k++)if(job->renderer.actor_mask&(1u<<k))actor_unchanged[k]++;
            stable_resumed_frames=job->renderer.resumed_frames;stable_resumed_pixels=job->renderer.resumed_pixels;
            stable_converted_pixels=job->renderer.converted_pixels;
        }
        shown_weather=job->weather;
        /* A valid different variant has a different active mask, so
         * normally cannot be unchanged. Keep the displayed choices. */
        if (selection_active) { selection_active=false; selection_failed=true; update_actor_panel(); }
#ifdef PRISM_SCENE_HOST_BACKEND
        memcpy(host_actions,job->renderer.action_id,sizeof(host_actions));memcpy(host_starts,job->action_starts,sizeof(host_starts));host_fallbacks=job->action_fallbacks;
#endif
        lifecycle_snapshot();
        atomic_store(&phase,JOB_IDLE);
    }
    uint32_t now=aster_os_uptime32();
    bool effects_covered=covered || (actor_panel && !lv_obj_has_flag(actor_panel,LV_OBJ_FLAG_HIDDEN));
    motion_tick(now,effects_covered);
    environment_tick(now,effects_covered);
    now=aster_os_uptime32();
    /* Normal PAL cadence is independent of audio sample rate. The existing
     * measured PCM pressure and compressed watermark still gate I/O. */
    unsigned fps=prism_anim_target_fps(governor.mode,job->dynamic?PRISM_BOARD_NORMAL_FPS:5u);
    target_fps=covered?0:fps;
    if(fps!=scheduled_fps){
        scheduled_fps=fps;
        actor_slots[0]=(prism_scene_slot_t){.due=now};
        actor_slots[1]=(prism_scene_slot_t){.due=now};
    }
    unsigned interval=fps?(1000u+fps-1u)/fps:1000u;
    /* Normal mode aligns deadlines so one DMA fence can publish both tokens.
     * Each actor owns its own latest-only mailbox and may still be requested
     * independently. Advance by the logical deadline, not the noisy UI tick. */
    unsigned lead=governor.mode==PR_ANIM_NORMAL?35u:0u;
    if(!covered&&fps&&job->dynamic)for(unsigned k=0;k<2;k++){
        bool pending=actor_slots[k].pending;
        if(prism_scene_slot_offer(&actor_slots[k],now,interval,lead)){
            actor_offers[k]++;if(pending)actor_coalesced[k]++;
        }
    }
    int32_t order=(int32_t)(actor_slots[0].due-actor_slots[1].due);
    atomic_store(&prefetch_preferred,order==0?2u:order<0?0u:1u);
    atomic_store(&prefetch_deadline,actor_slots[order<=0?0:1].due-lead);
    if (!covered && atomic_load(&phase)==JOB_IDLE) {
        unsigned due=prism_scene_slot_mask(actor_slots);
        bool selecting=queued_slot>=0;
        bool request=job->dynamic?(due||selecting):now-last_request>=interval;
        if(governor.mode!=PR_ANIM_NORMAL&&now-last_request<interval)request=false;
        if (fps && request && aster_audio_qos_permit_kind(ASTER_QOS_ANIMATION)) {
            sample(job,front^1u,now-started);
            memcpy(job->choices,selected,sizeof(selected));
            job->selecting=selecting;
            if(selecting||!job->dynamic)due=3u;
            else if(governor.mode!=PR_ANIM_NORMAL&&due==3u)due=1u<<(stagger++&1u);
            job->renderer.actor_mask=due;job->renderer.timed_mask=0;job->publish_due=now;
            for(unsigned k=0;k<2;k++)if(due&(1u<<k)){
                actor_requests[k]++;
                if(!selecting&&job->dynamic&&governor.mode==PR_ANIM_NORMAL&&actor_slots[k].pending){
                    uint32_t t=prism_scene_slot_take(&actor_slots[k],interval);
                    job->renderer.frame_elapsed[k]=t-started;
                    if(!job->renderer.timed_mask||prism_scene_due(t,job->publish_due))job->publish_due=t;
                    job->renderer.timed_mask|=1u<<k;
                }else actor_slots[k]=(prism_scene_slot_t){.due=now+interval};
            }
            if (job->selecting) {
                memcpy(job->previous,selected,sizeof(selected));
                job->choices[queued_slot]=queued_variant;
                queued_slot=-1; selection_active=true; update_actor_panel();
            }
            order=(int32_t)(actor_slots[0].due-actor_slots[1].due);
            atomic_store(&prefetch_preferred,order==0?2u:order<0?0u:1u);
            atomic_store(&prefetch_deadline,actor_slots[order<=0?0:1].due-lead);
            last_request=now; atomic_store(&phase,JOB_REQUEST);
        } else if((!fps || governor.mode>=PR_ANIM_PROTECT)&&now-last_request>=100u){
            aster_audio_qos_note_defer();last_request=now;
        }
    }
    if(!covered && governor.mode==PR_ANIM_NORMAL) {
        if(now-music_updated>=500u){music_updated=now;poll_media();}
        device_widgets_update(now);
    }
    update_clock();
    aster_ui_shell_settings_flush_brightness(); aster_ui_shell_volume_flush();
    aster_ui_shell_settings_tick(); aster_ui_lvgl_pump();
}
/* System weather provider publishes on any task; the UI/worker samples
 * the atomic snapshot. Never derive real weather from the theme pack. */
bool prism_scene_weather_publish(unsigned weather)
{
    if(weather>PRISM_WEATHER_FOG)return false;
    atomic_store(&system_weather,weather);return true;
}
/* Console may call on another task. Atomic packed override avoids touching LVGL. */
bool prism_scene_lifecycle_request(unsigned slot,unsigned variant,bool tap)
{
    if(slot<1||slot>2||(!tap&&(!variant||variant>PRISM_BOARD_LIBRARY_MAX))||(tap&&variant))return false;
    unsigned empty=0,request=(slot<<8)|variant|(tap?0x10000u:0u);
    return atomic_compare_exchange_strong(&lifecycle_request,&empty,request);
}
void prism_scene_lifecycle_cancel(void){atomic_store(&lifecycle_request,0);}
bool prism_scene_test_set(int weather,unsigned period)
{
    if(weather< -1||weather>PRISM_WEATHER_FOG||period>2u)return false;
    atomic_store(&scene_test_override,((unsigned)period<<8)|(unsigned)(weather+1));
    return true;
}
void prism_scene_stable_diagnostics(void)
{
    if(job)printf("FAIRY CODEC pages=%u hits=%u page_read_bytes=%u scratch_limit=%u cache_bytes=%u reuse=%u base_hits=%u decode_count=%u decode_ms=%u worker_count=%u worker_ms=%u io_us=%u io_calls=%u io_bytes=%u decode_cpu_us=%u stream_bytes=%u index_hits=%u index_loads=%u block_hits=%u block_loads=%u stream_reuse_bytes=%u io_seeks=%u qos_checks=%u qos_yields=%u qos_wait_us=%u warm_blocks=%u warm_attempts=%u prefetch_cancels=%u cache_evictions=%u resumed_frames=%u resumed_pixels=%u converted_pixels=%u\n",
        atomic_load(&job->codec_pages),atomic_load(&job->codec_hits),atomic_load(&job->codec_bytes),PZC_SCRATCH,
        atomic_load(&job->cache_bytes),atomic_load(&job->cache_reuse),atomic_load(&job->cache_base_hits),
        atomic_load(&job->decode_count),atomic_load(&job->decode_ms),atomic_load(&job->worker_count),atomic_load(&job->worker_ms),
        atomic_load(&job->io_us),atomic_load(&job->io_calls),atomic_load(&job->io_bytes),atomic_load(&job->decode_cpu_us),atomic_load(&job->stream_bytes),
        atomic_load(&job->index_hits),atomic_load(&job->index_loads),atomic_load(&job->block_hits),
        atomic_load(&job->block_loads),atomic_load(&job->stream_reuse_bytes),atomic_load(&job->io_seeks),
        atomic_load(&job->qos_checks),atomic_load(&job->qos_yields),atomic_load(&job->qos_wait_us),
        atomic_load(&job->warm_blocks),atomic_load(&job->warm_attempts),atomic_load(&job->prefetch_cancels),atomic_load(&job->cache_evictions),
        (unsigned)stable_resumed_frames,(unsigned)stable_resumed_pixels,(unsigned)stable_converted_pixels);
    printf("FAIRY MOTION active=%u elapsed_ms=%u sprite=%u person_dx=%d person_angle=%d\n",
        (unsigned)(ready&&job&&job->motion_valid),(unsigned)motion_elapsed,
        (unsigned)(ready&&job&&job->motion_valid&&job->motion.sprite_kind!=255),
        (int)(ready?motion_values[1].dx:0),(int)(ready?motion_values[1].angle:0));
    unsigned test=atomic_load(&scene_test_override);
    printf("FAIRY ENV weather=%u particles=%u updates=%u skips=%u limit=%u bytes=%u cloud_mask=%u cloud_bytes=%u cloud_slots=%u period=%u night=%u applied_weather=%u applied_night=%u test_weather=%d test_period=%u skip_covered=%u skip_qos=%u skip_drain=%u skip_capacity=%u cloud_updates=%u cloud_reuse=%u cloud_ms=%u cloud_count=%u damage_rects=%u damage_pixels=%u damage_merges=%u\n",
        shown_weather,env_count+cloud_count_live,(unsigned)env_updates,(unsigned)env_skips,PRISM_ENV_MAX,
        (unsigned)(sizeof(env_particles)+sizeof(env_next)+sizeof(clouds)+sizeof(cloud_next)),(unsigned)(ready&&job&&job->cloud_pixel_mask?job->cloud_mask_version:1),
        ready&&job?job->cloud_bytes:0u,ready&&job&&job->cloud_pixel_mask?job->cloud_capacity:0u,
        ready?shown_period:0u,(unsigned)(ready&&job&&(job->manifest.night_mask&(1u<<shown_period))!=0),
        env_applied_weather,env_applied_night,(int)(test&255u)-1,test>>8,
        (unsigned)env_skip_covered,(unsigned)env_skip_qos,(unsigned)env_skip_drain,(unsigned)env_skip_capacity,
        (unsigned)env_cloud_updates,(unsigned)env_cloud_reuse,(unsigned)cloud_ms,(unsigned)cloud_count,
        (unsigned)damage_rects,(unsigned)damage_pixels,(unsigned)damage_merges);
    printf("FAIRY SCENE ready=%u worker=%u layered=%u live=%u peak=%u frames=%u "
           "prefetch=%u cache_hits=%u pressure=%u hold_ms=%llu target_fps=%u person_frames=%u pet_frames=%u person_requests=%u pet_requests=%u drain_count=%u drain_ms=%u drain_errors=%u person_prefetch=%u pet_prefetch=%u person_prefetch_hits=%u pet_prefetch_hits=%u person_prefetch_attempts=%u pet_prefetch_attempts=%u person_offers=%u pet_offers=%u person_coalesced=%u pet_coalesced=%u person_unchanged=%u pet_unchanged=%u publish_count=%u publish_us=%u publish_pixels=%u publish_late_ms=%u publish_max_late_ms=%u person_id=%u pet_id=%u person_count=%u pet_count=%u select_pending=%u select_failed=%u person_action=%u pet_action=%u person_action_starts=%u pet_action_starts=%u person_peer_starts=%u pet_peer_starts=%u person_signal_starts=%u pet_signal_starts=%u person_tap_starts=%u pet_tap_starts=%u person_clips=%u pet_clips=%u action_fallbacks=%u person_frame_bytes=%u pet_frame_bytes=%u lifecycle_pending=%u lifecycle_accepted=%u lifecycle_rejected=%u\n",
           (unsigned)ready,(unsigned)(job!=NULL),(unsigned)stable_layered,
           (unsigned)live,(unsigned)(job&&atomic_load(&job->resource_peak)>stable_peak?atomic_load(&job->resource_peak):stable_peak),(unsigned)frames,(unsigned)stable_reads,
           (unsigned)stable_hits,(unsigned)governor.mode,(unsigned long long)governor.hold_ms, target_fps,
           (unsigned)actor_presented[0],(unsigned)actor_presented[1],(unsigned)actor_requests[0],(unsigned)actor_requests[1],(unsigned)drain_count,(unsigned)drain_ms,(unsigned)drain_errors,
        (unsigned)stable_slot_reads[0],(unsigned)stable_slot_reads[1],(unsigned)stable_slot_hits[0],(unsigned)stable_slot_hits[1],
        (unsigned)stable_slot_attempts[0],(unsigned)stable_slot_attempts[1],
        (unsigned)actor_offers[0],(unsigned)actor_offers[1],(unsigned)actor_coalesced[0],(unsigned)actor_coalesced[1],
        (unsigned)actor_unchanged[0],(unsigned)actor_unchanged[1],(unsigned)publish_count,(unsigned)publish_us,
        (unsigned)publish_pixels,(unsigned)publish_late_ms,(unsigned)publish_max_late_ms,
        (unsigned)(ready?selected[0]:0),(unsigned)(ready?selected[1]:0),
        (unsigned)(ready?actor_counts[0]:0),(unsigned)(ready?actor_counts[1]:0),
        (unsigned)(ready&&(queued_slot>=0||selection_active)),(unsigned)(ready&&selection_failed),
        (unsigned)(ready?lifecycle_actions[0]:0),(unsigned)(ready?lifecycle_actions[1]:0),
        (unsigned)lifecycle_starts[0],(unsigned)lifecycle_starts[1],(unsigned)lifecycle_peers[0],(unsigned)lifecycle_peers[1],
        (unsigned)lifecycle_signals[0],(unsigned)lifecycle_signals[1],(unsigned)lifecycle_taps[0],(unsigned)lifecycle_taps[1],
        (unsigned)(ready?lifecycle_clips[0]:0),(unsigned)(ready?lifecycle_clips[1]:0),(unsigned)lifecycle_fallbacks,
        (unsigned)(ready?lifecycle_frame_bytes[0]:0),(unsigned)(ready?lifecycle_frame_bytes[1]:0),
        (unsigned)(atomic_load(&lifecycle_request)!=0),(unsigned)lifecycle_accepted,(unsigned)lifecycle_rejected);
}
const aster_ui_theme_t prism_ui_theme_scene_s31={
    .id="prism.scene",.name="Scene Engine (S31)",.init=init,.show=show,.hide=hide,
    .request_show=request_show,.show_page=show_page,.step_page=step_page,.tick=tick,
    .idle_wait_ms=idle_wait,.is_visible=visible,.can_switch=can_switch,.palette=palette,
    .art_stats=stats,.power_error=power_error,.prepare=prepare,.cancel_prepare=cancel_prepare
};

#ifdef PRISM_SCENE_HOST_BACKEND
bool prism_scene_host_minute(int minute)
{
    if (minute< -1 || minute>=1440) return false;
    host_minute=minute; return true;
}
bool prism_scene_host_playing(int playing)
{
    if (playing< -1 || playing>1) return false;
    host_playing=playing; return true;
}
bool prism_scene_host_weather(int weather)
{
    if(weather< -1 || weather>PRISM_WEATHER_FOG)return false;
    host_weather=weather;host_temperature=-999;return true;
}
bool prism_scene_host_weather_info(int weather,int temperature,int configured)
{
    if(weather<0 || weather>PRISM_WEATHER_FOG ||
       (temperature!=-999 && (temperature< -100 || temperature>100)) ||
       (configured!=0 && configured!=1) || (!configured && weather))return false;
    host_weather=weather;host_temperature=temperature;host_city_configured=configured;
    return true;
}
bool prism_scene_host_actor(unsigned slot,unsigned variant)
{
    if (!ready || slot<1 || slot>2 || !variant || variant>actor_counts[slot-1] ||
        variant==selected[slot-1] || selection_active || queued_slot>=0 ||
        launch_queued || pending_id[0]) return false;
    queued_slot=(int)slot-1; queued_variant=variant; selection_failed=false;
    update_actor_panel(); return true;
}
void prism_scene_host_stats(prism_scene_host_stats_t *out)
{
    if (!out) return;
    *out=(prism_scene_host_stats_t){
        .ready=ready,.worker=job!=NULL,.phase=(uint32_t)atomic_load(&phase),
        .live=live,.peak=host_peak,.frames=frames,.period=host_period,
        .counts={ready?actor_counts[0]:0,ready?actor_counts[1]:0},
        .active={ready?selected[0]:0,ready?selected[1]:0},
        .pending=selection_active || queued_slot>=0,.rollback=selection_failed,
        .weather=shown_weather,.particles=env_count+cloud_count_live,.env_updates=env_updates,.env_skips=env_skips,
        .action={ready?host_actions[0]:0,ready?host_actions[1]:0},
        .action_starts={ready?host_starts[0]:0,ready?host_starts[1]:0},.action_fallbacks=ready?host_fallbacks:0,
        .motion_active=ready&&job&&job->motion_valid,.motion_ms=ready?motion_elapsed:0,
        .motion_sprite=ready&&job&&job->motion_valid&&job->motion.sprite_kind!=255,
        .person_dx=ready?motion_values[1].dx:0,.person_angle=ready?motion_values[1].angle:0};
}
void prism_scene_host_shutdown(void)
{
    /* Caller is exiting the native process; no task may outlive its VFS.
     * Quarantined display storage is intentionally retained until exit. */
    atomic_store(&stop,true);
    if(worker.handle) (void)aster_os_task_join(&worker,ASTER_OS_WAIT_FOREVER);
    if (!quarantined && !ready) (void)reap();
}
#endif
