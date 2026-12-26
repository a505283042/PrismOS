/* SPDX-License-Identifier: MIT */
/* UI owner only for LVGL. S31 optional async frame prefetch; mount and
 * day/night background reads remain synchronous while paused on other paths.
 * S31 theme switches prepare detached buffers in a cancellable worker.
 * No APP ABI changes; hardware QoS requires testing. */
#include "ui_theme.h"
#include "ui_shell.h"
#include "ui_shell_input.h"
#include "ui_shell_lifecycle.h"
#include "ui_shell_settings.h"
#include "ui_shell_state.h"
#include "ui_lvgl.h"
#include "ui_font.h"
#include "gesture.h"
#include "aster_os.h"
#include "aster_player_service.h"
#include "prism_actor_runtime.h"
#include "prism_scene_view.h"
#include "prism_fairy_diag.h"
#include "prism_animation_pack.h"
#include "prism_pack_cursor.h"
#ifdef ASTER_S31_AUDIO_QOS
#include "aster_audio_qos.h"
#endif
#if defined(PRISM_ADAPTIVE_ANIMATION) && defined(ASTER_S31_AUDIO_QOS)
#define FAIRY_ADAPTIVE 1
#include "prism_anim_governor.h"
#endif
#ifdef PRISM_AUDIO_PRIORITY_LOAD
#include "aster_audio_io_qos.h"
#endif
#include <errno.h>
#include <aster/icon.h>
#include <src/misc/cache/instance/lv_image_cache.h>
#include <stdio.h>
#include <string.h>
#ifdef PRISM_FAIRY_ASYNC_PREFETCH
#include "prism_frame_mailbox.h"
#endif

#define FAIRY_ROOT "/SD:/prism/themes/fairy/"
#ifndef PRISM_FAIRY_FRAME_CHUNK_KIB
#define PRISM_FAIRY_FRAME_CHUNK_KIB 32
#endif
#if PRISM_FAIRY_FRAME_CHUNK_KIB != 8 && PRISM_FAIRY_FRAME_CHUNK_KIB != 16 && PRISM_FAIRY_FRAME_CHUNK_KIB != 32
#error "Fairy frame chunk must be 8, 16 or 32 KiB"
#endif
#define FRAME_CHUNK (PRISM_FAIRY_FRAME_CHUNK_KIB*1024u)
typedef struct {
    prism_actor_t clock;
    prism_bitmap_t buf[2];
    lv_obj_t *image;
    unsigned front;
    aster_os_file_t pack;
    prism_pack_index_t pack_index;
    prism_pack_cursor_t pack_cursor;
    bool packed;
    int shown_state,shown_frame;
#ifdef FAIRY_ADAPTIVE
    prism_anim_pacer_t pacer;
#endif
} fairy_slot_t;
static prism_scene_t scene;
static fairy_slot_t slots[PRISM_ACTORS];
static prism_layout_t layout;
static prism_scene_view_t scenery;
static lv_obj_t *root,*clock_label,*date_label,*card,*track_label,*artist_label,*progress,*elapsed_label,*duration_label;
static lv_obj_t *controls[3],*glyphs[3][2];
#ifndef PRISM_FAIRY_ASYNC_PREFETCH
typedef struct {
    aster_os_file_t file;
    size_t offset,size;
    unsigned slot,back;
    prism_state_t state;
    uint16_t frame;
    bool open,packed;
} frame_read_t;
static frame_read_t pending;
#else
typedef struct {
    prism_frame_mailbox_t mailbox;
    unsigned back;
    prism_state_t state;
    uint16_t frame;
    uint64_t epoch;
    size_t size;
    uint32_t pack_offset;
    char path[PRISM_RESOURCE_PATH_MAX];
    bool ok;
    prism_fairy_diag_t io;
} fairy_prefetch_t;
static fairy_prefetch_t preload[PRISM_ACTORS];
static aster_os_task_t preload_worker;
static aster_os_sem_t preload_wake;
static atomic_bool preload_stop;
static bool preload_quarantined;
#endif
static bool ready,want_show,night,playing,player_known;
static uint32_t playback_state;
static uint64_t poll_after,day_after;
static unsigned next_slot;
static uint32_t cached_bytes;
static prism_fairy_diag_t counters;
#ifdef FAIRY_ADAPTIVE
static prism_anim_governor_t adaptive;
static uint32_t adaptive_defers;
static unsigned adaptive_pressure(void){
    aster_audio_qos_snapshot_t q;aster_audio_qos_snapshot(&q);
    if(!q.active)return PR_ANIM_NORMAL;
    switch(q.mode){
    case ASTER_QOS_NORMAL:return PR_ANIM_NORMAL;
    case ASTER_QOS_PROTECT:return PR_ANIM_PROTECT;
    case ASTER_QOS_WARNING:return PR_ANIM_WARNING;
    default:return PR_ANIM_CRITICAL;
    }
}
static bool adaptive_request(unsigned k,uint64_t now){
    fairy_slot_t *s=&slots[k];
    if(prism_anim_can_request(&s->pacer,adaptive.mode,s->clock.def->fps,now))return true;
    adaptive_defers++;return false;
}
#endif
#ifdef PRISM_AUDIO_PRIORITY_LOAD
/* While this worker exists it exclusively owns scene/layout/slots/scenery
 * and the bitmap counters. UI diagnostics use the last immutable snapshot.
 * The worker never invokes a LVGL API and never accesses a mounted view. */
static aster_os_task_t mount_worker;
static atomic_bool mount_cancel;
static bool mount_ok,mount_prepared,mount_dark;
static uint32_t mount_started,mount_prepare_us,mount_last_prepare_us,mount_last_commit_us;
static prism_fairy_diag_t mount_snapshot;
#endif

