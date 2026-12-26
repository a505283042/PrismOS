/* SPDX-License-Identifier: MIT */
#ifndef PRISM_SCENE_VIEW_H
#define PRISM_SCENE_VIEW_H
#include "prism_scene_resource.h"
#include <lvgl.h>
#include <stdatomic.h>

#define PRISM_RESOURCE_PATH_MAX 160u
typedef struct {
    uint8_t *pixels;
    size_t capacity;
    lv_image_dsc_t dsc;
} prism_bitmap_t;
typedef struct {
    lv_obj_t *obj;
    prism_bitmap_t buffers[2];
    unsigned front;
    bool loaded,night;
} prism_layer_view_t;
typedef struct {
    const prism_layout_t *layout;
    const char *root_dir; /* trusted theme root, lifetime >= view */
    lv_obj_t *root;
    prism_layer_view_t layers[PRISM_LAYER_MAX];
    uint32_t bytes;
} prism_scene_view_t;

bool prism_scene_read(const char *root,prism_scene_t *scene,prism_layout_t *layout);
bool prism_scene_read_cancel(const char *root,prism_scene_t *scene,prism_layout_t *layout,const atomic_bool *cancel);
bool prism_scene_path(char *out,size_t size,const char *root,const char *relative);
/* Exclusive-owner lifetime counters; detached worker owns them until joined.
 * Payload capacity includes ASTI headers;
 * these are not full-system heap or LVGL cache measurements. */
typedef struct { uint32_t live,peak,allocs,frees; } prism_bitmap_stats_t;
prism_bitmap_stats_t prism_bitmap_stats(void);
bool prism_bitmap_reserve(prism_bitmap_t *b,size_t cap,uint32_t *bytes);
void prism_bitmap_drop(prism_bitmap_t *b,uint32_t *bytes);
bool prism_bitmap_finish(prism_bitmap_t *b,size_t size,uint16_t w,uint16_t h,uint8_t cf);
bool prism_bitmap_load(prism_bitmap_t *b,const char *path,uint16_t w,uint16_t h,uint8_t cf);
bool prism_bitmap_load_cancel(prism_bitmap_t *b,const char *path,uint16_t w,uint16_t h,uint8_t cf,const atomic_bool *cancel);
/* Worker only on a fresh detached view. Call create/apply after joining.
 * No LVGL access or cache entries until the UI owner publishes the view. */
bool prism_scene_view_prepare(prism_scene_view_t *v,const prism_layout_t *layout,const char *root,bool night,const atomic_bool *cancel);
bool prism_scene_view_create(prism_scene_view_t *v,lv_obj_t *parent,const prism_layout_t *layout,const char *root);
bool prism_scene_view_apply(prism_scene_view_t *v,bool night);
lv_obj_t *prism_scene_view_actor(const prism_scene_view_t *v,unsigned slot);
/* Call after the UI owner has removed the view's entire LVGL object tree. */
void prism_scene_view_release(prism_scene_view_t *v);
#endif
