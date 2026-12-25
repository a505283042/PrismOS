/* SPDX-License-Identifier: MIT */
#include "prism_scene_resource.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint8_t raw[PRISM_LAYOUT_MAX];
static uint8_t original[PRISM_LAYOUT_MAX];
static size_t n;
static unsigned off(unsigned i){return PRISM_LAYOUT_HEADER+i*PRISM_LAYOUT_RECORD;}
static void reset(void){memcpy(raw,original,n);}
static void bad(prism_layout_t *layout){
    prism_layout_t before=*layout;
    assert(!prism_layout_parse(layout,raw,n));
    assert(!memcmp(layout,&before,sizeof(*layout)));
    reset();
}
int main(int argc,char **argv){
    assert(argc==2);
    FILE *f=fopen(argv[1],"rb");assert(f);n=fread(raw,1,sizeof(raw),f);assert(fgetc(f)==EOF);fclose(f);
    memcpy(original,raw,n);
    prism_layout_t v;assert(prism_layout_parse(&v,raw,n));
    assert(v.count==5&&v.overlay_bytes==48*32*3);
    assert(v.layers[0].kind==PR_LAYER_BACKGROUND);
    assert(!strcmp(prism_layer_asset(&v.layers[0],false),"sky.asti"));
    assert(!strcmp(prism_layer_asset(&v.layers[0],true),"moon.asti"));
    assert(v.layers[1].kind==PR_LAYER_SHADOW&&v.layers[1].color==0x123456);
    assert(prism_layout_actor(&v,0)->x==310&&prism_layout_actor(&v,1)->y==350);
    assert(!strcmp(prism_layout_actor(&v,1)->day,"a1"));
    assert(!prism_layer_visible(&v.layers[4],false)&&prism_layer_visible(&v.layers[4],true));
    assert(!strcmp(prism_layer_asset(&v.layers[4],true),"light.asti"));
    assert(!prism_layout_parse(&v,raw,n-1));
    raw[4]=2;bad(&v);
    raw[11]=1;bad(&v);
    raw[off(0)]=PR_LAYER_IMAGE;bad(&v);
    raw[off(3)+1]=0;bad(&v); /* duplicate actor slot */
    raw[off(2)+2]=0;bad(&v);
    raw[off(2)+3]=0;bad(&v);
    raw[off(2)+4]=255;raw[off(2)+5]=127;bad(&v);
    memset(raw+off(2)+16,'x',48);bad(&v);
    memset(raw+off(2)+16,0,48);memcpy(raw+off(2)+16,"../actor",8);bad(&v);
    raw[off(2)+19]=1;bad(&v); /* nonzero padding */
    raw[off(4)+16]='x';bad(&v); /* asset when invisible */
    raw[off(4)+8]=0;bad(&v);
    /* Replicate the image record to exceed the shared overlay budget. */
    size_t old_n=n;uint8_t old_count=raw[10];
    uint8_t *image=raw+off(4);
    image[8]=image[10]=0xcc;image[9]=image[11]=1; /* 460*460*3 */
    memcpy(raw+off(5),image,PRISM_LAYOUT_RECORD);
    raw[10]=6;n+=PRISM_LAYOUT_RECORD;bad(&v);
    n=old_n;raw[10]=old_count;reset();
    prism_scene_t actors={0};actors.actors[0].x=330;actors.actors[1].x=390;
    actors.actors[0].y=actors.actors[1].y=355;
    prism_layout_default(&v,&actors);
    assert(v.count==3&&v.overlay_bytes==0&&prism_layout_actor(&v,0)->x==330);
    assert(!strcmp(prism_layout_actor(&v,1)->day,"a1"));
    puts("PASS PRSC layering, legacy compatibility, visibility, malformed names, geometry and memory budget");
}
