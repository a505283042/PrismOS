"""PRAP compiler and actual C parser cross-format regression."""
import pathlib, subprocess, sys, tempfile, unittest, struct, os
ROOT=pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'tools'))
from prepare_animation_pack import compile_packs, HEADER_SIZE
from test_prism_scene_resource import fixture

class AnimationPack(unittest.TestCase):
    def test_compiler_and_parser(self):
        with tempfile.TemporaryDirectory() as d:
            p=pathlib.Path(d); src=p/'src'; fixture(src)
            # Exercise variable clip geometry/count and preserve exact ASTI bytes.
            raw=bytearray((src/'scene.prac').read_bytes())
            struct.pack_into('<HHHhh',raw,20,32,16,3,16,16)
            (src/'scene.prac').write_bytes(raw)
            for i in range(3):
                size=32*16*3
                (src/f'a0_0_{i:03}.asti').write_bytes(struct.pack('<4sHHHBBI',b'ASTI',1,32,16,4,0,size)+bytes([i])*size)
            before={f.name:f.read_bytes() for f in src.iterdir()}
            rep=compile_packs(src,p/'pack')
            self.assertEqual(rep['files'][0]['frames'],11)
            self.assertEqual(before,{f.name:f.read_bytes() for f in src.iterdir()})
            for slot in range(2):
                data=(p/'pack'/f'a{slot}.prap').read_bytes()
                self.assertEqual(data[HEADER_SIZE:],b''.join(f.read_bytes() for f in sorted(src.glob(f'a{slot}_*.asti'))))
            r=ROOT/'systems/zephyr/ui/launcher'; c=p/'check.c'
            c.write_text(r'''
#include "prism_animation_pack.h"
#include <assert.h>
#include <stdio.h>
int main(int argc,char **argv){
    assert(argc==3);
    uint8_t scene_raw[128],header[PRISM_PACK_HEADER];prism_scene_t scene;
    FILE *f=fopen(argv[1],"rb");assert(f && fread(scene_raw,1,128,f)==128);fclose(f);
    assert(prism_scene_parse(&scene,scene_raw,128));
    f=fopen(argv[2],"rb");assert(f && fread(header,1,sizeof(header),f)==sizeof(header));
    assert(!fseek(f,0,SEEK_END));long size=ftell(f);fclose(f);
    prism_pack_index_t v;uint32_t off,n;
    assert(prism_pack_parse(&v,header,sizeof(header),size,&scene.actors[0],0));
    assert(prism_pack_frame(&v,0,2,&off,&n));
    assert(n==1552 && off==56+2*1552);
    assert(prism_pack_frame(&v,1,0,&off,&n) && off==56+3*1552 && n==1744);
    assert(!prism_pack_frame(&v,0,3,&off,&n));
    assert(!prism_pack_frame(&v,5,0,&off,&n));
    assert(!prism_pack_parse(&v,header,sizeof(header),size-1,&scene.actors[0],0));
    assert(!prism_pack_parse(&v,header,sizeof(header),size,&scene.actors[0],1));
    header[16]^=1;assert(!prism_pack_parse(&v,header,sizeof(header),size,&scene.actors[0],0));
    return 0;
}
''')
            exe=p/('test.exe' if os.name=='nt' else 'test')
            subprocess.run([os.environ.get('CC','cc'),'-std=c11','-Wall','-Wextra','-Werror','-I'+str(r),str(c),str(r/'prism_actor_runtime.c'),'-o',str(exe)],check=True)
            subprocess.run([str(exe),str(src/'scene.prac'),str(p/'pack/a0.prap')],check=True)
            (src/'a1_2_001.asti').write_bytes(b'bad')
            with self.assertRaises(ValueError):compile_packs(src,p/'bad')
            self.assertFalse((p/'bad').exists())

if __name__=='__main__':unittest.main()
