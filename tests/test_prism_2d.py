"""Platform-independent 2D compositor gate; not a physical LCD benchmark."""
import ctypes as C
from pathlib import Path
import random
import shutil
import struct
import subprocess
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[1]
U8=C.POINTER(C.c_uint8)
RGB565, RGB565A8, BGRA=1,2,3

class Rect(C.Structure):
    _fields_=[(n,C.c_int32) for n in ("x","y","w","h")]
    def __iter__(self):
        return iter((self.x,self.y,self.w,self.h))

class Bitmap(C.Structure):
    _fields_=[("pixels",U8),("bytes",C.c_size_t),("stride",C.c_size_t),
              ("width",C.c_uint32),("height",C.c_uint32),("format",C.c_int)]

class Target(C.Structure):
    _fields_=Bitmap._fields_[:-1]

class Layer(C.Structure):
    _fields_=[("bitmap",Bitmap),("x",C.c_int32),("y",C.c_int32),
              ("opacity",C.c_uint8),("restore_background",C.c_bool),
              ("width",C.c_uint32),("height",C.c_uint32)]

class Scene(C.Structure):
    _fields_=[("background",Bitmap),("layers",C.POINTER(Layer)),("count",C.c_size_t)]

class Damage(C.Structure):
    _fields_=[("width",C.c_uint32),("height",C.c_uint32),("count",C.c_size_t),("rects",Rect*16)]

class Stamp(C.Structure):
    _fields_=[("rect",Rect),("asset",C.c_uint32),("revision",C.c_uint32),("opacity",C.c_uint8)]

def bitmap(w,h,fmt,data,padding=0):
    bpp={RGB565:2,RGB565A8:3,BGRA:4}[fmt]
    stride=w*bpp+padding
    assert len(data)==w*h*bpp
    data=b"".join(data[y*w*bpp:(y+1)*w*bpp]+b"\xba"*padding for y in range(h))
    raw=(C.c_uint8*len(data)).from_buffer_copy(data)
    # ctypes retains raw via the cast and nested structures.
    return Bitmap(C.cast(raw,U8),len(data),stride,w,h,fmt)

def solid(w,h,color,alpha=255,fmt=RGB565A8):
    if fmt==RGB565:
        tile=struct.pack("<H",color)
    elif fmt==RGB565A8:
        tile=struct.pack("<HB",color,alpha)
    else:
        r,g,b=(color>>11)&31,(color>>5)&63,color&31
        tile=bytes(((b<<3)|(b>>2),(g<<2)|(g>>4),(r<<3)|(r>>2),alpha))
    return bitmap(w,h,fmt,tile*w*h)

def scene(bg,layers):
    a=(Layer*len(layers))(*layers)
    return Scene(bg,a,len(a))

def target(w,h,pad=0):
    stride=w*2+pad
    raw=(C.c_uint8*(stride*h))(*([0xab]*(stride*h)))
    return raw,Target(C.cast(raw,U8),len(raw),stride,w,h)

def pixels(raw,w,h,stride):
    return [struct.unpack_from("<H",raw,y*stride+x*2)[0] for y in range(h) for x in range(w)]

