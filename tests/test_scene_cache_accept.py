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

class RecoveryWindow(unittest.TestCase):
    def test_reuse_after_reallocation_not_only_idle_window(self):
        from unittest.mock import patch
        import copy
        def snap(ids=(1,1),decoded=917280,evictions=0,hits=2,frames=10):
            return {"CODEC":{"cache_bytes":decoded,"stream_bytes":917472,
                              "cache_evictions":evictions,"block_hits":hits,"reuse":0},
                    "SCENE":{"person_id":ids[0],"pet_id":ids[1],
                             "person_frame_bytes":LARGE if ids[0]==2 else 12288,
                             "pet_frame_bytes":LARGE if ids[1]==2 else 12288,
                             "person_frames":frames,"pet_frames":frames,
                             "live":2600000,"peak":3131704},
                    "THEME":{"switches":1}}
        names=["day","night","warm","person-large","pet-large","large-hold","person-small","pet-small","rewarm"]
        states=[snap(),snap(),snap(),snap((2,1)),snap((2,2),0,1,54),
                snap((2,2),0,1,54,20),snap((1,2),794430,1,58,30),
                snap((1,1),794430,1,62,40),snap((1,1),794430,1,62,50)]
        cases=[]
        for i,(name,end) in enumerate(zip(names,states)):
            cases.append(dict(name=name,result="PASS",start=states[max(0,i-1)],end=end,selected=end))
        r=dict(fixture_schema="s31-cache-pressure-v1",expected_rate=96000,counts=[2,2],restored=True,cases=cases)
        with patch("s31_scene_cache_accept.checks",return_value=[]):
            self.assertEqual(evaluate(r),[])
            # No reuse after the rebuilt arena must still fail.
            bad=copy.deepcopy(r)
            for c in bad["cases"][6:]:
                for k in ("start","selected","end"):c[k]["CODEC"]["block_hits"]=54
            self.assertIn("decoded/compressed cache reuse not observed after recovery",evaluate(bad))
