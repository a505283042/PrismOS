"""Passive serial capture of S31 action events. Does not change theme or playback."""
import argparse,json,re,time
from pathlib import Path
def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument("--port",required=True);p.add_argument("--baud",type=int,default=115200)
    p.add_argument("--seconds",type=float,default=60);p.add_argument("--label",required=True);p.add_argument("--output",required=True,type=Path);a=p.parse_args()
    if not 1<=a.seconds<=600:p.error("seconds 1..600")
    import serial
    events=[];starts=[0,0];returns=[0,0];fallbacks=0;end=time.monotonic()+a.seconds
    a.output.parent.mkdir(parents=True,exist_ok=True)
    with serial.Serial(a.port,a.baud,timeout=.2) as port:
        while time.monotonic()<end:
            raw=port.readline().decode("utf-8","replace").strip()
            if "scene-action:" not in raw:continue
            print(raw);events.append(raw);m=re.search(r"slot=(\d+) clip=(\d+)",raw)
            if m and int(m[1]) in (1,2):
                (starts if int(m[2]) else returns)[int(m[1])-1]+=1
            if "rollback" in raw or "missing clip" in raw or "invalid" in raw:fallbacks+=1
    report={"label":a.label,"seconds":a.seconds,"starts":starts,"returns":returns,"optional_faults":fallbacks,"events":events,
            "result":"REVIEW" if fallbacks else "CAPTURED","note":"Passive events only: not PCM underrun or audible quality proof"}
    a.output.write_text(json.dumps(report,ensure_ascii=False,indent=2),encoding="utf-8");print("CAPTURED:",a.output)
if __name__=="__main__":main()
