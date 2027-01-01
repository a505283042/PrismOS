#!/usr/bin/env python3
"""S31 scene release acceptance. Use the exported pack audit, not guessed actor IDs."""
import argparse
import json
import time
from pathlib import Path
from s31_weather_accept import Link, audio_findings, audio_ready, counter_delta

KEYS=("person","pet")
def pair(s):
    return tuple(s["SCENE"].get(k+"_id") for k in KEYS)

def ready(s):
    t=s["THEME"];c=s.get("SCENE",{})
    return t["active"]=="prism.scene" and not any(t.get(k) for k in ("app","off","fault")) and all(c.get(k)==1 for k in ("ready","worker","layered")) and c.get("select_pending")==c.get("lifecycle_pending")==0

def wait(link,predicate,timeout):
    end=time.monotonic()+timeout
    while True:
        s=link.snapshot()
        if predicate(s):return s
        if time.monotonic()>=end:raise TimeoutError("state not reached: "+str(s.get("SCENE",{})))
        time.sleep(.35)

def delta(a,b,section,key):
    return counter_delta(a,b,section,key)

def checks(a,b,rate):
    f=audio_findings(a,b,rate)
    for section,key in (("THEME","failures"),("THEME","rollbacks")):
        if delta(a,b,section,key)!=0:f.append(section+" "+key+" changed or missing")
    if a.get("SCENE",{}).get("drain_errors")!=0 or b.get("SCENE",{}).get("drain_errors")!=0:f.append("display drain error or missing diagnostics")
    if b["THEME"].get("fault"):f.append("theme fault")
    if b.get("SCENE",{}).get("peak",0)>3*1024*1024:f.append("3 MiB scene budget exceeded")
    return f

def request(link,slot,variant):
    link.send(f"aster ui fairy actor {slot} {variant}")
    ack=f"FAIRY LIFECYCLE queued slot={slot} variant={variant} tap=0"
    link.wait(lambda line,_:True if line.strip().endswith(ack) else None,5)

def change(link,slot,variant,rate,timeout,hold):
    a=wait(link,ready,timeout);target=list(pair(a));target[slot-1]=variant
    if pair(a)!=tuple(target):request(link,slot,variant)
    b=wait(link,lambda s:ready(s) and pair(s)==tuple(target),timeout)
    time.sleep(hold);c=link.snapshot()
    f=checks(a,c,rate)
    if not ready(c) or pair(c)!=tuple(target):f.append("pair not stable")
    for key in KEYS:
        if c["SCENE"].get(key+"_frame_bytes",0)<=0:f.append(key+" has no published frame")
    if c["SCENE"].get("select_failed") or delta(a,c,"SCENE","lifecycle_rejected")!=0:f.append("selection rejected")
    if delta(a,c,"SCENE","lifecycle_accepted")!=int(pair(a)!=tuple(target)):f.append("selection ACK mismatch")
    stats={k:delta(a,c,"CODEC",k) for k in ("io_calls","io_bytes","block_hits","stream_reuse_bytes","cache_evictions")}
    return dict(slot=slot,variant=variant,result="PASS" if not f else "REVIEW",findings=f,
                start=a,selected=b,end=c,cache=stats)

def record(link,name,predicate,rate,timeout,manual=False,action=None):
    a=link.snapshot()
    if manual:print(name,flush=True)
    if action:action()
    b=wait(link,predicate,timeout)
    time.sleep(1);c=link.snapshot();f=checks(a,c,rate)
    if not predicate(c):f.append("state no longer matches")
    return dict(name=name,start=a,transition=b,end=c,findings=f,result="PASS" if not f else "REVIEW")

def command_theme(link,name):
    link.send("aster ui theme "+name)
    link.wait(lambda line,_:True if "THEME queued="+name+" " in line else None,5)

