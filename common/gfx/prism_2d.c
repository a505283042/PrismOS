/* SPDX-License-Identifier: MIT */
#include "prism_2d.h"
#include <string.h>

static bool extent(uint32_t w, uint32_t h)
{
    return w && h && w <= PRISM_2D_MAX_EXTENT && h <= PRISM_2D_MAX_EXTENT;
}

static int64_t end_x(prism_2d_rect_t r) { return (int64_t)r.x + r.w; }
static int64_t end_y(prism_2d_rect_t r) { return (int64_t)r.y + r.h; }

static bool intersection(prism_2d_rect_t a, prism_2d_rect_t b, prism_2d_rect_t *out)
{
    int64_t x = a.x > b.x ? a.x : b.x, y = a.y > b.y ? a.y : b.y;
    int64_t right = end_x(a) < end_x(b) ? end_x(a) : end_x(b);
    int64_t bottom = end_y(a) < end_y(b) ? end_y(a) : end_y(b);
    if (a.w <= 0 || a.h <= 0 || b.w <= 0 || b.h <= 0 || right <= x || bottom <= y)
        return false;
    *out = (prism_2d_rect_t){(int32_t)x, (int32_t)y, (int32_t)(right-x), (int32_t)(bottom-y)};
    return true;
}

static prism_2d_rect_t bounds(uint32_t w, uint32_t h)
{
    return (prism_2d_rect_t){0,0,(int32_t)w,(int32_t)h};
}

static bool inside(prism_2d_rect_t r, uint32_t w, uint32_t h)
{
    return r.w > 0 && r.h > 0 && r.x >= 0 && r.y >= 0 &&
        end_x(r) <= w && end_y(r) <= h;
}

static bool damage_valid(const prism_2d_damage_t *d)
{
    if (!d || !extent(d->width,d->height) || d->count > PRISM_2D_MAX_DAMAGE) return false;
    for (size_t i=0;i<d->count;++i)
        if (!inside(d->rects[i],d->width,d->height)) return false;
    return true;
}

bool prism_2d_damage_init(prism_2d_damage_t *d, uint32_t w, uint32_t h)
{
    if (!d || !extent(w,h)) return false;
    *d = (prism_2d_damage_t){.width=w,.height=h};
    return true;
}

bool prism_2d_damage_full(prism_2d_damage_t *d)
{
    if (!damage_valid(d)) return false;
    d->count=1;
    d->rects[0]=bounds(d->width,d->height);
    return true;
}

bool prism_2d_damage_add(prism_2d_damage_t *d, prism_2d_rect_t rect)
{
    if (!damage_valid(d) || rect.w <= 0 || rect.h <= 0) return false;
    prism_2d_rect_t r;
    if (!intersection(rect,bounds(d->width,d->height),&r)) return true;
    /* Inputs are now bounded by the screen. Merge touching regions too;
     * re-scan because a union can intersect a previously disjoint region. */
    for (size_t i=0;i<d->count;) {
        prism_2d_rect_t b=d->rects[i];
        if (r.x<=end_x(b) && b.x<=end_x(r) && r.y<=end_y(b) && b.y<=end_y(r)) {
            int32_t x=r.x<b.x?r.x:b.x, y=r.y<b.y?r.y:b.y;
            int32_t right=(int32_t)(end_x(r)>end_x(b)?end_x(r):end_x(b));
            int32_t bottom=(int32_t)(end_y(r)>end_y(b)?end_y(r):end_y(b));
            r=(prism_2d_rect_t){x,y,right-x,bottom-y};
            d->rects[i]=d->rects[--d->count];
            i=0;
        } else ++i;
    }
    if (d->count==PRISM_2D_MAX_DAMAGE) return prism_2d_damage_full(d);
    d->rects[d->count++]=r;
    return true;
}

static bool same_stamp(const prism_2d_stamp_t *a, const prism_2d_stamp_t *b)
{
    return a->asset==b->asset && a->revision==b->revision && a->opacity==b->opacity &&
        a->rect.x==b->rect.x && a->rect.y==b->rect.y &&
        a->rect.w==b->rect.w && a->rect.h==b->rect.h;
}

static bool stamps_valid(const prism_2d_stamp_t *s, size_t count)
{
    if (count>PRISM_2D_MAX_LAYERS || (count && !s)) return false;
    for (size_t i=0;i<count;++i)
        if (s[i].opacity && (s[i].rect.w<=0 || s[i].rect.h<=0 ||
            s[i].rect.w>(int32_t)PRISM_2D_MAX_EXTENT || s[i].rect.h>(int32_t)PRISM_2D_MAX_EXTENT))
            return false;
    return true;
}

bool prism_2d_damage_diff(prism_2d_damage_t *d, const prism_2d_stamp_t *before,
                          size_t bn, const prism_2d_stamp_t *after, size_t an,
                          bool background_changed)
{
    if (!damage_valid(d) || !stamps_valid(before,bn) || !stamps_valid(after,an)) return false;
    if (background_changed) return prism_2d_damage_full(d);
    for (size_t i=0;i<bn || i<an;++i) {
        const prism_2d_stamp_t *a=i<bn?&before[i]:NULL, *b=i<an?&after[i]:NULL;
        if (a && b && same_stamp(a,b)) continue;
        if (a && a->opacity && !prism_2d_damage_add(d,a->rect)) return false;
        if (b && b->opacity && !prism_2d_damage_add(d,b->rect)) return false;
    }
    return true;
}

static unsigned pixel_bytes(prism_2d_format_t f)
{
    switch (f) {
        case PRISM_2D_RGB565: return 2;
        case PRISM_2D_RGB565A8: return 3;
        case PRISM_2D_BGRA8888: return 4;
        default: return 0;
    }
}

