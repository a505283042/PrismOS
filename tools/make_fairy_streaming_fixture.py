"""Synthetic PAL/1 fixture, no private artwork. 48 persons + 12 pets."""
import argparse
import json
from pathlib import Path
import struct
from build_fairy_streaming_library import HEADER, descriptor
from migrate_fairy_assets import make_layer, STATES, ROOT

def make(sd):
    root=Path(sd)/"aster/themes/prism.fairy"
    root.mkdir(parents=True)
    (root/"actors").mkdir()
    (root/"layers").mkdir()
    (root/"backgrounds").mkdir()
    m=json.loads((ROOT/"tests/fixtures/theme_scene/manifest.json").read_text())
    m.update(id="prism.fairy",version=5,layers=[])
    m.pop("sky")
    m["timeline"]=[[360,"backgrounds/bg-day.rgb565",0,0,0],[1200,"backgrounds/bg-night.rgb565",0,0,1]]
    for name,color in (("day",0x1234),("night",0x4321)):
        (root/f"backgrounds/bg-{name}.rgb565").write_bytes(struct.pack("<H",color)*(460*460))
    counts=(48,12)
    index={}
    for slot in (1,2):
        key="person" if slot==1 else "pet"
        index[key]=[]
        for id in range(1,counts[slot-1]+1):
            layers=[]
            for state in range(3):
                # Changing clip geometry verifies the old cache is evicted.
                w,h=4+id%9,6+id%7
                path=f"layers/ly-{slot}-{id}-{STATES[state]}.rgb565a8"
                layer=make_layer(path,slot,1,state,280+slot*40,300,w,h,2,2)
                layers.append(layer)
                color=0x8000+slot*0x1000+id*8+state
                (root/path).write_bytes(b"".join(struct.pack("<HB",color+i,255)*(w*h) for i in (0,1)))
            descriptor(root,slot,id,layers)
            if id==1: m["layers"].extend(layers)
            index[key].append({"variant":id,"id":f"{key}-{id}","source":f"{key}-{id}"})
    (root/"manifest.json").write_text(json.dumps(m,separators=(",",":")),encoding="ascii")
    (root/"actors/library.pal").write_bytes(HEADER.pack(b"PAL1",1,*counts,0))
    (root/"actor-index.json").write_text(json.dumps(index),encoding="utf-8")
    return root

if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--sd",type=Path,required=True)
    print(make(p.parse_args().sd))
