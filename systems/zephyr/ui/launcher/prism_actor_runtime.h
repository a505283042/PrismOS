/* SPDX-License-Identifier: MIT */
#ifndef PRISM_ACTOR_RUNTIME_H
#define PRISM_ACTOR_RUNTIME_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define PRISM_ACTORS 2
#define PRISM_STATES 5
#define PRISM_SCENE_SIZE 128
#define PRISM_SCREEN 460
#define PRISM_MAX_ACTOR_BYTES (256u * 256u * 3u)
typedef enum { PR_IDLE, PR_MUSIC, PR_SLEEP, PR_TAP, PR_ACTION } prism_state_t;
typedef struct { uint16_t w,h,count; int16_t ax,ay; } prism_clip_t;
typedef struct { int16_t x,y; uint8_t fps; prism_clip_t clips[PRISM_STATES]; } prism_actor_def_t;
typedef struct { prism_actor_def_t actors[PRISM_ACTORS]; } prism_scene_t;
typedef struct { const prism_actor_def_t *def; prism_state_t state; uint16_t frame; uint64_t epoch,pause_at,tap_until; bool paused; } prism_actor_t;
bool prism_scene_parse(prism_scene_t *out,const uint8_t *data,size_t n);
void prism_actor_init(prism_actor_t *a,const prism_actor_def_t *d,uint64_t now);
bool prism_actor_select(prism_actor_t *a,prism_state_t s,uint64_t now);
/* Semantic policy independent of LVGL and media service. */
void prism_actor_interact(prism_actor_t *a,uint64_t now);
void prism_actor_environment(prism_actor_t *a,bool playing,bool night,uint64_t now);
bool prism_actor_tick(prism_actor_t *a,uint64_t now);
void prism_actor_pause(prism_actor_t *a,uint64_t now);
void prism_actor_resume(prism_actor_t *a,uint64_t now);
uint32_t prism_actor_max_bytes(const prism_actor_def_t *d);
#endif
