/* SPDX-License-Identifier: MIT */
#ifndef PRISM_SCENE_PAGE_CACHE_H
#define PRISM_SCENE_PAGE_CACHE_H
#include "prism_asset_codec.h"
#include "prism_theme_scene.h"
#include <stdio.h>
#define SCENE_PAGE_CACHE_SLOTS 64u
#define SCENE_PAGE_CACHE_MAX_SLOTS 112u
#define SCENE_PAGE_CACHE_BYTES (SCENE_PAGE_CACHE_SLOTS*PZC_PAGE)
typedef struct {
    char path[PRISM_SCENE_PATH_BYTES];
    uint32_t total,physical,page,stamp;
    pzc_entry_t entry;
} prism_scene_page_key_t;
/* Callers exclusively own the cache and store only CRC-verified pages.
 * Cache is scoped to one mounted scene (immutable asset files). */
static inline bool prism_scene_page_get_slots(uint8_t *cache,prism_scene_page_key_t *keys,unsigned slots,uint32_t *stamp,
    const char *path,const pzc_meta_t *m,uint32_t page,const pzc_entry_t *entry,uint8_t *out)
{
    if(!cache||!slots||slots>SCENE_PAGE_CACHE_MAX_SLOTS)return false;
    for(unsigned i=0;i<slots;i++){
        prism_scene_page_key_t *k=&keys[i];
        if(k->total!=m->raw||k->physical!=m->physical||strcmp(k->path,path))continue;
        bool alias=entry&&entry->mode!=5&&k->entry.mode!=5&&
            k->entry.offset==entry->offset&&k->entry.raw==entry->raw&&
            k->entry.stored==entry->stored&&k->entry.crc==entry->crc&&k->entry.mode==entry->mode;
        if(k->page!=page&&!alias)continue;
        memcpy(out,cache+i*PZC_PAGE,k->entry.raw);
        k->stamp=++*stamp;return true;
    }
    return false;
}
static inline void prism_scene_page_put_slots(uint8_t *cache,prism_scene_page_key_t *keys,unsigned slots,uint32_t *stamp,
    const char *path,const pzc_meta_t *m,uint32_t page,const pzc_entry_t *entry,const uint8_t *src)
{
    if(!cache||!slots||slots>SCENE_PAGE_CACHE_MAX_SLOTS||!entry->raw||entry->raw>PZC_PAGE)return;
    unsigned victim=0;
    for(unsigned i=0;i<slots;i++){
        if(!keys[i].total){victim=i;break;}
        if(*stamp-keys[i].stamp>*stamp-keys[victim].stamp)victim=i;
    }
    prism_scene_page_key_t *k=&keys[victim];
    memcpy(cache+victim*PZC_PAGE,src,entry->raw);
    *k=(prism_scene_page_key_t){.total=m->raw,.physical=m->physical,.page=page,
        .stamp=++*stamp,.entry=*entry};
    snprintf(k->path,sizeof(k->path),"%s",path);
}
static inline bool prism_scene_page_get(uint8_t *cache,prism_scene_page_key_t *keys,uint32_t *stamp,
    const char *path,const pzc_meta_t *m,uint32_t page,const pzc_entry_t *entry,uint8_t *out)
{return prism_scene_page_get_slots(cache,keys,SCENE_PAGE_CACHE_SLOTS,stamp,path,m,page,entry,out);}
static inline void prism_scene_page_put(uint8_t *cache,prism_scene_page_key_t *keys,uint32_t *stamp,
    const char *path,const pzc_meta_t *m,uint32_t page,const pzc_entry_t *entry,const uint8_t *src)
{prism_scene_page_put_slots(cache,keys,SCENE_PAGE_CACHE_SLOTS,stamp,path,m,page,entry,src);}
#endif
