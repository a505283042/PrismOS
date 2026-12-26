#!/usr/bin/env python3
"""Automated FakePod S31 FLUX/Fairy switching acceptance over one serial port.

Uses the firmware's theme stress command (which validates each transition and
guards internal heap), plus passive audio/bitmap/QoS snapshots. No firmware
change, no playback commands, no concurrent COM readers.
"""
import argparse
import json
import re
import time
from pathlib import Path
import s31_fairy_baseline as baseline


class SerialLink:
    def __init__(self, serial_port, log):
        self.ser, self.log = serial_port, log
        self.parser = baseline.Parser()
        self.fragment = b""
        self.started = None
        self.ended = None
        self.refused = None

    def send(self, cmd):
        self.log.write(f">>> {cmd}\n")
        self.log.flush()
        self.ser.write((cmd+"\r\n").encode("ascii"))
        self.ser.flush()

    def poll(self):
        raw = self.ser.readline()
        if not raw:
            return None
        self.fragment += raw
        if not self.fragment.endswith(b"\n"):
            if len(self.fragment)>16384:
                self.fragment=b""
                self.parser.invalid+=1
            return None
        line = self.fragment.decode("utf-8",errors="replace")
        self.fragment = b""
        self.log.write(line)
        self.log.flush()
        # Do not confuse an echoed command with a firmware completion record.
        m = re.search(r"THEME STRESS start target=(\d+)",line)
        if m:
            self.started = int(m.group(1))
        m = re.search(r"THEME STRESS end=(\w+) done=(\d+) target=(\d+)",line)
        if m:
            self.ended = {"reason":m.group(1),"done":int(m.group(2)),"target":int(m.group(3))}
        if "THEME STRESS refused:" in line:
            self.refused = line.strip()
        return self.parser.feed(line)

    def snapshot(self, timeout):
        self.send("aster ui fairy stats")
        deadline = time.monotonic()+timeout
        while time.monotonic()<deadline:
            sample=self.poll()
            if sample is not None:
                return sample
        raise RuntimeError("No complete FAIRY BASELINE response (COM port, firmware or UI busy)")

    def stop_stress(self):
        self.send("aster ui theme stress stop")
        deadline=time.monotonic()+3
        while self.ended is None and time.monotonic()<deadline:
            self.poll()


def baseline_args(a):
    return argparse.Namespace(
        label="auto-theme-switch", expect_theme=None,
        expect_rate=None if a.idle else a.rate, expect_idle=a.idle,
        expect_codec=None if a.idle else a.codec, steady_audio=not a.idle,
        expect_pcm_buffer_kib=None if a.idle else a.pcm_kib,
        require_audio_qos=not a.idle and not a.no_qos,
        max_pcm_empty_events=None if a.idle else 0,
        max_interval_progress_gap_ms=None if a.idle else a.max_gap_ms,
        min_switches=a.cycles*2,
        require_adaptive_animation=getattr(a,"require_adaptive_animation",False),
    )


def preflight(s,a):
    th, m, p = s["THEME"], s["MEDIA"], s["PLAYER"]
    if th["active"] not in ("flux","fairy") or th["app"] or th["off"] or th["fault"] or th.get("preparing",0):
        raise RuntimeError("Require visible FLUX/Fairy home, no foreground APP, screen on, no pending theme")
    if s["UI"]["pipe_fault"] or m["result"] or m["error"]:
        raise RuntimeError("Existing display/media error; resolve before acceptance")
    if a.idle:
        if p["result"] or p["state"] not in (0,4):
            raise RuntimeError("Idle test requires stopped playback")
    else:
        if p["result"] or p["state"]!=2 or p["rate"]!=a.rate or p["bits"]!=a.bits or m["state"]!=2 or m["codec"]!=baseline.CODECS[a.codec] or m["endpoint"]!=1:
            raise RuntimeError(f"Start a long native wired {a.rate} Hz/{a.bits} bit {a.codec.upper()} track before running")
        pcm=s.get("PCM",{})
        if not pcm.get("active") or pcm.get("fallback") or pcm.get("capacity")!=a.pcm_kib*128:
            raise RuntimeError("Expected PCM ring not active")
        if not a.no_qos and not s.get("QOS",{}).get("active"):
            raise RuntimeError("Expected audio QoS not active")


