"""Portable regression for the production PAL layered renderer (no LVGL/SD timing claims)."""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/"tools"))
from make_fairy_action_fixture import actions as make

HARNESS=r"""
#include "prism_scene_board.h"
#include "prism_anim_governor.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static const char *root;static size_t live,reads;static bool denied,fail;
static void *alloc(void *c,size_t n){(void)c;size_t *p=malloc(n+sizeof(*p));assert(p);*p=n;live+=n;return p+1;}
static void release(void *c,void *p){(void)c;size_t *a=(size_t*)p-1;live-=*a;free(a);}
static size_t file(const char *name,void *dst,size_t n){char path[512];snprintf(path,sizeof(path),"%s/%s",root,name);
    FILE *f=fopen(path,"rb");assert(f);size_t got=fread(dst,1,n,f);fclose(f);return got;}
static bool read(const void *unused,const char *name,uint32_t total,uint32_t offset,uint8_t *dst,size_t n){
    (void)unused;if(denied||(fail&&strstr(name,"ly-1-46-")))return false;
    char path[512];snprintf(path,sizeof(path),"%s/%s",root,name);
    FILE *f=fopen(path,"rb");if(!f)return false;
    bool ok=!fseek(f,0,SEEK_END)&&ftell(f)==(long)total&&!fseek(f,offset,SEEK_SET)&&fread(dst,1,n,f)==n;
    fclose(f);reads++;return ok;}
static bool read_cb(void *c,const char *p,uint32_t t,uint32_t o,uint8_t *d,size_t n){return read(c,p,t,o,d,n);}
static bool checkpoint(void *c){(void)c;return !denied;}
static prism_board_surface_t *front(prism_board_scene_t *s,unsigned k){return &s->surfaces[k][s->shown[k]];}
static unsigned color(prism_board_surface_t *a){return a->pixels[0]+256u*a->pixels[1];}
static unsigned expected(unsigned slot,unsigned id,unsigned state){return 0x8000+slot*0x1000+id*8+state;}
static bool actor(unsigned slot,unsigned id,prism_scene_sprite_t c[3]){
    char path[64];uint8_t raw[48];snprintf(path,sizeof(path),"actors/a-%u-%u.pac",slot,id);
    return file(path,raw,48)==48&&prism_board_library_actor(raw,48,slot,id,c);}
int main(int argc,char **argv){
    assert(argc==2);root=argv[1];
    static prism_scene_manifest_t m,scratch;char raw[16384];size_t n=file("manifest.json",raw,sizeof(raw));
    assert(prism_scene_parse_scratch(raw,n,&m,&scratch)&&prism_board_library_base(&m));
    prism_board_scene_t s;const prism_board_scene_io_t io={NULL,alloc,release,read_cb,checkpoint};
    uint32_t chosen[2]={1,1};assert(prism_board_scene_init_layered(&s,&m,&io));
    assert(prism_board_scene_render(&s,0,600,PRISM_WEATHER_UNKNOWN,false,chosen,0)==1);
    assert(!s.canvas[0]&&!s.canvas[1]&&!s.background);
    assert(color(front(&s,0))==0x1234&&color(front(&s,1))==expected(1,1,0));
    prism_board_surface_t *a=front(&s,1);uint8_t *old=a->pixels;
    assert(a->pixels[a->w*a->h*2]==255);
    size_t before=reads;prism_board_scene_prefetch(&s);prism_board_scene_prefetch(&s);
    assert(s.prefetch_reads==2&&reads==before+2);assert(a->pixels==old&&color(a)==expected(1,1,0));
    before=reads;prism_board_scene_prefetch(&s);assert(reads==before);
    assert(prism_board_scene_render(&s,1,600,PRISM_WEATHER_UNKNOWN,false,chosen,500)==1);
    assert(reads==before&&s.prefetch_hits>=2&&color(front(&s,1))==expected(1,1,0)+1);
    assert(color(a)==expected(1,1,0)); /* old published pixels not overwritten */
    s.actor_mask=1;
    unsigned pet=front(&s,2)->frame;assert(prism_board_scene_render(&s,0,600,PRISM_WEATHER_UNKNOWN,false,chosen,1000)==1);
    assert(front(&s,2)->frame==pet&&front(&s,1)->frame==0);
    s.actor_mask=3;
    prism_scene_sprite_t c[3];assert(actor(1,48,c));
    assert(prism_board_scene_replace_actor(&s,&m,1,c,1,600,PRISM_WEATHER_UNKNOWN,false,0)==1);
    assert(color(front(&s,1))==expected(1,48,0));
    assert(actor(1,46,c));fail=true;
    assert(prism_board_scene_replace_actor(&s,&m,1,c,0,600,PRISM_WEATHER_UNKNOWN,false,0)==2);
    assert(color(front(&s,1))==expected(1,48,0));fail=false;
    assert(actor(2,12,c));assert(prism_board_scene_replace_actor(&s,&m,2,c,0,600,PRISM_WEATHER_UNKNOWN,false,0)==1);
    assert(color(front(&s,2))==expected(2,12,0));
    assert(prism_board_scene_render(&s,1,1300,PRISM_WEATHER_UNKNOWN,false,chosen,0)==1);
    assert(color(front(&s,0))==0x4321&&color(front(&s,1))==expected(1,48,2));
    /* Optional PAD action and interaction share unchanged portable scheduler. */
    assert(actor(1,1,c));assert(prism_board_scene_replace_actor(&s,&m,1,c,0,600,PRISM_WEATHER_UNKNOWN,false,0)==1);
    uint8_t pad[PRISM_ACTION_FILE_MAX];n=file("actors/a-1-1.pad",pad,sizeof(pad));
    prism_action_catalog_t cat;assert(prism_action_parse(pad,n,1,1,&cat));
    prism_scene_sprite_t action;assert(prism_action_sprite(&cat,1,&action));
    assert(prism_board_scene_action(&s,1,1,&action,0));
    assert(prism_board_scene_render(&s,1,600,PRISM_WEATHER_UNKNOWN,false,chosen,0)==1);
    assert(!strcmp(front(&s,1)->path,action.path));
    assert(s.peak<=PRISM_BOARD_SCENE_LIMIT && s.live==live);
    denied=true;prism_board_scene_prefetch(&s);denied=false;
    prism_board_scene_drop(&s);assert(!live);
    /* Old 5/2 FPS assets can run at the NEW 10 FPS runtime cadence. */
    assert(prism_board_runtime_fps(1,0)==0);
    assert(prism_board_runtime_fps(1,5)==5);
    assert(prism_board_runtime_fps(20,5)==10);
    c[0].frames=20;c[0].fps=prism_board_runtime_fps(c[0].frames,2);
    assert(prism_scene_frame_at(&c[0],99)==0);
    assert(prism_scene_frame_at(&c[0],100)==1);
    assert(prism_scene_frame_at(&c[0],1900)==19);
    assert(prism_scene_frame_at(&c[0],2000)==0);
    assert(prism_anim_target_fps(PR_ANIM_NORMAL,PRISM_BOARD_NORMAL_FPS)==10);
    assert(prism_anim_target_fps(PR_ANIM_PROTECT,PRISM_BOARD_NORMAL_FPS)==5);
    assert(prism_anim_target_fps(PR_ANIM_WARNING,PRISM_BOARD_NORMAL_FPS)==0);
    assert(prism_anim_target_fps(PR_ANIM_CRITICAL,PRISM_BOARD_NORMAL_FPS)==0);
    prism_anim_governor_t g={0};prism_anim_begin(&g,0,100);
    assert(prism_anim_update(&g,2,101)&&prism_anim_hold(g.mode));
    assert(!prism_anim_update(&g,0,200)&&prism_anim_hold(g.mode));
    assert(!prism_anim_update(&g,0,449));assert(prism_anim_update(&g,0,450)&&!prism_anim_hold(g.mode));
    puts("PASS stable PAL planar pixels, two independent banks, no canvas, prefetch, stagger, rollback, day/night, PAD, zero live, QoS hysteresis");
}
"""

class StableRuntime(unittest.TestCase):
    @unittest.skipUnless(shutil.which("cc"),"host C compiler required")
    def test_layered(self):
        with tempfile.TemporaryDirectory() as t:
            t=Path(t); pack=make(t)
            # make_fairy_action_fixture.make returns the base scene directory.
            if pack is None: pack=t/"aster/themes/prism.fairy"
            theme=ROOT/"common/theme";gfx=ROOT/"common/gfx"
            c=t/"h.c";c.write_text(HARNESS);exe=t/"h"
            subprocess.run(["cc","-std=c11","-Wall","-Wextra","-Werror","-I",str(theme),"-I",str(gfx),
                            "-I",str(ROOT/"systems/zephyr/ui/launcher"),str(c),
                            str(theme/"prism_scene_board.c"),str(theme/"prism_theme_scene.c"),
                            str(gfx/"prism_2d.c"),"-o",str(exe)],check=True)
            subprocess.run([str(exe),str(pack)],check=True)
