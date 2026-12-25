"""Host PRAC parser/scheduler regression; synthetic data only."""
import os, pathlib, subprocess, struct, tempfile, unittest
ROOT=pathlib.Path(__file__).resolve().parents[1]
RUNTIME=ROOT/'systems/zephyr/ui/launcher'
class ActorRuntimeTest(unittest.TestCase):
    def test_parser_and_timing(self):
        data=bytearray(struct.pack('<4sHHHBB',b'PRAC',1,460,460,2,5))
        for slot in range(2):
            data.extend(struct.pack('<hhB3x',330+60*slot,355,10 if slot==0 else 8))
            for state in range(5):data.extend(struct.pack('<HHHhh',120 if slot==0 else 60,160 if slot==0 else 60,21 if slot==0 else 11,55 if slot==0 else 30,158 if slot==0 else 59))
        with tempfile.TemporaryDirectory() as d:
            p=pathlib.Path(d);(p/'scene.prac').write_bytes(data);exe=p/('actor.exe' if os.name=='nt' else 'actor')
            subprocess.run([os.environ.get('CC','cc'),'-std=c11','-Wall','-Wextra','-Werror','-I'+str(RUNTIME),str(RUNTIME/'prism_actor_runtime.c'),str(ROOT/'tests/prism_actor_runtime_test.c'),'-o',str(exe)],check=True)
            subprocess.run([str(exe),str(p/'scene.prac')],check=True)
if __name__=='__main__':unittest.main()
