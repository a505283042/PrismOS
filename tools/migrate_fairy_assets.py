"""Offline Fairy asset migration: legacy PRAC/ASTI or PRAP, and selected raw actors.

No changes to source files. Output is a new schema-2 scene folder. Pillow is
only required for raw images. Run 'catalog' to index a mixed image directory.
"""
import argparse
from contextlib import contextmanager
import json
from pathlib import Path, PurePosixPath
import re
import struct
import tempfile
import zipfile

ASTI = struct.Struct("<4sHHHBBI")
PRAP = struct.Struct("<4sHHBBHI")
CLIP = struct.Struct("<HHHH")
STATES = ("idle", "music", "sleep", "tap", "action")
PATTERN = re.compile(r"^(?P<character>.+?)[ _.-]+(?P<action>.+?)[ _.-]+(?P<frame>\d+)$")
IMAGE_EXT = {".png", ".webp", ".jpg", ".jpeg", ".bmp"}
MAX_FILE = 256 * 1024 * 1024
ROOT = Path(__file__).resolve().parents[1]


def require(ok, message):
    if not ok:
        raise ValueError(message)


class Legacy:
    def __init__(self, path):
        self.path = Path(path).resolve()
        self.zip = None
        self.prefix = ""
        if self.path.is_dir():
            self.path = self.path.resolve()
            require((self.path / "scene.prac").is_file(), "Expected prepared Fairy directory containing scene.prac")
        else:
            self.zip = zipfile.ZipFile(self.path)
            try:
                entries = [i for i in self.zip.infolist() if not i.is_dir()]
                require(len(entries) <= 4096, "Too many ZIP entries")
                names = [i.filename for i in entries]
                require(len({n.casefold() for n in names}) == len(names), "Duplicate ZIP paths")
                require(all(i.file_size <= MAX_FILE for i in entries), "Oversized ZIP entry")
                for n in names:
                    p = PurePosixPath(n)
                    require(not p.is_absolute() and ".." not in p.parts and "\\" not in n and ":" not in n, "Unsafe ZIP path")
                found = [n for n in names if PurePosixPath(n).name == "scene.prac"]
                require(len(found) == 1, "Expected exactly one scene.prac in ZIP")
                self.prefix = found[0][:-len("scene.prac")]
            except BaseException:
                self.zip.close()
                raise

    def exists(self, name):
        return self.prefix + name in self.zip.namelist() if self.zip else (self.path / name).is_file()

    @contextmanager
    def open(self, name):
        if self.zip:
            with self.zip.open(self.prefix + name) as f:
                yield f
        else:
            p = (self.path / name).resolve()
            require(p.is_relative_to(self.path) and p.is_file() and p.stat().st_size <= MAX_FILE, f"Missing/invalid: {name}")
            with p.open("rb") as f:
                yield f

    def read(self, name):
        with self.open(name) as f:
            return f.read(MAX_FILE + 1)

    def close(self):
        if self.zip:
            self.zip.close()


def read_asti(f, w, h, cf):
    n = w*h*(3 if cf == 4 else 2)
    require(f.read(ASTI.size) == ASTI.pack(b"ASTI", 1, w, h, cf, 0, n), "Invalid ASTI header")
    pixels = f.read(n)
    require(len(pixels) == n, "Truncated ASTI pixels")
    if cf == 3:
        return pixels
    # Legacy ASTI is planar RGB565 then A8. Scene format is interleaved.
    out = bytearray(n)
    out[0::3] = pixels[:w*h*2:2]
    out[1::3] = pixels[1:w*h*2:2]
    out[2::3] = pixels[w*h*2:]
    return out


def legacy_actor(source, slot):
    data = source.read("scene.prac")
    require(len(data) == 128 and data[:12] == struct.pack("<4sHHHBB", b"PRAC", 1, 460, 460, 2, 5), "Invalid PRAC")
    off = 12 + 58*slot
    x,y,fps = struct.unpack_from("<hhB", data, off)
    require(0 <= x <= 460 and 0 <= y <= 460 and 1 <= fps <= 20 and data[off+5:off+8] == b"\0"*3, "Invalid PRAC placement")
    clips = [struct.unpack_from("<HHHhh", data, off+8+10*i) for i in range(5)]
    for w,h,n,ax,ay in clips:
        require(1<=w<=256 and 1<=h<=256 and 1<=n<=256 and -460<=ax<=460 and -460<=ay<=460, "Invalid PRAC clip")
    return x,y,min(fps,10),clips


