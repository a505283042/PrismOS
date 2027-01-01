/* SPDX-License-Identifier: MIT */
#include "prism_scene_board.h"
#include <string.h>
#include <stdio.h>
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
    for (unsigned k=0;k<3;k++) for(unsigned b=0;b<2;b++)
        drop(s,&s->surfaces[k][b].pixels,s->surfaces[k][b].capacity);
    drop(s,&s->scratch,PRISM_BOARD_LAYER_SCRATCH);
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
bool prism_board_scene_init_layered(prism_board_scene_t *s,const prism_scene_manifest_t *m,
                                    const prism_board_scene_io_t *io)
{
    if (!s || !m || !io || !io->alloc || !io->release || !io->read || !io->checkpoint ||
        m->sprite_count!=6 || m->period_count!=2) return false;
    memset(s,0,sizeof(*s));s->manifest=m;s->io=*io;s->layered=true;s->actor_mask=3;
    s->scratch=take(s,PRISM_BOARD_LAYER_SCRATCH);
    return s->scratch!=NULL;
}
static bool surface_match(const prism_board_surface_t *b,const char *path,uint32_t frame,
                          uint32_t total,uint32_t x,uint32_t y,uint32_t w,uint32_t h)
{
    return b->valid && b->frame==frame && b->total==total && b->x==x && b->y==y &&
        b->w==w && b->h==h && !strcmp(b->path,path);
}
/* PAL disk frames interleave RGB565+A8. LVGL RGB565A8 uses a color plane
 * followed by an alpha plane (same layout as the original Fairy runtime).
 * Convert in bounded chunks, never allocate a whole packed frame transient. */
static bool surface_load(prism_board_scene_t *s,prism_board_surface_t *b,
                         const char *path,uint32_t total,uint32_t frame,uint32_t frames,
                         uint32_t x,uint32_t y,uint32_t w,uint32_t h,bool alpha)
{
    uint32_t pixels=w*h, bytes=pixels*(alpha?3u:2u);
    if (!bytes || frame>=frames || total!=(uint64_t)bytes*frames) return false;
    /* A cancelled prefetch keeps only its validated, fully converted prefix.
     * Never resume a different frame/clip, or publish a partially filled bank. */
    bool resume=alpha&&!b->valid&&b->pixels&&b->capacity==bytes&&b->converted&&
        b->converted<pixels&&b->frame==frame&&b->frames==frames&&b->total==total&&
        b->x==x&&b->y==y&&b->w==w&&b->h==h&&!strcmp(b->path,path);
    b->valid=false;
    if (b->capacity!=bytes) {
        drop(s,&b->pixels,b->capacity);b->capacity=0;b->converted=0;
        b->pixels=take(s,bytes);if(!b->pixels)return false;b->capacity=bytes;
    }
    if(!resume)b->converted=0;
    else {s->resumed_frames++;s->resumed_pixels+=b->converted;}
    b->bytes=bytes;b->frame=frame;b->frames=frames;b->total=total;
    b->x=x;b->y=y;b->w=w;b->h=h;
    snprintf(b->path,sizeof(b->path),"%s",path);
    if (!alpha) {
        if (!s->io.read(s->io.ctx,path,total,0,b->pixels,bytes)) return false;
    } else {
        for (uint32_t at=b->converted;at<pixels;) {
            if (!s->io.checkpoint(s->io.ctx)) return false;
            uint32_t n=pixels-at;
            if(n>PRISM_BOARD_LAYER_SCRATCH/3)n=PRISM_BOARD_LAYER_SCRATCH/3;
            if(!s->io.read(s->io.ctx,path,total,frame*bytes+at*3u,s->scratch,n*3u)) return false;
            /* Sequential destination pointers: byte-exact, alignment independent. */
            const uint8_t *src=s->scratch;uint8_t *rgb=b->pixels+at*2u,*a=b->pixels+pixels*2u+at;
            for(uint32_t i=0;i<n;i++,src+=3,rgb+=2) {
                rgb[0]=src[0];rgb[1]=src[1];*a++=src[2];
            }
            at+=n;b->converted=at;s->converted_pixels+=n;
        }
    }
    b->valid=true;
    return true;
}

