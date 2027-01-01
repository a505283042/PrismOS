import contextlib
import io
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/"tools"))
from make_fairy_action_fixture import actions
from audit_fairy_scene_pack import audit,fingerprint,decode,pixel
from s31_scene_cache_accept import make,install,restore,read,write,fixture_ok,evaluate,REL,BACKUP,USED,LIMIT,WARM,PRESSURE,LARGE
class CachePressure(unittest.TestCase):
    def test_real_geometry_and_install_restore(self):
        with tempfile.TemporaryDirectory() as t,contextlib.redirect_stdout(io.StringIO()):
            t=Path(t);src,a=make(t/"fixture");self.assertTrue(fixture_ok(a));self.assertLess(WARM,LIMIT);self.assertGreater(PRESSURE,LIMIT)
            sd=t/"sd";old=actions(sd)
            original=audit(old,True);write(t/"orig.json",original)
            install(t/"fixture",sd,t/"orig.json",t/"install.json")
            installed=read(t/"install.json");self.assertEqual(installed["compare_fingerprint"],a["fingerprint"])
            self.assertEqual(fingerprint(old.with_name(BACKUP))[0],original["fingerprint"])
            with self.assertRaises(ValueError):install(t/"fixture",sd,t/"orig.json",t/"install.json")
            restore(sd,t/"install.json",t/"orig.json")
            self.assertEqual(fingerprint(old)[0],original["fingerprint"])
            self.assertEqual(fingerprint(old.with_name(USED))[0],a["fingerprint"])
    def test_missing_evidence(self):
        self.assertTrue(evaluate({}))
    @unittest.skipUnless(shutil.which("cc"),"host C compiler required")
    def test_production_manifest_preflight(self):
        with tempfile.TemporaryDirectory() as t,contextlib.redirect_stdout(io.StringIO()):
            t=Path(t);root,_=make(t/"fixture")
            c=t/"check.c";c.write_text(r"""
#include "prism_scene_board.h"
#include <assert.h>
#include <stdio.h>
static prism_scene_manifest_t m,temp;
int main(int argc,char **argv){
    assert(argc==2);char name[512];uint8_t raw[16384];
    snprintf(name,sizeof(name),"%s/manifest.json",argv[1]);
    FILE *f=fopen(name,"rb");assert(f);size_t n=fread(raw,1,sizeof(raw),f);fclose(f);
    assert(prism_scene_parse_scratch(raw,n,&m,&temp)&&prism_board_library_base(&m));
    for(unsigned k=1;k<=2;k++){
      snprintf(name,sizeof(name),"%s/actors/a-%u-2.pac",argv[1],k);
      f=fopen(name,"rb");assert(f);n=fread(raw,1,sizeof(raw),f);fclose(f);
      assert(prism_board_library_actor(raw,n,k,2,&m.sprites[(k-1)*3]));
    }
    uint32_t bound=0;
    assert(prism_scene_desktop_cache_for(&m,PRISM_BOARD_SCENE_LIMIT-2*PRISM_SCENE_BG_BYTES,&bound));
    printf("large actor preflight passes, bytes=%u\n",bound);return 0;
}""")
            theme=ROOT/"common/theme";gfx=ROOT/"common/gfx"
            exe=t/"check";subprocess.run(["cc","-std=c11","-Wall","-Wextra","-Werror","-I",str(theme),"-I",str(gfx),str(c),str(theme/"prism_scene_board.c"),str(theme/"prism_theme_scene.c"),str(gfx/"prism_2d.c"),"-o",str(exe)],check=True)
            subprocess.run([str(exe),str(root)],check=True)
