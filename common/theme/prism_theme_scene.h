/* SPDX-License-Identifier: MIT */
#ifndef PRISM_THEME_SCENE_H
#define PRISM_THEME_SCENE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Experimental raw-asset contract, separate from schema-1 layout.json.
 * Not an install format, not an SDK ABI, and not enabled in the Shell. */
#define PRISM_SCENE_MAX_BYTES 4096u
#define PRISM_SCENE_ID_BYTES 48u
#define PRISM_SCENE_PATH_BYTES 64u
#define PRISM_SCENE_WIDTH 460u
#define PRISM_SCENE_HEIGHT 460u
#define PRISM_SCENE_BACKGROUNDS 5u
#define PRISM_SCENE_MAX_SPRITES 8u
#define PRISM_SCENE_CACHE_LIMIT (512u * 1024u)
#define PRISM_SCENE_SCRATCH_RESERVE (16u * 1024u)
#define PRISM_SCENE_BG_BYTES (PRISM_SCENE_WIDTH * PRISM_SCENE_HEIGHT * 2u)
#define PRISM_SCENE_MAX_FPS 10u
#define PRISM_SCENE_MAX_FRAMES 16u
#define PRISM_SCENE_REGISTRY_MAX 8u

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
    PRISM_SCENE_ALWAYS, PRISM_SCENE_PLAYING, PRISM_SCENE_WHEN_CLOUDY,
    PRISM_SCENE_WHEN_OVERCAST, PRISM_SCENE_WHEN_RAIN, PRISM_SCENE_WHEN_SNOW,
    PRISM_SCENE_WHEN_FOG, PRISM_SCENE_WHEN_NIGHT
} prism_scene_trigger_t;

typedef struct {
    char path[PRISM_SCENE_PATH_BYTES];
    uint32_t x, y, width, height, frames, fps, bytes;
    prism_scene_trigger_t when;
} prism_scene_sprite_t;

typedef struct {
    char id[PRISM_SCENE_ID_BYTES];
    uint32_t version;
    char backgrounds[PRISM_SCENE_BACKGROUNDS][PRISM_SCENE_PATH_BYTES];
    uint32_t sprite_count, cache_bytes; /* Raw cache + scratch reserve. */
    prism_scene_sprite_t sprites[PRISM_SCENE_MAX_SPRITES];
} prism_scene_manifest_t;

typedef struct {
    prism_scene_period_t period;
    uint32_t sprite_mask; /* Sprite order is the painter's order. */
    uint32_t visible_bytes;
} prism_scene_plan_t;

typedef struct {
    char id[PRISM_SCENE_ID_BYTES];
    uint32_t version;
} prism_scene_entry_t;

typedef struct {
    uint32_t count;
    prism_scene_entry_t entries[PRISM_SCENE_REGISTRY_MAX];
} prism_scene_registry_t;

/* Only parsed manifests may be passed to subsequent APIs. No I/O or heap.
 * On failure parsing and planning leave the output unchanged. */
bool prism_scene_parse(const void *bytes, size_t len, prism_scene_manifest_t *out);
bool prism_scene_plan(const prism_scene_manifest_t *manifest, unsigned minute,
                      prism_scene_weather_t weather, bool playing,
                      prism_scene_plan_t *out);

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

/* Desktop ARGB8888 adapter expands all cached sprite frames from packed
 * RGB565+A8. Check the REAL expanded total (not just stored byte lengths).
 * Reserve includes scratch; UI-owner objects are separately budgeted. */
bool prism_scene_desktop_cache(const prism_scene_manifest_t *manifest, uint32_t *out);
bool prism_scene_expand_argb8888(uint8_t *buffer, size_t packed_bytes, size_t capacity);
unsigned prism_scene_frame_at(const prism_scene_sprite_t *sprite, uint32_t elapsed_ms);

#define PRISM_SCENE_WEATHER_PARTICLES 18u
typedef struct {
    uint16_t x, y, width, height;
    uint8_t opacity;
} prism_scene_particle_t;
/* Small, deterministic weather primitives; no full-screen particle buffer.
 * False means the index is inactive for this weather. */
bool prism_scene_particle(prism_scene_weather_t weather, uint32_t elapsed_ms,
                           unsigned index, prism_scene_particle_t *out);
#endif
