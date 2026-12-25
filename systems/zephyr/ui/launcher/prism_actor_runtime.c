/* SPDX-License-Identifier: MIT */
#include "prism_actor_runtime.h"
#include <string.h>
static uint16_t u16(const uint8_t *p){return (uint16_t)(p[0]|((uint16_t)p[1]<<8));}
static int16_t i16(const uint8_t *p){uint16_t v=u16(p);return (int16_t)(v<=32767?v:(int32_t)v-65536);}
bool prism_scene_parse(prism_scene_t *out,const uint8_t *p,size_t n){
    if(!out||!p||n!=PRISM_SCENE_SIZE||memcmp(p,"PRAC",4)||u16(p+4)!=1||u16(p+6)!=460||u16(p+8)!=460||p[10]!=2||p[11]!=5)return false;
    prism_scene_t s={0};
    for(unsigned k=0;k<PRISM_ACTORS;k++){
        const uint8_t *q=p+12+k*58;
        prism_actor_def_t *a=&s.actors[k];a->x=i16(q);a->y=i16(q+2);a->fps=q[4];
        if(a->x<0||a->x>460||a->y<0||a->y>460||!a->fps||a->fps>20||q[5]||q[6]||q[7])return false;
        for(unsigned j=0;j<PRISM_STATES;j++){
            const uint8_t *v=q+8+j*10;prism_clip_t *c=&a->clips[j];
            c->w=u16(v);c->h=u16(v+2);c->count=u16(v+4);c->ax=i16(v+6);c->ay=i16(v+8);
            if(!c->w||!c->h||c->w>256||c->h>256||!c->count||c->count>256||c->ax < -460||c->ax>460||c->ay < -460||c->ay>460)return false;
        }
    }
    *out=s;return true;
}
void prism_actor_init(prism_actor_t *a,const prism_actor_def_t *d,uint64_t now){*a=(prism_actor_t){.def=d,.epoch=now};}
bool prism_actor_select(prism_actor_t *a,prism_state_t s,uint64_t now){
    if((unsigned)s>=PRISM_STATES||s==a->state)return false;
    a->state=s;a->frame=0;a->epoch=now;if(a->paused)a->pause_at=now;return true;
}
void prism_actor_interact(prism_actor_t *a,uint64_t now){
    a->state=PR_TAP;a->frame=0;a->epoch=now;
    if(a->paused)a->pause_at=now;
    const uint64_t ms=((uint64_t)a->def->clips[PR_TAP].count*1000+a->def->fps-1)/a->def->fps;
    a->tap_until=now+ms;
}
void prism_actor_environment(prism_actor_t *a,bool playing,bool night,uint64_t now){
    if(a->paused)return;
    if(a->tap_until&&now<a->tap_until)return;
    a->tap_until=0;
    prism_actor_select(a,playing?PR_MUSIC:night?PR_SLEEP:PR_IDLE,now);
}
bool prism_actor_tick(prism_actor_t *a,uint64_t now){
    if(a->paused||now<a->epoch)return false;
    uint64_t ms=now-a->epoch,n=a->def->clips[a->state].count,fps=a->def->fps;
    uint16_t f=(uint16_t)((((ms/1000)%n)*fps+(ms%1000)*fps/1000)%n);
    if(f==a->frame)return false;
    a->frame=f;return true;
}
void prism_actor_pause(prism_actor_t *a,uint64_t now){if(!a->paused){prism_actor_tick(a,now);a->pause_at=now;a->paused=true;}}
void prism_actor_resume(prism_actor_t *a,uint64_t now){if(a->paused&&now>=a->pause_at){uint64_t delta=now-a->pause_at;a->epoch+=delta;if(a->tap_until)a->tap_until+=delta;a->paused=false;}}
uint32_t prism_actor_max_bytes(const prism_actor_def_t *d){
    uint32_t max=0;
    for(unsigned i=0;i<PRISM_STATES;i++){uint32_t n=(uint32_t)d->clips[i].w*d->clips[i].h*3;if(n>max)max=n;}
    return max;
}
