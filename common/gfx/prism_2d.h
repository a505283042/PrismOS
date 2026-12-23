/* SPDX-License-Identifier: MIT */
#ifndef PRISM_2D_H
#define PRISM_2D_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Bounded software compositor. No LVGL, OS, malloc or SDK ABI dependency.
 * All surfaces are little-endian; alpha is straight, not premultiplied.
 * The caller owns storage, assets, frame identity and display scheduling. */
#define PRISM_2D_MAX_LAYERS 32u
#define PRISM_2D_MAX_DAMAGE 16u
#define PRISM_2D_MAX_EXTENT 2048u

typedef struct { int32_t x, y, w, h; } prism_2d_rect_t;

typedef enum {
    PRISM_2D_RGB565 = 1,       /* low byte, high byte */
    PRISM_2D_RGB565A8 = 2,     /* low byte, high byte, straight alpha */
    PRISM_2D_BGRA8888 = 3      /* blue, green, red, straight alpha */
} prism_2d_format_t;

typedef struct {
    const uint8_t *pixels;
    size_t bytes, stride;
    uint32_t width, height;
    prism_2d_format_t format;
} prism_2d_bitmap_t;

typedef struct {
    uint8_t *pixels;
    size_t bytes, stride;
    uint32_t width, height;
} prism_2d_target_t; /* RGB565, rectangle-local coordinates. */

typedef struct {
    prism_2d_bitmap_t bitmap;
    int32_t x, y;
    uint8_t opacity;
    bool restore_background; /* alpha silhouette; ignore RGB, copy underlying background */
    uint32_t width, height; /* Both 0: native size; otherwise destination size. */
} prism_2d_layer_t;

/* List order is painter order; position is screen-relative. */
typedef struct {
    prism_2d_bitmap_t background;
    const prism_2d_layer_t *layers;
    size_t count;
} prism_2d_scene_t;

typedef struct {
    uint32_t width, height;
    size_t count;
    prism_2d_rect_t rects[PRISM_2D_MAX_DAMAGE];
} prism_2d_damage_t;

/* Stamp is a compact value-only snapshot, no retained pixel pointer.
 * asset must uniquely identify the layer/frame source in a scene; change
 * revision whenever source pixels, tint, mask semantics or dimensions change.
 * Opacity 0 means invisible. Array order must match the painter order. */
typedef struct {
    prism_2d_rect_t rect;
    uint32_t asset, revision;
    uint8_t opacity;
} prism_2d_stamp_t;

bool prism_2d_damage_init(prism_2d_damage_t *damage, uint32_t width, uint32_t height);
bool prism_2d_damage_add(prism_2d_damage_t *damage, prism_2d_rect_t rect);
bool prism_2d_damage_full(prism_2d_damage_t *damage);
/* Append old and new footprints of changed/inserted/removed/reordered layers.
 * background_changed forces a full update; first frame must set it true. */
bool prism_2d_damage_diff(prism_2d_damage_t *damage,
                          const prism_2d_stamp_t *before, size_t before_count,
                          const prism_2d_stamp_t *after, size_t after_count,
                          bool background_changed);

/* Compose a valid in-bounds screen rectangle into a rectangle-local target.
 * Target may be a reusable strip, not a full screen; all input and output
 * storage must be non-overlapping and stable for the duration of this call.
 * Replays the background + intersecting layers in painter order.
 * Validates all view dimensions/strides before writing any target pixels.
 * Caller may split large damage rectangles into smaller strips. */
bool prism_2d_compose(const prism_2d_scene_t *scene, prism_2d_rect_t rect,
                      const prism_2d_target_t *target);

#endif