def layers_for_legacy(source, stage, slot):
    x,y,fps,clips = legacy_actor(source, slot)
    packed = f"a{slot}.prap"
    result = []
    def convert_state(state, read_frame):
        w,h,n,ax,ay = clips[state]
        if state >= 3:  # validate packed stream, but do not export unsupported interactive states
            for i in range(n):
                read_frame(i,w,h)
            return
        name = f"layers/ly-{slot+1}-1-{STATES[state]}.rgb565a8"
        layer = make_layer(name, slot+1, 1, state, x-ax,y-ay,w,h,n,fps)
        with (stage/name).open("wb") as out:
            for i in range(n):
                out.write(read_frame(i,w,h))
        result.append(layer)
    if source.exists(packed):
        with source.open(packed) as stream:
            header_size = PRAP.size + 5*CLIP.size
            size = header_size + sum(n*(ASTI.size+w*h*3) for w,h,n,_,_ in clips)
            require(stream.read(PRAP.size) == PRAP.pack(b"PRAP",1,header_size,5,slot,0,size), "Invalid PRAP header")
            for w,h,n,_,_ in clips:
                require(stream.read(CLIP.size) == CLIP.pack(w,h,n,0), "PRAP/PRAC clip mismatch")
            for state in range(5):
                convert_state(state, lambda i,w,h: read_asti(stream,w,h,4))
            require(not stream.read(1), "Trailing PRAP bytes")
    else:
        for state in range(3):
            def frame(i,w,h):
                with source.open(f"a{slot}_{state}_{i:03}.asti") as f:
                    pixels = read_asti(f,w,h,4)
                    require(not f.read(1), "Trailing ASTI bytes")
                    return pixels
            convert_state(state, frame)
    return result


def make_layer(name, slot, variant, state, x,y,w,h,n,fps):
    require(0<=x<=460-w and 0<=y<=460-h, f"Actor outside screen: {name} ({x},{y},{w},{h})")
    return dict(path=name,slot=slot,variant=variant,x=x,y=y,width=w,height=h,frames=n,
                fps=fps if n>1 else 0,when="playing" if state==1 else "idle",
                periods=(3 if state==1 else 1 if state==0 else 2),weather=127,
                role="character",motion="still",travel=0,cycle_ms=0)


def scan(root):
    root = Path(root).resolve()
    require(root.is_dir(), "Raw asset directory does not exist")
    groups = {}
    unmatched = []
    for path in sorted(root.rglob("*")):
        if not path.is_file() or path.suffix.lower() not in IMAGE_EXT:
            continue
        rel = path.relative_to(root).as_posix()
        require(path.resolve().is_relative_to(root), f"Unsafe source image: {rel}")
        match = PATTERN.fullmatch(path.stem)
        if not match:
            unmatched.append(rel)
            continue
        name, action, frame = match["character"], match["action"].lower(), int(match["frame"])
        # Scanner counts boss as one group; retain this original grouping.
        groups.setdefault(name, {}).setdefault(action, []).append([frame,rel])
    for actions in groups.values():
        for files in actions.values():
            files.sort()
    output = {"schema":1,"character_count":len(groups),"action_count":sum(map(len,groups.values())),
              "image_count":sum(len(f) for a in groups.values() for f in a.values()),
              "unmatched":unmatched,"characters":groups}
    return output


