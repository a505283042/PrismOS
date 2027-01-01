/* SPDX-License-Identifier: MIT */
#ifndef PRISM_THEME_SCENE_H
#define PRISM_THEME_SCENE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Unified data-only scene contract (schema 2), native host experiment.
 * Not an SDK ABI or production installer. No legacy scene parsing. */
#define PRISM_SCENE_MAX_BYTES (16u * 1024u)
#define PRISM_SCENE_ID_BYTES 48u
#define PRISM_SCENE_PATH_BYTES 64u
#define PRISM_SCENE_WIDTH 460u
#define PRISM_SCENE_HEIGHT 460u
#define PRISM_SCENE_LEGACY_PERIODS 5u
#define PRISM_SCENE_BACKGROUNDS 16u
#define PRISM_SCENE_MAX_SPRITES 32u
#define PRISM_SCENE_LAYER_DEFAULT (2u * 1024u * 1024u)
#define PRISM_SCENE_LAYER_LIMIT (3u * 1024u * 1024u)
#define PRISM_SCENE_ALL_PERIODS 65535u
#define PRISM_SCENE_ALL_WEATHER 127u
#define PRISM_SCENE_SCRATCH_RESERVE (16u * 1024u)
#define PRISM_SCENE_BG_BYTES (PRISM_SCENE_WIDTH * PRISM_SCENE_HEIGHT * 2u)
#define PRISM_SCENE_MAX_FPS 10u
#define PRISM_SCENE_MAX_KEYS 8u
#define PRISM_SCENE_PATH_MAX_EXTENT 128u
#define PRISM_SCENE_MAX_FRAMES 1024u
/* One static frame, two-frame clips resident, longer clips demand-streamed. */
#define PRISM_SCENE_CACHE_FRAMES 2u
#define PRISM_SCENE_REGISTRY_MAX 8u
#define PRISM_SCENE_ACTOR_SLOTS 2u
#define PRISM_SCENE_ACTOR_VARIANTS 8u
#define PRISM_SCENE_ACTOR_TRANSITION_MS 400u

typedef enum {
    PRISM_SCENE_DAWN, PRISM_SCENE_MORNING, PRISM_SCENE_AFTERNOON,
    PRISM_SCENE_DUSK, PRISM_SCENE_NIGHT
} prism_scene_period_t;

typedef enum {
    PRISM_WEATHER_UNKNOWN, PRISM_WEATHER_CLEAR, PRISM_WEATHER_CLOUDY,
    PRISM_WEATHER_OVERCAST, PRISM_WEATHER_RAIN, PRISM_WEATHER_SNOW,
    PRISM_WEATHER_FOG
} prism_scene_weather_t;

typedef enum {
    PRISM_SCENE_ALWAYS, PRISM_SCENE_PLAYING, PRISM_SCENE_IDLE
} prism_scene_trigger_t;

typedef enum {
    PRISM_LAYER_CELESTIAL, PRISM_LAYER_CLOUD, PRISM_LAYER_LANDSCAPE,
    PRISM_LAYER_TREE, PRISM_LAYER_GROUND, PRISM_LAYER_CHARACTER,
    PRISM_LAYER_FOREGROUND, PRISM_LAYER_WEATHER, PRISM_LAYER_EFFECT
} prism_scene_role_t;
typedef enum {
    PRISM_MOTION_STILL, PRISM_MOTION_SWAY_X, PRISM_MOTION_SWAY_Y, PRISM_MOTION_PATH
} prism_scene_motion_t;

typedef enum {
    PRISM_EASE_LINEAR, PRISM_EASE_IN, PRISM_EASE_OUT, PRISM_EASE_IN_OUT, PRISM_EASE_STEP
} prism_scene_easing_t;
typedef enum {
    PRISM_LOOP_REPEAT, PRISM_LOOP_ONCE, PRISM_LOOP_PINGPONG
} prism_scene_loop_t;

/* Track key: time in ms, signed screen anchor, scale in permille, opacity 0..255.
 * Easing describes the outgoing segment; the last key must be linear. */
