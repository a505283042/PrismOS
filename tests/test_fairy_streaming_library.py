"""Dynamic PAL/PAC format, bounded cache, rollback and all-actor importer."""
from pathlib import Path
import json
import shutil
import subprocess
import sys
import tempfile
import unittest
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/"tools"))
from make_fairy_streaming_fixture import make
from build_fairy_streaming_library import build
from test_fairy_migration import fixture

HARNESS=r"""
#include "prism_scene_board.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static size_t live,peak,reads;
static const char *root;
static bool fail_frame;
static void *alloc(void *c,size_t n) {
    (void)c; size_t *p=malloc(n+sizeof(*p)); assert(p); *p=n;live+=n;
    if(live>peak)peak=live;
    return p+1;
}
static void release(void *c,void *p) {
    (void)c;size_t *a=(size_t*)p-1;live-=*a;free(a);
}
static size_t read_file(const char *name,void *dst,size_t n) {
    char path[1024];snprintf(path,sizeof(path),"%s/%s",root,name);
    FILE *f=fopen(path,"rb");assert(f);size_t got=fread(dst,1,n,f);fclose(f);return got;
}
static bool read_range(void *c,const char *name,uint32_t total,uint32_t offset,uint8_t *p,size_t n) {
    (void)c;
    if(fail_frame && strstr(name,"ly-1-46-")) return false;
    char path[1024];snprintf(path,sizeof(path),"%s/%s",root,name);
    FILE *f=fopen(path,"rb");if(!f)return false;
    bool ok=!fseek(f,0,SEEK_END)&&ftell(f)==(long)total&&!fseek(f,offset,SEEK_SET)&&fread(p,1,n,f)==n;
    fclose(f);reads++;return ok;
}
static bool checkpoint(void *c) {(void)c;return true;}
static unsigned pixel(const uint8_t *b,unsigned x,unsigned y) {
    b+=(y*460+x)*2;return b[0]+256u*b[1];
}
static unsigned color(unsigned slot,unsigned id,unsigned state) {return 0x8000+slot*0x1000+id*8+state;}
static bool actor(unsigned slot,unsigned id,prism_scene_sprite_t c[3]) {
    char path[64];uint8_t data[PRISM_BOARD_ACTOR_BYTES];snprintf(path,sizeof(path),"actors/a-%u-%u.pac",slot,id);
    return read_file(path,data,sizeof(data))==sizeof(data)&&prism_board_library_actor(data,sizeof(data),slot,id,c);
}
int main(int argc,char **argv) {
    assert(argc==2);root=argv[1];
    uint8_t hdr[12];uint32_t counts[2];assert(read_file("actors/library.pal",hdr,12)==12);
    assert(prism_board_library_header(hdr,12,counts));assert(counts[0]==48&&counts[1]==12);
    hdr[7]=1;assert(!prism_board_library_header(hdr,12,counts));hdr[7]=0;
    char data[16384];size_t n=read_file("manifest.json",data,sizeof(data));
    prism_scene_manifest_t m,scratch;assert(prism_scene_parse_scratch(data,n,&m,&scratch));
    assert(prism_board_library_base(&m));
    prism_scene_sprite_t c[3];assert(actor(1,48,c));
    uint8_t desc[48];assert(read_file("actors/a-1-48.pac",desc,48)==48);
    assert(!prism_board_library_actor(desc,48,2,48,c));
    desc[16]=0;desc[17]=0;assert(!prism_board_library_actor(desc,48,1,48,c));
    assert(actor(1,48,c));
    const prism_board_scene_io_t io={NULL,alloc,release,read_range,checkpoint};
    prism_board_scene_t s;uint32_t choices[2]={1,1};assert(prism_board_scene_init(&s,&m,&io));
    assert(prism_board_scene_render(&s,0,600,PRISM_WEATHER_UNKNOWN,false,choices,0)==1);
    assert(pixel(s.canvas[0],320,300)==color(1,1,0));
    size_t old_reads=reads;
    assert(prism_board_scene_replace_actor(&s,&m,1,c,1,600,PRISM_WEATHER_UNKNOWN,false,0)==1);
    assert(reads==old_reads+1);assert(pixel(s.canvas[1],320,300)==color(1,48,0));
    assert(pixel(s.canvas[0],320,300)==color(1,1,0)); /* front untouched */
    assert(pixel(s.canvas[1],360,300)==color(2,1,0));
    assert(actor(2,12,c));assert(prism_board_scene_replace_actor(&s,&m,2,c,0,600,PRISM_WEATHER_UNKNOWN,false,0)==1);
    assert(pixel(s.canvas[0],320,300)==color(1,48,0));assert(pixel(s.canvas[0],360,300)==color(2,12,0));
    assert(actor(1,46,c));fail_frame=true;
    assert(prism_board_scene_replace_actor(&s,&m,1,c,1,600,PRISM_WEATHER_UNKNOWN,false,0)==2);
    assert(pixel(s.canvas[1],320,300)==color(1,48,0));assert(pixel(s.canvas[0],320,300)==color(1,48,0));
    assert(pixel(s.canvas[1],360,300)==color(2,12,0));
    fail_frame=false;
    assert(prism_board_scene_replace_actor(&s,&m,2,NULL,0,1300,PRISM_WEATHER_UNKNOWN,true,0)==2);
    assert(pixel(s.canvas[0],320,300)==color(1,48,1));assert(pixel(s.canvas[0],360,300)==color(2,12,1));
    assert(prism_board_scene_render(&s,1,1300,PRISM_WEATHER_UNKNOWN,false,choices,0)==1);
    assert(pixel(s.canvas[1],320,300)==color(1,48,2));
    /* Sweep all IDs across both banks, constant active manifest size and pixel budget. */
    for(unsigned id=1;id<=48;id++) {
        assert(actor(1,id,c));
        assert(prism_board_scene_replace_actor(&s,&m,1,c,id%2,600,PRISM_WEATHER_UNKNOWN,false,0)==1);
        assert(m.sprite_count==6);assert(s.live==live);assert(live<1400000);
    }
    assert(peak<1400000);prism_board_scene_drop(&s);assert(live==0);
    puts("PASS: 48 actor selections, independent pet, rollback, bounded live and cleanup");
}
"""