def behavior_pair(audit):
    def eligible(c,mask):return c["events"]&mask and c["conditions"]&1 and c["conditions"]&4 and c["weight"]
    for a in audit["actors"]:
        if not a.get("chance") or not any(eligible(c,1) and c["signal"] for c in a["clips"]):continue
        for b in audit["actors"]:
            if b["slot"]!=a["slot"] and any(eligible(c,2) for c in b["clips"]):
                return [a,b]
    raise ValueError("no exported daytime idle random-signal/peer-compatible pair")

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--mode",choices=("sweep","behavior","lifecycle"),required=True)
    p.add_argument("--port",required=True);p.add_argument("--baud",type=int,default=115200)
    p.add_argument("--audit",required=True,type=Path);p.add_argument("--output",required=True,type=Path)
    p.add_argument("--expect-rate",type=int,choices=(0,96000),default=96000)
    p.add_argument("--slot",choices=("person","pet","both"),default="both")
    p.add_argument("--first",type=int,default=1);p.add_argument("--last",type=int,default=128)
    p.add_argument("--all",action="store_true");p.add_argument("--seconds",type=float,default=45)
    p.add_argument("--timeout",type=float,default=30);p.add_argument("--hold",type=float,default=1.5)
    args=p.parse_args()
    if args.hold<1 or args.timeout<5 or args.seconds<5 or not 1<=args.first<=args.last<=128:p.error("invalid interval")
    if args.mode=="behavior" and args.expect_rate:p.error("behavior uses idle audio (--expect-rate 0)")
    audit=json.loads(args.audit.read_text(encoding="utf-8"))
    if audit["result"]!="PASS":p.error("pack audit must PASS")
    import serial
    r=dict(schema=1,mode=args.mode,expected_rate=args.expect_rate,fingerprint=audit["fingerprint"],counts=audit["counts"],cases=[],findings=[],restored=False,result="REVIEW")
    args.output.parent.mkdir(parents=True,exist_ok=True)
    with args.output.with_suffix(".log").open("w",encoding="utf-8") as log:
        ser=serial.Serial(port=None,baudrate=args.baud,timeout=.2)
        ser.port,ser.dtr,ser.rts=args.port,False,False
        try:
            with ser:
                link=Link(ser,log);original=None
                try:
                    s=wait(link,ready,args.timeout);original=pair(s)
                    if [s["SCENE"].get(k+"_count") for k in KEYS]!=audit["counts"]:raise ValueError("device PAL counts differ from audit")
                    if args.expect_rate and not audio_ready(s,args.expect_rate,3):raise ValueError("start 96k/24 FLAC before testing")
                    if args.mode=="behavior" and s["PLAYER"]["state"]==2:raise ValueError("pause player for idle behavior")
                    if args.mode=="sweep":
                        for slot,k in enumerate(KEYS,1):
                            if args.slot not in (k,"both"):continue
                            rows=[a for a in audit["actors"] if a["slot"]==slot and args.first<=a["id"]<=args.last]
                            if not args.all and rows:rows=list({a["id"]:a for a in (rows[0],max(rows,key=lambda a:a["max_frame_bytes"]),rows[-1])}.values())
                            for a in rows:
                                print(f"{k} {a['id']}/{audit['counts'][slot-1]} {a['source']}",flush=True)
                                c=change(link,slot,a["id"],args.expect_rate,args.timeout,args.hold)
                                c["max_frame_bytes"]=a["max_frame_bytes"];r["cases"].append(c)
                                if c["result"]!="PASS":raise ValueError("selection/audio review; resume at failed ordinal")
                        # Revisit selected extremes only on representative (non-full) sweep.
                        if not args.all:
                            for slot,k in enumerate(KEYS,1):
                                if args.slot not in (k,"both"):continue
                                rows=[a for a in audit["actors"] if a["slot"]==slot and args.first<=a["id"]<=args.last]
                                if rows:r["cases"].append(change(link,slot,max(rows,key=lambda a:a["max_frame_bytes"])["id"],args.expect_rate,args.timeout,args.hold))
                    elif args.mode=="behavior":
                        link.override("clear","day")
                        for a in behavior_pair(audit):r["cases"].append(change(link,a["slot"],a["id"],0,args.timeout,args.hold))
                        a=wait(link,lambda s:ready(s) and s["ENV"].get("applied_night")==0,args.timeout)
                        samples=[a];end=time.monotonic()+args.seconds
                        while time.monotonic()<end:
                            time.sleep(min(2,max(0,end-time.monotonic())));samples.append(link.snapshot())
                        b=samples[-1];f=checks(a,b,0)
                        starts={k:{n:delta(a,b,"SCENE",k+"_"+n+"_starts") for n in ("action","signal","peer","tap")} for k in KEYS}
                        if not any(starts[k]["signal"] and starts[KEYS[1-i]]["peer"] for i,k in enumerate(KEYS)):f.append("random signal/peer-compatible action not observed")
                        if delta(a,b,"SCENE","action_fallbacks")!=0:f.append("action fallback or missing counter")
                        if any(not ready(s) or s["PLAYER"]["state"]==2 or pair(s)!=pair(a) for s in samples):f.append("behavior window not idle/visible/stable")
                        r["cases"].append(dict(name="behavior",start=a,end=b,samples=samples,starts=starts,findings=f,result="PASS" if not f else "REVIEW",cache={k:delta(a,b,"CODEC",k) for k in ("io_calls","io_bytes","block_hits","stream_reuse_bytes","cache_evictions")}))
                    else:
                        def home(s):return ready(s) and pair(s)==original
                        def released(s):return s["SCENE"].get("live")==s["SCENE"].get("worker")==s["SCENE"].get("ready")==0
                        for period,night in (("day",0),("night",1)):
                            r["cases"].append(record(link,period,lambda s,n=night:home(s) and s["ENV"].get("applied_night")==n and s["ENV"].get("night")==n and s["ENV"].get("test_period")==n+1,args.expect_rate,args.timeout,action=lambda p=period:link.override("clear",p)))
                        r["cases"].append(record(link,"auto",lambda s:home(s) and s["ENV"].get("test_period")==0 and s["ENV"].get("test_weather")==-1 and s["ENV"].get("night")==s["ENV"].get("applied_night"),args.expect_rate,args.timeout,action=lambda:link.override("auto","auto")))
                        r["cases"].append(record(link,"APP: open music player now",lambda s:s["THEME"].get("app")==1 and released(s),args.expect_rate,args.timeout,manual=True))
                        r["cases"].append(record(link,"APP: return home now",home,args.expect_rate,args.timeout,manual=True))
                        r["cases"].append(record(link,"SCREEN: turn off now",lambda s:s["THEME"].get("off")==1 and s["SCENE"].get("target_fps")==0,args.expect_rate,args.timeout,manual=True))
                        r["cases"].append(record(link,"SCREEN: wake now",home,args.expect_rate,args.timeout,manual=True))
                        r["cases"].append(record(link,"FLUX",lambda s:s["THEME"]["active"]=="flux" and released(s),args.expect_rate,args.timeout,action=lambda:command_theme(link,"flux")))
                        r["cases"].append(record(link,"Fairy reload",home,args.expect_rate,args.timeout,action=lambda:command_theme(link,"prism.scene")))
                finally:
                    if original:
                        try:
                            link.send("aster ui fairy cancel")
                            link.wait(lambda line,_:True if line.strip().endswith("FAIRY LIFECYCLE cancel") else None,5)
                            link.override("auto","auto")
                            s=link.snapshot()
                            if s["THEME"]["active"]=="flux":command_theme(link,"prism.scene")
                            s=wait(link,ready,args.timeout)
                            for slot,id in enumerate(original,1):
                                if pair(s)[slot-1]!=id:change(link,slot,id,0,args.timeout,args.hold);s=link.snapshot()
                            s=wait(link,lambda t:ready(t) and pair(t)==original and t["ENV"].get("test_period")==0 and t["ENV"].get("test_weather")==-1,args.timeout)
                            r["restored"]=True
                        except Exception as e:r["findings"].append("restore: "+str(e))
        except Exception as e:r["findings"].append(str(e))
    if r["cases"] and r["restored"] and not r["findings"] and all(c["result"]=="PASS" for c in r["cases"]):r["result"]="PASS"
    args.output.write_text(json.dumps(r,indent=2,ensure_ascii=False),encoding="utf-8")
    print(r["result"],args.output);return 0 if r["result"]=="PASS" else 1
if __name__=="__main__":raise SystemExit(main())
