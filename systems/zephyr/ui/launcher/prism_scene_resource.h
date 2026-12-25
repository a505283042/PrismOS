/* SPDX-License-Identifier: MIT */
#ifndef PRISM_SCENE_RESOURCE_H
#define PRISM_SCENE_RESOURCE_H
#include "prism_actor_runtime.h"

/* PRSC/1: bounded scene composition, independent of LVGL and filesystem. */
#define PRISM_LAYER_MAX 8u
#define PRISM_LAYER_PATH 48u
#define PRISM_LAYOUT_HEADER 16u
#define PRISM_LAYOUT_RECORD 112u
#define PRISM_LAYOUT_MAX (PRISM_LAYOUT_HEADER+PRISM_LAYOUT_RECORD*PRISM_LAYER_MAX)
#define PRISM_LAYER_PIXEL_BUDGET (768u*1024u)
#define PRISM_LAYOUT_DAY 1u
#define PRISM_LAYOUT_NIGHT 2u
#define PRISM_LAYOUT_BOTH 3u
#define PRISM_LAYER_NO_SLOT 255u
typedef enum {
    PR_LAYER_BACKGROUND=1, PR_LAYER_ACTOR=2, PR_LAYER_IMAGE=3, PR_LAYER_SHADOW=4
} prism_layer_kind_t;
typedef struct {
    uint8_t kind,slot,mask,opacity;
    int16_t x,y;
    uint16_t w,h;
    uint32_t color;
    char day[PRISM_LAYER_PATH],night[PRISM_LAYER_PATH];
} prism_layer_t;
typedef struct {
    uint8_t count,actor_index[PRISM_ACTORS];
    uint32_t overlay_bytes;
    prism_layer_t layers[PRISM_LAYER_MAX];
} prism_layout_t;

/* Invalid data never modifies out. Record order is back to front. */
bool prism_layout_parse(prism_layout_t *out,const uint8_t *data,size_t size);
void prism_layout_default(prism_layout_t *out,const prism_scene_t *scene);
bool prism_layer_visible(const prism_layer_t *layer,bool night);
const char *prism_layer_asset(const prism_layer_t *layer,bool night);
const prism_layer_t *prism_layout_actor(const prism_layout_t *layout,unsigned slot);
#endif