typedef struct {
    uint32_t ms;
    int16_t x, y;
    uint16_t scale;
    uint8_t opacity, easing;
} prism_scene_key_t;
typedef struct {
    int32_t x, y;
    uint32_t width, height;
    uint8_t opacity;
} prism_scene_pose_t;

typedef struct {
    char path[PRISM_SCENE_PATH_BYTES];
    uint32_t x, y, width, height, frames, fps, bytes;
    prism_scene_trigger_t when;
    /* Schema 2: explicit masks, painter order from array (not role).
     * Motion uses a bounded triangular displacement from x/y to x/y+travel. */
    uint32_t periods, weather, travel, cycle_ms;
    prism_scene_role_t role;
    prism_scene_motion_t motion;
    uint32_t lit, occluder, slot, variant; /* Optional schema 2 extensions. */
    uint16_t anchor_x, anchor_y;
    uint32_t key_count;
    prism_scene_key_t keys[PRISM_SCENE_MAX_KEYS];
    prism_scene_loop_t loop;
} prism_scene_sprite_t;

typedef struct { uint32_t x, y, width, height; } prism_scene_rect_t;
/* Widget/1: bounded, typed data and action identifiers, never scripts. */
typedef enum { PRISM_WIDGET_CLOCK, PRISM_WIDGET_DATE, PRISM_WIDGET_PARTNER,
    PRISM_WIDGET_MUSIC, PRISM_WIDGET_BATTERY, PRISM_WIDGET_VOLUME,
    PRISM_WIDGET_AUDIO, PRISM_WIDGET_WEATHER, PRISM_WIDGET_COUNT } prism_widget_kind_t;
typedef enum { PRISM_WIDGET_NONE, PRISM_WIDGET_SETTINGS, PRISM_WIDGET_SELECT,
    PRISM_WIDGET_TRANSPORT } prism_widget_action_t;
typedef struct {
    prism_scene_rect_t rect;
    uint32_t visible, font, opacity, radius, z, action;
    uint32_t day_fg, day_bg, day_accent, night_fg, night_bg, night_accent;
} prism_widget_t;
typedef enum {
    PRISM_UI_BRAND, PRISM_UI_CLOCK, PRISM_UI_DATE, PRISM_UI_STATUS,
    PRISM_UI_APPS, PRISM_UI_SETTINGS, PRISM_UI_RESCUE, PRISM_UI_CATALOG,
    PRISM_UI_COUNT
} prism_scene_ui_slot_t;

typedef struct {
    char id[PRISM_SCENE_ID_BYTES];
    uint32_t version;
    char backgrounds[PRISM_SCENE_BACKGROUNDS][PRISM_SCENE_PATH_BYTES];
    uint32_t sprite_count, cache_bytes; /* Peak resident packed cache + reserve. */
    prism_scene_sprite_t sprites[PRISM_SCENE_MAX_SPRITES];
    uint32_t schema;
    prism_scene_rect_t ui[PRISM_UI_COUNT];
    uint32_t day_text, night_text, panel_bg, panel_fg, panel_surface, panel_accent;
    uint32_t light_rgb[PRISM_SCENE_BACKGROUNDS], light_strength[PRISM_SCENE_BACKGROUNDS];
    uint32_t actor_count[PRISM_SCENE_ACTOR_SLOTS]; /* Derived, not a JSON field. */
    /* Chronological intervals, last wraps across midnight; bit i selects interval i. */
    uint32_t period_count, period_start[PRISM_SCENE_BACKGROUNDS], night_mask;
    /* Optional weather overrides: rain, snow, rain-night, snow-night. */
    char weather_sky[4][PRISM_SCENE_PATH_BYTES];
    uint32_t widget_mask; /* explicit overrides; other slots resolved from legacy UI */
    prism_widget_t widgets[PRISM_WIDGET_COUNT];
} prism_scene_manifest_t;