void prism_fairy_diag(prism_fairy_diag_t *out){
#ifdef PRISM_AUDIO_PRIORITY_LOAD
    if(mount_worker.handle){
        *out=mount_snapshot;out->preparing=true;
        out->prepare_elapsed_us=aster_os_cycle_us()-mount_started;
        return;
    }
#endif
    *out=counters;
#ifdef PRISM_AUDIO_PRIORITY_LOAD
    out->preparing=mount_prepared;
    out->prepare_us=mount_last_prepare_us;out->commit_us=mount_last_commit_us;
#endif
    prism_bitmap_stats_t b=prism_bitmap_stats();
    out->ready=ready;out->night=ready&&night;out->playing=ready&&playing;
    out->pack_live=0;out->pack_chunk_bytes=FRAME_CHUNK;
#ifdef PRISM_FAIRY_SEQUENTIAL_READ
    out->pack_sequential=1;
#endif
    for(unsigned k=0;k<PRISM_ACTORS;k++)if(slots[k].packed)out->pack_live++;
#ifdef PRISM_FAIRY_ASYNC_PREFETCH
    out->pending=false;
    for(unsigned k=0;k<PRISM_ACTORS;k++)if(prism_frame_phase(&preload[k].mailbox)==PRISM_FRAME_QUEUED)out->pending=true;
#else
    out->pending=pending.open;
#endif
    out->bytes=cached_bytes+scenery.bytes;
    out->live=b.live;out->peak=b.peak;out->allocs=b.allocs;out->frees=b.frees;
#ifdef FAIRY_ADAPTIVE
    out->adaptive_enabled=true;out->adaptive_active=adaptive.active&&ready;
    out->adaptive_mode=adaptive.mode;out->adaptive_changes=adaptive.changes;
    out->adaptive_defers=adaptive_defers;
    out->adaptive_protect_ms=adaptive.protect_ms;out->adaptive_hold_ms=adaptive.hold_ms;
    /* Account the tail without mutating policy from a diagnostic read. */
    uint64_t now=aster_os_uptime_ms();
    if(out->adaptive_active&&now>=adaptive.last_ms){
        if(prism_anim_hold(adaptive.mode))out->adaptive_hold_ms+=now-adaptive.last_ms;
        else if(adaptive.mode==PR_ANIM_PROTECT)out->adaptive_protect_ms+=now-adaptive.last_ms;
    }
    for(unsigned k=0;k<PRISM_ACTORS;k++)
        out->adaptive_fps[k]=out->adaptive_active&&slots[k].clock.def&&!slots[k].clock.paused?
            prism_anim_target_fps(adaptive.mode,slots[k].clock.def->fps):0;
#endif
    for(unsigned k=0;k<PRISM_ACTORS;k++){
        out->state[k]=ready?(int)slots[k].clock.state:-1;
        out->frame[k]=ready?(int)slots[k].clock.frame:-1;
        out->shown_state[k]=ready?slots[k].shown_state:-1;
        out->shown_frame[k]=ready?slots[k].shown_frame:-1;
        out->paused[k]=ready&&slots[k].clock.paused;
    }
}
static void report_failure(void){
    counters.errors++;
    aster_ui_shell_theme_report_mount_failure();
}
static char song[192],artist[128];

bool aster_ui_theme_fairy_available(void){
    aster_os_entry_t st={0};
    return aster_ui_shell_storage_mounted()&&!aster_os_stat(FAIRY_ROOT "scene.prac",&st)&&st.type==ASTER_OS_FILE&&st.size==PRISM_SCENE_SIZE;
}
static bool actor_path(char *path,size_t size,unsigned k,prism_state_t state,uint16_t frame){
    const prism_layer_t *l=prism_layout_actor(&layout,k);
    if(!l)return false;
    int n=snprintf(path,size,FAIRY_ROOT "%s_%u_%03u.asti",l->day,(unsigned)state,(unsigned)frame);
    return n>=0&&(size_t)n<size;
}
static void present_actor(unsigned k,unsigned b,prism_state_t state,uint16_t frame){
    fairy_slot_t *s=&slots[k];const prism_clip_t *c=&s->clock.def->clips[state];
    lv_image_set_src(s->image,&s->buf[b].dsc);
    const prism_layer_t *l=prism_layout_actor(&layout,k);
    lv_obj_set_pos(s->image,l->x-c->ax,l->y-c->ay);
    s->front=b;s->shown_state=state;s->shown_frame=frame;counters.presented[k]++;
#ifdef FAIRY_ADAPTIVE
    prism_anim_presented(&s->pacer,aster_os_uptime_ms());
#endif
}
/* Open only during mount. Missing packs support legacy assets; malformed
 * packs fail closed. Holding a handle never holds the shared files lock. */
static bool open_pack(unsigned k,const atomic_bool *cancel){
#ifdef PRISM_AUDIO_PRIORITY_LOAD
    if(!aster_audio_io_qos_wait(cancel))return false;
#else
    (void)cancel;
#endif
    fairy_slot_t *s=&slots[k];
    const prism_layer_t *l=prism_layout_actor(&layout,k);
    char path[PRISM_RESOURCE_PATH_MAX];uint8_t header[PRISM_PACK_HEADER];
    if(!l)return false;
    (void)prism_pack_cursor_invalidate(&s->pack_cursor);
    int n=snprintf(path,sizeof(path),FAIRY_ROOT "%s.prap",l->day);
    if(n<0||(size_t)n>=sizeof(path))return false;
    aster_os_entry_t st={0};
    aster_service_files_lock();
    int r=aster_os_stat(path,&st);
    if(r==-ENOENT){aster_service_files_unlock();return true;}
    bool ok=!r&&st.type==ASTER_OS_FILE&&st.size>=sizeof(header)&&
        !aster_os_file_open(&s->pack,path,ASTER_OS_READ);
    if(ok){
        s->packed=true;counters.pack_opens++;
        int got=aster_os_file_read(&s->pack,header,sizeof(header));
        ok=got==(int)sizeof(header)&&prism_pack_parse(&s->pack_index,header,sizeof(header),st.size,&scene.actors[k],k);
        if(ok)prism_pack_cursor_position(&s->pack_cursor,PRISM_PACK_HEADER);
    }
    aster_service_files_unlock();
    return ok;
}
static void close_pack(fairy_slot_t *s){
    if(!s->packed)return;
    aster_service_files_lock();
    int r=aster_os_file_close(&s->pack);
    aster_service_files_unlock();
    s->packed=false;counters.pack_closes++;
    (void)prism_pack_cursor_invalidate(&s->pack_cursor);
    if(r)counters.errors++;
}
/* Mount/teardown own the file outside worker lifetime; during steady
 * state the worker (or cooperative UI path) is its sole cursor owner. */
static void invalidate_pack(fairy_slot_t *s,prism_fairy_diag_t *diag){
    if(prism_pack_cursor_invalidate(&s->pack_cursor))diag->pack_cursor_invalidations++;
}
static bool seek_pack_counted(fairy_slot_t *s,uint32_t offset,prism_fairy_diag_t *diag){
#ifdef PRISM_FAIRY_SEQUENTIAL_READ
    if(prism_pack_cursor_matches(&s->pack_cursor,offset)){
        diag->pack_skips++;
        return true;
    }
#endif
    uint32_t begin=aster_os_cycle_us();
    aster_service_files_lock();
    int r=aster_os_file_seek(&s->pack,offset,ASTER_OS_SEEK_SET);
    aster_service_files_unlock();
    prism_fairy_latency_record(&diag->pack_seek,begin,aster_os_cycle_us());
    if(r)invalidate_pack(s,diag);
    else prism_pack_cursor_position(&s->pack_cursor,offset);
    return !r;
}
static bool seek_pack(fairy_slot_t *s,uint32_t offset){return seek_pack_counted(s,offset,&counters);}
static void pack_read_result(fairy_slot_t *s,size_t n,int got,prism_fairy_diag_t *diag){
    if(prism_pack_cursor_read_result(&s->pack_cursor,n,got,s->pack_index.size))
        diag->pack_cursor_invalidations++;
}
static bool initial_pack_frame(fairy_slot_t *s,prism_bitmap_t *buf,const prism_clip_t *c,const atomic_bool *cancel){
#ifdef PRISM_AUDIO_PRIORITY_LOAD
    if(!aster_audio_io_qos_wait(cancel))return false;
#else
    (void)cancel;
#endif
    uint32_t offset,size;
    if(!prism_pack_frame(&s->pack_index,s->clock.state,s->clock.frame,&offset,&size)||
       size>buf->capacity||!buf->pixels||!seek_pack(s,offset))return false;
    size_t done=0;
    while(done<size){
        size_t n=size-done;if(n>FRAME_CHUNK)n=FRAME_CHUNK;
#ifdef PRISM_AUDIO_PRIORITY_LOAD
        if(!aster_audio_io_qos_wait(cancel))return false;
        if(n>ASTER_AUDIO_QOS_CHUNK)n=ASTER_AUDIO_QOS_CHUNK;
#endif
        aster_service_files_lock();
        int got=aster_os_file_read(&s->pack,buf->pixels+done,n);
        aster_service_files_unlock();
        pack_read_result(s,n,got,&counters);
        if(got<=0||(size_t)got>n)return false;
        done+=(size_t)got;
#ifdef PRISM_AUDIO_PRIORITY_LOAD
        if(done<size)aster_audio_io_qos_yield();
#endif
    }
    return prism_bitmap_finish(buf,size,c->w,c->h,ASTER_ICON_CF_RGB565A8);
}
static bool load_actor_pixels(unsigned k,const atomic_bool *cancel){
    fairy_slot_t *s=&slots[k];const prism_clip_t *c=&s->clock.def->clips[s->clock.state];
    unsigned b=s->front^1u;char path[PRISM_RESOURCE_PATH_MAX];
    if(s->packed){
        if(!initial_pack_frame(s,&s->buf[b],c,cancel))return false;
    }else if(!actor_path(path,sizeof(path),k,s->clock.state,s->clock.frame)||
       !prism_bitmap_load_cancel(&s->buf[b],path,c->w,c->h,ASTER_ICON_CF_RGB565A8,cancel))return false;
    return true;
}
#ifndef PRISM_FAIRY_ASYNC_PREFETCH
/* Only one in-flight file and never write the displayed buffer. Close on
 * state change, overlay, screen off, or hide before freeing any pixels. */
