/* SPDX-License-Identifier: MIT */
#include "prism_scene_resource.h"
#include <string.h>

static uint16_t u16(const uint8_t *p){return (uint16_t)(p[0]|((uint16_t)p[1]<<8));}
static int16_t i16(const uint8_t *p){uint16_t v=u16(p);return (int16_t)(v<=32767?v:(int32_t)v-65536);}
static uint32_t u32(const uint8_t *p){return (uint32_t)u16(p)|((uint32_t)u16(p+2)<<16);}

/* A wire name is canonical NUL padding, restricted ASCII relative path.
 * No drive, backslash, traversal, empty components or control characters. */
static bool name(char *out,const uint8_t *p){
    size_t n=0;
    while(n<PRISM_LAYER_PATH&&p[n])n++;
    if(n==PRISM_LAYER_PATH)return false;
    for(size_t i=n;i<PRISM_LAYER_PATH;i++)if(p[i])return false;
    if(n){
        size_t start=0;
        for(size_t i=0;i<=n;i++){
            unsigned c=i<n?p[i]:'/';
            if(c=='/'){
                size_t len=i-start;
                if(!len||(len==1&&p[start]=='.')||(len==2&&p[start]=='.'&&p[start+1]=='.'))return false;
                start=i+1;
            }else if(!((c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9')||
                       c=='_'||c=='-'||c=='.'))return false;
        }
    }
    memcpy(out,p,PRISM_LAYER_PATH);return true;
}
static bool asti(const char *s){
    size_t n=strlen(s);
    return n>5&&!strcmp(s+n-5,".asti");
}
static bool rect(const prism_layer_t *l){
    return l->w&&l->h&&l->w<=PRISM_SCREEN&&l->h<=PRISM_SCREEN&&
        l->x<PRISM_SCREEN&&l->y<PRISM_SCREEN&&(int)l->x+l->w>0&&(int)l->y+l->h>0;
}
bool prism_layout_parse(prism_layout_t *out,const uint8_t *p,size_t n){
    if(!out||!p||n<PRISM_LAYOUT_HEADER||n>PRISM_LAYOUT_MAX||
       memcmp(p,"PRSC",4)||u16(p+4)!=1||u16(p+6)!=PRISM_SCREEN||u16(p+8)!=PRISM_SCREEN||
       p[10]<3||p[10]>PRISM_LAYER_MAX||p[11]||u32(p+12)||
       n!=PRISM_LAYOUT_HEADER+(size_t)p[10]*PRISM_LAYOUT_RECORD)return false;
    prism_layout_t v={.count=p[10],.actor_index={255,255}};
    for(unsigned i=0;i<v.count;i++){
        const uint8_t *q=p+PRISM_LAYOUT_HEADER+i*PRISM_LAYOUT_RECORD;
        prism_layer_t *l=&v.layers[i];
        l->kind=q[0];l->slot=q[1];l->mask=q[2];l->opacity=q[3];
        l->x=i16(q+4);l->y=i16(q+6);l->w=u16(q+8);l->h=u16(q+10);l->color=u32(q+12);
        if(!l->mask||l->mask>PRISM_LAYOUT_BOTH||!l->opacity||
           !name(l->day,q+16)||!name(l->night,q+64))return false;
        if(i==0&&l->kind!=PR_LAYER_BACKGROUND)return false;
        switch(l->kind){
        case PR_LAYER_BACKGROUND:
            if(i||l->slot!=PRISM_LAYER_NO_SLOT||l->mask!=PRISM_LAYOUT_BOTH||l->opacity!=255||
               l->x||l->y||l->w!=PRISM_SCREEN||l->h!=PRISM_SCREEN||l->color||
               !asti(l->day)||!asti(l->night))return false;
            break;
        case PR_LAYER_ACTOR:
            if(l->slot>=PRISM_ACTORS||v.actor_index[l->slot]!=255||l->w||l->h||l->color||
               l->x<0||l->x>PRISM_SCREEN||l->y<0||l->y>PRISM_SCREEN||
               !l->day[0]||l->night[0]||asti(l->day))return false;
            v.actor_index[l->slot]=(uint8_t)i;
            break;
        case PR_LAYER_IMAGE:
            if(l->slot!=PRISM_LAYER_NO_SLOT||l->color||!rect(l)||
               ((l->mask&PRISM_LAYOUT_DAY)?!asti(l->day):l->day[0]!=0)||
               ((l->mask&PRISM_LAYOUT_NIGHT)?!asti(l->night):l->night[0]!=0))return false;
            v.overlay_bytes+=(uint32_t)l->w*l->h*3;
            if(v.overlay_bytes>PRISM_LAYER_PIXEL_BUDGET)return false;
            break;
        case PR_LAYER_SHADOW:
            if(l->slot!=PRISM_LAYER_NO_SLOT||!rect(l)||l->color>0xffffff||
               l->day[0]||l->night[0])return false;
            break;
        default:return false;
        }
    }
    for(unsigned i=0;i<PRISM_ACTORS;i++)if(v.actor_index[i]==255)return false;
    *out=v;return true;
}
void prism_layout_default(prism_layout_t *out,const prism_scene_t *scene){
    memset(out,0,sizeof(*out));out->count=3;
    out->layers[0]=(prism_layer_t){.kind=PR_LAYER_BACKGROUND,.slot=255,.mask=3,.opacity=255,
        .w=PRISM_SCREEN,.h=PRISM_SCREEN,.day="day.asti",.night="night.asti"};
    for(unsigned k=0;k<PRISM_ACTORS;k++){
        out->actor_index[k]=(uint8_t)(k+1);
        out->layers[k+1]=(prism_layer_t){.kind=PR_LAYER_ACTOR,.slot=(uint8_t)k,.mask=3,.opacity=255,
            .x=scene->actors[k].x,.y=scene->actors[k].y};
        out->layers[k+1].day[0]='a';out->layers[k+1].day[1]=(char)('0'+k);
    }
}
bool prism_layer_visible(const prism_layer_t *l,bool night){return (l->mask&(night?PRISM_LAYOUT_NIGHT:PRISM_LAYOUT_DAY))!=0;}
const char *prism_layer_asset(const prism_layer_t *l,bool night){
    return l->kind==PR_LAYER_ACTOR?l->day:(night?l->night:l->day);
}
const prism_layer_t *prism_layout_actor(const prism_layout_t *l,unsigned slot){
    if(slot>=PRISM_ACTORS||l->actor_index[slot]>=l->count)return NULL;
    return &l->layers[l->actor_index[slot]];
}
