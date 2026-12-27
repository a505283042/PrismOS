/* SPDX-License-Identifier: MIT */
#include "prism_scene_board.h"
#include <string.h>
static uint8_t *take(prism_board_scene_t *s, uint32_t n)
{
    if (!n || n > PRISM_BOARD_SCENE_LIMIT - s->live) return NULL;
    uint8_t *p = s->io.alloc(s->io.ctx, n);
    if (p) { s->live += n; if (s->live > s->peak) s->peak = s->live; }
    return p;
}
static void drop(prism_board_scene_t *s, uint8_t **p, uint32_t n)
{
    if (*p) { s->io.release(s->io.ctx, *p); *p = NULL; s->live -= n; }
}
void prism_board_scene_drop(prism_board_scene_t *s)
{
    if (!s || !s->io.release) return;
    for (unsigned i=0;i<PRISM_SCENE_MAX_SPRITES;i++)
        drop(s,&s->cache[i].pixels,s->cache[i].bytes);
    drop(s,&s->background,PRISM_SCENE_BG_BYTES);
    for (unsigned i=0;i<2;i++) drop(s,&s->canvas[i],PRISM_SCENE_BG_BYTES);
    memset(s,0,sizeof(*s));
}
bool prism_board_scene_init(prism_board_scene_t *s, const prism_scene_manifest_t *m,
                            const prism_board_scene_io_t *io)
{
    uint32_t bound;
    if (!s || !m || !io || !io->alloc || !io->release || !io->read || !io->checkpoint ||
        !prism_scene_desktop_cache_for(m,PRISM_BOARD_SCENE_LIMIT-2u*PRISM_SCENE_BG_BYTES,&bound))
        return false;
    memset(s,0,sizeof(*s)); s->manifest=m; s->io=*io;
    s->background=take(s,PRISM_SCENE_BG_BYTES);
    for (unsigned i=0;i<2;i++) s->canvas[i]=take(s,PRISM_SCENE_BG_BYTES);
    if (!s->background || !s->canvas[0] || !s->canvas[1]) {
        prism_board_scene_drop(s); return false;
    }
    return true;
}
int prism_board_scene_render(prism_board_scene_t *s,unsigned bank,unsigned minute,
                             prism_scene_weather_t weather,bool playing,const uint32_t choices[2],
                             uint32_t elapsed)
{
    if (!s || !s->manifest || bank>1 || !s->canvas[bank]) return -1;
    const prism_scene_manifest_t *m=s->manifest;
    prism_scene_plan_t plan;
    if (!prism_scene_plan_selected(m,minute,weather,playing,choices,&plan)) return -1;
    const char *sky=prism_scene_background(m,plan.period,weather);
    if (!sky) return -1;
    bool change=!s->valid || s->period!=plan.period || s->mask!=plan.sprite_mask ||
        !s->sky || strcmp(s->sky,sky);
    if (!s->sky || strcmp(s->sky,sky)) {
        if (!s->io.read(s->io.ctx,sky,PRISM_SCENE_BG_BYTES,0,s->background,PRISM_SCENE_BG_BYTES)) return -1;
        s->sky=sky;
    }
    /* Drop inactive assets before allocating the new selection. */
    for (unsigned i=0;i<m->sprite_count;i++) {
        prism_board_scene_cache_t *c=&s->cache[i];
        if (!(plan.sprite_mask & (1u<<i))) {
            drop(s,&c->pixels,c->bytes); memset(c,0,sizeof(*c));
        } else if (m->sprites[i].lit && s->period!=plan.period) c->valid=false;
    }
    for (unsigned i=0;i<m->sprite_count;i++) {
        const prism_scene_sprite_t *a=&m->sprites[i];
        prism_board_scene_cache_t *c=&s->cache[i];
        prism_2d_stamp_t stamp={0};
        memset(&s->layers[i],0,sizeof(s->layers[i]));
        if (plan.sprite_mask & (1u<<i)) {
            if (!s->io.checkpoint(s->io.ctx)) return -1;
            prism_scene_pose_t pose;
            if (!prism_scene_layer_pose(a,elapsed,&pose)) return -1;
            uint32_t frame=prism_scene_frame_at(a,elapsed), bpp=a->lit?4u:3u;
            uint32_t packed=a->width*a->height*3u, bytes=a->width*a->height*bpp;
            if (!c->pixels) { c->pixels=take(s,bytes); c->bytes=bytes; }
            if (!c->pixels) return -1;
            if (!c->valid || c->frame!=frame) {
                if (!s->io.read(s->io.ctx,a->path,a->bytes,frame*packed,c->pixels,packed)) return -1;
                if (a->lit && (!prism_scene_expand_argb8888(c->pixels,packed,bytes) ||
                    !prism_scene_tint_argb8888(c->pixels,bytes,m->light_rgb[plan.period],m->light_strength[plan.period])))
                    return -1;
                c->valid=true; c->frame=frame;
                change=true;
            }
            s->layers[i]=(prism_2d_layer_t){
                .bitmap={c->pixels,bytes,a->width*bpp,a->width,a->height,
                    bpp==4?PRISM_2D_BGRA8888:PRISM_2D_RGB565A8},
                .x=pose.x,.y=pose.y,.opacity=pose.opacity,.restore_background=a->occluder!=0,
                .width=pose.width,.height=pose.height};
            stamp=(prism_2d_stamp_t){.rect={pose.x,pose.y,(int32_t)pose.width,(int32_t)pose.height},
                  .asset=i+1u,.revision=frame,.opacity=pose.opacity};
        }
        const prism_2d_stamp_t *old=&s->stamps[i];
        if (old->asset!=stamp.asset || old->revision!=stamp.revision || old->opacity!=stamp.opacity ||
            old->rect.x!=stamp.rect.x || old->rect.y!=stamp.rect.y ||
            old->rect.w!=stamp.rect.w || old->rect.h!=stamp.rect.h) change=true;
        s->stamps[i]=stamp;
    }
    if (!change) return 0;
    /* Compact active layers to avoid passing zero-sized inactive bitmaps. */
    unsigned count=0;
    for (unsigned i=0;i<m->sprite_count;i++)
        if (plan.sprite_mask & (1u<<i)) s->layers[count++]=s->layers[i];
    prism_2d_scene_t view={{s->background,PRISM_SCENE_BG_BYTES,920,460,460,PRISM_2D_RGB565},
                         s->layers,count};
    for (unsigned y=0;y<460;y+=8) {
        if (!s->io.checkpoint(s->io.ctx)) return -1;
        unsigned h=460-y<8?460-y:8;
        prism_2d_target_t target={s->canvas[bank]+y*920u,PRISM_SCENE_BG_BYTES-y*920u,920,460,h};
        if (!prism_2d_compose(&view,(prism_2d_rect_t){0,(int32_t)y,460,(int32_t)h},&target)) return -1;
    }
    s->period=plan.period; s->mask=plan.sprite_mask; s->valid=true;
    return 1;
}