def validate_sample(s,first,a):
    preflight_audio = not a.idle
    t,m,p=s["THEME"],s["MEDIA"],s["PLAYER"]
    if t["app"] or t["off"] or t["fault"] or s["UI"]["pipe_fault"]:
        raise RuntimeError("Unexpected APP, screen off or display fault during stress")
    if m["result"] or m["error"]:
        raise RuntimeError(f"Media error={m['error']} stage={m.get('error_stage')} (see JSON/log)")
    if preflight_audio:
        fm=first["MEDIA"]
        if p["state"]!=2 or m["state"]!=2 or p["rate"]!=a.rate or p["bits"]!=a.bits or any(m.get(k)!=fm.get(k) for k in ("session","seeks","codec","rate","endpoint")):
            raise RuntimeError("Playback session/rate/codec/route changed: use one long track without seek")
        pcm=s.get("PCM",{})
        if not pcm.get("active") or pcm.get("fallback") or pcm.get("capacity")!=a.pcm_kib*128:
            raise RuntimeError("PCM buffer inactive or fallback")
        if baseline.delta32(first["PCM"]["empty"],pcm["empty"]):
            raise RuntimeError("PCM ring starvation event observed")
        if not a.no_qos and not s.get("QOS",{}).get("active"):
            raise RuntimeError("Audio QoS inactive")
    elif p["state"] not in (0,4):
        raise RuntimeError("Playback started during idle acceptance")