static int close_frame_file(void){
    if(pending.packed)return 0;
    uint32_t begin=aster_os_cycle_us();
    aster_service_files_lock();
    int r=aster_os_file_close(&pending.file);
    aster_service_files_unlock();
    prism_fairy_latency_record(&counters.close,begin,aster_os_cycle_us());
    return r;
}
static void cancel_frame(void){
    if(pending.open){
        counters.cancels++;
        if(pending.packed)invalidate_pack(&slots[pending.slot],&counters);
        (void)close_frame_file();
    }
    memset(&pending,0,sizeof(pending));
}
static bool start_frame(unsigned k){
    fairy_slot_t *s=&slots[k];const prism_clip_t *c=&s->clock.def->clips[s->clock.state];
    unsigned b=s->front^1u;prism_bitmap_t *buf=&s->buf[b];char path[PRISM_RESOURCE_PATH_MAX];
    size_t size=ASTER_ICON_HDR_SIZE+aster_icon_payload_size(ASTER_ICON_CF_RGB565A8,c->w,c->h);
    if(!buf->pixels||size>buf->capacity||!actor_path(path,sizeof(path),k,s->clock.state,s->clock.frame))return false;
    if(buf->dsc.data)lv_image_cache_drop(&buf->dsc);
    if(s->packed){
        uint32_t offset,packed_size;
        if(!prism_pack_frame(&s->pack_index,s->clock.state,s->clock.frame,&offset,&packed_size)||
           size!=packed_size||!seek_pack(s,offset))return false;
        pending.open=true;pending.packed=true;pending.slot=k;pending.back=b;
        pending.state=s->clock.state;pending.frame=s->clock.frame;pending.size=size;
        return true;
    }
    aster_os_entry_t st={0};
    uint32_t begin=aster_os_cycle_us();
    aster_service_files_lock();
    uint32_t locked=aster_os_cycle_us();
    int stat_result=aster_os_stat(path,&st);
    uint32_t stated=aster_os_cycle_us();
    bool valid=!stat_result&&st.type==ASTER_OS_FILE&&st.size==size;
    uint32_t checked=aster_os_cycle_us(),opened=checked;
    bool ok=false;
    if(valid){
        ok=!aster_os_file_open(&pending.file,path,ASTER_OS_READ);
        opened=aster_os_cycle_us();
    }
    aster_service_files_unlock();
    uint32_t end=aster_os_cycle_us();
    prism_fairy_open_record(&counters,begin,locked,stated,checked,opened,end,valid);
    if(!ok)return false;
    pending.open=true;pending.slot=k;pending.back=b;pending.state=s->clock.state;pending.frame=s->clock.frame;pending.size=size;
    return true;
}
static bool pump_frame(void){
#ifdef ASTER_S31_AUDIO_QOS
    if(!aster_audio_qos_permit_kind(ASTER_QOS_ANIMATION)){aster_audio_qos_note_defer();return true;}
#endif
    if(pending.open&&slots[pending.slot].clock.state!=pending.state)cancel_frame();
    if(!pending.open){
        for(unsigned i=0;i<PRISM_ACTORS;i++){
            unsigned k=(next_slot+i)%PRISM_ACTORS;fairy_slot_t *s=&slots[k];
            if(prism_layer_visible(prism_layout_actor(&layout,k),night)&&
               (s->shown_state!=(int)s->clock.state||s->shown_frame!=(int)s->clock.frame)){
                #ifdef FAIRY_ADAPTIVE
                uint64_t now=aster_os_uptime_ms();
                if(!adaptive_request(k,now))continue;
                #endif
                if(!start_frame(k))return false;
                #ifdef FAIRY_ADAPTIVE
                prism_anim_requested(&s->pacer,now);
                #endif
                break;
            }
        }
    }
    if(!pending.open)return true;
    fairy_slot_t *s=&slots[pending.slot];prism_bitmap_t *b=&s->buf[pending.back];
    size_t n=pending.size-pending.offset;if(n>FRAME_CHUNK)n=FRAME_CHUNK;
#ifdef ASTER_S31_AUDIO_QOS
    n=aster_audio_qos_chunk((uint32_t)n);
#endif
    uint32_t lock_begin=aster_os_cycle_us();
    aster_service_files_lock();
    uint32_t io_begin=aster_os_cycle_us();
    int got=aster_os_file_read(pending.packed?&s->pack:&pending.file,b->pixels+pending.offset,n);
    uint32_t io_end=aster_os_cycle_us();
    aster_service_files_unlock();
    prism_fairy_latency_record(&counters.read_lock,lock_begin,io_begin);
    prism_fairy_latency_record(&counters.read_io,io_begin,io_end);
    if(pending.packed)pack_read_result(s,n,got,&counters);
    if(got<=0||(size_t)got>n){cancel_frame();return false;}
    counters.reads++;counters.read_bytes+=(uint32_t)got;
    if((uint32_t)got>counters.max_read)counters.max_read=(uint32_t)got;
    pending.offset+=(size_t)got;
    if(pending.offset<pending.size)return true;
    int closed=close_frame_file();
    pending.open=false;
    const prism_clip_t *c=&s->clock.def->clips[pending.state];
    if(closed||!prism_bitmap_finish(b,pending.size,c->w,c->h,ASTER_ICON_CF_RGB565A8)){cancel_frame();return false;}
    present_actor(pending.slot,pending.back,pending.state,pending.frame);
    next_slot=(pending.slot+1)%PRISM_ACTORS;
    cancel_frame();aster_ui_lvgl_request_frame();return true;
}

