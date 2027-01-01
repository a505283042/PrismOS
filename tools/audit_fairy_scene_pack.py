#!/usr/bin/env python3
"""Read-only PAL/PAC/PAD/PZC export audit; optionally decode every compressed page."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import zlib

PAGE=8190
STATES=("idle","music","sleep")

def require(ok,message):
    if not ok:
        raise ValueError(message)

def unpack(fmt,data):
    return struct.unpack(fmt,data)

def decode(mode,data,raw):
    out=bytearray();i=0
    if mode==0:
        require(len(data)==raw,"raw page length")
        return data
    if mode in (1,5):
        while i<len(data):
            k=data[i];i+=1;n=(k&127)+1
            if k<128:
                require(i+n<=len(data) and len(out)+n<=raw,"bad LZ literal")
                out.extend(data[i:i+n]);i+=n
            else:
                n+=2
                require(i+2<=len(data) and len(out)+n<=raw,"bad LZ backref")
                d=int.from_bytes(data[i:i+2],"little");i+=2
                require(0<d<=len(out),"bad LZ distance")
                pattern=out[-d:]
                out.extend((pattern*((n+d-1)//d))[:n])
    elif mode==2:
        require(raw%3==0,"bad sparse shape")
        while i<len(data):
            k=data[i];i+=1;n=((k&127)+1)*3
            require(len(out)+n<=raw,"bad sparse length")
            if k>=128:out.extend(bytes(n))
            else:
                require(i+n<=len(data),"bad sparse literal")
                out.extend(data[i:i+n]);i+=n
    elif mode in (3,4):
        require(len(data)>=2 and raw%2==0,"bad palette")
        count=data[0]+1;bits=6 if mode==3 else 8;start=1+2*count
        require(count<=1<<bits and start+(raw//2*bits+7)//8==len(data),"bad palette length")
        for j in range(raw//2):
            bit=j*bits;pos=start+bit//8
            v=int.from_bytes(data[pos:pos+2],"little")>>(bit%8)&((1<<bits)-1)
            require(v<count,"bad palette index");out.extend(data[1+2*v:3+2*v])
    else:raise ValueError("unknown PZC mode")
    require(len(out)==raw,"decoded length mismatch")
    return bytes(out)

def pixel(path,frame,frames,crc):
    raw=frame*frames;physical=path.stat().st_size
    if physical==raw:return {"bytes":physical,"raw":raw,"pages":0,"crc_pages":0}
    with path.open("rb") as f:
        magic,r,fr,page,count=unpack("<4s4I",f.read(20))
        blocks=(frame+PAGE-1)//PAGE
        require(magic==b"PZC1" and r==raw and fr==frame and page==PAGE and count==blocks*frames and 20+count*24<physical<raw,"invalid PZC header")
        entries=[unpack("<6I",f.read(24)) for _ in range(count)]
        for i,(off,n,size,stored_crc,mode,ref) in enumerate(entries):
            require(size==min(PAGE,frame-i%blocks*PAGE) and 0<n<=size and 20+count*24<=off<=physical-n and mode<=5 and (n==size if mode==0 else n<size),"invalid page index")
            require((i>=blocks and ref==i-blocks and entries[ref][4]!=5 and entries[ref][2]==size) if mode==5 else ref==0,"invalid delta ref")
        if crc:
            previous={}
            for i,(off,n,size,stored_crc,mode,ref) in enumerate(entries):
                f.seek(off);page=decode(mode,f.read(n),size)
                if mode==5:page=bytes(a^b for a,b in zip(page,previous[i%blocks]))
                require(zlib.crc32(page)==stored_crc,f"CRC page {i}")
                previous[i%blocks]=page
        return {"bytes":physical,"raw":raw,"pages":count,"crc_pages":count if crc else 0}

def geometry(g,pad=False):
    x,y,w,h,n,fps=g
    require(0<w<=256 and 0<h<=256 and x<=460-w and y<=460-h and 1<=n<=1024 and ((1<=fps<=10) if pad or n>1 else fps==0),"invalid clip geometry/FPS")
    return w*h*3,n

def fingerprint(root):
    h=hashlib.sha256();count=0
    for p in sorted(root.rglob("*")):
        require(not p.is_symlink(),"symlink not supported")
        if not p.is_file():continue
        rel=p.relative_to(root).as_posix()
        # All portable resource files, not Windows FS metadata or preview screenshots.
        if rel not in ("manifest.json","actor-index.json","actor-library.json","library-report.json","environment.pen","cloud.pcl","motion.pmo") and rel.split("/")[0] not in ("actors","layers","backgrounds","motion"):continue
        fh=hashlib.sha256()
        with p.open("rb") as f:
            for b in iter(lambda:f.read(1024*1024),b""):fh.update(b)
        h.update(rel.encode("utf-8")+b"\0"+fh.digest());count+=1
    return h.hexdigest(),count

def audit(root,crc=False,compare=None):
    root=Path(root).resolve()
    report=dict(schema=1,result="REVIEW",scope="PAL/PAC/PAD/PZC export audit",crc_requested=crc,errors=[],actors=[],counts=[],files=0,raw_bytes=0,stored_bytes=0,pages=0,crc_pages=0)
    def asset(rel,frame,frames):
        try:
            p=root/rel;require(p.resolve().is_relative_to(root) and not p.is_symlink(),"unsafe path")
            r=pixel(p,frame,frames,crc)
            report["files"]+=1
            for k,v in (("raw_bytes",r["raw"]),("stored_bytes",r["bytes"]),("pages",r["pages"]),("crc_pages",r["crc_pages"])):report[k]+=v
        except (OSError,ValueError,struct.error) as e:report["errors"].append(f"{rel}: {e}")
    try:
        magic,version,np,nt,reserved=unpack("<4s4H",(root/"actors/library.pal").read_bytes())
        require(magic==b"PAL1" and version==1 and reserved==0 and 1<=np<=128 and 1<=nt<=128,"invalid PAL")
        report["counts"]=[np,nt]
        m=json.loads((root/"manifest.json").read_text(encoding="utf-8"))
        require(m["id"]=="prism.fairy" and m["schema"]==2 and m["width"]==m["height"]==460 and len(m["timeline"])==2 and len(m["layers"])==6,"invalid Fairy manifest")
        require([r[4] for r in m["timeline"]]==[0,1],"invalid day/night timeline")
        for rel in sorted({r[1] for r in m["timeline"]}|set(m.get("weather_sky",{}).values())):
            require(rel.startswith("backgrounds/bg-") and rel.endswith(".rgb565"),"bad background path")
            asset(rel,460*460*2,1)
        index=json.loads((root/"actor-index.json").read_text(encoding="utf-8"))
        lib_report=root/"library-report.json"
        if lib_report.exists():
            summary=json.loads(lib_report.read_text(encoding="utf-8"))
            report["scanned_groups"]=summary.get("scanned_groups")
            report["scanned_actions"]=summary.get("scanned_actions")
            report["reported_actions"]=summary.get("all_actions")
            report["reported_action_frames"]=summary.get("all_action_frames")
            require(summary.get("person")==np and summary.get("pet")==nt,"library report counts disagree")
        bases={l["path"]:l for l in m["layers"]}
        for slot,number in enumerate((np,nt),1):
            key=("person","pet")[slot-1];rows=index[key]
            require(len(rows)==number and [v["variant"] for v in rows]==list(range(1,number+1)),"actor-index ordinals disagree")
            for ordinal,row in enumerate(rows,1):
                rel=f"actors/a-{slot}-{ordinal}"
                actor=dict(slot=slot,id=ordinal,source=row.get("id"),clips=[],max_frame_bytes=0,states=[])
                report["actors"].append(actor)
                try:
                    data=(root/(rel+".pac")).read_bytes()
                    require(len(data)==48 and unpack("<4s4H",data[:12])==(b"PAC1",1,slot,ordinal,0),"invalid PAC")
                    for k,state in enumerate(STATES):
                        g=unpack("<6H",data[12+k*12:24+k*12]);frame,frames=geometry(g)
                        path=f"layers/ly-{slot}-{ordinal}-{state}.rgb565a8"
                        actor["max_frame_bytes"]=max(actor["max_frame_bytes"],frame)
                        actor["states"].append(dict(state=state,frames=frames,frame_bytes=frame))
                        if ordinal==1:
                            layer=bases[path]
                            require(tuple(layer[q] for q in ("x","y","width","height","frames","fps"))==g,"manifest/PAC default disagreement")
                        asset(path,frame,frames)
                    side=root/(rel+".pad")
                    if side.exists():
                        data=side.read_bytes()
                        magic,ver,sid,vid,count,interval,chance=unpack("<4s6H",data[:16])
                        rec=26 if (magic,ver)==(b"PAD2",2) else 20 if (magic,ver)==(b"PAD1",1) else 0
                        require(rec and sid==slot and vid==ordinal and 1<=count<=32 and len(data)==16+count*rec and 1<=interval<=120 and chance<=100,"invalid PAD")
                        actor["interval"]=interval;actor["chance"]=chance
                        for i in range(count):
                            g=unpack("<"+"H"*(rec//2),data[16+i*rec:16+(i+1)*rec]);frame,frames=geometry(g[:6],True)
                            weight,repeats,cooldown,flags=g[6:10]
                            require(weight<=100 and 1<=repeats<=5 and cooldown<=600 and flags<=3,"invalid PAD rules")
                            events,conditions,priority=g[10:13] if rec==26 else (1|(2 if flags&1 else 0),5,0)
                            require(events<=1023 and conditions<=15 and conditions&3 and conditions&12 and priority<=15,"invalid PAD2 rules")
                            actor["clips"].append(dict(id=i+1,frames=frames,frame_bytes=frame,events=events,conditions=conditions,weight=weight,signal=bool(flags&2)))
                            actor["max_frame_bytes"]=max(actor["max_frame_bytes"],frame)
                            asset(f"layers/ac-{slot}-{ordinal}-{i+1}.rgb565a8",frame,frames)
                        if "all_actions" in row:
                            require([a["id"] for a in row["all_actions"]]==list(range(1,count+1)) and [a["frames"] for a in row["all_actions"]]==[c["frames"] for c in actor["clips"]],"index/PAD disagreement")
                    elif row.get("all_actions"):raise ValueError("indexed PAD missing")
                except (OSError,ValueError,KeyError,TypeError,struct.error) as e:report["errors"].append(f"{rel}: {e}")
                print(f"audit {key} {ordinal}/{number}",flush=True)
        report["fingerprint"],report["hashed_files"]=fingerprint(root)
        if compare:
            other,n=fingerprint(Path(compare).resolve());report["compare_fingerprint"]=other
            require(other==report["fingerprint"] and n==report["hashed_files"],"export/deployment fingerprint mismatch")
    except (OSError,ValueError,KeyError,IndexError,TypeError,struct.error) as e:report["errors"].append(str(e))
    report["actions"]=sum(len(a["clips"]) for a in report["actors"])
    report["action_frames"]=sum(c["frames"] for a in report["actors"] for c in a["clips"])
    for k,d in (("reported_actions","actions"),("reported_action_frames","action_frames")):
        if report.get(k) is not None and report[k]!=report[d]:report["errors"].append(k+" mismatch")
    report["result"]="PASS" if not report["errors"] else "REVIEW"
    return report

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--root",required=True,type=Path);p.add_argument("--compare",type=Path)
    p.add_argument("--crc",action="store_true");p.add_argument("--output",required=True,type=Path)
    a=p.parse_args();r=audit(a.root,a.crc,a.compare)
    a.output.parent.mkdir(parents=True,exist_ok=True);a.output.write_text(json.dumps(r,indent=2,ensure_ascii=False),encoding="utf-8")
    print(r["result"],a.output);return 0 if r["result"]=="PASS" else 1
if __name__=="__main__":raise SystemExit(main())
