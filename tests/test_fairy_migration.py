"""Legacy conversion and state-exclusive planner tests using synthetic inputs."""
import ctypes as C
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest
import zipfile
import test_theme_scene as contract
from test_theme_scene import Manifest, Plan
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"tools"))
from migrate_fairy_assets import migrate, scan, ASTI, PRAP, CLIP


def fixture(root, packed=False):
    root.mkdir()
    for name,color in (("day",0x1234),("night",0x4321)):
        data=struct.pack("<H",color)*(460*460)
        (root/(name+".asti")).write_bytes(ASTI.pack(b"ASTI",1,460,460,3,0,len(data))+data)
    prac=bytearray(struct.pack("<4sHHHBB",b"PRAC",1,460,460,2,5))
    for slot in range(2):
        prac.extend(struct.pack("<hhB3x",100+100*slot,300,8))
        frames=[]
        for state in range(5):
            prac.extend(struct.pack("<HHHhh",2,2,2,1,2))
            for i in range(2):
                payload=bytes([1+state,2+i,3,4,5,6,7,8,9,10,11,12])
                frame=ASTI.pack(b"ASTI",1,2,2,4,0,12)+payload
                frames.append(frame)
                if not packed:
                    (root/f"a{slot}_{state}_{i:03}.asti").write_bytes(frame)
        if packed:
            raw=b"".join(frames)
            (root/f"a{slot}.prap").write_bytes(PRAP.pack(b"PRAP",1,56,5,slot,0,56+len(raw))+CLIP.pack(2,2,2,0)*5+raw)
    (root/"scene.prac").write_bytes(prac)


class MigrationTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        contract.SceneTest.setUpClass()
        cls.addClassCleanup(contract.SceneTest.doClassCleanups)
        cls.parse=contract.SceneTest.parse
        cls.plan=contract.SceneTest.plan_selected

    def validate(self, path):
        data=(path/"manifest.json").read_bytes()
        m=Manifest()
        self.assertTrue(self.parse(C.create_string_buffer(data),len(data),C.byref(m)))
        for minute,playing,expected in ((600,False,0b001001),(1300,False,0b100100),
                                        (120,False,0b100100),(600,True,0b010010),(1300,True,0b010010)):
            plan=Plan()
            self.assertTrue(self.plan(C.byref(m),minute,0,playing,(C.c_uint32*2)(1,1),C.byref(plan)))
            self.assertEqual(plan.sprite_mask,expected)
        self.assertEqual((m.sprites[0].x,m.sprites[0].y),(99,298))
        self.assertEqual((path/"layers/ly-1-1-idle.rgb565a8").read_bytes()[:12],bytes([1,2,9,3,4,10,5,6,11,7,8,12]))

    def test_asti_zip_and_prap_equivalent(self):
        with tempfile.TemporaryDirectory() as t:
            t=Path(t)
            fixture(t/"asti");fixture(t/"pack",True)
            with zipfile.ZipFile(t/"legacy.zip","w") as z:
                for item in (t/"asti").iterdir():
                    z.write(item,"prism/themes/fairy/"+item.name)
            a=migrate(t/"legacy.zip",t/"a")
            b=migrate(t/"pack",t/"b")
            self.validate(a);self.validate(b)
            for f in a.rglob("*"):
                if f.is_file():
                    self.assertEqual(f.read_bytes(),(b/f.relative_to(a)).read_bytes())

    def test_corruption_and_nonoverwriting(self):
        with tempfile.TemporaryDirectory() as t:
            t=Path(t);fixture(t/"src",True)
            migrate(t/"src",t/"a")
            with self.assertRaises(ValueError):
                migrate(t/"src",t/"a")
            pack=t/"src/a1.prap"
            pack.write_bytes(pack.read_bytes()[:-1])
            with self.assertRaises(ValueError):
                migrate(t/"src",t/"bad")
            self.assertFalse((t/"bad").exists())

    def test_raw_catalog_and_variants(self):
        try:
            from PIL import Image
        except ImportError:
            self.skipTest("Pillow unavailable")
        with tempfile.TemporaryDirectory() as t:
            t=Path(t);fixture(t/"src");(t/"raw").mkdir()
            for name in ("201101","BOBO"):
                for action in ("stand","joy","sad"):
                    for i in (0,1):
                        im=Image.new("RGBA",(5+i,12),(0,0,0,0))
                        im.putpixel((2,11),(255,0,0,255))
                        im.save(t/"raw"/f"{name}-{action}_{i}.png")
            catalog=scan(t/"raw")
            self.assertEqual((catalog["character_count"],catalog["image_count"]),(2,12))
            out=migrate(t/"src",t/"out",t/"raw",["201101"],["BOBO"])
            data=(out/"manifest.json").read_bytes()
            m=Manifest()
            self.assertTrue(self.parse(C.create_string_buffer(data),len(data),C.byref(m)))
            self.assertEqual(list(m.actor_count),[2,2])
            for playing,minute in ((False,600),(True,600),(False,1300)):
                plan=Plan()
                self.assertTrue(self.plan(C.byref(m),minute,0,playing,(C.c_uint32*2)(2,1),C.byref(plan)))
                self.assertEqual(plan.sprite_mask.bit_count(),2)
            index=json.loads((out/"actor-index.json").read_text())
            self.assertEqual(index["person"][1]["actions"]["sleep"],"sad")
            (t/"raw/201101-sad_1.png").rename(t/"raw/201101-sad_2.png")
            with self.assertRaises(ValueError):
                migrate(t/"src",t/"bad",t/"raw",["201101"])


if __name__=="__main__":
    unittest.main()