#else
/* Exactly one worker, one look-ahead buffer per actor, no new bitmap
 * allocations. Only the worker touches pack handles during steady state.
 * The UI accesses completed payloads after acquire and owns all LVGL calls. */
#ifdef ASTER_S31_AUDIO_QOS
/* No timeout/fault on a deliberately deferred frame. The UI can cancel the
 * mailbox on state change, hide or SD removal; never wait under file locks. */
static bool frame_qos_wait(fairy_prefetch_t *j){
    bool noted=false;
    while(!prism_frame_cancelled(&j->mailbox)&&!atomic_load(&preload_stop)){
        if(aster_audio_qos_permit_kind(ASTER_QOS_ANIMATION))return true;
        if(!noted){aster_audio_qos_note_wait(ASTER_QOS_ANIMATION);noted=true;}
        aster_os_sleep_ms(5);
    }
    return false;
}
#endif
static bool read_preload(unsigned k,fairy_prefetch_t *j){
    fairy_slot_t *s=&slots[k];prism_fairy_diag_t *d=&j->io;
    aster_os_file_t file={0};
    if(prism_frame_cancelled(&j->mailbox))return false;
#ifdef ASTER_S31_AUDIO_QOS
    if(!frame_qos_wait(j))return false;
#endif
    if(s->packed){
        if(!seek_pack_counted(s,j->pack_offset,d))return false;
    }else{
        aster_os_entry_t st={0};
        uint32_t begin=aster_os_cycle_us();
        aster_service_files_lock();
        uint32_t locked=aster_os_cycle_us();
        int r=aster_os_stat(j->path,&st);
        uint32_t stated=aster_os_cycle_us();
        bool valid=!r&&st.type==ASTER_OS_FILE&&st.size==j->size;
        uint32_t checked=aster_os_cycle_us(),opened=checked;
        bool ok=false;
        if(valid){ok=!aster_os_file_open(&file,j->path,ASTER_OS_READ);opened=aster_os_cycle_us();}
        aster_service_files_unlock();
        prism_fairy_open_record(d,begin,locked,stated,checked,opened,aster_os_cycle_us(),valid);
        if(!ok)return false;
    }
    size_t done=0;
    while(done<j->size&&!prism_frame_cancelled(&j->mailbox)){
        size_t n=j->size-done;if(n>FRAME_CHUNK)n=FRAME_CHUNK;
#ifdef ASTER_S31_AUDIO_QOS
        if(!frame_qos_wait(j))break;
        n=aster_audio_qos_chunk((uint32_t)n);
#endif
        uint32_t lock_begin=aster_os_cycle_us();
        aster_service_files_lock();
        uint32_t io_begin=aster_os_cycle_us();
        int got=aster_os_file_read(s->packed?&s->pack:&file,s->buf[j->back].pixels+done,n);
        uint32_t io_end=aster_os_cycle_us();
        aster_service_files_unlock();
        prism_fairy_latency_record(&d->read_lock,lock_begin,io_begin);
        prism_fairy_latency_record(&d->read_io,io_begin,io_end);
        if(s->packed)pack_read_result(s,n,got,d);
        if(got<=0||(size_t)got>n)break;
        done+=(size_t)got;d->reads++;d->read_bytes+=(uint32_t)got;
        if((uint32_t)got>d->max_read)d->max_read=(uint32_t)got;
        /* Give other storage users a scheduling opportunity between chunks. */
        if(done<j->size)aster_os_sleep_ms(1);
    }
    int closed=0;
    if(!s->packed){
        uint32_t begin=aster_os_cycle_us();
        aster_service_files_lock();closed=aster_os_file_close(&file);aster_service_files_unlock();
        prism_fairy_latency_record(&d->close,begin,aster_os_cycle_us());
    }
    bool cancelled=prism_frame_cancelled(&j->mailbox);
    /* A completed read remains physically positioned even if the UI discards
     * it after publication. Cancelled partial reads explicitly invalidate. */
    if(s->packed&&cancelled&&done<j->size)invalidate_pack(s,d);
    return !closed&&done==j->size&&!cancelled;
}
static void preload_main(void *unused){
    (void)unused;
    while(!atomic_load(&preload_stop)){
        bool worked=false;
        for(unsigned k=0;k<PRISM_ACTORS&&!atomic_load(&preload_stop);k++){
            fairy_prefetch_t *j=&preload[k];
            if(prism_frame_phase(&j->mailbox)!=PRISM_FRAME_QUEUED)continue;
            j->ok=read_preload(k,j);
            prism_frame_complete(&j->mailbox);
            worked=true;
        }
        if(!worked)(void)aster_os_sem_take(&preload_wake,ASTER_OS_WAIT_FOREVER);
    }
}
static void merge_latency(prism_fairy_latency_t *to,const prism_fairy_latency_t *from){
    to->count+=from->count;to->total_us+=from->total_us;
    if(from->max_us>to->max_us)to->max_us=from->max_us;
}
static void retire_preload(fairy_prefetch_t *j){
    const prism_fairy_diag_t *d=&j->io;
    counters.reads+=d->reads;counters.read_bytes+=d->read_bytes;
    counters.pack_skips+=d->pack_skips;
    counters.pack_cursor_invalidations+=d->pack_cursor_invalidations;
    if(d->max_read>counters.max_read)counters.max_read=d->max_read;
#define MERGE_LATENCY(field) merge_latency(&counters.field,&d->field)
    MERGE_LATENCY(pack_seek);MERGE_LATENCY(open);MERGE_LATENCY(open_lock);
    MERGE_LATENCY(open_stat);MERGE_LATENCY(open_check);MERGE_LATENCY(open_io);
    MERGE_LATENCY(open_unlock);MERGE_LATENCY(read_lock);MERGE_LATENCY(read_io);
    MERGE_LATENCY(close);
#undef MERGE_LATENCY
    prism_frame_retire(&j->mailbox);
}
static void cancel_frame(void){
    for(unsigned k=0;k<PRISM_ACTORS;k++){
        fairy_prefetch_t *j=&preload[k];
        if(prism_frame_phase(&j->mailbox)==PRISM_FRAME_FREE)continue;
        if(prism_frame_cancel(&j->mailbox))counters.cancels++;
        if(prism_frame_phase(&j->mailbox)==PRISM_FRAME_DONE)retire_preload(j);
    }
}
static bool start_preload_worker(void){
    if(preload_worker.handle||preload_quarantined)return false;
    for(unsigned k=0;k<PRISM_ACTORS;k++){
        atomic_init(&preload[k].mailbox.phase,PRISM_FRAME_FREE);
        atomic_init(&preload[k].mailbox.cancelled,false);
    }
    atomic_store(&preload_stop,false);
    if(aster_os_sem_create(&preload_wake,0,1))return false;
    const aster_os_task_config_t cfg={.name="prism_frames",.stack_bytes=4096,
#ifdef ASTER_S31_AUDIO_QOS
        .priority=15,
#else
        .priority=22,
#endif
        .core=-1};
    if(aster_os_task_start(&preload_worker,&cfg,preload_main,NULL)){
        (void)aster_os_sem_destroy(&preload_wake);return false;
    }
    return true;
}
static bool stop_preload_worker(void){
    cancel_frame();
    if(!preload_worker.handle)return !preload_quarantined;
    atomic_store(&preload_stop,true);
    (void)aster_os_sem_give(&preload_wake);
    if(aster_os_task_join(&preload_worker,ASTER_OS_WAIT_FOREVER)){
        /* Never close files or free a possibly running worker's buffers. */
        preload_quarantined=true;return false;
    }
    (void)aster_os_sem_destroy(&preload_wake);
    for(unsigned k=0;k<PRISM_ACTORS;k++){
        fairy_prefetch_t *j=&preload[k];
        if(prism_frame_phase(&j->mailbox)==PRISM_FRAME_DONE)retire_preload(j);
        else prism_frame_retire(&j->mailbox); /* worker exited before dequeuing */
    }
    preload_quarantined=false;
    return true;
}
static bool queue_preload(unsigned k,uint16_t frame){
    fairy_slot_t *s=&slots[k];fairy_prefetch_t *j=&preload[k];
    const prism_clip_t *c=&s->clock.def->clips[s->clock.state];
    unsigned b=s->front^1u;prism_bitmap_t *buf=&s->buf[b];
    size_t size=ASTER_ICON_HDR_SIZE+aster_icon_payload_size(ASTER_ICON_CF_RGB565A8,c->w,c->h);
    if(!buf->pixels||size>buf->capacity)return false;
    if(s->packed){
        uint32_t n;
        if(!prism_pack_frame(&s->pack_index,s->clock.state,frame,&j->pack_offset,&n)||n!=size)return false;
    }else if(!actor_path(j->path,sizeof(j->path),k,s->clock.state,frame))return false;
    if(buf->dsc.data)lv_image_cache_drop(&buf->dsc);
    memset(&j->io,0,sizeof(j->io));j->back=b;j->state=s->clock.state;
    j->frame=frame;j->epoch=s->clock.epoch;j->size=size;j->ok=false;
    prism_frame_publish(&j->mailbox);
    counters.prefetch_queued++;
    (void)aster_os_sem_give(&preload_wake);
    return true;
}
static bool pump_frame(void){
    for(unsigned k=0;k<PRISM_ACTORS;k++){
        fairy_slot_t *s=&slots[k];fairy_prefetch_t *j=&preload[k];
        bool visible_now=!s->clock.paused&&prism_layer_visible(prism_layout_actor(&layout,k),night);
        unsigned phase=prism_frame_phase(&j->mailbox);
        if(phase!=PRISM_FRAME_FREE&&(!visible_now||j->state!=s->clock.state||j->epoch!=s->clock.epoch)){
            if(prism_frame_cancel(&j->mailbox))counters.cancels++;
        }
        bool due=s->shown_state!=(int)s->clock.state||s->shown_frame!=(int)s->clock.frame;
        if(phase==PRISM_FRAME_DONE){
            if(prism_frame_cancelled(&j->mailbox))retire_preload(j);
            else if(!j->ok){retire_preload(j);return false;}
            else if(due){
#ifdef FAIRY_ADAPTIVE
                if(!prism_anim_can_present(&s->pacer,adaptive.mode,s->clock.def->fps,aster_os_uptime_ms())){
                    adaptive_defers++;continue;
                }
#endif
                /* If the wall-clock skipped a frame, show the completed
                 * same-generation frame rather than blocking or starving. */
                const prism_clip_t *c=&s->clock.def->clips[j->state];
                if(j->back==s->front||!prism_bitmap_finish(&s->buf[j->back],j->size,c->w,c->h,ASTER_ICON_CF_RGB565A8)){
                    retire_preload(j);return false;
                }
                if(j->frame==s->clock.frame)counters.prefetch_hits++;
                else counters.prefetch_late++;
                present_actor(k,j->back,j->state,j->frame);
                retire_preload(j);aster_ui_lvgl_request_frame();
            }
        }
        if(visible_now&&prism_frame_phase(&j->mailbox)==PRISM_FRAME_FREE){
            const prism_clip_t *c=&s->clock.def->clips[s->clock.state];
            due=s->shown_state!=(int)s->clock.state||s->shown_frame!=(int)s->clock.frame;
            bool lookahead=c->count>1;
#ifdef FAIRY_ADAPTIVE
            /* No speculative reads at reduced cadence. */
            lookahead=lookahead&&adaptive.mode==PR_ANIM_NORMAL;
#endif
            if(due||lookahead){
#ifdef ASTER_S31_AUDIO_QOS
                if(!aster_audio_qos_permit_kind(ASTER_QOS_ANIMATION)){aster_audio_qos_note_defer();continue;}
#endif
#ifdef FAIRY_ADAPTIVE
                uint64_t now=aster_os_uptime_ms();
                if(!adaptive_request(k,now))continue;
#endif
                uint16_t frame=due?s->clock.frame:(uint16_t)((s->clock.frame+1u)%c->count);
                if(!queue_preload(k,frame))return false;
#ifdef FAIRY_ADAPTIVE
                prism_anim_requested(&s->pacer,now);
#endif
            }
        }
    }
    return true;
}
#endif

