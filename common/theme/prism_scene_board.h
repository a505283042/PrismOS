/* SPDX-License-Identifier: MIT */
#ifndef PRISM_SCENE_BOARD_H
#define PRISM_SCENE_BOARD_H
#include "prism_theme_scene.h"
#include "prism_2d.h"

/* PAD/1 optional per-actor catalogue. Fixed upper bound, no catalogue-wide
 * allocation; zero weight exports a clip but excludes autonomous playback. */
#define PRISM_ACTION_MAX 32u
#define PRISM_ACTION_HEADER 16u
#define PRISM_ACTION_RECORD_V1 20u
#define PRISM_ACTION_RECORD 26u
#define PRISM_ACTION_FILE_MAX (PRISM_ACTION_HEADER+PRISM_ACTION_MAX*PRISM_ACTION_RECORD)
enum { PRISM_ACTION_RESPOND=1, PRISM_ACTION_SIGNAL=2 };
enum { PRISM_EV_IDLE=1, PRISM_EV_PEER=2, PRISM_EV_TAP=4,
       PRISM_EV_PLAY=8, PRISM_EV_STOP=16, PRISM_EV_DAWN=32, PRISM_EV_NIGHT=64,
       PRISM_EV_RAIN=128, PRISM_EV_SNOW=256, PRISM_EV_WEATHER=512, PRISM_EV_ALL=1023 };
enum { PRISM_COND_DAY=1, PRISM_COND_NIGHT=2, PRISM_COND_IDLE=4, PRISM_COND_PLAYING=8 };
typedef struct { uint16_t x,y,w,h,frames,fps,weight,repeats,cooldown,flags,events,conditions,priority; } prism_action_clip_t;
typedef struct {
    uint16_t slot,id,count,interval,chance;
    prism_action_clip_t clips[PRISM_ACTION_MAX];
} prism_action_catalog_t;
typedef struct {
    uint32_t rng,wait_ms,elapsed_ms,last_ms,cooldown[PRISM_ACTION_MAX];
    unsigned active;
    bool initialized;
} prism_action_state_t;
bool prism_action_parse(const uint8_t *,size_t,unsigned,unsigned,prism_action_catalog_t *);
bool prism_action_sprite(const prism_action_catalog_t *,unsigned,prism_scene_sprite_t *);
void prism_action_upgrade_default(prism_action_catalog_t *);
void prism_action_reset(prism_action_state_t *,uint32_t);
unsigned prism_action_tick(prism_action_state_t *,const prism_action_catalog_t *,
    uint32_t now,bool idle,bool permitted,bool peer,bool *signal);

unsigned prism_behavior_tick(prism_action_state_t *,const prism_action_catalog_t *,
    uint32_t now,bool night,bool playing,bool permitted,unsigned events,bool *signal);

/* PAL runtime normal-pressure playback cadence. Keep static clips static;
 * old on-disk packs remain compatible without re-export. */
#define PRISM_BOARD_NORMAL_FPS 10u
static inline unsigned prism_board_runtime_fps(unsigned frames,unsigned authored)
{ return frames>1?PRISM_BOARD_NORMAL_FPS:authored; }

#define PRISM_BOARD_SCENE_LIMIT (3u * 1024u * 1024u)
typedef struct {
    void *ctx;
    void *(*alloc)(void *, size_t);
    void (*release)(void *, void *);
    bool (*read)(void *, const char *, uint32_t, uint32_t, uint8_t *, size_t);
    bool (*checkpoint)(void *);
} prism_board_scene_io_t;
typedef struct {
    uint8_t *pixels;
    uint32_t bytes, frame;
    bool valid;
} prism_board_scene_cache_t;
/* Stable PAL renderer: a static RGB565 background and two independent
 * planar RGB565+A8 sprite surfaces. Only the worker writes inactive banks. */
