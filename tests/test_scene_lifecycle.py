import contextlib
import io
import sys
import tempfile
import unittest
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"tools"))
from make_fairy_action_fixture import actions
from audit_fairy_scene_pack import audit,pixel
from prism_asset_codec import encode
from s31_scene_lifecycle_accept import behavior_pair
from scene_release_gate import gate

class Lifecycle(unittest.TestCase):
    def test_export_and_behavior(self):
        with tempfile.TemporaryDirectory() as t,contextlib.redirect_stdout(io.StringIO()):
            root=actions(t);r=audit(root,True,root)
            self.assertEqual(r["result"],"PASS",r["errors"])
            self.assertEqual(r["counts"],[48,12])
            self.assertEqual(r["actions"],2)
            self.assertEqual([a["slot"] for a in behavior_pair(r)],[1,2])
            self.assertEqual(r["fingerprint"],r["compare_fingerprint"])
            (root/"layers/ly-1-1-idle.rgb565a8").write_bytes(b"bad")
            self.assertEqual(audit(root)["result"],"REVIEW")
    def test_compressed_crc(self):
        with tempfile.TemporaryDirectory() as t:
            p=Path(t)/"frame";raw=bytes([1,2,255])*4000
            data,_=encode(raw*2,len(raw),True);p.write_bytes(data)
            r=pixel(p,len(raw),2,True);self.assertEqual(r["pages"],r["crc_pages"])
            self.assertGreater(r["pages"],0)
            d=bytearray(data);d[32]^=1;p.write_bytes(d)
            with self.assertRaises(ValueError):pixel(p,len(raw),2,True)
    def test_empty_gate_refuses_release(self):
        self.assertEqual(gate({},[],{},{},{},False)["result"],"REVIEW")
