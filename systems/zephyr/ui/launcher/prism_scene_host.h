/* SPDX-License-Identifier: MIT */
/* Host-only control surface for the exact S31 scene adapter. Not guest ABI. */
#ifndef PRISM_SCENE_HOST_H
#define PRISM_SCENE_HOST_H
#include <stdbool.h>
#include <stdint.h>
#include <stdatomic.h>
typedef struct {
    uint32_t ready, worker, phase, live, peak, frames, period;
    uint32_t counts[2], active[2], pending, rollback;
    uint32_t weather,particles,env_updates,env_skips;
    uint32_t action[2],action_starts[2],action_fallbacks;
    uint32_t motion_active,motion_ms,motion_sprite;
    int32_t person_dx,person_angle;
} prism_scene_host_stats_t;
bool prism_scene_host_minute(int minute);
bool prism_scene_host_playing(int playing);
bool prism_scene_host_weather(int weather);
bool prism_scene_host_weather_info(int weather,int temperature,int configured);
bool prism_scene_host_actor(unsigned slot,unsigned variant);
void prism_scene_host_stats(prism_scene_host_stats_t *out);
void prism_scene_host_shutdown(void);
/* Implemented by the desktop port. Delay is interruptible and outside FS lock. */
bool prism_scene_host_read_delay(const atomic_bool *cancel);
#endif
