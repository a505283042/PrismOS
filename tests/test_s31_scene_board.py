"""Real portable renderer, bounded allocator and synthetic files; not board timing."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
import sys
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/"tools"))
from make_s31_scene_fixture import make

HARNESS=r"""
#include "prism_scene_board.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static size_t live, count, fail_at, reads, checkpoint_count, cancel_at;
static const char *root;
static void *alloc(void *ctx,size_t size) {
    (void)ctx; if (++count==fail_at) return NULL;
    size_t *p=malloc(size+sizeof(*p)); assert(p); *p=size; live+=size; return p+1;
}
static void release(void *ctx,void *memory) {
    (void)ctx; size_t *p=(size_t *)memory-1; live-=*p; free(p);
}
static bool read_range(void *ctx,const char *name,uint32_t total,uint32_t offset,uint8_t *p,size_t n) {
    (void)ctx; char path[512]; snprintf(path,sizeof(path),"%s/%s",root,name);
    FILE *f=fopen(path,"rb"); if(!f) return false;
    bool ok=!fseek(f,0,SEEK_END) && ftell(f)==(long)total && !fseek(f,(long)offset,SEEK_SET) &&
       fread(p,1,n,f)==n;
    fclose(f); reads++; return ok;
}
static bool checkpoint(void *ctx) { (void)ctx; return ++checkpoint_count!=cancel_at; }
static unsigned pixel(const uint8_t *b,unsigned x,unsigned y) {
    b+=(y*460+x)*2; return b[0]+256u*b[1];
}
int main(int argc,char **argv) {
    assert(argc==2); root=argv[1]; char path[512];
    snprintf(path,sizeof(path),"%s/manifest.json",root);
    FILE *f=fopen(path,"rb"); assert(f);
    char data[16384]; size_t n=fread(data,1,sizeof(data),f); fclose(f);
    prism_scene_manifest_t m,scratch;
    assert(prism_scene_parse_scratch(data,n,&m,&scratch));
    const prism_board_scene_io_t io={NULL,alloc,release,read_range,checkpoint};
    prism_board_scene_t s; uint32_t choices[2]={1,1};
    for (fail_at=1;fail_at<=3;fail_at++) {
        count=0; assert(!prism_board_scene_init(&s,&m,&io)); assert(live==0);
    }
    fail_at=0; assert(prism_board_scene_init(&s,&m,&io));
    assert(prism_board_scene_render(&s,0,600,PRISM_WEATHER_UNKNOWN,false,choices,0)==1);
    assert(pixel(s.canvas[0],0,0)==0x8df2 && pixel(s.canvas[0],280,200)==0xf800);
    assert(pixel(s.canvas[0],380,300)==0x07e0);
    size_t old_reads=reads;
    assert(prism_board_scene_render(&s,1,600,PRISM_WEATHER_UNKNOWN,false,choices,100)==0);
    assert(reads==old_reads);
    assert(prism_board_scene_render(&s,1,600,PRISM_WEATHER_UNKNOWN,false,choices,500)==1);
    assert(pixel(s.canvas[1],280,200)==0xffe0 && pixel(s.canvas[1],380,300)==0x07ff);
    assert(pixel(s.canvas[0],280,200)==0xf800); /* front untouched */
    assert(prism_board_scene_render(&s,0,1300,PRISM_WEATHER_UNKNOWN,true,choices,500)==1);
    assert(pixel(s.canvas[0],0,0)==0x192b && pixel(s.canvas[1],0,0)==0x8df2);
    assert(s.live==live && s.peak<=PRISM_BOARD_SCENE_LIMIT);
    /* Independent selection, other actor and sky are not re-read when
     * the same frame/time are requested. */
    uint32_t person2[2]={2,1}, both2[2]={2,2};
    old_reads=reads;
    assert(prism_board_scene_select(&s,1,1300,PRISM_WEATHER_UNKNOWN,true,choices,person2,500)==1);
    assert(reads==old_reads+1);
    assert(pixel(s.canvas[1],280,200)==0x781f && pixel(s.canvas[1],380,300)==0x07ff);
    assert(pixel(s.canvas[0],280,200)==0xffe0);
    old_reads=reads;
    assert(prism_board_scene_select(&s,0,1300,PRISM_WEATHER_UNKNOWN,true,person2,both2,500)==1);
    assert(reads==old_reads+1);
    assert(pixel(s.canvas[0],280,200)==0x781f && pixel(s.canvas[0],380,300)==0xffff);
    /* New actor is unavailable: reconstruct previous selection without
     * overwriting the current displayed bank. */
    snprintf(path,sizeof(path),"%s/layers/ly-person.rgb565a8",root);
    assert(!remove(path));
    uint32_t missing[2]={1,2};
    assert(prism_board_scene_select(&s,1,1300,PRISM_WEATHER_UNKNOWN,true,both2,missing,500)==2);
    assert(pixel(s.canvas[1],280,200)==0x781f && pixel(s.canvas[1],380,300)==0xffff);
    assert(pixel(s.canvas[0],280,200)==0x781f && pixel(s.canvas[0],380,300)==0xffff);
    assert(s.live==live && s.peak<=PRISM_BOARD_SCENE_LIMIT);
    /* Recreate the diagnostic file for the older failure checks. */
    FILE *restore=fopen(path,"wb"); assert(restore);
    for(unsigned fr=0;fr<2;fr++) for(unsigned px=0;px<90u*160u;px++) {
        unsigned char p[]={0,(unsigned char)(fr?0xff:0xf8),255};
        assert(fwrite(p,1,3,restore)==3);
    }
    assert(!fclose(restore));

    cancel_at=checkpoint_count+3;
    assert(prism_board_scene_render(&s,1,600,PRISM_WEATHER_UNKNOWN,false,choices,0)==-1);
    assert(pixel(s.canvas[0],0,0)==0x192b);
    prism_board_scene_drop(&s); assert(live==0);
    /* Motion changes geometry without reopening the same cached frame. */
    cancel_at=0;
    prism_scene_sprite_t original=m.sprites[2], *pet=&m.sprites[2];
    pet->motion=PRISM_MOTION_PATH; pet->anchor_x=pet->anchor_y=0;
    pet->key_count=2; pet->loop=PRISM_LOOP_ONCE;
    pet->keys[0]=(prism_scene_key_t){0,375,294,1000,255,PRISM_EASE_IN};
    pet->keys[1]=(prism_scene_key_t){1000,175,294,1000,255,PRISM_EASE_LINEAR};
    assert(prism_board_scene_init(&s,&m,&io));
    assert(prism_board_scene_render(&s,0,600,PRISM_WEATHER_UNKNOWN,false,choices,0)==1);
    assert(pixel(s.canvas[0],420,300)==0x07e0 && pixel(s.canvas[0],370,300)==0x8df2);
    old_reads=reads;
    assert(prism_board_scene_render(&s,1,600,PRISM_WEATHER_UNKNOWN,false,choices,250)==1);
    assert(reads==old_reads && pixel(s.canvas[1],420,300)==0x8df2 &&
           pixel(s.canvas[1],370,300)==0x07e0);
    assert(prism_board_scene_render(&s,0,600,PRISM_WEATHER_UNKNOWN,false,choices,1000)==1);
    assert(pixel(s.canvas[0],180,300)==0x07e0);
    assert(prism_board_scene_render(&s,1,600,PRISM_WEATHER_UNKNOWN,false,choices,1250)==0);
    assert(reads==old_reads);
    prism_board_scene_drop(&s); assert(live==0); m.sprites[2]=original;
    assert(prism_board_scene_init(&s,&m,&io));
    fail_at=count+1;
    assert(prism_board_scene_render(&s,0,600,PRISM_WEATHER_UNKNOWN,false,choices,0)==-1);
    prism_board_scene_drop(&s); assert(live==0);
    fail_at=0; assert(prism_board_scene_init(&s,&m,&io));
    snprintf(path,sizeof(path),"%s/layers/ly-person.rgb565a8",root); assert(!remove(path));
    assert(prism_board_scene_render(&s,0,600,PRISM_WEATHER_UNKNOWN,false,choices,0)==-1);
    prism_board_scene_drop(&s); assert(live==0);
    return 0;
}
"""
class BoardScene(unittest.TestCase):
    @unittest.skipUnless(shutil.which("cc"),"host C compiler required")
    def test_pixels_lifetime_cancel_oom(self):
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp); fixture=make(root)
            with self.assertRaises(FileExistsError): make(root)
            source=root/"test.c"; source.write_text(HARNESS)
            binary=root/"test"
            theme=ROOT/"common/theme"; gfx=ROOT/"common/gfx"
            subprocess.run(["cc","-std=c11","-Wall","-Wextra","-Werror","-I",str(theme),
                "-I",str(gfx),str(source),str(theme/"prism_theme_scene.c"),
                str(theme/"prism_scene_board.c"),str(gfx/"prism_2d.c"),"-o",str(binary)],check=True)
            subprocess.run([str(binary),str(fixture)],check=True)

if __name__=="__main__": unittest.main()