int prism_board_scene_select(prism_board_scene_t *s,unsigned bank,unsigned minute,
                             prism_scene_weather_t weather,bool playing,
                             const uint32_t previous[2],const uint32_t requested[2],
                             uint32_t elapsed)
{
    if (!s || !s->valid || !previous || !requested || bank>1) return -1;
    /* Reject an invalid request before touching the previous cache/sky. */
    prism_scene_plan_t plan;
    if (!prism_scene_plan_selected(s->manifest,minute,weather,playing,previous,&plan))
        return -1;
    int rc=-1;
    if (prism_scene_plan_selected(s->manifest,minute,weather,playing,requested,&plan))
        rc=prism_board_scene_render(s,bank,minute,weather,playing,requested,elapsed);
    if (rc>=0) return rc;
    /* Rendering may have evicted the old slot or partially loaded/tinted
     * a frame. Rebuild from validated previous choices, without touching
     * the displayed canvas or retaining a second actor cache. */
    for (unsigned i=0;i<PRISM_SCENE_MAX_SPRITES;i++) {
        drop(s,&s->cache[i].pixels,s->cache[i].bytes);
        memset(&s->cache[i],0,sizeof(s->cache[i]));
    }
    s->valid=false; s->sky=NULL;
    memset(s->stamps,0,sizeof(s->stamps));
    rc=prism_board_scene_render(s,bank,minute,weather,playing,previous,elapsed);
    return rc==1?2:-1;
}
