#!/usr/bin/env python3
"""Offline evidence gate. Never creates or pushes a release tag."""
import argparse
import json
from pathlib import Path

def gate(a,sweeps,behavior,lifecycle,weather,visual,cache_evidence=None,cache_audit=None):
    f=[]
    def require(ok,msg):
        if not ok:f.append(msg)
    require(a.get("result")=="PASS" and a.get("crc_requested") and a.get("pages")==a.get("crc_pages") and a.get("pages",0)>0 and a.get("actions",0)>0,"full compressed pack CRC/action audit missing")
    require(a.get("fingerprint") and a.get("fingerprint")==a.get("compare_fingerprint"),"Studio/SD fingerprint comparison missing")
    require(a.get("scanned_groups")==47,"47 source groups not established by export report")
    require(a.get("actions",0)>=365 and a.get("action_frames",0)>=5905,"original all-action coverage not established")
    for r in [*sweeps,behavior,lifecycle]:
        require(r.get("result")=="PASS" and r.get("restored") and r.get("fingerprint")==a.get("fingerprint") and r.get("counts")==a.get("counts") and all(c.get("result")=="PASS" for c in r.get("cases",[])),"hardware report failed or pack mismatch")
    covered=set()
    for r in sweeps:
        require(r.get("mode")=="sweep" and r.get("expected_rate")==96000,"sweep must use 96k FLAC")
        covered.update((c.get("slot"),c.get("variant")) for c in r.get("cases",[]) if c.get("result")=="PASS")
    expected={(v["slot"],v["id"]) for v in a.get("actors",[])}
    require(bool(expected) and expected==covered,"exported actor coverage incomplete")
    require(behavior.get("mode")=="behavior" and behavior.get("expected_rate")==0 and any(c.get("name")=="behavior" and c.get("result")=="PASS" for c in behavior.get("cases",[])),"idle signal/peer behavior evidence missing")
    names={c.get("name") for c in lifecycle.get("cases",[]) if c.get("result")=="PASS"}
    require(lifecycle.get("mode")=="lifecycle" and lifecycle.get("expected_rate")==96000 and {"day","night","auto","APP: open music player now","APP: return home now","SCREEN: turn off now","SCREEN: wake now","FLUX","Fairy reload"}<=names,"96k lifecycle coverage incomplete")
    cases=[c for r in [*sweeps,behavior] for c in r.get("cases",[])]
    require(any((c.get("cache",{}).get("io_calls") or 0)>0 for c in cases),"cold resource IO not observed")
    require(any((c.get("cache",{}).get("block_hits") or 0)>0 or (c.get("cache",{}).get("stream_reuse_bytes") or 0)>0 for c in cases),"cache reuse not observed")
    eviction=any((c.get("cache",{}).get("cache_evictions") or 0)>0 for c in cases)
    if cache_evidence is not None or cache_audit is not None:
        from s31_scene_cache_accept import evaluate,fixture_ok
        try:
            separate=(fixture_ok(cache_audit or {}) and
                      cache_audit["fingerprint"]==cache_audit["compare_fingerprint"]==cache_evidence["fingerprint"] and
                      cache_audit["original_fingerprint"]==cache_evidence["original_fingerprint"]==a["fingerprint"] and
                      cache_evidence["result"]=="PASS" and not cache_evidence["findings"] and not evaluate(cache_evidence))
        except (KeyError,TypeError,ValueError):
            separate=False
        require(separate,"separate cache pressure evidence failed or does not match original pack")
        eviction=eviction or separate
    require(eviction,"cache eviction not observed; run large actor stress or document separate test")
    periods={(c.get("weather"),c.get("period")) for c in weather.get("cases",[]) if c.get("result")=="PASS" and min(c.get("actor_fps",{}).values(),default=0)>=9.5 and c.get("environment_fps",0)>=4.5 and c.get("cloud_fps",0)>=4.5}
    require(weather.get("result")=="PASS" and weather.get("expected_rate")==96000 and weather.get("require_pipeline") and weather.get("require_stream") and weather.get("restored") and len(periods)==12,"post-20 full 96k weather regression missing")
    require(visual,"actual audio listening, Studio/device visual comparison and real-clock day/night observation not confirmed")
    return {"schema":1,"result":"REVIEW" if f else "PASS","candidate":"Stable Scene Runtime V1.0","fingerprint":a.get("fingerprint"),"covered_actors":len(covered),"expected_actors":len(expected),"missing_actors":sorted(expected-covered),"findings":f}
def main():
    p=argparse.ArgumentParser(description=__doc__)
    for k in ("audit","behavior","lifecycle","weather","output"):p.add_argument("--"+k,required=True,type=Path)
    p.add_argument("--sweep",required=True,action="append",type=Path);p.add_argument("--visual-confirmed",action="store_true")
    p.add_argument("--cache-evidence",type=Path);p.add_argument("--cache-audit",type=Path)
    a=p.parse_args();read=lambda p:json.loads(p.read_text(encoding="utf-8"))
    r=gate(read(a.audit),[read(p) for p in a.sweep],read(a.behavior),read(a.lifecycle),read(a.weather),a.visual_confirmed,read(a.cache_evidence) if a.cache_evidence else None,read(a.cache_audit) if a.cache_audit else None)
    a.output.parent.mkdir(parents=True,exist_ok=True);a.output.write_text(json.dumps(r,indent=2),encoding="utf-8")
    print(json.dumps(r,indent=2));return 0 if r["result"]=="PASS" else 1
if __name__=="__main__":raise SystemExit(main())