typedef struct {
    uint32_t period; /* index in the parsed timeline */
    uint32_t sprite_mask; /* Sprite order is the painter's order. */
    uint32_t visible_bytes; /* Resident packed bytes, not total file lengths. */
} prism_scene_plan_t;

typedef struct {
    char id[PRISM_SCENE_ID_BYTES];
    uint32_t version;
} prism_scene_entry_t;

typedef struct {
    uint32_t count;
    prism_scene_entry_t entries[PRISM_SCENE_REGISTRY_MAX];
} prism_scene_registry_t;

/* Validate the external data-only theme namespace. */
bool prism_scene_valid_id(const char *id);

/* Only parsed manifests may be passed to subsequent APIs. No I/O or heap.
 * On failure parsing and planning leave the output unchanged. */
bool prism_scene_parse(const void *bytes, size_t len, prism_scene_manifest_t *out);
/* Caller-owned distinct scratch avoids a large task-stack allocation. */
bool prism_scene_parse_scratch(const void *bytes, size_t len, prism_scene_manifest_t *out,
                               prism_scene_manifest_t *scratch);
/* Select one background, prioritizing an available rain/snow override.
 * Returned pointer belongs to the parsed manifest. NULL on invalid input. */
const char *prism_scene_background(const prism_scene_manifest_t *manifest,
                                   unsigned period, prism_scene_weather_t weather);
bool prism_scene_plan(const prism_scene_manifest_t *manifest, unsigned minute,
                      prism_scene_weather_t weather, bool playing,
                      prism_scene_plan_t *out);

/* Theme-local persona and pet selections: 1-based; absent slot uses 0.
 * Existing prism_scene_plan selects the first variant of every present slot. */
bool prism_scene_plan_selected(const prism_scene_manifest_t *manifest, unsigned minute,
                               prism_scene_weather_t weather, bool playing,
                               const uint32_t choices[PRISM_SCENE_ACTOR_SLOTS], prism_scene_plan_t *out);

/* One slot at a time; EXIT old, swap at 0 opacity, ENTER new. No simultaneous
 * old/new caches. The UI owner owns the actual load/unload and scheduling. */
typedef enum { PRISM_ACTOR_IDLE, PRISM_ACTOR_EXIT, PRISM_ACTOR_ENTER } prism_scene_actor_phase_t;
typedef struct {
    uint32_t active, target, started;
    prism_scene_actor_phase_t phase;
} prism_scene_actor_t;
bool prism_scene_actor_request(prism_scene_actor_t *actor, uint32_t variant, uint32_t count, uint32_t now);
bool prism_scene_actor_tick(prism_scene_actor_t *actor, uint32_t now, bool animate);
uint8_t prism_scene_actor_opacity(const prism_scene_actor_t *actor, uint32_t now);

/* RGB565A8 expands to BGRA; tint exactly once after each asset read. Restore
 * the selected background RGB in a fixed occluder silhouette, preserving A8. */
bool prism_scene_tint_argb8888(uint8_t *pixels, size_t bytes, uint32_t rgb, uint32_t strength);
bool prism_scene_restore_background(uint8_t *pixels, size_t bytes,
                                    const uint8_t *background, size_t background_bytes,
                                    const prism_scene_sprite_t *sprite);

/* Supplied by the storage owner: root-relative, regular file, no links,
 * exact length. The host must keep the verified root/asset identity stable;
 * this callback alone is not a signature or TOCTOU guarantee. */
typedef bool (*prism_scene_asset_check_t)(void *context, const char *path,
                                          uint32_t expected_bytes);
bool prism_scene_check_assets(const prism_scene_manifest_t *manifest,
                              prism_scene_asset_check_t check, void *context);

/* In-memory candidate registry; duplicate stable ID is rejected. Call only
 * after root/manifest identity and assets have been checked. No activation,
 * persistence, upgrade, or uninstall transaction is performed here. */
bool prism_scene_register(prism_scene_registry_t *registry,
                           const prism_scene_manifest_t *manifest);