class Prism2DTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cc=shutil.which("cc") or shutil.which("gcc")
        if not cc:
            raise unittest.SkipTest("host C compiler unavailable")
        tmp=tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        library=Path(tmp.name)/"prism_2d.so"
        subprocess.run([cc,"-std=c11","-Wall","-Wextra","-Werror","-pedantic",
                        "-shared","-fPIC",str(ROOT/"common/gfx/prism_2d.c"),"-o",str(library)],check=True)
        lib=C.CDLL(str(library))
        cls.lib=lib
        for name,args in (
            ("damage_init",[C.POINTER(Damage),C.c_uint32,C.c_uint32]),
            ("damage_add",[C.POINTER(Damage),Rect]),
            ("damage_full",[C.POINTER(Damage)]),
            ("damage_diff",[C.POINTER(Damage),C.POINTER(Stamp),C.c_size_t,C.POINTER(Stamp),C.c_size_t,C.c_bool]),
            ("compose",[C.POINTER(Scene),Rect,C.POINTER(Target)]),
        ):
            fn=getattr(lib,"prism_2d_"+name)
            fn.argtypes=args
            fn.restype=C.c_bool
            setattr(cls,name,fn)

    def damage(self,w,h):
        d=Damage()
        self.assertTrue(self.damage_init(C.byref(d),w,h))
        return d

    def render(self,s,r,pad=0):
        raw,t=target(r.w,r.h,pad)
        self.assertTrue(self.compose(C.byref(s),r,C.byref(t)))
        return raw,t

    def test_painter_order_alpha_and_silhouette(self):
        bg=solid(5,3,0x001f,fmt=RGB565)
        cloud=Layer(solid(5,3,0xf800),0,0,255,False)
        # Transparent/opaque/half-alpha silhouette restores the background,
        # not a second castle asset; the later cloud is still in front.
        mask=Layer(bitmap(3,1,RGB565A8,bytes([0,0,0,0,0,255,0,0,128])),1,1,255,True)
        near=Layer(solid(1,1,0x07e0,fmt=BGRA),4,1,255,False)
        s=scene(bg,[cloud,mask,near])
        out,t=self.render(s,Rect(0,0,5,3),pad=3)
        self.assertEqual(pixels(out,5,3,t.stride),
                         [0xf800]*5+[0xf800,0xf800,0x001f,0x7810,0x07e0]+[0xf800]*5)
        for y in range(3):
            self.assertEqual(bytes(out[y*t.stride+10:(y+1)*t.stride]),b"\xab"*3)

    def test_packed_and_expanded_equivalent(self):
        rnd=random.Random(51)
        w,h=16,8
        variants=[]
        for c in range(w*h):
            rgb=rnd.randrange(65536);a=rnd.randrange(256)
            r,g,b=(rgb>>11)&31,(rgb>>5)&63,rgb&31
            variants.append((struct.pack("<HB",rgb,a),bytes(((b<<3)|(b>>2),(g<<2)|(g>>4),(r<<3)|(r>>2),a))))
        bg=solid(w,h,0x39e7,fmt=RGB565)
        results=[]
        for i,fmt in enumerate((RGB565A8,BGRA)):
            s=scene(bg,[Layer(bitmap(w,h,fmt,b"".join(v[i] for v in variants),padding=5),0,0,177,False)])
            raw,t=self.render(s,Rect(0,0,w,h))
            results.append(bytes(raw))
        self.assertEqual(*results)

    def test_damage_clip_merge_and_bounded_overflow(self):
        d=self.damage(460,460)
        self.assertTrue(self.damage_add(C.byref(d),Rect(-20,-30,30,40)))
        self.assertEqual(tuple(d.rects[0]),(0,0,10,10))
        self.assertTrue(self.damage_add(C.byref(d),Rect(10,10,20,30)))
        self.assertEqual((d.count,tuple(d.rects[0])),(1,(0,0,30,40)))
        self.assertTrue(self.damage_add(C.byref(d),Rect(2147483647,0,2147483647,1)))
        self.assertEqual(d.count,1)
        self.assertTrue(self.damage_add(C.byref(d),Rect(-2147483648,0,2147483647,1)))
        self.assertEqual(d.count,1)
        self.assertFalse(self.damage_add(C.byref(d),Rect(0,0,-1,1)))
        d=self.damage(460,460)
        for i in range(17):
            self.assertTrue(self.damage_add(C.byref(d),Rect(i*20,30,2,2)))
        self.assertEqual((d.count,tuple(d.rects[0])),(1,(0,0,460,460)))

    def test_damage_tracks_frame_fade_remove_reorder(self):
        a=(Stamp*2)(Stamp(Rect(1,1,4,4),1,0,255),Stamp(Rect(20,20,4,4),2,0,255))
        b=(Stamp*2)(Stamp(Rect(2,1,4,4),1,1,127),Stamp(Rect(20,20,4,4),2,0,255))
        d=self.damage(40,40)
        self.assertTrue(self.damage_diff(C.byref(d),a,2,a,2,False))
        self.assertEqual(d.count,0)
        self.assertTrue(self.damage_diff(C.byref(d),a,2,b,2,False))
        self.assertEqual((d.count,tuple(d.rects[0])),(1,(1,1,5,4)))
        d=self.damage(40,40)
        rr=(Stamp*2)(b[1],b[0])
        self.assertTrue(self.damage_diff(C.byref(d),b,2,rr,2,False))
        self.assertEqual({tuple(r) for r in d.rects[:d.count]},{(2,1,4,4),(20,20,4,4)})
        d=self.damage(40,40)
        self.assertTrue(self.damage_diff(C.byref(d),b,2,None,0,False))
        self.assertEqual(d.count,2)
        self.assertTrue(self.damage_diff(C.byref(d),None,0,None,0,True))
        self.assertEqual((d.count,tuple(d.rects[0])),(1,(0,0,40,40)))

    def test_dirty_replay_equals_full_for_random_scene_motion(self):
        rng=random.Random(987)
        w,h=52,39
        bg=bitmap(w,h,RGB565,b"".join(struct.pack("<H",rng.randrange(65536)) for _ in range(w*h)))
        art=[solid(5+i,6+i,rng.randrange(65536),alpha=147+i*20) for i in range(5)]
        before=None
        canvas=bytearray(w*h*2)
        for step in range(100):
            layers=[]
            stamps=[]
            order=list(range(5))
            if step%9==0:
                order.reverse()
            for i in order:
                x,y=rng.randrange(-8,w+8),rng.randrange(-8,h+8)
                opacity=rng.choice([0,64,160,255])
                dw,dh = (art[i].width,art[i].height) if i==3 else (rng.randrange(1,17),rng.randrange(1,17))
                layers.append(Layer(art[i],x,y,opacity,i==3,dw,dh))
                stamps.append(Stamp(Rect(x,y,dw,dh),i+1,0,opacity))
            after=(Stamp*len(stamps))(*stamps)
            s=scene(bg,layers)
            d=self.damage(w,h)
            self.assertTrue(self.damage_diff(C.byref(d),before,len(before) if before is not None else 0,
                                             after,len(after),before is None))
            # Recompose only touched rectangles, then compare to fresh full scene.
            for r in d.rects[:d.count]:
                raw,t=self.render(s,r)
                for y in range(r.h):
                    at=((r.y+y)*w+r.x)*2
                    canvas[at:at+r.w*2]=bytes(raw[y*t.stride:y*t.stride+r.w*2])
            full,_=self.render(s,Rect(0,0,w,h))
            self.assertEqual(canvas,bytes(full),f"frame {step}")
            before=after

    def test_s31_reusable_strip_matches_full_screen(self):
        w=h=460
        bg=solid(w,h,0x5e7f,fmt=RGB565)
        s=scene(bg,[Layer(solid(300,145,0xf800,127),-23,80,210,False),
                    Layer(solid(240,77,0x07e0,177),100,115,255,True),
                    Layer(solid(200,200,0x0fa0,190,fmt=BGRA),280,290,255,False)])
        full,_=self.render(s,Rect(0,0,w,h))
        raw,t=target(w,16)
        self.assertEqual(len(raw),14720)
        for y in range(0,h,16):
            rows=min(16,h-y)
            t.height=rows
            self.assertTrue(self.compose(C.byref(s),Rect(0,y,w,rows),C.byref(t)))
            self.assertEqual(bytes(raw[:rows*w*2]),bytes(full[y*w*2:(y+rows)*w*2]))

    def test_scaled_alpha_clip_and_invalid_destination(self):
        bg=solid(4,3,0,fmt=RGB565)
        art=bitmap(2,2,RGB565A8,b"".join(struct.pack("<HB",c,a) for c,a in
                   [(0xf800,255),(0x07e0,255),(0x001f,255),(0xffff,0)]))
        s=scene(bg,[Layer(art,-1,0,255,False,4,4)])
        raw,t=self.render(s,Rect(0,0,4,3))
        self.assertEqual(pixels(raw,4,3,t.stride),
                         [0xf800,0x07e0,0x07e0,0]*2+[0x001f,0,0,0])
        raw,t=target(4,3)
        initial=bytes(raw)
        for w,h,mask in [(0,4,False),(2049,4,False),(4,4,True)]:
            s.layers[0].width=w; s.layers[0].height=h; s.layers[0].restore_background=mask
            self.assertFalse(self.compose(C.byref(s),Rect(0,0,4,3),C.byref(t)))
            self.assertEqual(bytes(raw),initial)

    def test_reject_invalid_before_writing(self):
        bg=solid(8,8,0x001f,fmt=RGB565)
        raw,t=target(4,4)
        initial=bytes(raw)
        l=Layer(solid(4,4,0xf800),0,0,255,False)
        s=scene(bg,[l])
        bad_cases=[Rect(-1,0,4,4),Rect(0,0,9,4),Rect(0,0,0,4)]
        for r in bad_cases:
            self.assertFalse(self.compose(C.byref(s),r,C.byref(t)))
        t.stride=7
        self.assertFalse(self.compose(C.byref(s),Rect(0,0,4,4),C.byref(t)))
        t.stride=8
        s.layers[0].bitmap.bytes=1
        self.assertFalse(self.compose(C.byref(s),Rect(0,0,4,4),C.byref(t)))
        s.layers[0].bitmap.bytes=48
        s.layers[0].bitmap.stride=C.c_size_t(-1).value
        self.assertFalse(self.compose(C.byref(s),Rect(0,0,4,4),C.byref(t)))
        self.assertEqual(bytes(raw),initial)

if __name__=="__main__":
    unittest.main()
