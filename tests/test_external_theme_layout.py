"""Host C tests for the opt-in, bounded P1.4.1a JSON reader."""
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
VALID = {
    "schema": 1,
    "page": "home",
    "palette": {"bg": "#14263A", "fg": "#F1F5EF", "surface": "#28465D", "accent": "#78AE99"},
    "layout": {
        "type": "column", "role": "surface.background",
        "children": [
            {"type": "text", "role": "text.caption", "label": "外部主题"},
            {"type": "text", "role": "text.title", "bind": "system.clock"},
            {"type": "list", "role": "list.item", "bind": "desktop.apps", "item_action": "app.launch"},
            {"type": "button", "role": "button.secondary", "label": "返回 FLUX", "action": "theme.flux"},
        ],
    },
}


class Node(C.Structure):
    _fields_ = [("kind", C.c_int), ("text", C.c_char * 64)]


class Layout(C.Structure):
    _fields_ = [(n, C.c_uint32) for n in ("bg", "fg", "surface", "accent", "count")] + [
        ("nodes", Node * 4),
    ]


def encode(doc):
    return json.dumps(doc, ensure_ascii=False, separators=(",", ":")).encode()


class LayoutTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cc = shutil.which("cc") or shutil.which("gcc")
        if not cc:
            raise unittest.SkipTest("host C compiler unavailable")
        cls.temp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.temp.cleanup)
        library = Path(cls.temp.name) / "layout.so"
        subprocess.run([cc, "-std=c11", "-Wall", "-Wextra", "-Werror", "-shared", "-fPIC",
                        str(ROOT / "common/theme/prism_theme_layout.c"), "-o", str(library)],
                       check=True)
        cls.lib = C.CDLL(str(library))
        cls.parse = cls.lib.prism_layout_parse
        cls.parse.argtypes = (C.c_void_p, C.c_size_t, C.POINTER(Layout))
        cls.parse.restype = C.c_bool

    def result(self, data):
        out = Layout()
        C.memset(C.byref(out), 0xA5, C.sizeof(out))
        before = bytes(out)
        buf = C.create_string_buffer(data)
        ok = self.parse(buf, len(data), C.byref(out))
        if not ok:
            self.assertEqual(before, bytes(out), "failed parse mutated output")
        return ok, out

    def reject(self, data):
        self.assertFalse(self.result(data)[0])

    def test_owned_layout_in_file_order(self):
        ok, result = self.result(encode(VALID))
        self.assertTrue(ok)
        self.assertEqual(result.bg, 0x14263A)
        self.assertEqual(result.count, 4)
        self.assertEqual([n.kind for n in result.nodes], [0, 1, 2, 3])
        self.assertEqual(result.nodes[0].text.decode(), "外部主题")
        doc = copy.deepcopy(VALID)
        doc["layout"]["children"].reverse()
        ok, result = self.result(encode(doc))
        self.assertTrue(ok)
        self.assertEqual([n.kind for n in result.nodes], [3, 2, 1, 0])
        del doc["layout"]["children"][-1]
        self.assertTrue(self.result(encode(doc))[0])

    def test_bounds_and_no_trailing_bytes(self):
        data = encode(VALID)
        self.assertTrue(self.result(data + b" " * (4096 - len(data)))[0])
        for x in (b"", data + b" " * (4097 - len(data)), data + b"{}", data + b"\0",
                  data[:-1], b"\xef\xbb\xbf" + data):
            self.reject(x)
        for i in range(len(data)):
            self.reject(data[:i])

    def test_duplicate_unknown_missing_fields_and_bad_schema(self):
        data = encode(VALID)
        for old, new in [
            (b'"schema":1', b'"schema":1,"schema":1'),
            (b'"schema":1', b'"schema":2'),
            (b'"schema":1', b'"schema":10'),
            (b'"page":"home"', b'"page":"home","script":"run()"'),
            (b'"bg":"#14263A"', b'"bg":"#14263A","bg":"#000000"'),
            (b'"bg":"#14263A"', b'"bg":"#12345Z"'),
            (b'"page":"home"', b'"page":"../home"'),
            (b'"bind":"system.clock"', b'"bind":"file.read"'),
            (b'"action":"theme.flux"', b'"action":"shell.exec"'),
            (b'"item_action":"app.launch"', b'"item_action":"app.uninstall"'),
            (b'"role":"text.title"', b'"role":"text.title","role":"text.title"'),
            (b'"type":"column"', b'"type":"column","children":{}'),
        ]:
            self.assertIn(old, data)
            self.reject(data.replace(old, new, 1))
        for index in (1, 2, 3):
            doc = copy.deepcopy(VALID)
            del doc["layout"]["children"][index]
            self.reject(encode(doc))
        doc = copy.deepcopy(VALID)
        doc["layout"]["children"].append(doc["layout"]["children"][0])
        self.reject(encode(doc))
        del doc["layout"]["children"][1]
        self.reject(encode(doc))

    def test_utf8_controls_escapes_and_label_limit(self):
        data = encode(VALID)
        label = "外部主题".encode()
        for bad in (b"\xc0\xaf", b"\xed\xa0\x80", b"\xf4\x90\x80\x80", b"\xe4\xb8",
                    b"\x80", b"\n", b"\0", b"\\u4e00", b"a" * 64):
            self.reject(data.replace(label, bad))
        self.assertTrue(self.result(data.replace(label, b"a" * 63))[0])

    def test_invalid_random_bytes_do_not_crash(self):
        rng = random.Random(141)
        for _ in range(400):
            self.result(bytes(rng.randrange(256) for _ in range(rng.randrange(1, 300))))


if __name__ == "__main__":
    unittest.main()