/* Desktop ARGB8888 adapter expands only resident sprite frames from packed
 * RGB565+A8. Check the REAL expanded total (not just stored byte lengths).
 * Reserve includes scratch; UI-owner objects are separately budgeted. */
bool prism_scene_desktop_cache(const prism_scene_manifest_t *manifest, uint32_t *out);
/* The scene engine validates the worst simultaneous expanded assets over all time/weather/
 * playing combinations, then loads only the active layers. */
bool prism_scene_desktop_cache_for(const prism_scene_manifest_t *manifest,
                                   uint32_t limit, uint32_t *out);
bool prism_scene_layer_position(const prism_scene_sprite_t *sprite, uint32_t elapsed_ms,
                                 uint32_t *x, uint32_t *y);
/* Evaluates signed, clipped-at-render poses without allocation or asset I/O.
 * Only path motion has scale/opacity keys; still/sway retain native dimensions. */
bool prism_scene_layer_pose(const prism_scene_sprite_t *sprite, uint32_t elapsed_ms,
                            prism_scene_pose_t *out);
bool prism_scene_expand_argb8888(uint8_t *buffer, size_t packed_bytes, size_t capacity);
unsigned prism_scene_frame_at(const prism_scene_sprite_t *sprite, uint32_t elapsed_ms);

/* Total file length remains sprite->bytes. Cache charges at most two
 * equal-size frames; each read is an exact seekable range of the full file. */
uint32_t prism_scene_resident_bytes(const prism_scene_sprite_t *sprite, unsigned bpp);
typedef struct {
    uint32_t frame, bank;
    bool valid;
} prism_scene_frame_cache_t;
typedef bool (*prism_scene_frame_read_t)(void *context, uint32_t offset,
    uint32_t packed_bytes, uint8_t *target, size_t capacity);
/* Short clips are preloaded by the owner. For a streamed clip, read into the
 * non-displayed bank and commit only on success. No I/O on the same frame.
 * Caller owns backing storage, sync/drain and any expansion/tint in reader.
 * Failure leaves selection and output unchanged (staging bytes undefined). */
bool prism_scene_select_frame(const prism_scene_sprite_t *sprite, unsigned bpp,
    uint8_t *pixels, size_t capacity, unsigned frame, prism_scene_frame_cache_t *cache,
    prism_scene_frame_read_t reader, void *context, const uint8_t **out);


#define PRISM_SCENE_WEATHER_PARTICLES 18u
typedef struct {
    uint16_t x, y, width, height;
    uint8_t opacity;
} prism_scene_particle_t;
/* Small, deterministic weather primitives; no full-screen particle buffer.
 * False means the index is inactive for this weather. */
bool prism_scene_particle(prism_scene_weather_t weather, uint32_t elapsed_ms,
                           unsigned index, prism_scene_particle_t *out);
/* PEN/1 and PEN/2 optional environment overlay (bounded independently of PAL pixels). */
#define PRISM_ENV_MAX 24u
#define PRISM_ENV_HEADER 12u
#define PRISM_ENV_RECORD 24u
#define PRISM_ENV_KINDS 9u
#define PRISM_ENV_RECORDS_MAX (PRISM_ENV_KINDS*12u)
#define PRISM_ENV_FILE_MAX (PRISM_ENV_HEADER+PRISM_ENV_RECORDS_MAX*PRISM_ENV_RECORD)
enum {PRISM_ENV_RAIN,PRISM_ENV_SNOW,PRISM_ENV_LEAF,PRISM_ENV_PETAL,PRISM_ENV_FIREFLY,
      PRISM_ENV_STAR,PRISM_ENV_CLOUD,PRISM_ENV_LAMP,PRISM_ENV_HALO};
