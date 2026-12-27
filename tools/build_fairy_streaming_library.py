"""Compile a complete local mixed-frame library for Fairy PAL/1.

All resources remain data files under one prism.fairy theme. The base manifest
contains only the original two actors; new actors have fixed PAC descriptors.
"""
import argparse
import json
from pathlib import Path
import struct
import tempfile
from migrate_fairy_assets import migrate, raw_actor, scan, require

HEADER=struct.Struct("<4sHHHH")
CLIP=struct.Struct("<HHHHHH")
MAX_ACTORS=128

def descriptor(stage,slot,ordinal,layers):
    require(len(layers)==3,"Expected idle/music/sleep")
    data=HEADER.pack(b"PAC1",1,slot,ordinal,0)
    for l in layers:
        fields=tuple(l[k] for k in ("x","y","width","height","frames","fps"))
        data+=CLIP.pack(*fields)
        p=stage/l["path"]
        require(p.stat().st_size==l["width"]*l["height"]*l["frames"]*3,
                f"Wrong frame asset length: {p.name}")
    (stage/f"actors/a-{slot}-{ordinal}.pac").write_bytes(data)


def candidates(inventory):
    result={}
    for name,actions in inventory["characters"].items():
        if name.casefold()=="boss":
            # This group contains multiple beasts with combat actions.
            # No fabricated sad/joy: stand is deliberately used for all states.
            for action,files in actions.items():
                if action.endswith("-stand"):
                    actor=f"{name}/{action[:-6]}"
                    result[actor]=(2,{"stand":files},["stand"]*3)
        else:
            # Only a provisional filename-based partition, not visual recognition.
            result[name]=(1 if name.isdigit() else 2,actions,["stand","joy","sad"])
    return result


def build(legacy,raw,out,people=(),pets=(),exclude=()):
    raw=Path(raw).resolve();out=Path(out).resolve()
    require(not out.exists() and not out.is_relative_to(raw),"Output must be new and outside source")
    legacy=Path(legacy).resolve()
    require(not legacy.is_dir() or not out.is_relative_to(legacy),"Output must be outside legacy source")
    inventory=scan(raw)
    pool=candidates(inventory)
    require(len(set(people))==len(people) and len(set(pets))==len(pets) and not set(people)&set(pets),
            "Conflicting actor slot override")
    require((set(people)|set(pets)|set(exclude))<=set(pool),"Unknown actor ID in overrides/exclusions")
    require(not (set(people)|set(pets))&set(exclude),"Excluded actor also selected")
    for name in exclude: del pool[name]
    for slot,names in ((1,people),(2,pets)):
        for name in names:
            _,a,m=pool[name];pool[name]=(slot,a,m)
    slots=[[name for name in sorted(pool,key=lambda n:(n.casefold(),n)) if pool[name][0]==slot] for slot in (1,2)]
    counts=[len(ls)+1 for ls in slots]
    require(all(1<=n<=MAX_ACTORS for n in counts),"PAL/1 max 128 actors per slot")
    out.parent.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".fairy-library-",dir=out.parent) as tmp:
        stage=Path(tmp)/"scene"
        migrate(legacy,stage)
        (stage/"actors").mkdir()
        manifest=json.loads((stage/"manifest.json").read_text())
        index={}
        for slot,key,names in ((1,"person",slots[0]),(2,"pet",slots[1])):
            descriptor(stage,slot,1,[l for l in manifest["layers"] if l["slot"]==slot])
            index[key]=[{"variant":1,"source":"legacy","id":"legacy","actions":{"idle":"idle","music":"music","sleep":"sleep"}}]
            for ordinal,name in enumerate(names,2):
                _,actions,mapping=pool[name]
                print(f"{key} {ordinal}/{counts[slot-1]}: {name}",flush=True)
                layers=raw_actor(raw,{"characters":{name:actions}},stage,name,slot,ordinal,mapping=mapping)
                descriptor(stage,slot,ordinal,layers)
                index[key].append({"variant":ordinal,"source":name,"id":name,
                    "actions":dict(zip(("idle","music","sleep"),mapping)),
                    "anchor":"canvas-bottom-center (provisional)"})
        (stage/"actors/library.pal").write_bytes(HEADER.pack(b"PAL1",1,*counts,0))
        (stage/"actor-index.json").write_text(json.dumps(index,ensure_ascii=False,indent=2),encoding="utf-8")
        (stage/"actor-library.json").write_text(json.dumps(inventory,ensure_ascii=False,indent=2),encoding="utf-8")
        report={"schema":"PAL/1","scanned_groups":inventory["character_count"],
                "scanned_actions":inventory["action_count"],"classified_images":inventory["image_count"],
                "person":counts[0],"pet":counts[1],"legacy_included":2,"excluded":list(exclude),
                "raw_actor_count":len(pool),"base_layers":len(manifest["layers"]),
                "asset_bytes":sum(p.stat().st_size for p in stage.rglob("*") if p.is_file()),
                "classification":"provisional filename heuristic; --person/--pet override",
                "active_states":["idle","music","sleep"]}
        (stage/"library-report.json").write_text(json.dumps(report,ensure_ascii=False,indent=2),encoding="utf-8")
        require(not out.exists(),"Output appeared during build")
        stage.rename(out)
    return report


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--legacy",type=Path,required=True)
    p.add_argument("--raw",type=Path,required=True)
    p.add_argument("--out",type=Path,required=True)
    p.add_argument("--person",action="append",default=[],help="Override named actor classification as person (repeat)")
    p.add_argument("--pet",action="append",default=[],help="Override named actor classification as pet (repeat)")
    p.add_argument("--exclude",action="append",default=[],help="Explicitly skip an actor ID (repeat)")
    a=p.parse_args()
    print(json.dumps(build(a.legacy,a.raw,a.out,a.person,a.pet,a.exclude),ensure_ascii=False,indent=2))

if __name__=="__main__":
    main()
