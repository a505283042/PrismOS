"""Host tests for PRSC/1 compiler and C parser; synthetic assets only."""
import copy
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'tools'))
from prepare_scene_layers import compile_layout,default_layout,prac

def asti(path,w,h,cf):
    size=w*h*(3 if cf==4 else 2)
    path.write_bytes(struct.pack('<4sHHHBBI',b'ASTI',1,w,h,cf,0,size)+bytes(size))

def fixture(source):
    source.mkdir()
    raw=bytearray(struct.pack('<4sHHHBB',b'PRAC',1,460,460,2,5))
    for k in range(2):
        raw.extend(struct.pack('<hhB3x',330+60*k,355,10))
        for state in range(5):
            raw.extend(struct.pack('<HHHhh',24,24,2,12,24))
            for frame in range(2):asti(source/f'a{k}_{state}_{frame:03}.asti',24,24,4)
    (source/'scene.prac').write_bytes(raw)
    for name in ('sky','moon','day','night'):asti(source/(name+'.asti'),460,460,3)
    asti(source/'light.asti',48,32,4)
    return {'schema':'prismos-scene/1','screen':[460,460],'layers':[
        {'type':'background','day':'sky.asti','night':'moon.asti'},
        {'type':'shadow','position':[280,345],'size':[60,12],'color':'#123456','opacity':48},
        {'type':'actor','slot':0,'prefix':'a0','position':[310,350]},
        {'type':'actor','slot':1,'prefix':'a1','position':[400,350]},
        {'type':'image','position':[200,100],'size':[48,32],'visibility':'night','night':'light.asti'}
    ]}

class SceneResourceTest(unittest.TestCase):
    def test_compiler_and_parser(self):
        with tempfile.TemporaryDirectory() as d:
            p=Path(d);src=p/'source';layout=fixture(src)
            before={f.name:f.read_bytes() for f in src.iterdir()}
            result=compile_layout(src,p/'patch',layout)
            self.assertEqual(result['layers'],5)
            self.assertEqual(result['manifest_bytes'],576)
            self.assertEqual(result['overlay_pixel_bytes'],4608)
            self.assertEqual(before,{f.name:f.read_bytes() for f in src.iterdir()})
            exe=p/('scene.exe' if os.name=='nt' else 'scene')
            r=ROOT/'systems/zephyr/ui/launcher'
            subprocess.run([os.environ.get('CC','cc'),'-std=c11','-Wall','-Wextra','-Werror',
                            '-I'+str(r),str(r/'prism_scene_resource.c'),str(ROOT/'tests/prism_scene_resource_test.c'),'-o',str(exe)],check=True)
            subprocess.run([str(exe),str(p/'patch/scene.prsc')],check=True)
            shadows=compile_layout(src,p/'shadows',shadows=True)
            self.assertEqual(shadows['overlay_pixel_bytes'],0)
            self.assertEqual(shadows['layers'],5)
            for key,value in [('prefix','../a0'),('position',[461,0]),('slot',1)]:
                broken=copy.deepcopy(layout);broken['layers'][2][key]=value
                with self.assertRaises(ValueError):compile_layout(src,p/'bad',broken)
                self.assertFalse((p/'bad').exists())
            with self.assertRaises(ValueError):compile_layout(src,src/'bad',default_layout(prac(src)))
            (src/'light.asti').write_bytes(b'bad')
            with self.assertRaises(ValueError):compile_layout(src,p/'bad',layout)

if __name__=='__main__':unittest.main()