typedef struct {uint16_t kind,count,periods,weather,speed,opacity,x,y,w,h;uint32_t color;} prism_env_effect_t;
typedef struct {uint16_t weather,count;prism_env_effect_t effects[PRISM_ENV_RECORDS_MAX];} prism_environment_t;
typedef struct {uint16_t x,y,w,h,opacity,kind;uint32_t color,variant;} prism_env_particle_t;
bool prism_environment_parse(const uint8_t *,size_t,prism_environment_t *);
void prism_environment_default(prism_environment_t *);
unsigned prism_environment_frame(const prism_environment_t *,bool,prism_scene_weather_t,uint32_t,prism_env_particle_t out[PRISM_ENV_MAX]);
/* PCL1: non-overlapping cloud-visible rectangles, day/night. */
#define PRISM_CLOUD_RECTS 8u
#define PRISM_CLOUD_FILE_MAX (8u+2u*PRISM_CLOUD_RECTS*8u)
typedef struct {uint8_t count[2];prism_scene_rect_t rect[2][PRISM_CLOUD_RECTS];} prism_cloud_mask_t;
void prism_cloud_mask_default(prism_cloud_mask_t *);
bool prism_cloud_mask_parse(const uint8_t *,size_t,prism_cloud_mask_t *);
/* PCL2: two packed 2-bit visibility planes, 460x460, four pixels per byte.
 * 0=foreground occludes, 3=fully visible, intermediate values feather edges. */
#define PRISM_CLOUD_PIXEL_W 460u
#define PRISM_CLOUD_PIXEL_PLANE (460u*460u/4u)
#define PRISM_CLOUD_PIXEL_FILE (8u+2u*PRISM_CLOUD_PIXEL_PLANE)
#define PRISM_CLOUD_PIXEL_MAX (PRISM_CLOUD_PIXEL_FILE+12u)
typedef struct {const uint8_t *data;uint16_t x,y,w,h,stride;} prism_cloud_plane_t;
unsigned prism_environment_cloud_budget(const prism_environment_t *);
bool prism_cloud_pixel_parse(const uint8_t *,size_t,prism_cloud_plane_t out[2]);
uint8_t prism_cloud_plane_alpha(const prism_cloud_plane_t *,unsigned,unsigned);
void prism_cloud_plane_tile(uint8_t *,const uint8_t *,unsigned,unsigned,const prism_cloud_plane_t *,unsigned,unsigned);
bool prism_cloud_pixel_mask_valid(const uint8_t *,size_t);
uint8_t prism_cloud_pixel_alpha(const uint8_t *plane,unsigned x,unsigned y);
void prism_cloud_mask_tile(uint8_t *dst,const uint8_t *src,unsigned w,unsigned h,
                          const uint8_t *plane,unsigned x,unsigned y);
/* PMO/1: optional mount-time motion sidecar for the stable PAL planes.
 * Target 0 background, 1 person, 2 pet, 3..10 widget enum order, 11 rear and 12 foreground.
 * All positions relative to the underlying resource rectangle. */
#define PRISM_MOTION_TARGETS 13u
#define PRISM_MOTION_TRACKS 26u
#define PRISM_MOTION_SPRITE_BYTES 768u
#define PRISM_MOTION_FILE_MAX (16u+PRISM_MOTION_TRACKS*(4u+8u*14u)+PRISM_MOTION_SPRITE_BYTES+16u)
typedef struct { uint32_t ms; int16_t dx,dy; uint16_t scale; int16_t angle; uint8_t opacity,easing; } prism_motion_key_t;
typedef struct { uint8_t target,periods,loop,count; prism_motion_key_t keys[8]; } prism_motion_track_t;
typedef struct {
    uint8_t count,sprite_kind,strength[2];
    uint32_t tint[2];
    prism_motion_track_t tracks[PRISM_MOTION_TRACKS];
    uint8_t sprite[PRISM_MOTION_SPRITE_BYTES];
    uint16_t overlay[2][4]; /* x,y,w,h; w=h=0 absent */
} prism_motion_scene_t;
typedef struct { int16_t dx,dy; uint16_t scale; int16_t angle; uint8_t opacity; } prism_motion_value_t;
bool prism_motion_parse(const uint8_t *,size_t,prism_motion_scene_t *);
bool prism_motion_sample(const prism_motion_scene_t *,unsigned target,bool night,uint32_t elapsed,prism_motion_value_t *);
#endif
