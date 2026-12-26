/* SPDX-License-Identifier: MIT */
#ifndef PRISM_ANIMATION_PACK_H
#define PRISM_ANIMATION_PACK_H
#include "prism_actor_runtime.h"
#include <string.h>

/* PRAP/1: 16-byte header + five 8-byte clip descriptors, then canonical
 * ASTI blobs in state/frame order. Fixed-size frames per clip need no
 * per-frame index allocation. All integers little endian. */
#define PRISM_PACK_HEADER 56u
#define PRISM_PACK_ASTI_HEADER 16u
typedef struct {
    uint32_t base[PRISM_STATES],stride[PRISM_STATES];
    uint16_t count[PRISM_STATES];
    uint32_t size;
} prism_pack_index_t;
static inline uint16_t prism_pack_u16(const uint8_t *p){
    return (uint16_t)(p[0]|((uint16_t)p[1]<<8));
}
static inline uint32_t prism_pack_u32(const uint8_t *p){
    return (uint32_t)prism_pack_u16(p)|((uint32_t)prism_pack_u16(p+2)<<16);
}
static inline bool prism_pack_parse(prism_pack_index_t *out,const uint8_t *p,size_t n,
                                    uint64_t file_size,const prism_actor_def_t *a,unsigned slot){
    if(!out||!p||!a||slot>=PRISM_ACTORS||n!=PRISM_PACK_HEADER||
       memcmp(p,"PRAP",4)||prism_pack_u16(p+4)!=1||
       prism_pack_u16(p+6)!=PRISM_PACK_HEADER||p[8]!=PRISM_STATES||p[9]!=slot||
       prism_pack_u16(p+10)||prism_pack_u32(p+12)!=file_size)return false;
    prism_pack_index_t v={0};uint64_t pos=PRISM_PACK_HEADER;
    for(unsigned s=0;s<PRISM_STATES;s++){
        const uint8_t *q=p+16+s*8;const prism_clip_t *c=&a->clips[s];
        if(!c->w||!c->h||c->w>256||c->h>256||!c->count||c->count>256||
           prism_pack_u16(q)!=c->w||prism_pack_u16(q+2)!=c->h||
           prism_pack_u16(q+4)!=c->count||prism_pack_u16(q+6))return false;
        v.base[s]=(uint32_t)pos;v.stride[s]=PRISM_PACK_ASTI_HEADER+(uint32_t)c->w*c->h*3u;
        v.count[s]=c->count;pos+=(uint64_t)v.stride[s]*c->count;
        if(pos>file_size||pos>INT32_MAX)return false;
    }
    if(pos!=file_size)return false;
    v.size=(uint32_t)pos;*out=v;return true;
}
static inline bool prism_pack_frame(const prism_pack_index_t *v,unsigned state,unsigned frame,
                                    uint32_t *offset,uint32_t *size){
    if(!v||!offset||!size||state>=PRISM_STATES||frame>=v->count[state])return false;
    uint64_t p=(uint64_t)v->base[state]+(uint64_t)v->stride[state]*frame;
    if(p<PRISM_PACK_HEADER||!v->stride[state]||p+v->stride[state]>v->size)return false;
    *offset=(uint32_t)p;*size=v->stride[state];return true;
}
#endif