static bool storage_valid(const void *p, size_t bytes, size_t stride,
                          uint32_t w, uint32_t h, unsigned bpp)
{
    if (!p || !bpp || !extent(w,h)) return false;
    size_t row=(size_t)w*bpp;
    /* Validate the final used byte, allowing padding after preceding rows. */
    return stride>=row && bytes>=row &&
        (h==1 || stride<=(bytes-row)/(h-1u));
}

static bool bitmap_valid(const prism_2d_bitmap_t *b)
{
    return storage_valid(b->pixels,b->bytes,b->stride,b->width,b->height,pixel_bytes(b->format));
}

static uint16_t load565(const uint8_t *p) { return (uint16_t)(p[0]|((uint16_t)p[1]<<8)); }
static void store565(uint8_t *p,uint16_t v) { p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8); }

static void unpack565(uint16_t p, unsigned *r, unsigned *g, unsigned *b)
{
    *r=(p>>11)&31u; *g=(p>>5)&63u; *b=p&31u;
    *r=(*r<<3)|(*r>>2); *g=(*g<<2)|(*g>>4); *b=(*b<<3)|(*b>>2);
}

static uint16_t pack565(unsigned r,unsigned g,unsigned b)
{
    return (uint16_t)(((r>>3)<<11)|((g>>2)<<5)|(b>>3));
}

static uint16_t blend565(uint16_t dst, unsigned r, unsigned g, unsigned b, unsigned alpha)
{
    if (!alpha) return dst;
    if (alpha==255u) return pack565(r,g,b);
    unsigned dr,dg,db;
    unpack565(dst,&dr,&dg,&db);
    unsigned inv=255u-alpha;
    return pack565((r*alpha+dr*inv+127u)/255u,
                   (g*alpha+dg*inv+127u)/255u,
                   (b*alpha+db*inv+127u)/255u);
}

bool prism_2d_compose(const prism_2d_scene_t *s, prism_2d_rect_t rect,
                      const prism_2d_target_t *t)
{
    if (!s || !t || s->count>PRISM_2D_MAX_LAYERS || (s->count && !s->layers) ||
        !bitmap_valid(&s->background) || s->background.format!=PRISM_2D_RGB565 ||
        !inside(rect,s->background.width,s->background.height) ||
        t->width!=(uint32_t)rect.w || t->height!=(uint32_t)rect.h ||
        !storage_valid(t->pixels,t->bytes,t->stride,t->width,t->height,2u)) return false;
    for (size_t i=0;i<s->count;++i) {
        const prism_2d_layer_t *l=&s->layers[i];
        if (l->opacity && (!bitmap_valid(&l->bitmap) ||
            (!!l->width != !!l->height) ||
            (l->width && !extent(l->width,l->height)) ||
            (l->restore_background && (l->bitmap.format==PRISM_2D_RGB565 ||
                (l->width && (l->width!=l->bitmap.width || l->height!=l->bitmap.height)))))) return false;
    }
    const prism_2d_bitmap_t *bg=&s->background;
    for (int32_t y=0;y<rect.h;++y)
        memcpy(t->pixels+(size_t)y*t->stride,
               bg->pixels+(size_t)(rect.y+y)*bg->stride+(size_t)rect.x*2u,(size_t)rect.w*2u);
    for (size_t i=0;i<s->count;++i) {
        const prism_2d_layer_t *l=&s->layers[i];
        if (!l->opacity) continue;
        const prism_2d_bitmap_t *b=&l->bitmap;
        uint32_t w=l->width?l->width:b->width, h=l->height?l->height:b->height;
        bool scaled=w!=b->width || h!=b->height;
        prism_2d_rect_t hit;
        if (!intersection(rect,(prism_2d_rect_t){l->x,l->y,(int32_t)w,(int32_t)h},&hit))
            continue;
        unsigned n=pixel_bytes(b->format);
        for (int32_t y=hit.y;y<end_y(hit);++y) {
            uint32_t sy=(uint32_t)((int64_t)y-l->y);
            if (scaled) sy=sy*b->height/h;
            uint32_t sx=(uint32_t)((int64_t)hit.x-l->x);
            const uint8_t *row=b->pixels+(size_t)sy*b->stride;
            const uint8_t *src=row+(size_t)(scaled?sx*b->width/w:sx)*n;
            uint8_t *dst=t->pixels+(size_t)(y-rect.y)*t->stride+(size_t)(hit.x-rect.x)*2u;
            if (!scaled && b->format==PRISM_2D_RGB565 && l->opacity==255u) {
                memcpy(dst,src,(size_t)hit.w*2u);
                continue;
            }
            const uint8_t *back=bg->pixels+(size_t)y*bg->stride+(size_t)hit.x*2u;
            for (int32_t x=0;x<hit.w;++x,dst+=2,back+=2) {
                src=row+(size_t)(scaled?(sx+(uint32_t)x)*b->width/w:sx+(uint32_t)x)*n;
                unsigned alpha=b->format==PRISM_2D_RGB565?255u:src[n-1u];
                alpha=(alpha*l->opacity+127u)/255u;
                if (!alpha) continue;
                unsigned r,g,blue;
                if (l->restore_background) unpack565(load565(back),&r,&g,&blue);
                else if (b->format==PRISM_2D_BGRA8888) { blue=src[0];g=src[1];r=src[2]; }
                else unpack565(load565(src),&r,&g,&blue);
                store565(dst,blend565(load565(dst),r,g,blue,alpha));
            }
        }
    }
    return true;
}
