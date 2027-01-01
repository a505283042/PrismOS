"""Host-only resource contract gate; no renderer or real theme installation."""
import copy
import ctypes as C
import json
from pathlib import Path
import random
import shutil
import subprocess
import struct
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from prism_motion import pose as reference_pose

VALID = json.loads((ROOT / "tests/fixtures/theme_scene/manifest.json").read_text())
BG = 460 * 460 * 2
LIMIT = 3 * 1024 * 1024
SCRATCH = 16 * 1024


class Key(C.Structure):
    _fields_ = [("ms", C.c_uint32), ("x", C.c_int16), ("y", C.c_int16),
                ("scale", C.c_uint16), ("opacity", C.c_uint8), ("easing", C.c_uint8)]

class Pose(C.Structure):
    _fields_ = [("x", C.c_int32), ("y", C.c_int32), ("width", C.c_uint32),
                ("height", C.c_uint32), ("opacity", C.c_uint8)]

class Sprite(C.Structure):
    _fields_ = [("path", C.c_char * 64)] + [(n, C.c_uint32) for n in
        ("x", "y", "width", "height", "frames", "fps", "bytes")] + [("when", C.c_int)] + [(n, C.c_uint32) for n in
        ("periods", "weather", "travel", "cycle_ms")] + [("role", C.c_int), ("motion", C.c_int)] + [(n, C.c_uint32) for n in ("lit","occluder","slot","variant")] + [("anchor_x", C.c_uint16), ("anchor_y", C.c_uint16), ("key_count", C.c_uint32), ("keys", Key * 8), ("loop", C.c_int)]


class MotionKey(C.Structure):
    _fields_=[("ms",C.c_uint32),("dx",C.c_int16),("dy",C.c_int16),("scale",C.c_uint16),
              ("angle",C.c_int16),("opacity",C.c_uint8),("easing",C.c_uint8)]
class MotionTrack(C.Structure):
    _fields_=[(n,C.c_uint8) for n in ("target","periods","loop","count")]+[("keys",MotionKey*8)]
class MotionScene(C.Structure):
    _fields_=[("count",C.c_uint8),("sprite_kind",C.c_uint8),("strength",C.c_uint8*2),
              ("tint",C.c_uint32*2),("tracks",MotionTrack*26),("sprite",C.c_uint8*768),("overlay",(C.c_uint16*4)*2)]
class MotionValue(C.Structure):
    _fields_=[("dx",C.c_int16),("dy",C.c_int16),("scale",C.c_uint16),("angle",C.c_int16),("opacity",C.c_uint8)]

class Rect(C.Structure):
    _fields_ = [(n,C.c_uint32) for n in ("x","y","width","height")]

class Widget(C.Structure):
    _fields_ = [("rect", Rect)] + [(n, C.c_uint32) for n in
        ("visible","font","opacity","radius","z","action","day_fg","day_bg","day_accent",
         "night_fg","night_bg","night_accent")]

class Manifest(C.Structure):
    _fields_ = [("id", C.c_char * 48), ("version", C.c_uint32),
                ("backgrounds", (C.c_char * 64) * 16),
                ("sprite_count", C.c_uint32), ("cache_bytes", C.c_uint32),
                ("sprites", Sprite * 32), ("schema", C.c_uint32), ("ui", Rect * 8)] + [(n,C.c_uint32) for n in ("day_text","night_text","panel_bg","panel_fg","panel_surface","panel_accent")] + [("light_rgb", C.c_uint32*16), ("light_strength", C.c_uint32*16), ("actor_count", C.c_uint32*2), ("period_count", C.c_uint32), ("period_start", C.c_uint32*16), ("night_mask", C.c_uint32), ("weather_sky", (C.c_char * 64) * 4), ("widget_mask", C.c_uint32), ("widgets", Widget * 8)]


class Plan(C.Structure):
    _fields_ = [("period", C.c_int), ("sprite_mask", C.c_uint32),
                ("visible_bytes", C.c_uint32)]


class Actor(C.Structure):
    _fields_ = [(n,C.c_uint32) for n in ("active","target","started")] + [("phase",C.c_int)]


class Particle(C.Structure):
    _fields_ = [(n, C.c_uint16) for n in ("x", "y", "width", "height")] + [("opacity", C.c_uint8)]


class Entry(C.Structure):
    _fields_ = [("id", C.c_char * 48), ("version", C.c_uint32)]


class Registry(C.Structure):
    _fields_ = [("count", C.c_uint32), ("entries", Entry * 8)]


class FrameCache(C.Structure):
    _fields_ = [("frame", C.c_uint32), ("bank", C.c_uint32), ("valid", C.c_bool)]


ReadFrame = C.CFUNCTYPE(C.c_bool, C.c_void_p, C.c_uint32, C.c_uint32,
                        C.POINTER(C.c_uint8), C.c_size_t)
Check = C.CFUNCTYPE(C.c_bool, C.c_void_p, C.c_char_p, C.c_uint32)


def encode(obj):
    return json.dumps(obj, separators=(",", ":")).encode()


class SceneTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cc = shutil.which("cc") or shutil.which("gcc")
        if not cc:
            raise unittest.SkipTest("host C compiler unavailable")
        temp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(temp.cleanup)
        library = Path(temp.name) / "scene.so"
        subprocess.run([cc, "-std=c11", "-Wall", "-Wextra", "-Werror",
                        "-pedantic", "-shared", "-fPIC",
                        str(ROOT / "common/theme/prism_theme_scene.c"),
                        "-o", str(library)], check=True)
        cls.lib = C.CDLL(str(library))
        for name, args in (
            ("parse", [C.c_void_p, C.c_size_t, C.POINTER(Manifest)]),
            ("plan", [C.POINTER(Manifest), C.c_uint, C.c_int, C.c_bool, C.POINTER(Plan)]),
            ("plan_selected", [C.POINTER(Manifest), C.c_uint, C.c_int, C.c_bool, C.POINTER(C.c_uint32), C.POINTER(Plan)]),
            ("tint_argb8888", [C.POINTER(C.c_uint8), C.c_size_t, C.c_uint32, C.c_uint32]),
            ("restore_background", [C.POINTER(C.c_uint8), C.c_size_t, C.POINTER(C.c_uint8), C.c_size_t, C.POINTER(Sprite)]),
            ("actor_request", [C.POINTER(Actor), C.c_uint32, C.c_uint32, C.c_uint32]),
            ("actor_tick", [C.POINTER(Actor), C.c_uint32, C.c_bool]),
            ("check_assets", [C.POINTER(Manifest), Check, C.c_void_p]),
            ("register", [C.POINTER(Registry), C.POINTER(Manifest)]),
            ("desktop_cache", [C.POINTER(Manifest), C.POINTER(C.c_uint32)]),
            ("desktop_cache_for", [C.POINTER(Manifest), C.c_uint32, C.POINTER(C.c_uint32)]),
            ("layer_pose", [C.POINTER(Sprite), C.c_uint32, C.POINTER(Pose)]),
            ("layer_position", [C.POINTER(Sprite), C.c_uint32, C.POINTER(C.c_uint32), C.POINTER(C.c_uint32)]),
            ("expand_argb8888", [C.POINTER(C.c_uint8), C.c_size_t, C.c_size_t]),
            ("particle", [C.c_int, C.c_uint32, C.c_uint, C.POINTER(Particle)]),
            ("select_frame", [C.POINTER(Sprite), C.c_uint, C.POINTER(C.c_uint8), C.c_size_t,
                              C.c_uint, C.POINTER(FrameCache), ReadFrame, C.c_void_p,
                              C.POINTER(C.POINTER(C.c_uint8))]),
        ):
            fn = getattr(cls.lib, "prism_scene_" + name)
            fn.argtypes, fn.restype = args, C.c_bool
            setattr(cls, name, fn)

        cls.background = cls.lib.prism_scene_background
        cls.background.argtypes = [C.POINTER(Manifest), C.c_uint, C.c_int]
        cls.background.restype = C.c_char_p
        cls.resident_bytes = cls.lib.prism_scene_resident_bytes
        cls.resident_bytes.argtypes = [C.POINTER(Sprite), C.c_uint]
        cls.resident_bytes.restype = C.c_uint32
        cls.opacity = cls.lib.prism_scene_actor_opacity
        cls.opacity.argtypes = [C.POINTER(Actor), C.c_uint32]
        cls.opacity.restype = C.c_uint8
        cls.frame_at = cls.lib.prism_scene_frame_at
        cls.frame_at.argtypes = [C.POINTER(Sprite), C.c_uint32]
        cls.frame_at.restype = C.c_uint

    def layered(self, layers):
        return dict(VALID, layers=layers)

    def layer(self, name, **kwargs):
        s = dict(path=f"layers/ly-{name}.rgb565a8", x=0, y=160,
                 width=200, height=250, frames=1, fps=0, when="always",
                 periods=31, weather=127, role="landscape", motion="still",
                 travel=0, cycle_ms=0)
        s.update(kwargs)
        return s

    def test_weather_background_priority_and_asset_checks(self):
        doc=copy.deepcopy(VALID)
        plain=self.parsed(doc)
        doc["weather_sky"]={k:f"backgrounds/bg-{k}.rgb565" for k in ("rain","snow","rain-night","snow-night")}
        m=self.parsed(doc)
        self.assertEqual(m.cache_bytes,plain.cache_bytes)
        for p in range(m.period_count):
            for weather in range(7):
                k={4:"rain",5:"snow"}.get(weather)
                if k and (m.night_mask & (1<<p)):k+="-night"
                expected=doc["weather_sky"].get(k,m.backgrounds[p].value)
                if isinstance(expected,str):expected=expected.encode()
                self.assertEqual(self.background(C.byref(m),p,weather),expected)
        self.assertIsNone(self.background(C.byref(m),m.period_count,4))
        self.assertIsNone(self.background(C.byref(m),0,7))
        checked=[]
        @Check
        def check(_,path,size):
            checked.append((path,size));return path!=b"backgrounds/bg-snow.rgb565"
        self.assertFalse(self.check_assets(C.byref(m),check,None))
        self.assertIn((b"backgrounds/bg-rain.rgb565",BG),checked)
        self.assertIn((b"backgrounds/bg-snow.rgb565",BG),checked)
        del doc["weather_sky"]["snow"]
        del doc["weather_sky"]["rain-night"]
        m=self.parsed(doc)
        self.assertEqual(self.background(C.byref(m),0,5),m.backgrounds[0].value)
        self.assertEqual(self.background(C.byref(m),m.period_count-1,4),b"backgrounds/bg-rain.rgb565")
        self.assertEqual(self.background(C.byref(m),m.period_count-1,5),b"backgrounds/bg-snow-night.rgb565")
        for bad in ({}, {"fog":"backgrounds/bg-fog.rgb565"},
                    {"rain":"../bg-rain.rgb565"}, {"snow":123}):
            doc["weather_sky"]=bad
            data=encode(doc);self.assertFalse(self.parse(C.create_string_buffer(data),len(data),C.byref(Manifest())))
        doc["weather_sky"]={"rain":"backgrounds/bg-rain.rgb565"}
        data=encode(doc).replace(b'"rain":',b'"rain":"backgrounds/bg-rain.rgb565","rain":')
        self.assertFalse(self.parse(C.create_string_buffer(data),len(data),C.byref(Manifest())))

    def test_path_interpolates_signed_anchor_scale_opacity_and_wrap(self):
        path = self.layer("bird", width=32, height=24, motion="path", role="effect",
                          track=[[0,-20,200,500,0],[1000,100,240,1500,255],
                                 [2000,500,200,500,0]])
        m = self.parsed(self.layered([path]))
        p = Pose()
        for ms, expected in [(0,(-28,194,16,12,0)),(500,(24,208,32,24,127)),
                             (1000,(76,222,48,36,255)),(2000,(-28,194,16,12,0))]:
            self.assertTrue(self.layer_pose(C.byref(m.sprites[0]),ms,C.byref(p)))
            self.assertEqual((p.x,p.y,p.width,p.height,p.opacity),expected)
        self.assertEqual(m.cache_bytes, self.parsed(self.layered([
            self.layer("bird", width=32,height=24)])).cache_bytes)
        path["anchor"]=[500,1000]
        m=self.parsed(self.layered([path]))
        self.assertTrue(self.layer_pose(C.byref(m.sprites[0]),1000,C.byref(p)))
        self.assertEqual((p.x,p.y),(76,204))

    def test_motion_easing_and_loop(self):
        for easing, expected in [(0, 50), (1, 25), (2, 75), (3, 50), (4, 0)]:
            path = self.layer("bird", width=20, height=20, motion="path",
                              anchor=[0,0], loop="once",
                              track=[[0,0,0,1000,0,easing],[1000,100,100,2000,200]])
            m=self.parsed(self.layered([path]))
            p=Pose()
            self.assertTrue(self.layer_pose(C.byref(m.sprites[0]),500,C.byref(p)))
            self.assertEqual((p.x,p.y,p.width,p.opacity),(expected,expected,20+expected//5,expected*2))
            for ms in (1000,1001,4294967295):
                self.assertTrue(self.layer_pose(C.byref(m.sprites[0]),ms,C.byref(p)))
                self.assertEqual((p.x,p.y,p.width,p.opacity),(100,100,40,200))
        path["track"]=[[0,0,0,1000,255,0],[1000,100,0,1000,255]]
        for loop, points in [("repeat",[(1000,0),(1250,25),(2000,0)]),
                             ("pingpong",[(1000,100),(1250,75),(2000,0),(2250,25)])]:
            path["loop"]=loop
            m=self.parsed(self.layered([path]))
            for ms,x in points:
                self.assertTrue(self.layer_pose(C.byref(m.sprites[0]),ms,C.byref(p)))
                self.assertEqual(p.x,x)
        for bad in (dict(path,loop="bad"),dict(path,motion="still"),
                    dict(path,track=[[0,0,0,1000,255,5],[1000,100,0,1000,255]]),
                    dict(path,track=[[0,0,0,1000,255],[1000,100,0,1000,255,1]])):
            self.reject(encode(self.layered([bad])))

    def test_pmo_sidecar_bounds_and_sampling(self):
        parse=self.lib.prism_motion_parse;parse.argtypes=[C.c_void_p,C.c_size_t,C.POINTER(MotionScene)];parse.restype=C.c_bool
        sample=self.lib.prism_motion_sample;sample.argtypes=[C.POINTER(MotionScene),C.c_uint,C.c_bool,C.c_uint32,C.POINTER(MotionValue)];sample.restype=C.c_bool
        def track(target,period,loop,keys):
            return struct.pack("<4B",target,period,loop,len(keys))+b"".join(struct.pack("<IhhHhBB",*k) for k in keys)
        def blob(tracks,kind=255,sprite=b"",strength=20):
            return struct.pack("<4s4B2I",b"PMO1",len(tracks),kind,strength,64,0x123456,0xabcdef)+b"".join(tracks)+sprite+bytes(16)
        state=MotionScene();v=MotionValue()
        for e,expected in enumerate((50,25,75,50,0)):
            day=track(1,1,2,[[0,0,0,1000,0,55,e],[1000,100,-100,1500,400,255,0]])
            night=track(1,2,1,[[0,12,0,1000,0,255,0],[400,15,0,1000,0,255,0]])
            b=blob([day,night],3,bytes(range(256))*3)
            self.assertTrue(parse(b,len(b),C.byref(state)))
            self.assertEqual((state.count,state.sprite_kind,state.strength[1]),(2,3,64))
            self.assertEqual(bytes(state.sprite),bytes(range(256))*3)
            for t in (500,1500):
                self.assertTrue(sample(C.byref(state),1,False,t,C.byref(v)))
                self.assertEqual((v.dx,v.dy,v.scale,v.angle,v.opacity),(expected,-expected,1000+expected*5,expected*4,55+expected*2))
            self.assertTrue(sample(C.byref(state),1,True,4294967295,C.byref(v)));self.assertEqual(v.dx,15)
            self.assertFalse(sample(C.byref(state),2,True,0,C.byref(v)));self.assertEqual(v.scale,1000)
        for bad in [blob([day,day]),blob([day],3),blob([day],strength=97),
                    blob([track(0,1,0,[[0,10,0,1000,0,255,0],[1000,0,0,1000,0,255,0]])]),
                    blob([track(3,1,0,[[0,0,0,1000,10,255,0],[1000,0,0,1000,0,255,0]])]),
                    b[:-1],b+b"\x00"]:
            self.assertFalse(parse(bad,len(bad),C.byref(state)))
            self.assertEqual((state.count,state.sprite_kind),(0,255))
        bg=blob([track(0,3,2,[[0,-8,0,1060,0,255,3],[1000,8,0,1060,0,255,0]])])
        self.assertTrue(parse(bg,len(bg),C.byref(state)))
        self.assertTrue(sample(C.byref(state),0,False,1000,C.byref(v)));self.assertEqual(v.dx,8)

    def test_motion_reference_parity(self):
        rng=random.Random(19)
        for loop in ("repeat", "once", "pingpong"):
            for easing in range(5):
                path=self.layer("bird",width=31,height=47,motion="path",
                    anchor=[333,1000],loop=loop,
                    track=[[0,-20,500,1100,40,easing],
                           [827,450,-100,300,245,4],
                           [2031,15,200,2000,0]])
                m=self.parsed(self.layered([path]))
                p=Pose()
                for ms in [0,1,826,827,828,2030,2031,2032,4062,4294967295] + [
                        rng.randrange(0,10000) for _ in range(100)]:
                    self.assertTrue(self.layer_pose(C.byref(m.sprites[0]),ms,C.byref(p)))
                    self.assertEqual((p.x,p.y,p.width,p.height,p.opacity),reference_pose(path,ms))

    def test_path_contract_rejects_unbounded_or_incompatible_keys(self):
        path = self.layer("bird", width=64,height=64, motion="path",
                          track=[[0,-20,200,500,0],[1000,500,200,2000,255]])
        bad = [dict(path,track=[]),dict(path,track=[[1,0,0,1000,255],[1000,0,0,1000,255]]),
               dict(path,track=[[0,0,0,1000,255],[0,0,0,1000,255]]),
               dict(path,track=[[0,-461,0,1000,255],[1000,0,0,1000,255]]),
               dict(path,track=[[0,0,0,1000,256],[1000,0,0,1000,255]]),
               dict(path,track=[[0,0,0,99,255],[1000,0,0,1000,255]]),
               dict(path,track=[[0,0,0,1000,255],[199,0,0,1000,255]]),
               dict(path,track=[[i*200,0,0,1000,255] for i in range(9)]),
               dict(path,anchor=[500,1001]),dict(path,width=65),dict(path,motion="still"),
               dict(path,occluder=1),dict(path,travel=1)]
        missing = dict(path); del missing["track"]; bad.append(missing)
        for item in bad:
            self.reject(encode(self.layered([item])))

    def test_actor_select_and_worst_joint_cache(self):
        layers = [self.layer("mask", width=2, height=2, occluder=1),
                  self.layer("girl", role="character", slot=1, variant=1),
                  self.layer("girl-night", role="character", slot=1, variant=1, periods=16),
                  self.layer("boy", role="character", slot=1, variant=2, width=100),
                  self.layer("cat", role="character", slot=2, variant=1, width=80),
                  self.layer("dog", role="character", slot=2, variant=2, width=50)]
        doc = dict(self.layered(layers),lighting=[[0x987654,20],[0,0],[0,0],[0x123456,40],[0,0]])
        m = self.parsed(doc)
        self.assertEqual(list(m.actor_count), [2,2])
        p=Plan()
        for minute in range(0,1440,17):
            for weather in range(7):
                for playing in (False,True):
                    self.assertTrue(self.plan_selected(C.byref(m),minute,weather,playing,
                        (C.c_uint32*2)(2,1),C.byref(p)))
                    self.assertEqual(p.sprite_mask,1|8|16)
        peak=C.c_uint32()
        self.assertTrue(self.desktop_cache_for(C.byref(m), 2*1024*1024,C.byref(peak)))
        self.assertEqual(peak.value,BG+SCRATCH+16+(2*200*250+80*250)*4)
        self.assertFalse(self.plan_selected(C.byref(m),600,0,False,(C.c_uint32*2)(0,1),C.byref(p)))
        for fail in (dict(layers[0],lit=1), dict(layers[0],frames=2,fps=1),
                     dict(layers[1],slot=3),dict(layers[1],role="tree")):
            self.reject(encode(self.layered([fail])))
        self.reject(encode(self.layered([dict(layers[1],variant=2)])))
        self.reject(encode(self.layered([dict(layers[1],periods=15)])))
        self.reject(encode(self.layered([layers[1],layers[0],layers[3]])))
        self.reject(encode(dict(doc,lighting=[[0,256]]*5)))

    def test_light_and_silhouette_alpha(self):
        data=(C.c_uint8*8)(0,0,255,128,19,30,40,0)
        self.assertTrue(self.tint_argb8888(data,8,0x0000ff,128))
        self.assertEqual(list(data[:4]),[128,0,127,128])
        self.assertEqual(data[7],0)
        self.assertFalse(self.tint_argb8888(data,7,0,10))
        bg=(C.c_uint8*BG)()
        offset=(160*460+0)*2
        bg[offset]=0xe0;bg[offset+1]=0x07
        bg[offset+2]=0x1f;bg[offset+3]=0
        m=self.parsed(self.layered([self.layer("mask",width=2,height=1,occluder=1)]))
        self.assertTrue(self.restore_background(data,8,bg,BG,C.byref(m.sprites[0])))
        self.assertEqual(list(data),[0,255,0,128,255,0,0,0])

    def test_actor_transition_wrap_and_static(self):
        a=Actor(active=1)
        now=0xffffff00
        self.assertTrue(self.actor_request(C.byref(a),2,2,now))
        self.assertFalse(self.actor_request(C.byref(a),1,2,now))
        self.assertEqual(self.opacity(C.byref(a),now),255)
        self.assertEqual(self.opacity(C.byref(a),(now+200)&0xffffffff),128)
        self.assertFalse(self.actor_tick(C.byref(a),(now+399)&0xffffffff,True))
        self.assertTrue(self.actor_tick(C.byref(a),(now+400)&0xffffffff,True))
        self.assertEqual((a.active,a.phase,self.opacity(C.byref(a),(now+400)&0xffffffff)),(2,2,0))
        self.assertFalse(self.actor_tick(C.byref(a),(now+800)&0xffffffff,True))
        self.assertEqual((a.active,a.phase),(2,0))
        self.assertTrue(self.actor_request(C.byref(a),1,2,1000))
        self.assertTrue(self.actor_tick(C.byref(a),1001,False))
        self.assertEqual((a.active,a.phase),(1,0))

    def test_layered_peak_all_states_and_profiles(self):
        # Weather variants do not coexist. Their combined bytes exceed 1MiB
        # while each active state fits. Music can coexist with either.
        layers = [self.layer("land"), self.layer("clear", weather=7),
                  self.layer("rain-snow-fog", weather=120),
                  self.layer("note", width=10, height=10, when="playing")]
        m = self.parsed(self.layered(layers))
        self.assertEqual(m.schema, 2)
        peak = C.c_uint32()
        expected = BG+SCRATCH+2*200*250*4+10*10*4
        self.assertTrue(self.desktop_cache_for(C.byref(m), 1024*1024, C.byref(peak)))
        self.assertEqual(peak.value, expected)
        self.assertLess(peak.value, 1024*1024)
        for minute in range(0,1440,19):
            for weather in range(7):
                for playing in (False, True):
                    p = Plan()
                    self.assertTrue(self.plan(C.byref(m), minute, weather, playing, C.byref(p)))
                    self.assertEqual(p.sprite_mask, 1|(2 if weather<3 else 4)|(8 if playing else 0))
        # Worst case occurs in night/snow/playing, not today's active state.
        layers += [self.layer("snow-night", width=320, height=280, weather=32, periods=16,
                              when="playing")]
        m = self.parsed(self.layered(layers))
        peak.value = 99
        self.assertFalse(self.desktop_cache_for(C.byref(m), 1024*1024, C.byref(peak)))
        self.assertEqual(peak.value, 99)
        self.assertTrue(self.desktop_cache_for(C.byref(m), 2*1024*1024, C.byref(peak)))
        self.assertEqual(peak.value, expected+320*280*4)
        self.assertFalse(self.desktop_cache_for(C.byref(m), 4*1024*1024, C.byref(peak)))

    def test_layered_masks_order_and_motion(self):
        layers = [self.layer("sun", periods=15, weather=3), self.layer("moon", periods=16),
                  self.layer("cloud", width=50, height=30, x=10, y=80, role="cloud",
                             motion="sway-x", travel=300, cycle_ms=60000),
                  self.layer("fog", role="weather", weather=64),
                  self.layer("raincoat", role="character", weather=16)]
        m = self.parsed(self.layered(layers))
        for minute, weather, mask in ((600,1,5),(1320,1,6),(600,3,4),(600,6,12),(600,4,20)):
            p=Plan()
            self.assertTrue(self.plan(C.byref(m), minute, weather, False, C.byref(p)))
            self.assertEqual(p.sprite_mask, mask)
        for t,x in ((0,10),(15000,160),(30000,310),(45000,160),(60000,10)):
            px, py = C.c_uint32(), C.c_uint32()
            self.assertTrue(self.layer_position(C.byref(m.sprites[2]), t, C.byref(px),C.byref(py)))
            self.assertEqual((px.value,py.value),(x,80))
        # More than eight layers allowed; array index 31 survives the mask.
        m = self.parsed(self.layered([self.layer(str(i), width=1, height=1) for i in range(32)]))
        p=Plan()
        self.assertTrue(self.plan(C.byref(m),600,0,False,C.byref(p)))
        self.assertEqual(p.sprite_mask, 0xffffffff)

    def test_layered_reject_unknown_bounds_mixed_keys_and_inactive_asset(self):
        layer=self.layer("a")
        for k,v in (("path","layers/../ly-a.rgb565a8"),("path","sprites/sp-a.rgb565a8"),
                    ("periods",0),("periods",32),("weather",0),("weather",128),("role","script"),
                    ("motion","spin"),("travel",1),("cycle_ms",1),("when","rain")):
            self.reject(encode(self.layered([dict(layer, **{k:v})])))
        for motion,travel,cycle in (("sway-x",261,1000),("sway-y",51,1000),
                                     ("sway-x",1,199),("sway-x",1,600001),("sway-x",0,1000)):
            self.reject(encode(self.layered([dict(layer,motion=motion,travel=travel,cycle_ms=cycle)])))
        self.reject(encode(self.layered([layer]*2)))
        self.reject(encode(self.layered([self.layer(str(i),width=1,height=1) for i in range(33)])))
        self.reject(encode(dict(self.layered([layer]),sprites=[])))
        self.reject(encode(dict(self.layered([layer]),backgrounds=VALID["sky"])))
        # Long sequences no longer charge all disk frames, but joint resident
        # banks still cannot exceed the hard runtime budget.
        self.reject(encode(self.layered([dict(layer,path=f"layers/ly-huge{i}.rgb565a8",
            width=460,height=300,y=0,frames=16,fps=10) for i in range(4)])))
        self.reject(encode(self.layered([dict(layer,frames=1025,fps=10)])))
        doc = self.layered([self.layer("night",periods=16)])
        m = self.parsed(doc)
        @Check
        def check(_,path,size):
            return path != b"layers/ly-night.rgb565a8"
        self.assertFalse(self.check_assets(C.byref(m),check,None))

    def test_all_rgb565_values_expand_in_place(self):
        src = bytes(b for n in range(65536) for b in (n & 255, n >> 8, n & 255))
        buf = (C.c_uint8 * (65536 * 4))()
        C.memmove(buf, src, len(src))
        self.assertFalse(self.expand_argb8888(buf, len(src), len(buf)-1))
        self.assertEqual(bytes(buf[:len(src)]), src)
        self.assertTrue(self.expand_argb8888(buf, len(src), len(buf)))
        expected = bytearray()
        for n in range(65536):
            r, g, b = n >> 11, (n >> 5) & 63, n & 31
            expected.extend(((b << 3) | (b >> 2), (g << 2) | (g >> 4),
                             (r << 3) | (r >> 2), n & 255))
        self.assertEqual(bytes(buf), expected)

    def test_long_file_budget_and_full_length_preflight(self):
        # 3.6 MB per sequence, two incompatible weather sets, two independent
        # actor variants: disk > memory, active bank peak independent of length.
        layers=[self.layer("clear",width=160,height=180,frames=60,fps=8,weather=7),
                self.layer("rain",width=160,height=180,frames=180,fps=8,weather=120)]
        m=self.parsed(self.layered(layers))
        self.assertGreater(sum(x.bytes for x in m.sprites[:2]),LIMIT)
        self.assertEqual(m.sprites[0].bytes,160*180*3*60)
        self.assertEqual(m.cache_bytes,BG+SCRATCH+160*180*3*2)
        peak=C.c_uint32()
        self.assertTrue(self.desktop_cache_for(C.byref(m),2*1024*1024,C.byref(peak)))
        self.assertEqual(peak.value,BG+SCRATCH+160*180*4*2)
        for weather in range(7):
            p=Plan()
            self.assertTrue(self.plan(C.byref(m),600,weather,False,C.byref(p)))
            self.assertEqual(p.visible_bytes,BG+160*180*3*2)
            self.assertEqual(p.sprite_mask,1 if weather<3 else 2)
        @Check
        def check(_,path,size):
            # Deliberately truncated inactive sequence (only the resident banks).
            return size==BG or (path.endswith(b"clear.rgb565a8") and size==160*180*3*60)
        self.assertFalse(self.check_assets(C.byref(m),check,None))
        maximal=self.parsed(self.layered([self.layer("long",width=460,height=460,y=0,frames=1024,fps=10)]))
        self.assertEqual(maximal.sprites[0].bytes,460*460*3*1024)
        self.assertEqual(self.frame_at(C.byref(maximal.sprites[0]),102300),1023)
        self.assertEqual(self.frame_at(C.byref(maximal.sprites[0]),102400),0)

    def test_stream_banks_transaction_and_wrap(self):
        s=self.parsed(self.layered([self.layer("stream",width=2,height=3,frames=60,fps=8)])).sprites[0]
        for bpp in (3,4):
            resident=self.resident_bytes(C.byref(s),bpp)
            stride=2*3*bpp
            self.assertEqual(resident,2*stride)
            buf=(C.c_uint8*resident)()
            cache=FrameCache()
            ptr=C.POINTER(C.c_uint8)()
            reads=[]; fail=[False]
            @ReadFrame
            def reader(_,offset,packed,target,capacity):
                reads.append((offset,packed,capacity))
                C.memset(target,offset//18+1,capacity)
                return not fail[0]
            def select(frame,capacity=resident):
                return self.select_frame(C.byref(s),bpp,buf,capacity,frame,C.byref(cache),
                                         reader,None,C.byref(ptr))
            self.assertTrue(select(0));self.assertEqual((cache.frame,cache.bank),(0,0))
            self.assertTrue(select(0));self.assertEqual(len(reads),1)
            self.assertTrue(select(59));self.assertEqual((cache.frame,cache.bank),(59,1))
            self.assertEqual(reads[-1],(59*18,18,stride))
            self.assertEqual(C.string_at(ptr,stride),bytes([60])*stride)
            old=C.cast(ptr,C.c_void_p).value
            fail[0]=True
            self.assertFalse(select(0))
            self.assertEqual((cache.frame,cache.bank),(59,1))
            self.assertEqual(C.cast(ptr,C.c_void_p).value,old)
            self.assertEqual(C.string_at(ptr,stride),bytes([60])*stride)
            fail[0]=False
            self.assertTrue(select(0));self.assertEqual((cache.frame,cache.bank),(0,0))
            self.assertEqual(C.string_at(ptr,stride),bytes([1])*stride)
            n=len(reads)
            self.assertFalse(select(60));self.assertFalse(select(1,resident-1))
            self.assertEqual(len(reads),n)
            short=self.parsed(self.layered([self.layer("short",width=2,height=3,frames=2,fps=8)])).sprites[0]
            self.assertTrue(self.select_frame(C.byref(short),bpp,buf,resident,1,C.byref(FrameCache()),
                                             reader,None,C.byref(ptr)))
            self.assertEqual(C.cast(ptr,C.c_void_p).value,C.addressof(buf)+stride)
            self.assertEqual(len(reads),n)

    def test_frame_clock(self):
        s = self.parsed(self.layered([self.layer("frame",frames=4,fps=5)])).sprites[0]
        for t in (0, 99, 199, 200, 599, 800, 0xffffffff):
            self.assertEqual(self.frame_at(C.byref(s), t), (t * s.fps // 1000) % s.frames)
        s.fps = 0
        self.assertEqual(self.frame_at(C.byref(s), 800), 0)

    def test_weather_particles_bounded_and_moving(self):
        for weather, count in enumerate((0, 0, 0, 0, 18, 18, 0)):
            for i in range(19):
                p, q = Particle(), Particle()
                self.assertEqual(self.particle(weather, 0, i, C.byref(p)), i < count)
                if i >= count:
                    continue
                self.assertTrue(self.particle(weather, 500, i, C.byref(q)))
                self.assertNotEqual((p.x,p.y), (q.x,q.y))
                for t in (0, 100, 0xffffffff):
                    self.assertTrue(self.particle(weather, t, i, C.byref(p)))
                    self.assertLessEqual(p.x + p.width, 460)
                    self.assertLessEqual(p.y + p.height, 460)
                    self.assertGreater(p.opacity, 0)

    def result(self, data):
        out = Manifest()
        C.memset(C.byref(out), 0xA5, C.sizeof(out))
        before = bytes(out)
        buf = C.create_string_buffer(data)
        ok = self.parse(buf, len(data), C.byref(out))
        if not ok:
            self.assertEqual(bytes(out), before)
        return ok, out

    def parsed(self, obj=VALID):
        ok, manifest = self.result(encode(obj))
        self.assertTrue(ok)
        return manifest

    def reject(self, data):
        self.assertFalse(self.result(data)[0])

    def test_contract_layout_and_no_legacy(self):
        m = self.parsed()
        self.assertEqual(m.id,b"prism.storybook")
        self.assertEqual(m.schema,2)
        self.assertEqual(m.cache_bytes,BG+SCRATCH)
        self.assertEqual(m.ui[4].x,16)
        self.assertEqual(m.panel_bg,0x2d281f)
        self.reject(encode(dict(VALID,schema=1)))
        for slot,value in (("apps",[0,412,10,38]),("settings",VALID["ui"]["apps"]),
                           ("catalog",[10,410,320,40]),("brand",[0,0,461,50]),
                           ("day_text",0x1000000),("rescue",[300,450,100,30])):
            doc=copy.deepcopy(VALID)
            doc["ui"][slot]=value
            self.reject(encode(doc))
        doc=copy.deepcopy(VALID)
        del doc["ui"]["rescue"]
        self.reject(encode(doc))
        for id in ("prism.storybook","prism.flux","prism.preview","prism.other"):
            self.assertEqual(self.parsed(dict(VALID,id=id)).id,id.encode())
        for id in ("prism.scene","prism.1","prism./x","aster.test","prism..a","prism."+"a"*48):
            self.reject(encode(dict(VALID,id=id)))

    def test_widget_v1_defaults_and_validation(self):
        m=self.parsed()
        self.assertEqual(m.widget_mask,0)
        self.assertEqual(m.widgets[3].rect.width,226)
        self.assertEqual(m.widgets[3].action,3)
        self.assertEqual(m.widgets[4].visible,0)
        self.assertEqual(m.widgets[7].visible,0)
        fairy=dict(VALID,id="prism.fairy")
        self.assertEqual(self.parsed(fairy).widgets[7].visible,1)
        # Custom layouts cannot accidentally be covered by the legacy fallback.
        blocker=dict(kind="volume",rect=[37,154,200,28],visible=1,font=16,
            opacity=0,radius=0,z=5,action="none",day=[0,0,0],night=[0,0,0])
        self.assertEqual(self.parsed(dict(fairy,widgets=dict(version=1,items=[blocker]))).widgets[7].visible,0)
        self.assertEqual(self.parsed(dict(fairy,widgets=dict(version=1,items=[dict(blocker,kind="weather",visible=0)]))).widgets[7].visible,0)
        music=dict(kind="music",rect=[20,190,230,165],visible=1,font=20,
            opacity=210,radius=18,z=4,action="transport",day=[0x123456,0xffffff,0x669944],
            night=[0xffffff,0x112233,0x8899aa])
        battery=dict(music,kind="battery",rect=[330,60,110,34],font=16,action="settings")
        doc=dict(VALID,widgets=dict(version=1,items=[music,battery]))
        m=self.parsed(doc)
        self.assertEqual(m.widget_mask,(1<<3)|(1<<4))
        self.assertEqual(m.widgets[3].rect.y,190)
        self.assertEqual(m.widgets[4].day_fg,0x123456)
        for bad in (dict(music,rect=[20,410,230,165]),dict(music,rect=[20,180,40,160]),
                    dict(music,font=56),dict(music,opacity=256),dict(music,z=16),
                    dict(music,action="shell"),dict(music,day=[0,0,0x1000000]),
                    dict(music,visible=2),dict(music,kind="arbitrary")):
            self.reject(encode(dict(VALID,widgets=dict(version=1,items=[bad]))))
        self.reject(encode(dict(VALID,widgets=dict(version=2,items=[music]))))
        self.reject(encode(dict(VALID,widgets=dict(version=1,items=[music,music]))))
        self.reject(encode(dict(VALID,widgets=dict(version=1,items=[dict(battery,rect=[20,190,230,165]),music]))))
        self.reject(encode(dict(VALID,widgets=dict(version=1,items=[dict(battery,rect=[16,412,136,38])]))))
        self.assertEqual(self.parsed(dict(VALID,widgets=dict(version=1,items=[dict(music,visible=0)]))).widgets[3].visible,0)

    def test_asset_preflight_registry_and_output_unchanged(self):
        m=self.parsed(self.layered([self.layer("land"),self.layer("rain",weather=16)]))
        expected = {x.value: BG for x in m.backgrounds[:m.period_count]}
        expected.update({x.path:x.bytes for x in m.sprites[:m.sprite_count]})
        seen=[]
        @Check
        def check(_,path,size):
            seen.append(path)
            return expected.get(path)==size
        self.assertTrue(self.check_assets(C.byref(m),check,None))
        self.assertEqual(set(seen),set(expected))
        for path in list(expected):
            n=expected.pop(path)
            self.assertFalse(self.check_assets(C.byref(m),check,None))
            expected[path]=n
        registry=Registry()
        self.assertTrue(self.register(C.byref(registry),C.byref(m)))
        before=bytes(registry)
        self.assertFalse(self.register(C.byref(registry),C.byref(m)))
        self.assertEqual(bytes(registry),before)
        for i in range(7):
            self.assertTrue(self.register(C.byref(registry),C.byref(self.parsed(dict(VALID,id=f"prism.test-{i}")))))
        self.assertFalse(self.register(C.byref(registry),C.byref(self.parsed(dict(VALID,id="prism.overflow")))))
        plan=Plan(3,42,123)
        for minute,weather in ((1440,0),(0,-1),(0,7)):
            self.assertFalse(self.plan(C.byref(m),minute,weather,False,C.byref(plan)))
            self.assertEqual((plan.period,plan.sprite_mask,plan.visible_bytes),(3,42,123))

    def test_parser_bounds_and_invalid_field(self):
        data=encode(VALID)
        for key in VALID:
            doc=dict(VALID)
            del doc[key]
            self.reject(encode(doc))
        for a,b in ((b'"schema":2',b'"schema":2,"schema":2'),
                    (b'"schema":2',b'"schema":02'),(b'"schema":2',b'"schema":2.0'),
                    (b'"kind":"desktop-scene"',b'"kind":"desktop-scene","script":"exec"'),
                    (b'"width":460',b'"width":459')):
            self.assertIn(a,data)
            self.reject(data.replace(a,b,1))
        for path in ("../bg-x.rgb565","backgrounds/../bg-x.rgb565","backgrounds/bg-X.rgb565",
                     "/backgrounds/bg-x.rgb565","backgrounds/bg-x.rgb565:stream","backgrounds/bg-.rgb565"):
            doc=copy.deepcopy(VALID)
            doc["sky"]["night"]=path
            self.reject(encode(doc))
        self.assertTrue(self.result(data+b" "*(16384-len(data)))[0])
        self.reject(data+b" "*(16385-len(data)))
        for i in range(len(data)): self.reject(data[:i])
        rng=random.Random(142)
        for _ in range(400):
            self.reject(bytes(rng.randrange(256) for _ in range(rng.randrange(1,300))))

    def test_timeline_nine_slots_eight_assets(self):
        starts = [300, 360, 450, 660, 810, 990, 1050, 1110, 1170]
        paths = [f"backgrounds/bg-{i}.rgb565" for i in range(9)]
        paths[4] = paths[2]
        doc = self.layered([self.layer("day", periods=127),
                            self.layer("night", periods=384)])
        doc.pop("sky")
        doc["timeline"] = [[n, paths[i], 0x334455, i, int(i >= 7)]
                           for i,n in enumerate(starts)]
        m = self.parsed(doc)
        self.assertEqual(m.period_count,9)
        self.assertEqual(m.backgrounds[2].value,m.backgrounds[4].value)
        self.assertEqual(m.night_mask,384)
        seen = []
        @Check
        def check(_,path,size):
            seen.append(path)
            return True
        self.assertTrue(self.check_assets(C.byref(m),check,None))
        self.assertEqual(len(seen), 10) # 8 sky files, 2 layers
        for minute in range(1440):
            phase = max((i for i,n in enumerate(starts) if minute >= n), default=8)
            plan = Plan()
            self.assertTrue(self.plan(C.byref(m),minute,1,False,C.byref(plan)))
            self.assertEqual(plan.period,phase)
            self.assertEqual(plan.sprite_mask,1 if phase < 7 else 2)
        for mutate in (
            lambda d: d["timeline"].__setitem__(1,[300,paths[1],0,0,0]),
            lambda d: d["timeline"][8].__setitem__(0,1440),
            lambda d: d["timeline"][0].__setitem__(4,2),
            lambda d: d["timeline"][0].__setitem__(3,256),
            lambda d: d["timeline"][0].__setitem__(1,"../bad"),
            lambda d: d.update(sky=VALID["sky"]),
            lambda d: d.update(lighting=[[0,0]]*5),
            lambda d: d["layers"][0].update(periods=512),
            lambda d: d.update(timeline=[]),
        ):
            bad=copy.deepcopy(doc); mutate(bad); self.reject(encode(bad))

    def test_time_cross_product(self):
        m=self.parsed(self.layered([self.layer("night",periods=16),self.layer("sun",periods=15,weather=7),
                                   self.layer("music",when="playing"),self.layer("rain",weather=16)]))
        for minute in range(1440):
            phase=4 if minute<300 or minute>=1200 else 0 if minute<480 else 1 if minute<720 else 2 if minute<1020 else 3
            for weather in range(7):
                for playing in (False,True):
                    plan=Plan()
                    self.assertTrue(self.plan(C.byref(m),minute,weather,playing,C.byref(plan)))
                    self.assertEqual(plan.period,phase)
                    self.assertEqual(plan.sprite_mask,(1 if phase==4 else 2 if weather<=2 else 0)|
                                     (4 if playing else 0)|(8 if weather==4 else 0))



class SceneTargetAbiTest(unittest.TestCase):
    def test_uint32_unsigned_long_parser(self):
        """Exercise S31's distinct uint32_t/unsigned int types without linking."""
        cc = shutil.which("gcc") or shutil.which("cc")
        if not cc:
            self.skipTest("GNU C compiler unavailable")
        with tempfile.TemporaryDirectory() as tmp:
            shim = Path(tmp)
            # Use an ILP32 compiler mode and GCC's freestanding stdint.h.
            # No 32-bit host libc or linker is needed.
            (shim / "string.h").write_text(
                "#include <stddef.h>\n"
                "void *memcpy(void *,const void *,size_t);\n"
                "void *memset(void *,int,size_t);\n"
                "int memcmp(const void *,const void *,size_t);\n"
                "size_t strlen(const char *);\n"
                "int strcmp(const char *,const char *);\n"
                "int strncmp(const char *,const char *,size_t);\n")
            probe = shim / "probe.c"
            probe.write_text(
                "#include <stdint.h>\n"
                '_Static_assert(sizeof(uint32_t)==4,"32-bit width");\n'
                '_Static_assert(__builtin_types_compatible_p(uint32_t,unsigned long),"long type");\n'
                '_Static_assert(!__builtin_types_compatible_p(uint32_t,unsigned int),"distinct types");\n')
            cmd = [cc, "-m32", "-ffreestanding", "-U__UINT32_TYPE__",
                   "-D__UINT32_TYPE__=long unsigned int", "-std=c11",
                   "-Wall", "-Wextra", "-Werror", "-I", str(shim), "-fsyntax-only"]
            if subprocess.run(cmd + [str(probe)], capture_output=True).returncode:
                self.skipTest("compiler does not support the ILP32 unsigned-long ABI probe")
            subprocess.run(cmd + [str(ROOT / "common/theme/prism_theme_scene.c")], check=True)


if __name__ == "__main__":
    unittest.main()