def raw_actor(root, catalog, stage, name, slot, variant, fps=5, mapping=None):
    from PIL import Image
    actions = catalog["characters"].get(name)
    require(actions is not None, f"Unknown character: {name}")
    # Explicit selection determines slot; do not infer pet/person visually.
    mapping = ["stand", "joy", "sad"] if mapping is None else mapping
    require(len(mapping)==3, "Three state actions required")
    for action in mapping:
        require(action in actions, f"{name}: missing {action}; choose a complete actor")
    all_sizes = []
    for action in mapping:
        files = actions[action]
        ids = [i for i,_ in files]
        require(len(ids)==len(set(ids)) and 1<=len(ids)<=1024 and ids==list(range(ids[0],ids[0]+len(ids))), f"{name}/{action}: duplicate or missing frame")
        for _,rel in files:
            with Image.open(root/rel) as im:
                require(im.width*im.height<=16_000_000, f"Image too large: {rel}")
                all_sizes.append(im.size)
    max_w,max_h=max(w for w,h in all_sizes),max(h for w,h in all_sizes)
    limit_w,limit_h=(156,180) if slot==1 else (70,75)
    scale=min(limit_w/max_w,limit_h/max_h,1)
    # Stable canvas across all actions: original canvas bottom-center, no per-frame trimming.
    w,h=max(1,round(max_w*scale)),max(1,round(max_h*scale))
    x,y=(330,355) if slot==1 else (390,355)
    layers=[]
    for state,action in enumerate(mapping):
        files=actions[action]
        path=f"layers/ly-{slot}-{variant}-{STATES[state]}.rgb565a8"
        layer=make_layer(path,slot,variant,state,x-w//2,y-h,w,h,len(files),fps)
        with (stage/path).open("wb") as dst:
            for _,rel in files:
                with Image.open(root/rel) as im:
                    rgba=im.convert("RGBA")
                    amin,amax=rgba.getchannel("A").getextrema()
                    require(amin<255 and amax>0, f"Missing transparency or entirely transparent: {rel}")
                    rgba=rgba.resize((max(1,round(im.width*scale)),max(1,round(im.height*scale))),Image.Resampling.LANCZOS)
                    canvas=Image.new("RGBA",(w,h))
                    canvas.paste(rgba,((w-rgba.width)//2,h-rgba.height))
                    data=bytearray(w*h*3)
                    pixels=canvas.tobytes()
                    for i in range(w*h):
                        r,g,b,a=pixels[4*i:4*i+4]
                        struct.pack_into("<HB",data,3*i,((r>>3)<<11)|((g>>2)<<5)|(b>>3),a)
                    dst.write(data)
        layers.append(layer)
    return layers


def migrate(source_path, out, raw=None, people=(), pets=()):
    out=Path(out).resolve()
    require(not out.exists(), f"Will not overwrite: {out}")
    src=Legacy(source_path)
    try:
        require(not src.path.is_dir() or not out.is_relative_to(src.path), "Output must be outside source")
        require(not src.exists("scene.prsc"), "Custom PRSC overlays not yet supported; use original PRAC export")
        require(not (people or pets) or raw is not None, "Raw directory required for selected actors")
        require(len(people)<=7 and len(pets)<=7 and len(people)+len(pets)<=8, "At most 8 variants per slot and 32 layers total (including legacy)")
        require(len(set(people))==len(people) and len(set(pets))==len(pets), "Duplicate actor selection")
        inventory=scan(raw) if raw is not None else None
        if raw is not None:
            raw=Path(raw).resolve()
            require(not out.is_relative_to(raw), "Output must be outside raw source")
        doc=json.loads((ROOT/"tests/fixtures/theme_scene/manifest.json").read_text())
        doc.update(id="prism.fairy",version=4,layers=[])
        doc.pop("sky")
        doc["timeline"]=[[360,"backgrounds/bg-day.rgb565",0,0,0],[1200,"backgrounds/bg-night.rgb565",0,0,1]]
        # Preserve functional UI locations; choose distinct readable day/night colors.
        doc["ui"].update(day_text=0x344c22,night_text=0xfff0cf)
        out.parent.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix=".fairy-stage-",dir=out.parent) as tmp:
            stage=Path(tmp)/"scene"
            (stage/"backgrounds").mkdir(parents=True)
            (stage/"layers").mkdir()
            for label in ("day","night"):
                with src.open(label+".asti") as f:
                    pixels=read_asti(f,460,460,3)
                    require(not f.read(1), "Trailing background bytes")
                    (stage/f"backgrounds/bg-{label}.rgb565").write_bytes(pixels)
            index={}
            for slot,names,key in ((1,people,"person"),(2,pets,"pet")):
                doc["layers"].extend(layers_for_legacy(src,stage,slot-1))
                index[key]=[{"variant":1,"source":"legacy","actions":dict(zip(STATES[:3],STATES[:3]))}]
                for v,name in enumerate(names,2):
                    doc["layers"].extend(raw_actor(raw,inventory,stage,name,slot,v))
                    index[key].append({"variant":v,"source":name,"actions":{"idle":"stand","music":"joy","sleep":"sad"},"anchor":"canvas-bottom-center (provisional)"})
            encoded=json.dumps(doc,separators=(",",":")).encode("ascii")
            require(len(doc["layers"])<=32 and len(encoded)<=16384,"Scene contract limit")
            (stage/"actor-index.json").write_text(json.dumps(index,ensure_ascii=False,indent=2),encoding="utf-8")
            if inventory is not None:
                (stage/"actor-library.json").write_text(json.dumps(inventory,ensure_ascii=False,indent=2),encoding="utf-8")
            (stage/"manifest.json").write_bytes(encoded)
            require(not out.exists(), "Output appeared during migration")
            stage.rename(out)
    finally:
        src.close()
    return out


def main():
    p=argparse.ArgumentParser(description=__doc__)
    sub=p.add_subparsers(dest="command",required=True)
    s=sub.add_parser("catalog");s.add_argument("--raw",type=Path,required=True);s.add_argument("--out",type=Path,required=True)
    m=sub.add_parser("migrate");m.add_argument("--legacy",type=Path,required=True);m.add_argument("--out",type=Path,required=True)
    m.add_argument("--raw",type=Path);m.add_argument("--person",action="append",default=[]);m.add_argument("--pet",action="append",default=[])
    args=p.parse_args()
    if args.command=="catalog":
        data=scan(args.raw)
        with args.out.open("x",encoding="utf-8") as f:
            json.dump(data,f,ensure_ascii=False,indent=2)
        print(f"{data['character_count']} character groups, {data['action_count']} actions, {data['image_count']} classified images")
    else:
        print(migrate(args.legacy,args.out,args.raw,args.person,args.pet))

if __name__=="__main__":
    main()
