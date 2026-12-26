/* SPDX-License-Identifier: MIT */
#ifndef PRISM_ANIM_GOVERNOR_H
#define PRISM_ANIM_GOVERNOR_H
#include <stdbool.h>
#include <stdint.h>
/* Portable UI-owner policy: no LVGL, I/O, allocation, RTOS or audio dependency.
 * Input severity is mapped by the caller. Keep logical clip time independent
 * of presentation cadence; the caller pauses clip clocks at HOLD. */
enum { PR_ANIM_NORMAL, PR_ANIM_PROTECT, PR_ANIM_WARNING, PR_ANIM_CRITICAL };
enum { PR_ANIM_PROTECT_FPS_MAX=6, PR_ANIM_RECOVERY_MS=250 };
typedef struct {
    bool active, recovering;
    unsigned mode, candidate;
    uint64_t last_ms, candidate_ms, protect_ms, hold_ms;
    uint32_t changes;
} prism_anim_governor_t;
typedef struct {
    bool requested, presented;
    uint64_t request_ms, present_ms;
} prism_anim_pacer_t;
static inline unsigned prism_anim_mode(unsigned mode){
    return mode<=PR_ANIM_CRITICAL?mode:PR_ANIM_CRITICAL;
}
static inline bool prism_anim_hold(unsigned mode){return mode>=PR_ANIM_WARNING;}
static inline unsigned prism_anim_target_fps(unsigned mode,unsigned authored){
    if(prism_anim_hold(mode)||!authored)return 0;
    if(mode==PR_ANIM_NORMAL)return authored;
    unsigned half=(authored+1)/2;
    return half>PR_ANIM_PROTECT_FPS_MAX?PR_ANIM_PROTECT_FPS_MAX:half;
}
static inline void prism_anim_account(prism_anim_governor_t *g,uint64_t now){
    if(g->active&&now>=g->last_ms){
        uint64_t elapsed=now-g->last_ms;
        if(prism_anim_hold(g->mode))g->hold_ms+=elapsed;
        else if(g->mode==PR_ANIM_PROTECT)g->protect_ms+=elapsed;
    }
    g->last_ms=now;
}
static inline void prism_anim_begin(prism_anim_governor_t *g,unsigned mode,uint64_t now){
    g->active=true;g->recovering=false;g->mode=prism_anim_mode(mode);
    g->last_ms=now;
    if(g->mode!=PR_ANIM_NORMAL)g->changes++;
}
static inline void prism_anim_end(prism_anim_governor_t *g,uint64_t now){
    prism_anim_account(g,now);g->active=false;g->recovering=false;g->mode=PR_ANIM_NORMAL;
}
/* Return true on a real policy transition. Worsening is immediate. Recovery
 * requires the same lower-pressure mode continuously for 250 ms. */
static inline bool prism_anim_update(prism_anim_governor_t *g,unsigned requested,uint64_t now){
    requested=prism_anim_mode(requested);
    if(!g->active){prism_anim_begin(g,requested,now);return requested!=PR_ANIM_NORMAL;}
    prism_anim_account(g,now);
    if(requested==g->mode){g->recovering=false;return false;}
    if(requested<g->mode){
        if(!g->recovering||g->candidate!=requested||now<g->candidate_ms){
            g->recovering=true;g->candidate=requested;g->candidate_ms=now;return false;
        }
        if(now-g->candidate_ms<PR_ANIM_RECOVERY_MS)return false;
    }
    g->mode=requested;g->recovering=false;g->changes++;return true;
}
static inline bool prism_anim_elapsed(bool valid,uint64_t previous,uint64_t now,unsigned fps){
    return fps&&(!valid||(now>=previous&&now-previous>=(1000u+fps-1u)/fps));
}
/* Normal preserves native look-ahead. Protect gates BOTH reading and
 * presentation and never accumulates missed-frame credits. */
static inline bool prism_anim_can_request(const prism_anim_pacer_t *p,unsigned mode,unsigned authored,uint64_t now){
    if(mode==PR_ANIM_NORMAL)return true;
    unsigned fps=prism_anim_target_fps(mode,authored);
    return prism_anim_elapsed(p->requested,p->request_ms,now,fps)&&
           prism_anim_elapsed(p->presented,p->present_ms,now,fps);
}
static inline bool prism_anim_can_present(const prism_anim_pacer_t *p,unsigned mode,unsigned authored,uint64_t now){
    if(mode==PR_ANIM_NORMAL)return true;
    return prism_anim_elapsed(p->presented,p->present_ms,now,prism_anim_target_fps(mode,authored));
}
static inline void prism_anim_requested(prism_anim_pacer_t *p,uint64_t now){p->requested=true;p->request_ms=now;}
static inline void prism_anim_presented(prism_anim_pacer_t *p,uint64_t now){p->presented=true;p->present_ms=now;}
#endif
