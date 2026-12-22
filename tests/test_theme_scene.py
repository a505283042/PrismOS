"""Host-only resource contract gate; no renderer or real theme installation."""
import copy
import ctypes as C
import json
from pathlib import Path
import random
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
VALID = json.loads((ROOT / "tests/fixtures/theme_scene/manifest.json").read_text())
BG = 460 * 460 * 2
LIMIT = 512 * 1024
SCRATCH = 16 * 1024


class Sprite(C.Structure):
    _fields_ = [("path", C.c_char * 64)] + [(n, C.c_uint32) for n in
        ("x", "y", "width", "height", "frames", "fps", "bytes")] + [("when", C.c_int)]


class Manifest(C.Structure):
    _fields_ = [("id", C.c_char * 48), ("version", C.c_uint32),
                ("backgrounds", (C.c_char * 64) * 5),
                ("sprite_count", C.c_uint32), ("cache_bytes", C.c_uint32),
                ("sprites", Sprite * 8)]


class Plan(C.Structure):
    _fields_ = [("period", C.c_int), ("sprite_mask", C.c_uint32),
                ("visible_bytes", C.c_uint32)]


class Particle(C.Structure):
    _fields_ = [(n, C.c_uint16) for n in ("x", "y", "width", "height")] + [("opacity", C.c_uint8)]


class Entry(C.Structure):
    _fields_ = [("id", C.c_char * 48), ("version", C.c_uint32)]