typedef struct {
    uint8_t *pixels;
    uint32_t capacity, bytes, frame, frames, total, x,y,w,h;
    uint32_t converted; /* verified planar prefix of inactive bank */
    char path[PRISM_SCENE_PATH_BYTES];
    bool valid;
} prism_board_surface_t;
typedef struct {
    const prism_scene_manifest_t *manifest;
    prism_board_scene_io_t io;
    uint8_t *background, *canvas[2];
    prism_board_scene_cache_t cache[PRISM_SCENE_MAX_SPRITES];
    prism_2d_layer_t layers[PRISM_SCENE_MAX_SPRITES];
    prism_2d_stamp_t stamps[PRISM_SCENE_MAX_SPRITES];
    uint32_t live, peak, period, mask;
    const char *sky;
    bool valid, layered;
    prism_board_surface_t surfaces[3][2];
    uint8_t shown[3], *scratch;
    unsigned actor_mask, prefetch_attempted, prefetch_turn;
    uint32_t prefetch_reads,prefetch_hits;
    uint32_t prefetch_slot_reads[2],prefetch_slot_hits[2],prefetch_slot_attempts[2];
    unsigned prefetch_ready;
    unsigned timed_mask, published_mask;
    uint32_t frame_elapsed[2], resumed_frames, resumed_pixels, converted_pixels;
    unsigned action_id[2];
    uint32_t action_elapsed[2];
    prism_scene_sprite_t action_sprite[2];
} prism_board_scene_t;
/* Single worker owns all mutable renderer state. The owner may display only
 * a completed canvas; never request a write to the displayed bank. */
bool prism_board_scene_init(prism_board_scene_t *, const prism_scene_manifest_t *,
                            const prism_board_scene_io_t *);
void prism_board_scene_drop(prism_board_scene_t *);
bool prism_board_scene_init_layered(prism_board_scene_t *, const prism_scene_manifest_t *,
                                   const prism_board_scene_io_t *);
void prism_board_scene_prefetch(prism_board_scene_t *);
/* Preferred actor slot 0/1; returns 1 completed, 0 no work, -1 interrupted. */
int prism_board_scene_prefetch_one(prism_board_scene_t *,unsigned preferred);
#define PRISM_BOARD_LAYER_SCRATCH 8190u
bool prism_board_scene_action(prism_board_scene_t *,unsigned slot,unsigned id,
    const prism_scene_sprite_t *,uint32_t elapsed);
void prism_board_scene_action_recover(prism_board_scene_t *);
/* -1 error (discard context), 0 unchanged, 1 complete candidate.
 * No partial canvas is ever eligible for display. */
int prism_board_scene_render(prism_board_scene_t *, unsigned bank, unsigned minute,
                             prism_scene_weather_t, bool playing, const uint32_t choices[2],
                             uint32_t elapsed);
/* Selection transaction: 2 = old selection reconstructed in staging bank.
 * A failed new selection never publishes a partial frame or uses a second
 * set of actor caches. If rollback itself fails, return -1 (FLUX recovery).
 * Both choice arrays must belong to the caller and remain stable during I/O. */
int prism_board_scene_select(prism_board_scene_t *, unsigned bank, unsigned minute,
                             prism_scene_weather_t, bool playing,
                             const uint32_t previous[2], const uint32_t requested[2],
                             uint32_t elapsed);
/* PAL/1 dynamic library: counts/ordinals are independent of the 6 active
 * schema-2 sprites. Data is decoded on the resource worker only. */
#define PRISM_BOARD_LIBRARY_MAX 128u
#define PRISM_BOARD_LIBRARY_HEADER 12u
#define PRISM_BOARD_ACTOR_BYTES 48u
bool prism_board_library_header(const uint8_t *,size_t,uint32_t counts[2]);
bool prism_board_library_base(const prism_scene_manifest_t *);
bool prism_board_library_actor(const uint8_t *,size_t,unsigned slot,unsigned id,
                               prism_scene_sprite_t out[3]);
/* Candidate must be decoded using prism_board_library_actor and preflighted
 * by the caller. NULL requests rollback without altering the old metadata.
 * Only writes staging canvas; return 1 commit, 2 rollback, -1 fatal. */
int prism_board_scene_replace_actor(prism_board_scene_t *,prism_scene_manifest_t *,
        unsigned slot,const prism_scene_sprite_t candidate[3],unsigned bank,
        unsigned minute,prism_scene_weather_t weather,bool playing,uint32_t elapsed);
#endif