static bool surface_stage(prism_board_scene_t *s,unsigned k,uint8_t *candidate,
                          const char *path,uint32_t total,uint32_t frame,uint32_t frames,
                          uint32_t x,uint32_t y,uint32_t w,uint32_t h)
{
    unsigned front=s->shown[k],back=front^1u;
    prism_board_surface_t *a=&s->surfaces[k][front], *b=&s->surfaces[k][back];
    if(surface_match(a,path,frame,total,x,y,w,h)) {*candidate=(uint8_t)front;return true;}
    if(surface_match(b,path,frame,total,x,y,w,h)){
        s->prefetch_hits++;
        if(k&&(s->prefetch_ready&(1u<<k)))s->prefetch_slot_hits[k-1]++;
    }else if(!surface_load(s,b,path,total,frame,frames,x,y,w,h,k!=0)){
        s->prefetch_ready&=~(1u<<k);return false;
    }
    s->prefetch_ready&=~(1u<<k);
    *candidate=(uint8_t)back;return true;
}
static int render_layered(prism_board_scene_t *s,unsigned minute,prism_scene_weather_t weather,
                          bool playing,const uint32_t choices[2],uint32_t elapsed)
{
    prism_scene_plan_t plan;const prism_scene_manifest_t *m=s->manifest;
    if(!prism_scene_plan_selected(m,minute,weather,playing,choices,&plan))return -1;
    const char *sky=prism_scene_background(m,plan.period,weather);
    uint8_t next[3];memcpy(next,s->shown,sizeof(next));
    if(!sky || !surface_stage(s,0,&next[0],sky,PRISM_SCENE_BG_BYTES,0,1,0,0,460,460))return -1;
    for(unsigned k=0;k<2;k++) {
        unsigned begin=k*3,i=begin;
        while(i<begin+3 && !(plan.sprite_mask&(1u<<i)))i++;
        if(i==begin+3)return -1;
        const prism_scene_sprite_t *a=&m->sprites[i];uint32_t t=elapsed;
        if(s->action_id[k]){a=&s->action_sprite[k];t=s->action_elapsed[k];}
        if(a->lit || a->occluder || a->motion!=PRISM_MOTION_STILL)return -1;
        if(s->timed_mask&(1u<<k)){
            if(!s->action_id[k])t=s->frame_elapsed[k];
            else {
                int32_t offset=(int32_t)(s->frame_elapsed[k]-elapsed);
                if(offset<0){uint32_t d=0u-(uint32_t)offset;t=t>d?t-d:0;}
                else t+=(uint32_t)offset;
            }
        }
        uint32_t frame=prism_scene_frame_at(a,t);
        prism_board_surface_t *front=&s->surfaces[k+1][s->shown[k+1]];
        /* Under pressure stagger same-clip reads; state/actor changes still
         * publish promptly and atomically. No missed-frame queue. */
        if(!(s->actor_mask&(1u<<k)) && front->valid && !strcmp(front->path,a->path))frame=front->frame;
        if(!surface_stage(s,k+1,&next[k+1],a->path,a->bytes,frame,a->frames,
                          a->x,a->y,a->width,a->height))return -1;
    }
    bool change=!s->valid || s->period!=plan.period || memcmp(next,s->shown,sizeof(next));
    s->published_mask=0;
    for(unsigned k=0;k<3;k++)if(next[k]!=s->shown[k]||!s->valid){
        s->published_mask|=1u<<k;
        if(k)s->prefetch_attempted&=~(1u<<k);
    }
    memcpy(s->shown,next,sizeof(next));s->period=plan.period;s->mask=plan.sprite_mask;
    s->sky=sky;s->valid=true;return change?1:0;
}
int prism_board_scene_prefetch_one(prism_board_scene_t *s,unsigned preferred)
{
    if(!s || !s->layered || !s->valid)return 0;
    for(unsigned i=0;i<2;i++) {
        unsigned k=1u+((preferred+i)&1u);
        prism_board_surface_t *a=&s->surfaces[k][s->shown[k]],*b=&s->surfaces[k][s->shown[k]^1u];
        if(!a->valid || a->frames<2 || (s->prefetch_attempted&(1u<<k)))continue;
        uint32_t next=(a->frame+1)%a->frames;
        if(surface_match(b,a->path,next,a->total,a->x,a->y,a->w,a->h))continue;
        s->prefetch_attempted|=1u<<k;s->prefetch_turn=k&1u;
        s->prefetch_ready&=~(1u<<k);s->prefetch_slot_attempts[k-1]++;
        if(surface_load(s,b,a->path,a->total,next,a->frames,a->x,a->y,a->w,a->h,true)){
            s->prefetch_reads++;s->prefetch_slot_reads[k-1]++;s->prefetch_ready|=1u<<k;return 1;
        }
        return -1; /* never publish incomplete staging bank */
    }
    return 0;
}
void prism_board_scene_prefetch(prism_board_scene_t *s)
{ if(s)(void)prism_board_scene_prefetch_one(s,s->prefetch_turn); }
int prism_board_scene_render(prism_board_scene_t *s,unsigned bank,unsigned minute,
                             prism_scene_weather_t weather,bool playing,const uint32_t choices[2],
                             uint32_t elapsed)
{
    if (!s || !s->manifest || bank>1) return -1;
    if(s->layered)return render_layered(s,minute,weather,playing,choices,elapsed);
    if(!s->canvas[bank])return -1;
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
        uint32_t actor_elapsed=elapsed;
        if (i<6 && (plan.sprite_mask & (1u<<i)) && s->action_id[i/3]) {
            a=&s->action_sprite[i/3]; actor_elapsed=s->action_elapsed[i/3];
        }
        prism_board_scene_cache_t *c=&s->cache[i];
        prism_2d_stamp_t stamp={0};
        memset(&s->layers[i],0,sizeof(s->layers[i]));
        if (plan.sprite_mask & (1u<<i)) {
            if (!s->io.checkpoint(s->io.ctx)) return -1;
            prism_scene_pose_t pose;
            if (!prism_scene_layer_pose(a,actor_elapsed,&pose)) return -1;
            uint32_t frame=prism_scene_frame_at(a,actor_elapsed), bpp=a->lit?4u:3u;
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

/* PAL/1: fixed 12-byte header, plus one fixed 48-byte PAC/1 descriptor
 * per actor on disk. No allocation depends on catalogue length. */
static unsigned read16(const uint8_t *p) { return p[0] | ((unsigned)p[1]<<8); }

bool prism_board_library_header(const uint8_t *data,size_t n,uint32_t counts[2])
{
    if (!data || !counts || n!=PRISM_BOARD_LIBRARY_HEADER ||
        memcmp(data,"PAL1",4) || read16(data+4)!=1 || read16(data+10))
        return false;
    unsigned a=read16(data+6), b=read16(data+8);
    if (!a || !b || a>PRISM_BOARD_LIBRARY_MAX || b>PRISM_BOARD_LIBRARY_MAX) return false;
    counts[0]=a; counts[1]=b; return true;
}

static bool actor_paths(const prism_scene_sprite_t *s,unsigned slot,unsigned id,unsigned state)
{
    static const char *const names[]={"idle","music","sleep"};
    char expected[PRISM_SCENE_PATH_BYTES];
    int n=snprintf(expected,sizeof(expected),"layers/ly-%u-%u-%s.rgb565a8",slot,id,names[state]);
    return n>0 && (size_t)n<sizeof(expected) && !strcmp(s->path,expected);
}

bool prism_board_library_base(const prism_scene_manifest_t *m)
{
    /* PAL/1 intentionally supports the migrated 2-period Fairy scene.
     * Existing ordinary schema-2 packages are unaffected. */
    if (!m || m->schema!=2 || strcmp(m->id,"prism.fairy") ||
        m->sprite_count!=6 || m->actor_count[0]!=1 || m->actor_count[1]!=1 ||
        m->period_count!=2 || m->night_mask!=2) return false;
    for (unsigned i=0;i<6;i++) {
        const prism_scene_sprite_t *s=&m->sprites[i];
        unsigned state=i%3,slot=i/3+1;
        if (s->slot!=slot || s->variant!=1 || s->role!=PRISM_LAYER_CHARACTER ||
            s->motion!=PRISM_MOTION_STILL || s->lit || s->occluder ||
            s->periods!=(state==0?1u:state==1?3u:2u) || s->weather!=127 ||
            s->when!=(state==1?PRISM_SCENE_PLAYING:PRISM_SCENE_IDLE) ||
            !actor_paths(s,slot,1,state)) return false;
    }
    return true;
}

bool prism_board_library_actor(const uint8_t *data,size_t n,unsigned slot,unsigned id,
                               prism_scene_sprite_t out[3])
{
    if (!data || !out || n!=PRISM_BOARD_ACTOR_BYTES || slot<1 || slot>2 ||
        !id || id>PRISM_BOARD_LIBRARY_MAX || memcmp(data,"PAC1",4) ||
        read16(data+4)!=1 || read16(data+6)!=slot ||
        read16(data+8)!=id || read16(data+10)) return false;
    /* Validate all fields before assigning output. */
    for (unsigned i=0;i<3;i++) {
        const uint8_t *p=data+12+i*12;
        unsigned x=read16(p),y=read16(p+2),w=read16(p+4),h=read16(p+6);
        unsigned frames=read16(p+8),fps=read16(p+10);
        if (!w || !h || w>256 || h>256 || x>460-w || y>460-h ||
            !frames || frames>PRISM_SCENE_MAX_FRAMES ||
            (frames==1?fps!=0:(!fps || fps>PRISM_SCENE_MAX_FPS))) return false;
    }
    static const char *const names[]={"idle","music","sleep"};
    for (unsigned i=0;i<3;i++) {
        const uint8_t *p=data+12+i*12;
        prism_scene_sprite_t *s=&out[i];
        memset(s,0,sizeof(*s));
        snprintf(s->path,sizeof(s->path),"layers/ly-%u-%u-%s.rgb565a8",slot,id,names[i]);
        s->x=read16(p);s->y=read16(p+2);s->width=read16(p+4);s->height=read16(p+6);
        s->frames=read16(p+8);s->fps=read16(p+10);s->bytes=s->width*s->height*3u*s->frames;
        s->slot=slot;s->variant=1;s->role=PRISM_LAYER_CHARACTER;s->weather=127;
        s->periods=i==0?1u:i==1?3u:2u;s->when=i==1?PRISM_SCENE_PLAYING:PRISM_SCENE_IDLE;
        s->anchor_x=s->anchor_y=500;
    }
    return true;
}

static void evict(prism_board_scene_t *s,unsigned begin,unsigned end)
{
    for (unsigned i=begin;i<end;i++) {
        drop(s,&s->cache[i].pixels,s->cache[i].bytes);
        memset(&s->cache[i],0,sizeof(s->cache[i]));
        memset(&s->stamps[i],0,sizeof(s->stamps[i]));
    }
    s->valid=false;
}

int prism_board_scene_replace_actor(prism_board_scene_t *s,prism_scene_manifest_t *m,
        unsigned slot,const prism_scene_sprite_t candidate[3],unsigned bank,
        unsigned minute,prism_scene_weather_t weather,bool playing,uint32_t elapsed)
{
    if (!s || !m || s->manifest!=m || !s->valid || slot<1 || slot>2 ||
        m->sprite_count!=6 || bank>1) return -1;
    const uint32_t choices[2]={1,1};
    unsigned begin=(slot-1)*3;
    prism_scene_sprite_t previous[3];
    memcpy(previous,&m->sprites[begin],sizeof(previous));
    if (candidate) {
        memcpy(&m->sprites[begin],candidate,sizeof(previous));
        uint32_t bound;
        if (prism_scene_desktop_cache_for(m,PRISM_BOARD_SCENE_LIMIT-2u*PRISM_SCENE_BG_BYTES,&bound)) {
            evict(s,begin,begin+3);
            if (prism_board_scene_render(s,bank,minute,weather,playing,choices,elapsed)==1)
                return 1;
            /* A partial candidate render may have affected either cache. */
            evict(s,0,m->sprite_count);s->sky=NULL;
        }
        memcpy(&m->sprites[begin],previous,sizeof(previous));
    }
    /* Preflight failed or render failed: publish a complete old selection.
     * Force compose even if time/state and old frame are unchanged. */
    s->valid=false;
    return prism_board_scene_render(s,bank,minute,weather,playing,choices,elapsed)==1?2:-1;
}


/* PAD/1 is independent of PAL/1. Validate the entire fixed-size optional
 * record before exposing it; missing/malformed sidecars leave basic states. */
bool prism_action_parse(const uint8_t *data,size_t n,unsigned slot,unsigned id,prism_action_catalog_t *out)
{
    if (!data || !out || n<PRISM_ACTION_HEADER ||
        read16(data+6)!=slot || read16(data+8)!=id ||
        slot<1 || slot>2 || !id || id>PRISM_BOARD_LIBRARY_MAX) return false;
    bool v2=!memcmp(data,"PAD2",4) && read16(data+4)==2;
    if (!v2 && (memcmp(data,"PAD1",4) || read16(data+4)!=1)) return false;
    unsigned record=v2?PRISM_ACTION_RECORD:PRISM_ACTION_RECORD_V1;
    unsigned count=read16(data+10),interval=read16(data+12),chance=read16(data+14);
    if (!count || count>PRISM_ACTION_MAX || n!=PRISM_ACTION_HEADER+count*record ||
        interval<1 || interval>120 || chance>100) return false;
    for (unsigned i=0;i<count;i++) {
        const uint8_t *p=data+PRISM_ACTION_HEADER+i*record;
        unsigned x=read16(p),y=read16(p+2),w=read16(p+4),h=read16(p+6);
        unsigned frames=read16(p+8),fps=read16(p+10);
        if (!w || !h || w>256 || h>256 || x>460-w || y>460-h ||
            !frames || frames>PRISM_SCENE_MAX_FRAMES || !fps || fps>PRISM_SCENE_MAX_FPS ||
            read16(p+12)>100 || !read16(p+14) || read16(p+14)>5 ||
            read16(p+16)>600 || read16(p+18)>3) return false;
        if (v2 && (read16(p+20)>PRISM_EV_ALL || read16(p+22)>15 ||
            !(read16(p+22)&3) || !(read16(p+22)&12) || read16(p+24)>15)) return false;
    }
    memset(out,0,sizeof(*out));out->slot=slot;out->id=id;out->count=count;
    out->interval=interval;out->chance=chance;
    for (unsigned i=0;i<count;i++) {
        const uint8_t *p=data+PRISM_ACTION_HEADER+i*record;
        out->clips[i]=(prism_action_clip_t){read16(p),read16(p+2),read16(p+4),
            read16(p+6),read16(p+8),read16(p+10),read16(p+12),read16(p+14),
            read16(p+16),read16(p+18),
            v2?read16(p+20):PRISM_EV_IDLE|((read16(p+18)&PRISM_ACTION_RESPOND)?PRISM_EV_PEER:0),
            v2?read16(p+22):PRISM_COND_DAY|PRISM_COND_IDLE,v2?read16(p+24):0};
    }
    return true;
}
bool prism_action_sprite(const prism_action_catalog_t *c,unsigned id,prism_scene_sprite_t *s)
{
    if (!c || !s || !id || id>c->count || c->count>PRISM_ACTION_MAX) return false;
    const prism_action_clip_t *a=&c->clips[id-1];
    memset(s,0,sizeof(*s));
    int n=snprintf(s->path,sizeof(s->path),"layers/ac-%u-%u-%u.rgb565a8",c->slot,c->id,id);
    if (n<=0 || (size_t)n>=sizeof(s->path)) return false;
    s->x=a->x;s->y=a->y;s->width=a->w;s->height=a->h;s->frames=a->frames;s->fps=a->frames==1?0:a->fps;
    s->bytes=(uint32_t)a->w*a->h*3u*a->frames;s->slot=c->slot;s->variant=1;
    s->role=PRISM_LAYER_CHARACTER;s->weather=127;s->periods=1;s->when=PRISM_SCENE_IDLE;
    s->anchor_x=s->anchor_y=500;return true;
}
/* Upgrade only the old Studio default frequency. Explicit custom timing,
 * disabled actions and conditional/priority rules remain intact. */
void prism_action_upgrade_default(prism_action_catalog_t *c)
{
    if(!c||c->count>PRISM_ACTION_MAX||c->interval!=20||c->chance!=60)return;
    c->interval=7;c->chance=90;
    for(unsigned i=0;i<c->count;i++){
        prism_action_clip_t *a=&c->clips[i];
        if((a->events&PRISM_EV_IDLE)&&a->weight&&a->cooldown==15)a->cooldown=6;
    }
}
void prism_action_reset(prism_action_state_t *s,uint32_t seed)
{
    memset(s,0,sizeof(*s));s->rng=seed?seed:1;
}
static uint32_t random32(prism_action_state_t *s)
{
    uint32_t x=s->rng?s->rng:1;x^=x<<13;x^=x>>17;x^=x<<5;return s->rng=x;
}
static bool eligible(const prism_action_clip_t *a,unsigned context)
{
    return (a->conditions & context)==context;
}
static void finish_action(prism_action_state_t *s,const prism_action_catalog_t *c)
{
    if (s->active) s->cooldown[s->active-1]=(uint32_t)c->clips[s->active-1].cooldown*1000u;
    s->active=0;s->elapsed_ms=0;s->wait_ms=(uint32_t)c->interval*1000u;
}
unsigned prism_behavior_tick(prism_action_state_t *s,const prism_action_catalog_t *c,
    uint32_t now,bool night,bool playing,bool permitted,unsigned events,bool *signal)
{
    if (signal) *signal=false;
    if (!s || !c || !c->count || c->count>PRISM_ACTION_MAX) return 0;
    unsigned context=(night?PRISM_COND_NIGHT:PRISM_COND_DAY)|(playing?PRISM_COND_PLAYING:PRISM_COND_IDLE);
    uint32_t dt=s->initialized?now-s->last_ms:0;s->last_ms=now;
    if (!s->initialized) {s->initialized=true;s->wait_ms=(uint32_t)c->interval*1000u;}
    if (s->active && !eligible(&c->clips[s->active-1],context)) finish_action(s,c);
    if (!permitted) return s->active;
    if (dt>200) dt=200;
    for (unsigned i=0;i<c->count;i++) s->cooldown[i]=s->cooldown[i]>dt?s->cooldown[i]-dt:0;
    bool completed=false;
    if (s->active) {
        const prism_action_clip_t *a=&c->clips[s->active-1];
        s->elapsed_ms+=dt;
        uint32_t duration=((uint32_t)a->frames*a->repeats*1000u+a->fps-1u)/a->fps;
        if (s->elapsed_ms>=duration) {finish_action(s,c);completed=true;}
    }
    events &= PRISM_EV_ALL & ~PRISM_EV_IDLE;
    if (!s->active && !completed && !events && !playing) {
        if (s->wait_ms>dt) s->wait_ms-=dt;
        else {s->wait_ms=(uint32_t)c->interval*1000u;
            if (random32(s)%100u<c->chance) events=PRISM_EV_IDLE;
        }
    }
    if (!events) return s->active;
    int best=s->active?(int)c->clips[s->active-1].priority:-1;
    unsigned total=0;
    for (unsigned i=0;i<c->count;i++) {
        const prism_action_clip_t *a=&c->clips[i];
        if (s->cooldown[i] || !a->weight || !eligible(a,context) || !(a->events&events)
            || (s->active && a->priority<=c->clips[s->active-1].priority)) continue;
        if ((int)a->priority>best) {best=a->priority;total=0;}
        if ((int)a->priority==best) total+=a->weight;
    }
    if (!total) return s->active;
    unsigned pick=random32(s)%total;
    for (unsigned i=0;i<c->count;i++) {
        const prism_action_clip_t *a=&c->clips[i];
        if (s->cooldown[i] || !a->weight || !eligible(a,context) || !(a->events&events) || a->priority!=best
            || (s->active && a->priority<=c->clips[s->active-1].priority)) continue;
        if (pick<a->weight) {
            finish_action(s,c);s->active=i+1;
            /* Peer-origin events cannot recursively trigger a new partner event. */
            if (signal) *signal=!(events&PRISM_EV_PEER) && (a->flags&PRISM_ACTION_SIGNAL)!=0;
            return s->active;
        }
        pick-=a->weight;
    }
    return s->active;
}
unsigned prism_action_tick(prism_action_state_t *s,const prism_action_catalog_t *c,
    uint32_t now,bool idle,bool permitted,bool peer,bool *signal)
{
    return prism_behavior_tick(s,c,now,!idle,false,permitted,peer?PRISM_EV_PEER:0,signal);
}
bool prism_board_scene_action(prism_board_scene_t *s,unsigned slot,unsigned id,
    const prism_scene_sprite_t *sprite,uint32_t elapsed)
{
    if (!s || slot<1 || slot>2 || (id && (!sprite || sprite->slot!=slot))) return false;
    unsigned k=slot-1,i=k*3;
    if (s->action_id[k]!=id) {
        for(unsigned q=i;q<i+3;q++) {
            drop(s,&s->cache[q].pixels,s->cache[q].bytes);
            memset(&s->cache[q],0,sizeof(s->cache[q]));
            memset(&s->stamps[q],0,sizeof(s->stamps[q]));
        }
        s->action_id[k]=id;
        if (id) s->action_sprite[k]=*sprite;
    }
    s->action_elapsed[k]=elapsed;
    return true;
}
void prism_board_scene_action_recover(prism_board_scene_t *s)
{
    if (!s) return;
    for (unsigned i=0;i<2;i++) s->action_id[i]=0;
    evict(s,0,s->manifest->sprite_count);s->sky=NULL;
}
