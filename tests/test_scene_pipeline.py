"""Portable tests of the production 19l mailbox and resumable planar frame path."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[1]
HARNESS=r"""
#include "prism_scene_perf.h"
#include "prism_scene_board.c"
#include "prism_scene_page_cache.h"
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
static unsigned reads, fail_at;
static uint32_t offsets[32];
static void *mem_alloc(void *c,size_t n){(void)c;return malloc(n);}
static void mem_free(void *c,void *p){(void)c;free(p);}
static bool check(void *c){(void)c;return !fail_at||reads<fail_at;}
static bool reader(void *c,const char *p,uint32_t total,uint32_t off,uint8_t *out,size_t n){
  (void)c;(void)p;assert(off+n<=total);assert(reads<32);
  offsets[reads++]=off;
  for(size_t i=0;i<n;i++)out[i]=(uint8_t)((off+i)*17u+3u);
  return true;
}
static void verify(prism_board_surface_t *b,uint32_t frame){
  for(unsigned i=0;i<b->w*b->h;i++){
    uint32_t off=frame*b->bytes+i*3u;
    assert(b->pixels[2*i]==(uint8_t)(off*17u+3u));
    assert(b->pixels[2*i+1]==(uint8_t)((off+1)*17u+3u));
    assert(b->pixels[2*b->w*b->h+i]==(uint8_t)((off+2)*17u+3u));
  }
}
int main(void){
  prism_scene_slot_t slots[2]={{.due=100},{.due=150}};
  assert(!prism_scene_slot_offer(&slots[0],64,100,35));
  assert(prism_scene_slot_offer(&slots[0],65,100,35));
  assert(prism_scene_slot_mask(slots)==1);
  assert(!prism_scene_slot_offer(&slots[0],70,100,35));
  assert(prism_scene_slot_offer(&slots[1],115,100,35));
  assert(prism_scene_slot_mask(slots)==3);
  assert(prism_scene_slot_take(&slots[1],100)==150);
  assert(prism_scene_slot_mask(slots)==1);
  assert(prism_scene_slot_offer(&slots[0],355,100,35));
  assert(prism_scene_slot_take(&slots[0],100)==300&&slots[0].due==400);
  slots[0]=(prism_scene_slot_t){.due=UINT32_MAX-9};
  assert(prism_scene_slot_offer(&slots[0],5,100,0));
  assert(prism_scene_slot_take(&slots[0],100)==UINT32_MAX-9&&slots[0].due==90);
  prism_board_scene_t s={0};s.io=(prism_board_scene_io_t){NULL,mem_alloc,mem_free,reader,check};
  s.scratch=take(&s,PRISM_BOARD_LAYER_SCRATCH);
  prism_board_surface_t *b=&s.surfaces[1][1];
  fail_at=1;
  assert(!surface_load(&s,b,"layers/test",60000,0,2,0,0,100,100,true));
  assert(!b->valid&&b->converted==2730&&reads==1);
  fail_at=0;
  assert(surface_load(&s,b,"layers/test",60000,0,2,0,0,100,100,true));
  assert(b->valid&&offsets[1]==8190&&s.resumed_frames==1&&s.resumed_pixels==2730);
  verify(b,0);
  fail_at=reads+1;
  assert(!surface_load(&s,b,"layers/test",60000,1,2,0,0,100,100,true));
  assert(!b->valid&&b->converted==2730);
  fail_at=0;unsigned n=reads;
  assert(surface_load(&s,b,"layers/test",60000,0,2,0,0,100,100,true));
  assert(offsets[n]==0&&s.resumed_frames==1);
  verify(b,0);
  prism_board_scene_drop(&s);assert(!s.live);
  /* Capacity-dependent cache must never read/write outside its slot count. */
  static uint8_t data[2*PZC_PAGE],src[PZC_PAGE],dst[PZC_PAGE];
  static prism_scene_page_key_t keys[2];uint32_t stamp=0;
  pzc_meta_t m={.raw=3*PZC_PAGE,.frame=PZC_PAGE,.count=3,.physical=100};
  pzc_entry_t e={.raw=PZC_PAGE,.stored=1,.offset=20,.mode=1,.crc=3};
  memset(src,0xa5,sizeof(src));prism_scene_page_put_slots(data,keys,2,&stamp,"a",&m,0,&e,src);
  assert(prism_scene_page_get_slots(data,keys,2,&stamp,"a",&m,0,NULL,dst)&&!memcmp(src,dst,sizeof(src)));
  e.offset++;prism_scene_page_put_slots(data,keys,2,&stamp,"a",&m,1,&e,src);
  e.offset++;prism_scene_page_put_slots(data,keys,2,&stamp,"a",&m,2,&e,src);
  assert(!prism_scene_page_get_slots(data,keys,2,&stamp,"a",&m,0,NULL,dst));
  puts("PASS deadline mailboxes, wrap, coalescing, interrupted planar prefix, exact resume, changed-frame discard, bounded cache");
}
"""
class Pipeline(unittest.TestCase):
    def test_production_paths(self):
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp);(p/"h.c").write_text(HARNESS)
            theme=ROOT/"common/theme";gfx=ROOT/"common/gfx"
            subprocess.run(["cc","-std=c11","-Wall","-Wextra","-Werror","-I",str(theme),"-I",str(gfx),str(p/"h.c"),str(theme/"prism_theme_scene.c"),str(gfx/"prism_2d.c"),"-o",str(p/"h")],check=True)
            subprocess.run([str(p/"h")],check=True)
