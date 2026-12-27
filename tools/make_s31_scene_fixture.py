"""Create a synthetic schema-2 S31 test fixture, not production Fairy assets."""
import argparse
import json
from pathlib import Path
import struct

def make(sd):
    root = Path(sd) / "aster/themes/prism.fairy"
    if root.exists():
        raise FileExistsError(f"Refusing to overwrite existing scene: {root}")
    manifest = json.loads((Path(__file__).resolve().parents[1]
                           / "tests/fixtures/theme_scene/manifest.json").read_text())
    manifest["id"] = "prism.fairy"
    root.mkdir(parents=True)
    for (key, name), color in zip(manifest["sky"].items(), (0x3210,0x8df2,0x9e34,0x6aeb,0x192b)):
        path = root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(struct.pack("<H", color) * (460*460))
    for slot, prefix, x, y, w, h, colors in [
        (1,"person",276,190,90,160,(0xf800,0xffe0)),
        (2,"pet",375,294,48,56,(0x07e0,0x07ff))]:
        for variant, palette in [(1,colors),(2,(0x001f,0x781f) if slot==1 else (0xf81f,0xffff))]:
            name = f"layers/ly-{prefix}{'' if variant==1 else '-2'}.rgb565a8"
            manifest["layers"].append(dict(path=name,x=x,y=y,width=w,height=h,
                frames=2,fps=2,when="always",periods=31,weather=127,role="character",
                motion="still",travel=0,cycle_ms=0,slot=slot,variant=variant))
            path = root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(b"".join(struct.pack("<HB",c,255)*(w*h) for c in palette))
    (root / "manifest.json").write_text(json.dumps(manifest,indent=2),encoding="ascii")
    return root

if __name__ == "__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sd",type=Path,required=True,help="SD root or temporary test folder")
    args=parser.parse_args()
    print(make(args.sd))
