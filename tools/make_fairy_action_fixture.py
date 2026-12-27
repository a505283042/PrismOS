"""Synthetic PAD/1 extras above the unchanged PAL fixture."""
import argparse,struct
from pathlib import Path
from make_fairy_streaming_fixture import make
def actions(sd):
    root=make(sd)
    for slot in (1,2):
        # Person randomly signals; pet only responds (chance=0).
        (root/f"actors/a-{slot}-1.pad").write_bytes(
            struct.pack("<4s6H",b"PAD1",1,slot,1,1,1,100 if slot==1 else 0)+
            struct.pack("<10H",280+slot*40,300,5,7,5,5,100,1,1,2 if slot==1 else 1))
        (root/f"layers/ac-{slot}-1-1.rgb565a8").write_bytes(
            b"".join(struct.pack("<HB",0x07e0+slot+i,255)*35 for i in range(5)))
    return root
if __name__=="__main__":
    p=argparse.ArgumentParser();p.add_argument("--sd",required=True,type=Path)
    print(actions(p.parse_args().sd))
