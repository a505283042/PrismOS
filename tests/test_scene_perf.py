"""Portable tests for 19j timing, damage and pixel-exact PCL3 clipping."""
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT=Path(__file__).resolve().parents[1]
HARNESS=r"""
#include "prism_scene_perf.h"
#include "prism_scene_stream_cache.h"
#include "prism_scene_page_cache.h"
#include "prism_theme_scene.h"
#include <assert.h>
#include <string.h>
#include <stdio.h>
int main(void){
    assert(!prism_scene_due(90,100));
    assert(prism_scene_due(100,100));
    assert(prism_scene_next_due(250,100,100)==300);
    assert(prism_scene_due(3,UINT32_MAX-5));
    assert(prism_scene_next_due(3,UINT32_MAX-5,10)==4);
    prism_scene_damage_t a={0,0,9,9},b={10,0,19,9};
    assert(prism_scene_damage_merge(&a,b)&&a.x2==19);
    assert(!prism_scene_damage_merge(&a,(prism_scene_damage_t){200,200,210,210}));
    assert(!prism_scene_damage_merge(&a,(prism_scene_damage_t){19,9,22,70}));
    prism_scene_damage_t scattered[24], original[24];
    for(unsigned i=0;i<24;i++)scattered[i]=(prism_scene_damage_t){(int32_t)(i%6)*72,(int32_t)(i/6)*110,(int32_t)(i%6)*72+5,(int32_t)(i/6)*110+18};
    memcpy(original,scattered,sizeof(original));
    unsigned nr=prism_scene_damage_compact(scattered,24,12);
    assert(nr==12);
    for(unsigned i=0;i<24;i++){
        bool covered=false;
        for(unsigned j=0;j<nr;j++)if(scattered[j].x1<=original[i].x1&&scattered[j].x2>=original[i].x2&&scattered[j].y1<=original[i].y1&&scattered[j].y2>=original[i].y2)covered=true;
        assert(covered);
    }
    prism_stream_key_t blocks[2]={0};uint32_t ss=UINT32_MAX-2;
    assert(prism_stream_find(blocks,2,&ss,1,0,1)==2);
    prism_stream_commit(&blocks[0],&ss,1,8192,8192);
    prism_stream_commit(&blocks[1],&ss,2,8192,8192);
    assert(prism_stream_find(blocks,2,&ss,1,16383,1)==0);
    assert(prism_stream_find(blocks,2,&ss,1,16383,2)==2);
    assert(prism_stream_find(blocks,2,&ss,3,8192,1)==2);
    assert(prism_stream_victim(blocks,2,ss)==1);
    blocks[0].bytes=0;assert(prism_stream_victim(blocks,2,ss)==0);
    assert(PRISM_STREAM_CACHE_BYTES<900u*1024);
    uint8_t plane[32*30],src[80*24],dst[80*24];
    for(unsigned i=0;i<sizeof(plane);i++)plane[i]=(uint8_t)(i*47u);
    for(unsigned i=0;i<sizeof(src);i++)src[i]=(uint8_t)(i*7u);
    prism_cloud_plane_t p={plane,33,18,125,30,32};
    for(unsigned y=0;y<70;y+=3)for(unsigned x=0;x<180;x+=3){
        prism_cloud_plane_tile(dst,src,80,24,&p,x,y);
        for(unsigned j=0;j<24;j++)for(unsigned i=0;i<80;i++)
            assert(dst[j*80+i]==(unsigned)src[j*80+i]*prism_cloud_plane_alpha(&p,x+i,y+j)/255u);
    }
    memset(plane,255,sizeof(plane));prism_cloud_plane_tile(dst,src,80,24,&p,40,19);
    assert(!memcmp(dst,src,sizeof(dst)));
    memset(plane,0,sizeof(plane));prism_cloud_plane_tile(dst,src,80,24,&p,40,19);
    for(unsigned i=0;i<sizeof(dst);i++)assert(dst[i]==0);
    static uint8_t cache[SCENE_PAGE_CACHE_BYTES],out[PZC_PAGE],frame[PZC_PAGE];
    static prism_scene_page_key_t keys[SCENE_PAGE_CACHE_SLOTS];
    uint32_t stamp=0;
    pzc_meta_t m={.raw=PZC_PAGE*100u,.frame=PZC_PAGE,.count=100,.physical=10000};
    pzc_entry_t e={.offset=2500,.stored=48,.raw=PZC_PAGE,.crc=123,.mode=1};
    memset(frame,0xa5,sizeof(frame));
    prism_scene_page_put(cache,keys,&stamp,"layers/a", &m,0,&e,frame);
    assert(prism_scene_page_get(cache,keys,&stamp,"layers/a",&m,0,0,out));
    assert(!memcmp(out,frame,sizeof(out)));
    assert(prism_scene_page_get(cache,keys,&stamp,"layers/a",&m,1,&e,out));
    assert(!prism_scene_page_get(cache,keys,&stamp,"layers/b",&m,0,&e,out));
    pzc_entry_t delta=e;delta.mode=5;
    assert(!prism_scene_page_get(cache,keys,&stamp,"layers/a",&m,1,&delta,out));
    for(unsigned i=1;i<=SCENE_PAGE_CACHE_SLOTS;i++){
        e.offset++;prism_scene_page_put(cache,keys,&stamp,"layers/a",&m,i,&e,frame);
    }
    assert(!prism_scene_page_get(cache,keys,&stamp,"layers/a",&m,0,0,out));
    assert(prism_scene_page_get(cache,keys,&stamp,"layers/a",&m,SCENE_PAGE_CACHE_SLOTS,0,out));
    memset(keys,0,sizeof(keys));assert(!prism_scene_page_get(cache,keys,&stamp,"layers/a",&m,1,0,out));
    puts("PASS scene deadlines, bounded damage, pixel-exact cropped sky, bounded decoded cache");
}
"""
class ScenePerf(unittest.TestCase):
    def test_portable(self):
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp);(p/"h.c").write_text(HARNESS)
            theme=ROOT/"common/theme";gfx=ROOT/"common/gfx"
            subprocess.run(["cc","-std=c11","-Wall","-Wextra","-Werror","-I",str(theme),"-I",str(gfx),str(p/"h.c"),str(theme/"prism_theme_scene.c"),str(gfx/"prism_2d.c"),"-o",str(p/"h")],check=True)
            subprocess.run([str(p/"h")],check=True)
