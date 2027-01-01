/* SPDX-License-Identifier: MIT */
/* Bounded demand-filled cache for immutable PZC resource files. No SD access
 * here: callers publish entries only after a complete, QoS-gated read. */
#ifndef PRISM_SCENE_STREAM_CACHE_H
#define PRISM_SCENE_STREAM_CACHE_H
#include "prism_asset_codec.h"
#define PRISM_STREAM_BLOCK 8192u
#define PRISM_STREAM_BLOCKS 96u
#define PRISM_STREAM_INDEX_SLOTS 4u
#define PRISM_STREAM_INDEX_ENTRIES 1365u
#define PRISM_STREAM_INDEX_BYTES (PRISM_STREAM_INDEX_ENTRIES*PZC_ENTRY)
#define PRISM_STREAM_DATA_BYTES (PRISM_STREAM_BLOCK*PRISM_STREAM_BLOCKS)
#define PRISM_STREAM_CACHE_BYTES (PRISM_STREAM_DATA_BYTES+PRISM_STREAM_INDEX_SLOTS*PRISM_STREAM_INDEX_BYTES)
typedef struct {uint32_t file,offset,bytes,stamp;} prism_stream_key_t;
static inline unsigned prism_stream_find(prism_stream_key_t *keys,unsigned count,uint32_t *stamp,
    uint32_t file,uint32_t offset,uint32_t bytes)
{
    for(unsigned k=0;k<count;k++){
        prism_stream_key_t *p=&keys[k];
        if(p->file==file&&p->bytes&&offset>=p->offset&&
           offset-p->offset<=p->bytes&&bytes<=p->bytes-(offset-p->offset)){
            p->stamp=++*stamp;return k;
        }
    }
    return count;
}
static inline unsigned prism_stream_victim(prism_stream_key_t *keys,unsigned count,uint32_t stamp)
{
    unsigned k=0;
    for(unsigned i=0;i<count;i++){
        if(!keys[i].bytes)return i;
        if(stamp-keys[i].stamp>stamp-keys[k].stamp)k=i;
    }
    return k;
}
static inline void prism_stream_commit(prism_stream_key_t *k,uint32_t *stamp,uint32_t file,uint32_t offset,uint32_t bytes)
{ *k=(prism_stream_key_t){file,offset,bytes,++*stamp}; }
#endif
