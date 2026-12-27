"""Offline composition of user-exported schema 2 resources and strict C gate."""
from pathlib import Path
import json
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/"tools"))
from make_s31_scene_fixture import make
from build_fairy_actor_library import combine

HARNESS=r"""
#include "prism_theme_scene.h"
#include "prism_scene_board.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static bool check(void *ctx,const char *path,uint32_t bytes) {
    char full[1024]; snprintf(full,sizeof(full),"%s/%s",(char*)ctx,path);
    FILE *f=fopen(full,"rb"); if(!f) return false;
    bool ok=!fseek(f,0,SEEK_END) && ftell(f)==(long)bytes; fclose(f); return ok;
}
int main(int argc,char **argv) {
    assert(argc==2);
    char path[1024],data[16384]; snprintf(path,sizeof(path),"%s/manifest.json",argv[1]);
    FILE *f=fopen(path,"rb"); assert(f); size_t n=fread(data,1,sizeof(data),f); fclose(f);
    prism_scene_manifest_t m,scratch;
    assert(prism_scene_parse_scratch(data,n,&m,&scratch));
    assert(!strcmp(m.id,"prism.fairy"));
    assert(m.actor_count[0]==4 && m.actor_count[1]==2);
    assert(prism_scene_check_assets(&m,check,argv[1]));
    uint32_t bound;
    assert(prism_scene_desktop_cache_for(&m,PRISM_BOARD_SCENE_LIMIT-2u*PRISM_SCENE_BG_BYTES,&bound));
    prism_scene_plan_t p;
    for(unsigned person=1;person<=4;person++) for(unsigned pet=1;pet<=2;pet++) {
        uint32_t choices[2]={person,pet};
        assert(prism_scene_plan_selected(&m,600,PRISM_WEATHER_UNKNOWN,false,choices,&p));
        assert(p.sprite_mask!=0);
    }
    return 0;
}
"""
class FairyLibrary(unittest.TestCase):
    @unittest.skipUnless(shutil.which("cc"),"host C compiler required")
    def test_combined_package_strict_parser_and_asset_sizes(self):
        with tempfile.TemporaryDirectory() as temp:
            root=Path(temp); a=make(root/"a"); b=make(root/"b")
            result=combine(a,[a,b],[b],root/"new")
            self.assertEqual(len(json.loads((result/"actor-index.json").read_text())["person"]),4)
            self.assertEqual(json.loads((a/"manifest.json").read_text())["id"],"prism.fairy")
            with self.assertRaises(FileExistsError): combine(a,[a],[b],result)
            c=root/"check.c"; c.write_text(HARNESS)
            bin=root/"check"; theme=ROOT/"common/theme"; gfx=ROOT/"common/gfx"
            subprocess.run(["cc","-std=c11","-Wall","-Wextra","-Werror","-I",str(theme),"-I",str(gfx),
                            str(c),str(theme/"prism_theme_scene.c"),"-o",str(bin)],check=True)
            subprocess.run([str(bin),str(result)],check=True)

    def test_reject_limit_missing_path_and_timeline(self):
        with tempfile.TemporaryDirectory() as temp:
            root=Path(temp); a=make(root/"a"); b=make(root/"b")
            out=root/"new"
            with self.assertRaises(ValueError): combine(a,[a]*5,[b],out)
            self.assertFalse(out.exists())
            manifest=b/"manifest.json"; doc=json.loads(manifest.read_text())
            layer=doc["layers"][0]; saved=layer["path"]
            layer["path"]="../bad"; manifest.write_text(json.dumps(doc))
            with self.assertRaises(ValueError): combine(a,[b],[a],out)
            self.assertFalse(out.exists())
            layer["path"]=saved
            doc["timeline"]=[[0,"backgrounds/bg-night.rgb565",0,0,1]]
            doc.pop("sky"); manifest.write_text(json.dumps(doc))
            with self.assertRaises(ValueError): combine(a,[b],[a],out)
            self.assertFalse(out.exists())

if __name__=="__main__": unittest.main()