static lv_obj_t *lab(lv_obj_t *parent,const char *text,int x,int y,int w,unsigned px,uint32_t color){
    lv_obj_t *o=lv_label_create(parent);if(!o)return NULL;
    lv_obj_set_pos(o,x,y);lv_obj_set_width(o,w);lv_obj_set_style_text_font(o,aster_ui_font(px),0);
    lv_obj_set_style_text_color(o,lv_color_hex(color),0);lv_label_set_long_mode(o,LV_LABEL_LONG_MODE_DOTS);
    aster_ui_font_warm(px,text);lv_label_set_text(o,text);return o;
}
static void media_control(uint32_t command){
    aster_player_request_t q={.size=sizeof(q),.version=1,.command=command};
    if(player_known)(void)aster_player_service_control(&q);
}
static void on_prev(lv_event_t *e){(void)e;media_control(ASTER_PLAYER_PREVIOUS);}
static void on_next(lv_event_t *e){(void)e;media_control(ASTER_PLAYER_NEXT);}
static void on_play(lv_event_t *e){(void)e;if(playback_state==ASTER_PLAYER_PLAYING)media_control(ASTER_PLAYER_PAUSE);else if(playback_state==ASTER_PLAYER_PAUSED)media_control(ASTER_PLAYER_RESUME);}
static void tap(lv_event_t *e){
    unsigned k=lv_event_get_user_data(e)==&slots[1]?1u:0u;
    prism_actor_interact(&slots[k].clock,aster_os_uptime_ms());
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
static bool button(unsigned idx,int x,lv_event_cb_t cb){
    lv_obj_t *b=lv_button_create(card);if(!b)return false;controls[idx]=b;
    lv_obj_set_size(b,58,40);lv_obj_set_pos(b,x,112);lv_obj_set_style_pad_all(b,0,0);
    lv_obj_set_style_radius(b,14,0);lv_obj_set_style_shadow_width(b,0,0);
    glyphs[idx][0]=line_icon(b,idx==0?prev_arrow:idx==1?play_arrow:next_arrow,idx==1?4:3);
    glyphs[idx][1]=line_icon(b,idx==0?prev_bar:idx==1?pause_right:next_bar,2);
    if(!glyphs[idx][0]||!glyphs[idx][1])return false;
    if(idx==1)lv_obj_add_flag(glyphs[idx][1],LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,NULL);return true;
}
static void set_play_icon(bool active){
    lv_line_set_points(glyphs[1][0],active?pause_left:play_arrow,active?2:4);
    if(active)lv_obj_remove_flag(glyphs[1][1],LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(glyphs[1][1],LV_OBJ_FLAG_HIDDEN);
}
static void color_ui(void){
    uint32_t fg=night?0xf3f0db:0x36552e,sub=night?0xb8cbd8:0x647e50;
    lv_obj_set_style_text_color(clock_label,lv_color_hex(fg),0);
    lv_obj_set_style_text_color(date_label,lv_color_hex(fg),0);
    lv_obj_set_style_bg_color(card,lv_color_hex(night?0x23374e:0xfff9e5),0);
    lv_obj_set_style_border_color(card,lv_color_hex(night?0x8da9bb:0xe5e8c6),0);
    lv_obj_set_style_text_color(track_label,lv_color_hex(fg),0);
    lv_obj_set_style_text_color(artist_label,lv_color_hex(sub),0);
    lv_obj_set_style_text_color(elapsed_label,lv_color_hex(sub),0);
    lv_obj_set_style_text_color(duration_label,lv_color_hex(sub),0);
    lv_obj_set_style_bg_color(progress,lv_color_hex(night?0x53677a:0xd7dfbd),LV_PART_MAIN);
    lv_obj_set_style_bg_color(progress,lv_color_hex(night?0xd8dfa4:0x74954c),LV_PART_INDICATOR);
    for(unsigned k=0;k<3;k++){
        lv_obj_set_style_bg_color(controls[k],lv_color_hex(night?0x48617a:0x74954c),0);
        for(unsigned j=0;j<2;j++)lv_obj_set_style_line_color(glyphs[k][j],lv_color_hex(0xffffee),0);
    }
}
static void label_change(lv_obj_t *o,const char *s,unsigned px){
    if(strcmp(lv_label_get_text(o),s)){aster_ui_font_warm(px,s);lv_label_set_text(o,s);}
}
static void update_time(bool *dark){
    static const char *const weekdays[]={"日","一","二","三","四","五","六"};
    aster_time_info_t t={.size=sizeof(t),.version=1};char s[48];
    if(!aster_ui_shell_wall_clock(&t)){
        (void)snprintf(s,sizeof(s),"%02u:%02u",(unsigned)t.hour,(unsigned)t.minute);label_change(clock_label,s,56);
        (void)snprintf(s,sizeof(s),"%u月%u日  星期%s",(unsigned)t.month,(unsigned)t.day,t.weekday<7?weekdays[t.weekday]:"?");
        label_change(date_label,s,20);*dark=t.hour<6||t.hour>=18;
    }
}
static void fmt_duration(char *out,size_t n,uint32_t ms){
    uint32_t sec=ms/1000;snprintf(out,n,"%u:%02u",(unsigned)(sec/60),(unsigned)(sec%60));
}
static void poll_media(void){
    aster_player_info_t info={.size=sizeof(info),.version=1};
    player_known=aster_player_service_info(&info)==0;
    playback_state=player_known?info.state:ASTER_PLAYER_IDLE;playing=playback_state==ASTER_PLAYER_PLAYING;
    info.title[sizeof(info.title)-1]=0;info.artist[sizeof(info.artist)-1]=0;
    const char *s=player_known&&info.title[0]?info.title:"音乐";
    const char *a=player_known&&info.artist[0]?info.artist:playback_state==ASTER_PLAYER_OPENING?"正在打开":playback_state==ASTER_PLAYER_ERROR?"播放失败":info.title[0]?"":"尚未播放";
    if(strcmp(song,s)){snprintf(song,sizeof(song),"%s",s);label_change(track_label,song,20);}
    if(strcmp(artist,a)){snprintf(artist,sizeof(artist),"%s",a);label_change(artist_label,artist,16);}
    bool valid=player_known&&info.duration_ms&&(info.mode!=ASTER_PLAYER_BLUETOOTH||(info.flags&ASTER_PLAYER_F_POSITION));
    uint32_t pos=valid?(info.position_ms>info.duration_ms?info.duration_ms:info.position_ms):0;
    int value=valid?(int)((uint64_t)pos*1000/info.duration_ms):0;
    if(lv_bar_get_value(progress)!=value)lv_bar_set_value(progress,value,LV_ANIM_OFF);
    char t[24];if(valid)fmt_duration(t,sizeof(t),pos);else strcpy(t,"--:--");label_change(elapsed_label,t,14);
    if(player_known&&info.duration_ms)fmt_duration(t,sizeof(t),info.duration_ms);else strcpy(t,"--:--");label_change(duration_label,t,14);
    set_play_icon(playing);
    for(unsigned i=0;i<3;i++){
        bool enabled=player_known&&(i!=1||playback_state==ASTER_PLAYER_PLAYING||playback_state==ASTER_PLAYER_PAUSED);
        if(enabled)lv_obj_remove_state(controls[i],LV_STATE_DISABLED);else lv_obj_add_state(controls[i],LV_STATE_DISABLED);
    }
}
#ifdef PRISM_AUDIO_PRIORITY_LOAD
/* Only detached, never published descriptors are discarded here.
 * Null dsc.data prevents bitmap_drop from entering the LVGL cache. */
static void discard_detached(void){
    for(unsigned k=0;k<PRISM_ACTORS;k++){
        close_pack(&slots[k]);
        for(unsigned b=0;b<2;b++){
            slots[k].buf[b].dsc.data=NULL;
            prism_bitmap_drop(&slots[k].buf[b],&cached_bytes);
        }
        memset(&slots[k],0,sizeof(slots[k]));
    }
    for(unsigned i=0;i<PRISM_LAYER_MAX;i++)
        for(unsigned b=0;b<2;b++)scenery.layers[i].buffers[b].dsc.data=NULL;
    prism_scene_view_release(&scenery);
}
static bool prepare_detached(void){
    if(!prism_scene_read_cancel(FAIRY_ROOT,&scene,&layout,&mount_cancel)||
       !prism_scene_view_prepare(&scenery,&layout,FAIRY_ROOT,mount_dark,&mount_cancel))return false;
    for(unsigned k=0;k<PRISM_ACTORS;k++)if(!open_pack(k,&mount_cancel))return false;
    if(slots[0].packed!=slots[1].packed)return false;
    for(unsigned k=0;k<PRISM_ACTORS;k++){
        if(atomic_load(&mount_cancel))return false;
        fairy_slot_t *s=&slots[k];
        prism_actor_init(&s->clock,&scene.actors[k],0);
        uint32_t cap=prism_actor_max_bytes(&scene.actors[k]);
        if(!prism_bitmap_reserve(&s->buf[0],cap,&cached_bytes)||
           !prism_bitmap_reserve(&s->buf[1],cap,&cached_bytes)||
           !load_actor_pixels(k,&mount_cancel))return false;
    }
    return !atomic_load(&mount_cancel);
}
static void mount_main(void *unused){
    (void)unused;
    mount_ok=prepare_detached();
    if(!mount_ok||atomic_load(&mount_cancel)){
        mount_ok=false;
        discard_detached();
    }
    mount_prepare_us=aster_os_cycle_us()-mount_started;
}
/* UI owner only; a zero-time join is also the resource publication barrier. */
static void fairy_cancel_prepare(void){
    if(mount_worker.handle){
        atomic_store(&mount_cancel,true);
        if(aster_os_task_join(&mount_worker,0))return;
        if(mount_ok)discard_detached();
        mount_ok=false;
    }
    if(mount_prepared){discard_detached();mount_prepared=false;}
}
static int fairy_prepare(void){
    if(mount_prepared)return 1;
    if(mount_worker.handle){
        if(aster_os_task_join(&mount_worker,0))return 0;
        if(atomic_load(&mount_cancel)){
            if(mount_ok)discard_detached();
            mount_ok=false;
            return 0;
        }
        if(!mount_ok){counters.errors++;return -1;}
        mount_prepared=true;
        return 1;
    }
    if(!aster_ui_shell_storage_mounted()||ready||root||cached_bytes||scenery.bytes)return -1;
#ifdef PRISM_FAIRY_ASYNC_PREFETCH
    if(preload_worker.handle||preload_quarantined)return -1;
#endif
    aster_time_info_t t={.size=sizeof(t),.version=1};
    mount_dark=!aster_ui_shell_wall_clock(&t)&&(t.hour<6||t.hour>=18);
    prism_fairy_diag(&mount_snapshot);
    atomic_store(&mount_cancel,false);
    mount_ok=false;mount_started=aster_os_cycle_us();
    const aster_os_task_config_t cfg={.name="prism_mount",.stack_bytes=6144,
#ifdef ASTER_S31_AUDIO_QOS
        .priority=14,
#else
        .priority=23,
#endif
        .core=-1};
    if(aster_os_task_start(&mount_worker,&cfg,mount_main,NULL))return -1;
    return 0;
}
#endif

static bool fairy_mount(void){
    if(ready)return true;
#ifdef PRISM_FAIRY_ASYNC_PREFETCH
    if(preload_worker.handle||preload_quarantined)return false;
#endif
    bool staged=false;
#ifdef PRISM_AUDIO_PRIORITY_LOAD
    if(mount_worker.handle)return false;
    staged=mount_prepared;mount_prepared=false;
#endif
    if(!aster_ui_shell_storage_mounted()||(!staged&&!prism_scene_read(FAIRY_ROOT,&scene,&layout)))return false;
    aster_ui_shell_input_prepare_show();
    if(aster_ui_lvgl_width()!=460||aster_ui_lvgl_height()!=460||
       aster_ui_lvgl_layout_width()!=460||aster_ui_lvgl_layout_height()!=460)return false;
    aster_ui_fonts_prepare(460,460,"Music");
    aster_ui_shell_clear_for_show();
    root=lv_obj_create(aster_ui_lvgl_screen());if(!root)return false;
    lv_obj_remove_style_all(root);lv_obj_set_size(root,460,460);lv_obj_set_pos(root,0,0);lv_obj_clear_flag(root,LV_OBJ_FLAG_SCROLLABLE);
    if(!prism_scene_view_create(&scenery,root,&layout,FAIRY_ROOT))return false;
    /* All scene layers are below the live UI; actor z order belongs to PRSC. */
    clock_label=lab(root,"--:--",28,48,232,56,0x36552e);
    date_label=lab(root,"--/--",34,125,224,20,0x36552e);
    if(!clock_label||!date_label)return false;
    bool dark=false;update_time(&dark);
#ifdef PRISM_AUDIO_PRIORITY_LOAD
    /* A clock boundary may have passed during preparation. Publish the
     * prepared variant; the normal day/night policy handles the next one. */
    if(staged)dark=mount_dark;
#endif
    if(!prism_scene_view_apply(&scenery,dark))return false;
    night=dark;
    uint64_t now=aster_os_uptime_ms();
    if(!staged)for(unsigned k=0;k<PRISM_ACTORS;k++)if(!open_pack(k,NULL))return false;
    if(slots[0].packed!=slots[1].packed)return false;
    for(unsigned k=0;k<PRISM_ACTORS;k++){
        fairy_slot_t *s=&slots[k];prism_actor_init(&s->clock,&scene.actors[k],now);
        uint32_t cap=prism_actor_max_bytes(&scene.actors[k]);
        if(!staged&&(!prism_bitmap_reserve(&s->buf[0],cap,&cached_bytes)||
           !prism_bitmap_reserve(&s->buf[1],cap,&cached_bytes)))return false;
        s->image=prism_scene_view_actor(&scenery,k);if(!s->image)return false;
        lv_obj_add_flag(s->image,LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(s->image,tap,LV_EVENT_CLICKED,s);
        if(!staged&&!load_actor_pixels(k,NULL))return false;
        present_actor(k,s->front^1u,s->clock.state,s->clock.frame);
    }
    card=lv_obj_create(root);if(!card)return false;
    lv_obj_remove_style_all(card);lv_obj_set_size(card,226,164);lv_obj_set_pos(card,20,184);
    lv_obj_set_style_bg_opa(card,LV_OPA_90,0);lv_obj_set_style_radius(card,18,0);
    lv_obj_set_style_border_width(card,1,0);lv_obj_clear_flag(card,LV_OBJ_FLAG_SCROLLABLE);
    track_label=lab(card,"音乐",14,10,196,20,0x36552e);
    artist_label=lab(card,"尚未播放",14,41,196,16,0x647e50);
    progress=lv_bar_create(card);
    elapsed_label=lab(card,"--:--",14,82,94,14,0x647e50);
    duration_label=lab(card,"--:--",115,82,95,14,0x647e50);
    if(!track_label||!artist_label||!progress||!elapsed_label||!duration_label)return false;
    lv_obj_set_pos(progress,14,70);lv_obj_set_size(progress,196,6);lv_bar_set_range(progress,0,1000);
    lv_obj_set_style_text_align(duration_label,LV_TEXT_ALIGN_RIGHT,0);
    if(!button(0,14,on_prev)||!button(1,83,on_play)||!button(2,152,on_next))return false;
    color_ui();song[0]=artist[0]=0;poll_media();
#ifdef PRISM_FAIRY_ASYNC_PREFETCH
    if(!start_preload_worker())return false;
#endif
    ready=true;counters.mounts++;want_show=false;poll_after=day_after=0;next_slot=0;
#ifdef FAIRY_ADAPTIVE
    prism_anim_begin(&adaptive,adaptive_pressure(),aster_os_uptime_ms());
#endif
    aster_ui_shell_catalog_ack();aster_ui_shell_settings_on_show();aster_ui_shell_volume_discard_pending();return true;
}
static bool fairy_show(void){
    if(ready)return true;
    uint32_t begin=aster_os_cycle_us();
#ifdef PRISM_AUDIO_PRIORITY_LOAD
    bool staged=mount_prepared;
#endif
    bool ok=fairy_mount();
    uint32_t end=aster_os_cycle_us();
#ifdef PRISM_AUDIO_PRIORITY_LOAD
    if(staged){
        mount_last_prepare_us=mount_prepare_us;mount_last_commit_us=end-begin;
        aster_service_logf(3,"theme: prepared_us=%lu commit_us=%lu ok=%u",
           (unsigned long)mount_prepare_us,(unsigned long)(end-begin),(unsigned)ok);
        begin=mount_started;
    }
#endif
    prism_fairy_latency_record(&counters.mount,begin,end);
    if(!ok)counters.errors++;
    return ok;
}
static void fairy_hide(aster_ui_hide_reason_t why){
    (void)why;
    if(ready)counters.unmounts++;
#ifdef FAIRY_ADAPTIVE
    if(adaptive.active)prism_anim_end(&adaptive,aster_os_uptime_ms());
#endif
#ifdef PRISM_FAIRY_ASYNC_PREFETCH
    bool stopped=stop_preload_worker();
#else
    cancel_frame();
    bool stopped=true;
#endif
    if(stopped)for(unsigned k=0;k<PRISM_ACTORS;k++)close_pack(&slots[k]);
    if(root){aster_ui_shell_input_prepare_hide();aster_ui_shell_clear_for_hide();}
    root=clock_label=date_label=card=track_label=artist_label=progress=elapsed_label=duration_label=NULL;
    memset(controls,0,sizeof(controls));memset(glyphs,0,sizeof(glyphs));ready=want_show=false;
    if(!stopped){counters.errors++;return;}
    for(unsigned k=0;k<PRISM_ACTORS;k++){prism_bitmap_drop(&slots[k].buf[0],&cached_bytes);prism_bitmap_drop(&slots[k].buf[1],&cached_bytes);memset(&slots[k],0,sizeof(slots[k]));}
    prism_scene_view_release(&scenery);playing=player_known=false;playback_state=0;cached_bytes=0;
}
static void fairy_touch(const aster_touch_evt_t *e){
    bool pressed=e->action!=ASTER_TOUCH_UP;
    uint32_t allow=aster_qpanel_allow(true);if(!aster_qpanel_is_open())allow|=ASTER_GEST_ALLOW_PAGE;
    aster_gest_t g=aster_gesture_feed(e->x,e->y,pressed,allow,aster_ui_lvgl_height());
    aster_ui_lvgl_pointer(e->x,e->y,pressed);
    if(aster_qpanel_on_gesture(g,ASTER_QPANEL_OVER_LAUNCHER))lv_indev_wait_release(aster_ui_lvgl_indev());
    else if(g==ASTER_GEST_PAGE_NEXT||g==ASTER_GEST_PAGE_PREV){lv_indev_wait_release(aster_ui_lvgl_indev());aster_ui_shell_theme_request_id("flux");}
}
static void reset_drag(void){}
static void fairy_tick(void){
    if(aster_ui_shell_boot_frame_consumed(ready))return;
    if(!ready&&want_show){
        want_show=false;
        if(!fairy_show()){fairy_hide(ASTER_UI_HIDE_REFRESH);aster_ui_shell_theme_report_mount_failure();return;}
    }
    if(!ready)return;
    if(!aster_ui_shell_storage_mounted()){
#ifdef PRISM_FAIRY_ASYNC_PREFETCH
        if(stop_preload_worker())for(unsigned k=0;k<PRISM_ACTORS;k++)close_pack(&slots[k]);
#else
        cancel_frame();for(unsigned k=0;k<PRISM_ACTORS;k++)close_pack(&slots[k]);
#endif
        report_failure();return;
    }
    aster_ui_shell_input_poll(fairy_touch,reset_drag);
    uint64_t now=aster_os_uptime_ms();
    aster_launcher_power_tick();
    bool pressure_hold=false;
#ifdef FAIRY_ADAPTIVE
    unsigned prior=adaptive.mode;
    if(prism_anim_update(&adaptive,adaptive_pressure(),now)&&adaptive.mode>prior){
        /* Do not retain speculative work at higher audio pressure. A running
         * worker owns its back buffer until mailbox completion. */
        cancel_frame();
    }
    pressure_hold=prism_anim_hold(adaptive.mode);
#endif
    if(aster_ui_shell_power_is_off()){
        cancel_frame();
        for(unsigned k=0;k<2;k++)prism_actor_pause(&slots[k].clock,now);
        return;
    }
    bool covered=aster_qpanel_is_open()||aster_ui_shell_settings_pages_open();
    for(unsigned k=0;k<2;k++){if(covered||pressure_hold||!prism_layer_visible(prism_layout_actor(&layout,k),night))prism_actor_pause(&slots[k].clock,now);else prism_actor_resume(&slots[k].clock,now);}
    if(aster_ui_fonts_poll())lv_obj_invalidate(aster_ui_lvgl_screen());
    if(now>=poll_after){poll_media();poll_after=now+500;}
    if(now>=day_after){
        bool dark=night;update_time(&dark);day_after=now+1000;
        /* Avoid a full background read during playback; apply on pause. */
        if(dark!=night&&!playing&&!covered){
            cancel_frame();
            uint32_t begin=aster_os_cycle_us();
            bool ok=prism_scene_view_apply(&scenery,dark);
            prism_fairy_latency_record(&counters.background,begin,aster_os_cycle_us());
            if(!ok){report_failure();return;}
            night=dark;
            color_ui();
        }
    }
    for(unsigned k=0;k<PRISM_ACTORS;k++){
        prism_actor_environment(&slots[k].clock,playing,night,now);
        prism_actor_tick(&slots[k].clock,now);
    }
    if(covered||pressure_hold)cancel_frame();
    else if(!pump_frame()){report_failure();return;}
    aster_ui_shell_catalog_ack();aster_ui_shell_settings_flush_brightness();aster_ui_shell_volume_flush();
    aster_ui_shell_settings_tick();if(!aster_ui_shell_power_is_off())aster_ui_lvgl_pump();
}
static int fairy_init(void){return 0;}
static void request_show(void){want_show=true;}
static void page(int p){if(p)aster_ui_shell_theme_request_id("flux");}
static void step(int d){if(d)aster_ui_shell_theme_request_id("flux");}
static bool visible(void){return ready;}
static bool can_switch(void){return ready;}
static uint32_t wait_ms(void){return aster_ui_shell_power_is_off()?25:10;}
static void palette(aster_qpanel_palette_t *out){*out=night?(aster_qpanel_palette_t){.bg=0x253047,.fg=0xfff9e5,.dim=0xadc5ce,.surface=0x37445b,.accent=0xc9ce91}:(aster_qpanel_palette_t){.bg=0xfff9e5,.fg=0x36552e,.dim=0x78865a,.surface=0xe6ebcb,.accent=0x74954c};}
static void stats(uint32_t *a,uint32_t *b,uint32_t *c){*a=*b=0;*c=cached_bytes+scenery.bytes;}
const aster_ui_theme_t aster_ui_theme_fairy={
 .id="fairy",.name="Fairy (experimental)",.init=fairy_init,.show=fairy_show,.hide=fairy_hide,
 .request_show=request_show,.show_page=page,.step_page=step,.tick=fairy_tick,.idle_wait_ms=wait_ms,
 .is_visible=visible,.can_switch=can_switch,.palette=palette,.art_stats=stats,
#ifdef PRISM_AUDIO_PRIORITY_LOAD
 .prepare=fairy_prepare,.cancel_prepare=fairy_cancel_prepare,
#endif
};
