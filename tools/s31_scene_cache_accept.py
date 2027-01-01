#!/usr/bin/env python3
"""Real S31 allocator pressure via a separate synthetic PAL pack; no firmware hooks."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import struct
import time
from audit_fairy_scene_pack import audit, fingerprint
from build_fairy_streaming_library import HEADER, descriptor
from migrate_fairy_assets import make_layer, STATES, ROOT
from prism_asset_codec import encode
from s31_scene_lifecycle_accept import ready, pair, wait, change, checks, record
from s31_weather_accept import Link, audio_ready, counter_delta

LIMIT=3*1024*1024
SCHEMA="s31-cache-pressure-v1"
REL=Path("aster/themes/prism.fairy")
BACKUP="prism.fairy.cache-test-original"
STAGE="prism.fairy.cache-test-stage"
USED="prism.fairy.cache-test-used"
SMALL=64*64*3
LARGE=256*256*3
# Two 460x460 RGB565 backgrounds, scratch + PZC scratch, four small
# actor banks and full decoded/compressed arenas. Both 256x256 actor
# banks then exceed the real budget without changing that budget.
WARM=2*460*460*2+8190+24570+4*SMALL+917280+917472
PRESSURE=WARM+4*(LARGE-SMALL)

def require(ok,msg):
    if not ok:raise ValueError(msg)

def read(p):return json.loads(Path(p).read_text(encoding="utf-8"))
def write(p,r):
    p=Path(p);p.parent.mkdir(parents=True,exist_ok=True)
    p.write_text(json.dumps(r,indent=2,ensure_ascii=False),encoding="utf-8")

def make(sd):
    root=Path(sd)/REL
    root.mkdir(parents=True)
    for d in ("actors","layers","backgrounds"):(root/d).mkdir()
    m=read(ROOT/"tests/fixtures/theme_scene/manifest.json")
    m.update(id="prism.fairy",version=5,layers=[]);m.pop("sky")
    m["timeline"]=[[360,"backgrounds/bg-day.rgb565",0,0,0],[1200,"backgrounds/bg-night.rgb565",0,0,1]]
    for name,color in (("day",0x3A85),("night",0x0845)):
        (root/f"backgrounds/bg-{name}.rgb565").write_bytes(struct.pack("<H",color)*(460*460))
    index={}
    for slot,key in enumerate(("person","pet"),1):
        index[key]=[]
        for ordinal,size in ((1,64),(2,256)):
            layers=[]
            for state,name in enumerate(STATES[:3]):
                path=f"layers/ly-{slot}-{ordinal}-{name}.rgb565a8"
                # The large bounding box is intentional, not an original character.
                layer=make_layer(path,slot,1,state,0 if slot==1 else 204,150,size,size,2,10)
                layers.append(layer)
                # Distinct two frames with actual compression/CRC and alpha.
                color=0x1700+slot*0x2000+state*0x40
                raw=b"".join(struct.pack("<HB",color+i*0x20,210)*(size*size) for i in range(2))
                (root/path).write_bytes(raw)
            descriptor(root,slot,ordinal,layers)
            for l in layers:
                p=root/l["path"];data,_=encode(p.read_bytes(),size*size*3,True)
                require(data.startswith(b"PZC1"),"fixture did not compress")
                p.write_bytes(data)
            if ordinal==1:m["layers"].extend(layers)
            name=f"cache-{key}-{size}"
            index[key].append({"variant":ordinal,"id":name,"source":name})
    (root/"manifest.json").write_text(json.dumps(m,separators=(",",":")),encoding="ascii")
    (root/"actors/library.pal").write_bytes(HEADER.pack(b"PAL1",1,2,2,0))
    write(root/"actor-index.json",index)
    r=audit(root,True)
    require(fixture_ok(r),"generated fixture audit failed")
    return root,r

def fixture_ok(r):
    return (r.get("result")=="PASS" and r.get("counts")==[2,2] and r.get("crc_requested") and
            r.get("pages",0)>0 and r.get("pages")==r.get("crc_pages") and
            {(a["slot"],a["id"],a["max_frame_bytes"]) for a in r.get("actors",[])}
            =={(1,1,SMALL),(1,2,LARGE),(2,1,SMALL),(2,2,LARGE)})

def install(fixture_sd,sd,original_audit,out):
    src=Path(fixture_sd).resolve()/REL;dst=Path(sd).resolve()/REL
    require(src!=dst,"fixture must be on a separate directory")
    backup=dst.with_name(BACKUP);stage=dst.with_name(STAGE);used=dst.with_name(USED)
    require(dst.is_dir() and not any(p.exists() for p in (backup,stage,used)),"original missing or previous test directories exist; do not overwrite")
    old=read(original_audit)
    require(old.get("result")=="PASS" and fingerprint(dst)[0]==old.get("fingerprint"),"SD original differs from original release audit")
    r=audit(src,True);require(fixture_ok(r),"invalid synthetic pressure fixture")
    shutil.copytree(src,stage)
    require(fingerprint(stage)[0]==r["fingerprint"],"destination copy mismatch; original has not moved")
    dst.rename(backup)
    try:stage.rename(dst)
    except BaseException:
        backup.rename(dst);raise
    r["compare_fingerprint"]=fingerprint(dst)[0]
    r["original_fingerprint"]=old["fingerprint"];r["fixture_schema"]=SCHEMA
    require(r["compare_fingerprint"]==r["fingerprint"],"installed fixture mismatch")
    write(out,r);print("Installed synthetic fixture; original preserved:",backup)

def restore(sd,fixture_audit,original_audit):
    dst=Path(sd).resolve()/REL;backup=dst.with_name(BACKUP);used=dst.with_name(USED)
    original=read(original_audit);fixture=read(fixture_audit)
    require(backup.is_dir() and dst.is_dir() and not used.exists(),"backup/fixture missing or archive already exists")
    require(fingerprint(backup)[0]==original.get("fingerprint"),"original backup fingerprint mismatch")
    require(fingerprint(dst)[0]==fixture.get("fingerprint"),"active directory is not the test fixture")
    dst.rename(used)
    try:backup.rename(dst)
    except BaseException:
        used.rename(dst);raise
    require(fingerprint(dst)[0]==original["fingerprint"],"original restore fingerprint mismatch")
    print("Original Fairy restored; test fixture preserved:",used)

def cache(s,key):return s.get("CODEC",{}).get(key,0)
def evaluate(r):
    """Re-evaluate the actual observations, not only a reported PASS flag."""
    f=[];cs=r.get("cases",[])
    if r.get("fixture_schema")!=SCHEMA or r.get("expected_rate")!=96000 or r.get("counts")!=[2,2]:
        f.append("wrong fixture or sample rate")
    expected=["day","night","warm","person-large","pet-large","large-hold","person-small","pet-small","rewarm"]
    if [c.get("name") for c in cs]!=expected or any(c.get("result")!="PASS" for c in cs):
        return f+["pressure sequence incomplete or failed"]
    warm,large,hold,rewarm=cs[2]["end"],cs[4]["end"],cs[5]["end"],cs[-1]["end"]
    if pair(warm)!=(1,1) or cache(warm,"cache_bytes")!=917280 or cache(warm,"stream_bytes")!=917472:
        f.append("full original decoded/compressed arenas not warmed")
    if pair(large)!=(2,2) or any(large["SCENE"].get(k+"_frame_bytes")!=LARGE for k in ("person","pet")):
        f.append("maximum-sized actors not published")
    if not (counter_delta(warm,hold,"CODEC","cache_evictions") or 0)>0:
        f.append("real budget eviction not observed")
    if cache(hold,"cache_bytes")>=cache(warm,"cache_bytes"):
        f.append("decoded cache arena did not shrink")
    if pair(rewarm)!=(1,1) or not cache(rewarm,"cache_bytes") or not cache(rewarm,"stream_bytes"):
        f.append("cache did not rewarm with small actors")
    # Once both pixel banks contain the two-frame loop, playback can use
    # them forever without invoking the codec. Include the shrinking actor
    # transitions, but require reuse AFTER actual cache reallocation.
    recovered=next((s for c in cs[6:] for k in ("start","selected","end")
                    if (s:=c.get(k)) is not None and cache(s,"cache_bytes")>0
                    and cache(s,"stream_bytes")>0),None)
    if recovered is None or not any((counter_delta(recovered,rewarm,"CODEC",k) or 0)>0
                                    for k in ("block_hits","reuse")):
        f.append("decoded/compressed cache reuse not observed after recovery")
    f.extend(checks(cs[0]["start"],rewarm,96000))
    for c in cs:
        for a,b in ((c["start"],c["end"]),):
            f.extend(checks(a,b,96000))
        for s in (c["start"],c.get("selected",c["end"]),c["end"]):
            if not 0<s["SCENE"].get("live",0)<=s["SCENE"].get("peak",0)<=LIMIT:
                f.append("scene budget or resource accounting invalid")
    for c in (cs[5],cs[-1]):
        if any((counter_delta(c["start"],c["end"],"SCENE",k+"_frames") or 0)<=0 for k in ("person","pet")):
            f.append("actors stopped advancing during observation")
    if counter_delta(cs[0]["start"],rewarm,"THEME","switches")!=0:f.append("theme switched during pressure test")
    if not r.get("restored"):f.append("original test pair and automatic weather/period not restored")
    return list(dict.fromkeys(f))

def run(port,audit_path,out,timeout):
    a=read(audit_path)
    require(timeout>=5,"timeout must be >=5 seconds")
    require(fixture_ok(a) and a.get("fixture_schema")==SCHEMA and a.get("fingerprint")==a.get("compare_fingerprint") and a.get("original_fingerprint"),"run install and audit fixture first")
    import serial
    r=dict(schema=1,fixture_schema=SCHEMA,mode="cache-pressure",expected_rate=96000,counts=[2,2],fingerprint=a["fingerprint"],original_fingerprint=a["original_fingerprint"],cases=[],restored=False,findings=[],result="REVIEW")
    out=Path(out);out.parent.mkdir(parents=True,exist_ok=True)
    with out.with_suffix(".log").open("w",encoding="utf-8") as log:
        ser=serial.Serial(port=None,baudrate=115200,timeout=.2)
        ser.port,ser.dtr,ser.rts=port,False,False
        try:
            with ser:
                link=Link(ser,log); verified=False
                def step(name,slot,id):
                    print(name,flush=True)
                    c=change(link,slot,id,96000,timeout,1.5);c["name"]=name;r["cases"].append(c)
                    require(c["result"]=="PASS","actor switch review")
                def observe(name,seconds):
                    print(name,flush=True)
                    s=wait(link,ready,timeout);time.sleep(seconds);e=link.snapshot()
                    f=checks(s,e,96000)
                    if not ready(e) or pair(e)!=pair(s):f.append("scene not stable")
                    r["cases"].append(dict(name=name,start=s,end=e,findings=f,result="REVIEW" if f else "PASS"))
                    require(not f,name+" review")
                try:
                    s=wait(link,ready,timeout)
                    require([s["SCENE"].get(k+"_count") for k in ("person","pet")]==[2,2],"not running synthetic fixture; do not select actors")
                    verified=True
                    require(pair(s)==(1,1),"select both small actors (variant 1) before starting")
                    require(audio_ready(s,96000,45),"play 96k/24 FLAC with at least 46 seconds remaining")
                    for period,night in (("day",0),("night",1)):
                        print(period,flush=True)
                        c=record(link,period,lambda s,n=night:ready(s) and pair(s)==(1,1) and s["ENV"].get("applied_night")==n and s["ENV"].get("test_period")==n+1,96000,timeout,action=lambda p=period:link.override("clear",p))
                        r["cases"].append(c);require(c["result"]=="PASS","period review")
                    wait(link,lambda s:ready(s) and cache(s,"cache_bytes")==917280 and cache(s,"stream_bytes")==917472,timeout)
                    observe("warm",2)
                    step("person-large",1,2);step("pet-large",2,2)
                    observe("large-hold",4)
                    step("person-small",1,1);step("pet-small",2,1)
                    wait(link,lambda s:ready(s) and cache(s,"cache_bytes")>0 and cache(s,"stream_bytes")>0,timeout)
                    observe("rewarm",4)
                finally:
                    if verified:
                        try:
                            link.send("aster ui fairy cancel");link.wait(lambda l,_:True if l.strip().endswith("FAIRY LIFECYCLE cancel") else None,5)
                            link.override("auto","auto")
                            s=wait(link,ready,timeout)
                            for slot,id in enumerate(pair(s),1):
                                if id!=1:change(link,slot,1,0,timeout,1.5);s=link.snapshot()
                            wait(link,lambda s:ready(s) and pair(s)==(1,1) and s["ENV"].get("test_period")==0 and s["ENV"].get("test_weather")==-1,timeout)
                            r["restored"]=True
                        except Exception as e:r["findings"].append("restore: "+str(e))
        except Exception as e:r["findings"].append(str(e))
    r["findings"].extend(evaluate(r))
    if not r["findings"]:r["result"]="PASS"
    write(out,r);print(r["result"],out);return 0 if r["result"]=="PASS" else 1

def recheck(report,audit_path,out):
    """Offline correction of the original v1 observation-window false negative.
    Preserve the source report and every captured snapshot; no hardware rerun.
    """
    src=Path(report);out=Path(out)
    require(src.resolve()!=out.resolve() and not out.exists(),"choose a new verification output; preserve source")
    data=src.read_bytes();r=json.loads(data);a=read(audit_path)
    require(fixture_ok(a) and a.get("fixture_schema")==SCHEMA and
            a.get("fingerprint")==a.get("compare_fingerprint")==r.get("fingerprint") and
            a.get("original_fingerprint")==r.get("original_fingerprint"),"fixture audit/report mismatch")
    old=list(r.get("findings",[]))
    require(r.get("result") in ("PASS","REVIEW"),"unknown source status")
    # Never clear an unrelated hardware, transport, audio, or cleanup fault.
    window="decoded/compressed cache reuse not observed after recovery"
    f=[x for x in old if x!=window]
    f.extend(evaluate(r))
    if r["result"]=="REVIEW" and not old:f.append("source REVIEW without findings")
    r["recheck"]=dict(schema=1,source_sha256=hashlib.sha256(data).hexdigest(),
                      source_result=r["result"],source_findings=old,
                      correction="include actor downsizing after cache reallocation")
    r["findings"]=list(dict.fromkeys(f));r["result"]="REVIEW" if r["findings"] else "PASS"
    write(out,r);print(r["result"],out)
    return 0 if r["result"]=="PASS" else 1

def main():
    p=argparse.ArgumentParser(description=__doc__);s=p.add_subparsers(dest="cmd",required=True)
    m=s.add_parser("make");m.add_argument("--fixture",type=Path,required=True)
    i=s.add_parser("install");i.add_argument("--fixture",type=Path,required=True);i.add_argument("--sd",type=Path,required=True);i.add_argument("--original-audit",type=Path,required=True);i.add_argument("--output",type=Path,required=True)
    t=s.add_parser("run");t.add_argument("--port",required=True);t.add_argument("--audit",type=Path,required=True);t.add_argument("--output",type=Path,required=True);t.add_argument("--timeout",type=float,default=30)
    r=s.add_parser("restore");r.add_argument("--sd",type=Path,required=True);r.add_argument("--audit",type=Path,required=True);r.add_argument("--original-audit",type=Path,required=True)
    v=s.add_parser("recheck");v.add_argument("--report",type=Path,required=True);v.add_argument("--audit",type=Path,required=True);v.add_argument("--output",type=Path,required=True)
    a=p.parse_args()
    if a.cmd=="make":
        root,_=make(a.fixture);print("Fixture:",root,"modeled warm/pressure bytes:",WARM,PRESSURE)
    elif a.cmd=="install":install(a.fixture,a.sd,a.original_audit,a.output)
    elif a.cmd=="restore":restore(a.sd,a.audit,a.original_audit)
    elif a.cmd=="recheck":return recheck(a.report,a.audit,a.output)
    else:return run(a.port,a.audit,a.output,a.timeout)
    return 0
if __name__=="__main__":raise SystemExit(main())