class Registry(C.Structure):
    _fields_ = [("count", C.c_uint32), ("entries", Entry * 8)]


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
            ("check_assets", [C.POINTER(Manifest), Check, C.c_void_p]),
            ("register", [C.POINTER(Registry), C.POINTER(Manifest)]),
            ("desktop_cache", [C.POINTER(Manifest), C.POINTER(C.c_uint32)]),
            ("expand_argb8888", [C.POINTER(C.c_uint8), C.c_size_t, C.c_size_t]),
            ("particle", [C.c_int, C.c_uint32, C.c_uint, C.POINTER(Particle)]),
        ):
            fn = getattr(cls.lib, "prism_scene_" + name)
            fn.argtypes, fn.restype = args, C.c_bool
            setattr(cls, name, fn)

        cls.frame_at = cls.lib.prism_scene_frame_at
        cls.frame_at.argtypes = [C.POINTER(Sprite), C.c_uint32]
        cls.frame_at.restype = C.c_uint

    def test_expanded_cache(self):
        m = self.parsed()
        total = C.c_uint32()
        self.assertTrue(self.desktop_cache(C.byref(m), C.byref(total)))
        self.assertEqual(total.value, BG + SCRATCH + sum(m.sprites[i].bytes // 3 * 4
                         for i in range(m.sprite_count)))
        doc = copy.deepcopy(VALID)
        doc["sprites"] = [dict(path="sprites/sp-large.rgb565a8", x=0, y=0,
                               width=120, height=60, frames=3, fps=5, when="always")]
        m = self.parsed(doc)
        self.assertLess(m.cache_bytes, LIMIT)
        total.value = 123
        self.assertFalse(self.desktop_cache(C.byref(m), C.byref(total)))
        self.assertEqual(total.value, 123)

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

    def test_frame_clock(self):
        s = self.parsed().sprites[0]
        for t in (0, 99, 199, 200, 599, 800, 0xffffffff):
            self.assertEqual(self.frame_at(C.byref(s), t), (t * s.fps // 1000) % s.frames)
        s.fps = 0
        self.assertEqual(self.frame_at(C.byref(s), 800), 0)

    def test_weather_particles_bounded_and_moving(self):
        for weather, count in enumerate((0, 0, 0, 0, 18, 18, 6)):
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

    def test_example_budget_and_owned_paths(self):
        m = self.parsed()
        self.assertEqual(m.id, b"prism.storybook")
        self.assertEqual(m.backgrounds[0].value, b"backgrounds/bg-dawn.rgb565")
        self.assertEqual(m.sprite_count, 5)
        self.assertEqual(m.cache_bytes, BG + SCRATCH + sum(
            s["width"] * s["height"] * s["frames"] * 3 for s in VALID["sprites"]))
        self.assertLessEqual(m.cache_bytes, LIMIT)
        self.assertEqual(m.sprites[0].bytes, 48 * 16 * 4 * 3)

    def test_time_weather_playing_cross_product(self):
        m = self.parsed()
        for minute in range(1440):
            phase = 4 if minute < 300 or minute >= 1200 else (
                0 if minute < 480 else 1 if minute < 720 else 2 if minute < 1020 else 3)
            for weather in range(7):
                for playing in (False, True):
                    p = Plan()
                    self.assertTrue(self.plan(C.byref(m), minute, weather, playing, C.byref(p)))
                    self.assertEqual(p.period, phase)
                    mask = 1 | (2 if playing else 0) | (4 if weather == 4 else 0) | (
                        8 if weather == 5 else 0) | (16 if phase == 4 else 0)
                    self.assertEqual(p.sprite_mask, mask)
                    self.assertEqual(p.visible_bytes, BG + sum(m.sprites[i].bytes
                        for i in range(m.sprite_count) if mask & (1 << i)))
                    self.assertLessEqual(p.visible_bytes + SCRATCH, m.cache_bytes)
        p = Plan(3, 42, 123)
        for minute, weather in ((1440, 0), (0, -1), (0, 7)):
            self.assertFalse(self.plan(C.byref(m), minute, weather, False, C.byref(p)))
            self.assertEqual((p.period, p.sprite_mask, p.visible_bytes), (3, 42, 123))

    def test_other_weather_triggers(self):
        doc = copy.deepcopy(VALID)
        for s, trigger in zip(doc["sprites"], ("cloudy", "overcast", "fog", "rain", "snow")):
            s["when"] = trigger
        m = self.parsed(doc)
        for weather, expected in ((0, 0), (1, 0), (2, 1), (3, 2), (4, 8), (5, 16), (6, 4)):
            p = Plan()
            self.assertTrue(self.plan(C.byref(m), 720, weather, False, C.byref(p)))
            self.assertEqual(p.sprite_mask, expected)

    def test_asset_preflight_and_registry(self):
        m = self.parsed()
        expected = {x.value: BG for x in m.backgrounds}
        expected.update({s.path: s.bytes for s in m.sprites[:m.sprite_count]})
        seen = []
        @Check
        def check(_, path, size):
            seen.append(path)
            return expected.get(path) == size
        self.assertTrue(self.check_assets(C.byref(m), check, None))
        self.assertEqual(len(seen), 10)
        self.assertEqual(set(seen), set(expected))
        # Missing and wrong-sized assets fail before a caller registers/activates.
        for path in list(expected):
            old = expected.pop(path)
            self.assertFalse(self.check_assets(C.byref(m), check, None))
            expected[path] = old - 1
            self.assertFalse(self.check_assets(C.byref(m), check, None))
            expected[path] = old
        r = Registry()
        self.assertTrue(self.register(C.byref(r), C.byref(m)))
        self.assertEqual(r.entries[0].id, m.id)
        before = bytes(r)
        self.assertFalse(self.register(C.byref(r), C.byref(m)))
        self.assertEqual(bytes(r), before)
        for i in range(7):
            doc = dict(VALID, id="prism.test-" + str(i))
            other = self.parsed(doc)
            self.assertTrue(self.register(C.byref(r), C.byref(other)))
        before = bytes(r)
        self.assertFalse(self.register(C.byref(r), C.byref(self.parsed(dict(VALID, id="prism.overflow")))))
        self.assertEqual(bytes(r), before)

    def test_path_and_id_rejections(self):
        for bad in ("../bg-x.rgb565", "backgrounds/../bg-x.rgb565",
                    "backgrounds/bg-../x.rgb565", "/backgrounds/bg-x.rgb565",
                    "backgrounds/bg-X.rgb565", "C:/backgrounds/bg-x.rgb565",
                    "backgrounds/bg-x.rgb565:stream", "backgrounds/bg-x.png",
                    "backgrounds/bg-x.rgb565 ", "backgrounds/bg-.rgb565",
                    "backgrounds/bg-x\\.rgb565", "backgrounds/bg-%2e.rgb565"):
            doc = copy.deepcopy(VALID)
            doc["backgrounds"]["dawn"] = bad
            self.reject(encode(doc))
        for bad in ("flux", "prism.preview", "prism.flux", "aster.foo",
                    "con.foo", "prism./x", "prism.1", "prism..x", "prism.",
                    "prism." + "a" * 48, "Prism.foo"):
            self.reject(encode(dict(VALID, id=bad)))
        doc = copy.deepcopy(VALID)
        doc["backgrounds"]["night"] = doc["backgrounds"]["dawn"]
        self.reject(encode(doc))
        doc = copy.deepcopy(VALID)
        doc["sprites"][1]["path"] = doc["sprites"][0]["path"]
        self.reject(encode(doc))

    def test_geometry_fps_and_budget(self):
        for field, value in (("width", 0), ("width", 461), ("height", 0),
                             ("x", 413), ("y", 445), ("x", -1), ("x", 4294967296),
                             ("frames", 0), ("frames", 17), ("fps", 11), ("fps", 0),
                             ("when", "shell.exec")):
            doc = copy.deepcopy(VALID)
            doc["sprites"][0][field] = value
            self.reject(encode(doc))
        doc = copy.deepcopy(VALID)
        doc["sprites"][0].update(width=200, height=200, x=0, y=0)
        self.reject(encode(doc))
        doc = copy.deepcopy(VALID)
        doc["sprites"][0].update(frames=1)
        self.reject(encode(doc))
        doc = dict(VALID, sprites=[])
        self.assertEqual(self.parsed(doc).cache_bytes, BG + SCRATCH)
        # Every frame of every conditional asset counts; a mutually exclusive
        # weather trigger is NOT a budget exemption.
        doc = dict(VALID, sprites=[dict(VALID["sprites"][0], width=120, height=100,
            x=0, y=0, frames=1, fps=0)])
        self.parsed(doc)
        doc["sprites"] += [dict(doc["sprites"][0], path=f"sprites/sp-p{i}.rgb565a8",
                                 when="rain") for i in range(2)]
        self.reject(encode(doc))
        doc = dict(VALID, sprites=[dict(VALID["sprites"][0], path=f"sprites/sp-p{i}.rgb565a8",
                                       width=1, height=1) for i in range(9)])
        self.reject(encode(doc))

    def test_schema_duplicates_unknowns_and_bounds(self):
        data = encode(VALID)
        for old, new in (
            (b'"schema":1', b'"schema":1,"schema":1'),
            (b'"schema":1', b'"schema":01'),
            (b'"schema":1', b'"schema":2'),
            (b'"schema":1', b'"schema":1.0'),
            (b'"version":1', b'"version":4294967296'),
            (b'"kind":"desktop-scene"', b'"kind":"desktop-scene","script":"exec"'),
            (b'"board":"fakepod-s31"', b'"board":"esp32-s3"'),
            (b'"width":460', b'"width":459'),
            (b'"x":180', b'"x":180,"x":180'),
            (b'"when":"always"', b'"when":"always","action":"shell.exec"'),
            (b'"night":"backgrounds/bg-night.rgb565"', b'"night":"backgrounds/bg-night.rgb565","dawn":"backgrounds/bg-dawn.rgb565"'),
        ):
            self.assertIn(old, data)
            self.reject(data.replace(old, new, 1))
        for key in VALID:
            obj = dict(VALID)
            del obj[key]
            self.reject(encode(obj))
        self.assertTrue(self.result(data + b" " * (4096 - len(data)))[0])
        for item in (b"", data + b" " * (4097 - len(data)), data + b"{}", data + b"\0",
                     b"\xef\xbb\xbf" + data, data.replace(b"storybook", b"\xff")):
            self.reject(item)
        for i in range(len(data)):
            self.reject(data[:i])
        rng = random.Random(142)
        for _ in range(400):
            self.reject(bytes(rng.randrange(256) for _ in range(rng.randrange(1, 300))))


if __name__ == "__main__":
    unittest.main()