class StreamingTest(unittest.TestCase):
    @unittest.skipUnless(shutil.which("cc"),"host C compiler required")
    def test_descriptor_render_rollback_and_sweep(self):
        with tempfile.TemporaryDirectory() as t:
            t=Path(t);pack=make(t)
            theme=ROOT/"common/theme";gfx=ROOT/"common/gfx"
            c=t/"h.c";c.write_text(HARNESS);exe=t/"h"
            subprocess.run(["cc","-std=c11","-Wall","-Wextra","-Werror","-I",str(theme),"-I",str(gfx),
                str(c),str(theme/"prism_scene_board.c"),str(theme/"prism_theme_scene.c"),
                str(gfx/"prism_2d.c"),"-o",str(exe)],check=True)
            subprocess.run([str(exe),str(pack)],check=True)

    def test_full_import_and_override(self):
        try:
            from PIL import Image
        except ImportError:
            self.skipTest("Pillow unavailable")
        with tempfile.TemporaryDirectory() as t:
            t=Path(t);fixture(t/"legacy");raw=t/"raw";raw.mkdir()
            im=Image.new("RGBA",(8,8),(0,0,0,0));im.putpixel((3,7),(20,40,60,255))
            for n in [str(200000+i) for i in range(12)]+["BOBO"]:
                for action in ("stand","joy","sad"):
                    im.save(raw/f"{n}-{action}_0.png")
            for n in ("skunk","wildpig"):
                im.save(raw/f"boss-{n}-stand_0.png")
            report=build(t/"legacy",raw,t/"out",people=["BOBO"])
            self.assertEqual((report["person"],report["pet"],report["raw_actor_count"]),(14,3,15))
            manifest=json.loads((t/"out/manifest.json").read_text())
            self.assertEqual(len(manifest["layers"]),6)
            self.assertTrue((t/"out/actors/a-1-14.pac").is_file())
            index=json.loads((t/"out/actor-index.json").read_text())
            self.assertEqual(index["pet"][1]["actions"]["sleep"],"stand")
            with self.assertRaises(ValueError): build(t/"legacy",raw,t/"out")
            (raw/"200000-sad_0.png").unlink()
            with self.assertRaises(ValueError): build(t/"legacy",raw,t/"bad")
            self.assertFalse((t/"bad").exists())

if __name__=="__main__": unittest.main()
