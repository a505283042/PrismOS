"""Combine already-exported schema 2 actor variants into one Fairy scene.

No image conversion, rescaling, or legacy PRAP reconstruction is performed.
The board parser is the final strict contract gate. Output is never overwritten.
"""
import argparse
import copy
import json
from pathlib import Path, PurePosixPath
import shutil
import tempfile

BG_BYTES = 460*460*2
LEGACY_PERIODS = ((300,0),(480,0),(720,0),(1020,0),(1200,1))

def manifest(folder):
    doc=json.loads((folder/"manifest.json").read_text(encoding="utf-8"))
    if (doc.get("schema"),doc.get("kind"),doc.get("board"),doc.get("width"),doc.get("height")) != (
            2,"desktop-scene","fakepod-s31",460,460):
        raise ValueError(f"{folder}: not a 460x460 S31 schema 2 package")
    return doc

def periods(doc):
    return tuple((r[0],r[4]) for r in doc["timeline"]) if "timeline" in doc else LEGACY_PERIODS

def asset(folder, relative, expected):
    rel=PurePosixPath(relative)
    if rel.is_absolute() or not rel.parts or ".." in rel.parts or "\\" in relative or ":" in relative:
        raise ValueError(f"Unsafe path: {relative}")
    path=(folder / Path(*rel.parts)).resolve()
    if not path.is_relative_to(folder.resolve()) or not path.is_file() or path.stat().st_size!=expected:
        raise ValueError(f"Missing or wrong size: {path} (expected {expected})")
    return path

def layer_bytes(layer):
    w,h,n=(layer[k] for k in ("width","height","frames"))
    if any(type(i) is not int for i in (w,h,n)) or not (1<=w<=460 and 1<=h<=460 and 1<=n<=1024):
        raise ValueError("Invalid sprite extent/frame count")
    return w*h*n*3

def combine(base, people, pets, out):
    base=Path(base).resolve(); out=Path(out).resolve()
    if out.exists(): raise FileExistsError(f"Refusing to overwrite {out}")
    doc=manifest(base)
    original=copy.deepcopy(doc["layers"])
    output=copy.deepcopy(doc)
    output["id"]="prism.fairy"
    bands={}; copied={}; index={}
    for slot, sources, category in [(1,people,"person"),(2,pets,"pet")]:
        variants=[]
        if not sources:
            sources=[base]
        for source in sources:
            source=Path(source).resolve()
            data=manifest(source)
            if periods(data)!=periods(doc):
                raise ValueError(f"{source}: timeline boundaries/night flags differ from base")
            layers=[l for l in data["layers"] if l.get("slot",0)==slot]
            ids=sorted(set(l["variant"] for l in layers))
            if not ids and (source!=base or (people if slot==1 else pets)):
                raise ValueError(f"{source}: no {category} actor slot")
            if ids!=list(range(1,len(ids)+1)):
                raise ValueError(f"{source}: non-contiguous variant IDs")
            for v in ids:
                variants.append((source,v,[l for l in layers if l["variant"]==v]))
        if len(variants)>8:
            raise ValueError(f"{category}: at most 8 variants per current scene contract")
        band=[]; index[category]=[]
        for number,(source,old,layers) in enumerate(variants,1):
            index[category].append({"variant":number,"source":source.name,"source_variant":old})
            for i,layer in enumerate(layers):
                layer=copy.deepcopy(layer)
                destination=f"layers/ly-actor-{slot}-{number}-{i}.rgb565a8"
                copied[destination]=asset(source,layer["path"],layer_bytes(layer))
                layer.update(path=destination,slot=slot,variant=number)
                band.append(layer)
        bands[slot]=band
    # Preserve author painter order for existing bands. For an absent band,
    # insert alongside the other actor band, or before foreground/weather/effects.
    layers=[]; placed=set()
    for layer in original:
        slot=layer.get("slot",0)
        if slot in (1,2):
            if slot not in placed:
                layers.extend(bands[slot]); placed.add(slot)
        else:
            layers.append(layer)
            copied[layer["path"]]=asset(base,layer["path"],layer_bytes(layer))
    for slot in (1,2):
        if slot in placed: continue
        actor_indexes=[i for i,l in enumerate(layers) if l.get("slot",0) in (1,2)]
        if actor_indexes: at=actor_indexes[-1]+1
        else: at=next((i for i,l in enumerate(layers) if l.get("role") in ("foreground","weather","effect")),len(layers))
        layers[at:at]=bands[slot]
        placed.add(slot)
    if len(layers)>32: raise ValueError("More than 32 layers; split the library into smaller packs")
    paths=[l["path"] for l in layers]
    if len(set(paths))!=len(paths): raise ValueError("Layer path collision")
    output["layers"]=layers
    bg=list(doc.get("sky",{}).values())+[r[1] for r in doc.get("timeline",[])]+list(doc.get("weather_sky",{}).values())
    for rel in bg:
        if rel in paths: raise ValueError("Background / layer path collision")
        copied[rel]=asset(base,rel,BG_BYTES)
    encoded=json.dumps(output,ensure_ascii=True,separators=(",",":")).encode("ascii")
    if len(encoded)>16384: raise ValueError("Scene manifest exceeds 16 KiB")
    out.parent.mkdir(parents=True,exist_ok=True)
    # A failed copy must never leave an apparently valid half-installed pack.
    with tempfile.TemporaryDirectory(prefix=".fairy-stage-",dir=out.parent) as tmp:
        stage=Path(tmp)/"pack"; stage.mkdir()
        for rel,src in copied.items():
            dest=stage/rel
            dest.parent.mkdir(parents=True,exist_ok=True)
            shutil.copyfile(src,dest)
        (stage/"actor-index.json").write_text(json.dumps(index,ensure_ascii=False,indent=2),encoding="utf-8")
        (stage/"manifest.json").write_bytes(encoded)
        if out.exists(): raise FileExistsError(f"Refusing to overwrite {out}")
        stage.rename(out)
    return out

if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--base",type=Path,required=True,help="Base schema 2 package folder")
    parser.add_argument("--person",type=Path,action="append",default=[],help="Import all person variants from this package; repeat")
    parser.add_argument("--pet",type=Path,action="append",default=[],help="Import all pet variants from this package; repeat")
    parser.add_argument("--out",type=Path,required=True,help="New folder, never overwrite")
    args=parser.parse_args()
    print(combine(args.base,args.person,args.pet,args.out))
