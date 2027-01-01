/* SPDX-License-Identifier: MIT */
#ifndef PRISM_SCENE_PERF_H
#define PRISM_SCENE_PERF_H
#include <stdint.h>
#include <stdbool.h>
/* Wrap-safe deadlines; drop missed ticks instead of queuing old frames. */
static inline bool prism_scene_due(uint32_t now,uint32_t deadline)
{ return (int32_t)(now-deadline)>=0; }
static inline uint32_t prism_scene_next_due(uint32_t now,uint32_t deadline,unsigned interval)
{ return deadline+((now-deadline)/interval+1u)*interval; }
/* UI-owned one-entry mailbox per actor. An overdue deadline replaces
 * older work; frames never queue indefinitely. Capture the latest due
 * slot (or the next slot inside the lead window), not arbitrary UI time. */
typedef struct {uint32_t due, sample; bool pending;} prism_scene_slot_t;
static inline bool prism_scene_slot_offer(prism_scene_slot_t *s,uint32_t now,unsigned interval,unsigned lead)
{
    if(!interval||!prism_scene_due(now+lead,s->due))return false;
    uint32_t sample=s->due;
    if(prism_scene_due(now,sample))sample+=((now-sample)/interval)*interval;
    bool changed=!s->pending||sample!=s->sample;
    s->sample=sample;s->pending=true;return changed;
}
static inline uint32_t prism_scene_slot_take(prism_scene_slot_t *s,unsigned interval)
{
    uint32_t t=s->sample;s->due=t+interval;s->pending=false;return t;
}
static inline unsigned prism_scene_slot_mask(const prism_scene_slot_t s[2])
{return (s[0].pending?1u:0u)|(s[1].pending?2u:0u);}
/* Merge only when the bounding box is not substantially larger than
 * the two source rectangles. Inclusive coordinates, bounded 460x460. */
typedef struct { int32_t x1,y1,x2,y2; } prism_scene_damage_t;
static inline uint32_t prism_scene_damage_area(prism_scene_damage_t a)
{ return (uint32_t)(a.x2-a.x1+1)*(uint32_t)(a.y2-a.y1+1); }
static inline bool prism_scene_damage_merge(prism_scene_damage_t *a,prism_scene_damage_t b)
{
    if(a->x1>b.x2+4||b.x1>a->x2+4||a->y1>b.y2+4||b.y1>a->y2+4)return false;
    prism_scene_damage_t u={a->x1<b.x1?a->x1:b.x1,a->y1<b.y1?a->y1:b.y1,
        a->x2>b.x2?a->x2:b.x2,a->y2>b.y2?a->y2:b.y2};
    if(prism_scene_damage_area(u)>prism_scene_damage_area(*a)+prism_scene_damage_area(b)+64u)return false;
    *a=u;return true;
}
/* Inclusive union, used to intentionally cap invalidations before LVGL
 * overflows its invalidation list and refreshes the whole display. */
static inline prism_scene_damage_t prism_scene_damage_union(prism_scene_damage_t a,prism_scene_damage_t b)
{
    return (prism_scene_damage_t){a.x1<b.x1?a.x1:b.x1,a.y1<b.y1?a.y1:b.y1,
        a.x2>b.x2?a.x2:b.x2,a.y2>b.y2?a.y2:b.y2};
}
static inline unsigned prism_scene_damage_compact(prism_scene_damage_t *a,unsigned n,unsigned limit)
{
    if(!limit)return n;
    while(n>limit){
        unsigned x=0,y=1;int32_t best=INT32_MAX;
        for(unsigned i=0;i<n;i++)for(unsigned j=i+1;j<n;j++){
            int32_t extra=(int32_t)prism_scene_damage_area(prism_scene_damage_union(a[i],a[j]))-
                (int32_t)prism_scene_damage_area(a[i])-(int32_t)prism_scene_damage_area(a[j]);
            if(extra<best){best=extra;x=i;y=j;}
        }
        a[x]=prism_scene_damage_union(a[x],a[y]);a[y]=a[--n];
    }
    return n;
}
#endif