def run_acceptance(link,a,samples,meta):
    initial=link.snapshot(a.snapshot_timeout)
    samples.append(initial)
    preflight(initial,a)
    first_session=initial["MEDIA"].get("session")
    # A user can start on Fairy; only count requested stress cycles after
    # settling on FLUX. This alignment is not part of the stress report.
    if initial["THEME"]["active"]=="fairy":
        link.send("aster ui theme flux")
        deadline=time.monotonic()+a.snapshot_timeout+10
        while time.monotonic()<deadline:
            time.sleep(a.interval)
            initial=link.snapshot(a.snapshot_timeout)
            if initial["THEME"]["active"]=="flux" and not initial["THEME"].get("preparing",0):
                break
        else:
            raise RuntimeError("Could not align to FLUX")
        preflight(initial,a)
        if not a.idle and initial["MEDIA"].get("session")!=first_session:
            raise RuntimeError("Playback session changed while aligning to FLUX")
        meta["initial_alignment"]="fairy_to_flux"
    samples[0]=initial
    target=a.cycles*2
    meta["requested_switches"]=target
    meta["stress_issued"]=True
    link.started=link.ended=link.refused=None
    link.send(f"aster ui theme stress {target}")
    deadline=time.monotonic()+(a.test_timeout or (11*target+30))
    start_deadline=time.monotonic()+15
    while time.monotonic()<deadline:
        if link.refused:
            raise RuntimeError(link.refused)
        if link.ended:
            break
        if link.started is None and time.monotonic()>=start_deadline:
            raise RuntimeError("Firmware did not acknowledge stress start (busy or wrong firmware)")
        time.sleep(a.interval)
        s=link.snapshot(a.snapshot_timeout)
        samples.append(s)
        validate_sample(s,initial,a)
        done=baseline.delta32(initial["THEME"]["switches"],s["THEME"]["switches"])
        pcm=s.get("PCM",{})
        print(f"switches {done}/{target} | {s['THEME']['active']} | PCM {pcm.get('fill',0)}/{pcm.get('capacity',0)} | QoS {s.get('QOS',{}).get('mode','-')}",flush=True)
        if done>target:
            raise RuntimeError("Unexpected additional theme switches")
    if link.refused:
        raise RuntimeError(link.refused)
    if link.started!=target or link.ended!={"reason":"complete","done":target,"target":target}:
        raise RuntimeError(f"Firmware stress not completed: start={link.started} end={link.ended}")
    # Capture final settled state after firmware completion, not just before it.
    time.sleep(a.interval)
    end=link.snapshot(a.snapshot_timeout)
    samples.append(end)
    validate_sample(end,initial,a)
    if baseline.delta32(initial["THEME"]["switches"],end["THEME"]["switches"])!=target:
        raise RuntimeError("Final switch count mismatch")
    if end["THEME"]["active"]!="flux" or end["THEME"]["ready"] or end["THEME"].get("preparing",0) or end["BITMAP"]["live"] or end["BITMAP"]["owner_bytes"]:
        raise RuntimeError("Final FLUX resource release check failed")
    if end["STREAM"].get("pack_live",0):
        raise RuntimeError("Animation pack handles retained on FLUX")


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port",required=True)
    parser.add_argument("--baud",type=int,default=115200)
    parser.add_argument("--cycles",type=int,default=20,help="Full FLUX->Fairy->FLUX cycles (1..100)")
    parser.add_argument("--interval",type=float,default=2,help="Snapshot spacing, seconds")
    parser.add_argument("--snapshot-timeout",type=float,default=8)
    parser.add_argument("--test-timeout",type=float,default=None,help="Override firmware-derived overall timeout, seconds")
    parser.add_argument("--rate",type=int,choices=(88200,96000),default=96000)
    parser.add_argument("--bits",type=int,default=24)
    parser.add_argument("--codec",choices=tuple(baseline.CODECS),default="flac")
    parser.add_argument("--pcm-kib",type=int,choices=(128,256,384,512),default=384)
    parser.add_argument("--max-gap-ms",type=float,default=150)
    parser.add_argument("--require-adaptive-animation",action="store_true",help="Require enabled adaptive animation telemetry")
    parser.add_argument("--no-qos",action="store_true",help="A/B on firmware with QoS disabled, retains PCM checks")
    parser.add_argument("--idle",action="store_true",help="Test with playback stopped instead of high-rate PCM")
    parser.add_argument("--output",type=Path,default=Path("artifacts/fairy-baseline/qos-auto-switch.json"))
    a=parser.parse_args()
    if not 1<=a.cycles<=100 or a.interval<2 or a.snapshot_timeout<=0 or (a.test_timeout is not None and a.test_timeout<=0) or a.max_gap_ms<0:
        parser.error("Require cycles 1..100, interval >=2, positive timeouts and nonnegative gap")
    a.output.parent.mkdir(parents=True,exist_ok=True)
    samples=[];meta={"cycles":a.cycles,"requested_switches":a.cycles*2,"stress_issued":False}
    error=None
    invalid=0
    try:
        import serial
        with a.output.with_suffix(".log").open("w",encoding="utf-8") as log:
            ser=serial.Serial(port=None,baudrate=a.baud,timeout=0.2,write_timeout=2)
            ser.port=a.port;ser.dtr=False;ser.rts=False
            ser.open()
            link=SerialLink(ser,log)
            try:
                run_acceptance(link,a,samples,meta)
            except (Exception,KeyboardInterrupt) as exc:
                error=str(exc) or "Interrupted by user"
            finally:
                if meta["stress_issued"] and link.ended is None:
                    try:
                        link.stop_stress()
                    except Exception as exc:
                        meta["stop_error"]=str(exc)
                meta.update(firmware_start=link.started,firmware_end=link.ended,firmware_refusal=link.refused)
                invalid=link.parser.invalid+int(link.parser.current is not None)
                ser.close()
    except (Exception,KeyboardInterrupt) as exc:
        error=str(exc) or "Interrupted by user"
    report=baseline.summarize(samples,invalid,baseline_args(a))
    report["auto_switch"]=meta
    report["baseline_result"]=report["result"]
    if error:
        report["result"]="FAIL"
        report["capture_error"]=error
    else:
        report["result"]="PASS" if report["result"]=="CAPTURED" else "FAIL"
    report["limitations"].append("Software acceptance only: confirm listening quality separately.")
    a.output.write_text(json.dumps(report,indent=2)+"\n",encoding="utf-8")
    print(f"{report['result']}: {a.output}",flush=True)
    if error:
        print(error,flush=True)
    return 0 if report["result"]=="PASS" else 1


if __name__=="__main__":
    raise SystemExit(main())
