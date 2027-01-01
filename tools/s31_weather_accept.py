#!/usr/bin/env python3
"""Exercise the S31 scene weather/day-night overrides. No clock or settings writes."""
import argparse
import json
import time
from pathlib import Path
from s31_fairy_baseline import Parser, delta32

WEATHER = dict(clear=1, cloudy=2, overcast=3, rain=4, snow=5, fog=6)
PERIOD = dict(day=1, night=2)


def matches(s, weather, period, pcl3=False):
    e, sc, th = s.get("ENV", {}), s.get("SCENE", {}), s["THEME"]
    return (th["active"] == "prism.scene" and not th["app"] and not th["fault"] and not th.get("off",0)
            and all(sc.get(k) == 1 for k in ("ready", "worker", "layered"))
            and e.get("test_weather") == WEATHER[weather]
            and e.get("test_period") == PERIOD[period]
            and e.get("weather") == e.get("applied_weather") == WEATHER[weather]
            and e.get("night") == e.get("applied_night") == int(period == "night")
            and 0 <= e.get("particles", -1) <= e.get("limit", -1)
            and e.get("updates", 0) > 0
            and (not pcl3 or (e.get("cloud_mask") == 3 and e.get("cloud_slots", 0) > 0
                              and e.get("cloud_bytes", 0) > 0)))


def screen_off(*samples):
    return any(s["THEME"].get("off",0) for s in samples)


def audio_ready(s, rate, seconds=0):
    if not rate:
        return True
    p, m, pcm, qos = s["PLAYER"], s["MEDIA"], s.get("PCM", {}), s.get("QOS", {})
    if not (p["rate"] == m["rate"] == rate and p["bits"] == 24 and p["state"] == m["state"] == 2
            and not p["result"] and not m["result"] and not m["error"]
            and m.get("codec") == 2 and isinstance(m.get("session"), int)
            and pcm.get("active") == qos.get("active") == 1):
        return False
    return not seconds or (p["duration_ms"]-p["position_ms"]) >= (seconds+1)*1000


def audio_findings(a, b, rate, max_gap=150):
    if not rate:
        return []
    findings = []
    if not all(audio_ready(s, rate) for s in (a,b)):
        return ["expected active 24-bit FLAC, PCM and QoS"]
    if a["MEDIA"]["session"] != b["MEDIA"]["session"] or a["MEDIA"].get("seeks") != b["MEDIA"].get("seeks"):
        return ["audio session/seek changed"]
    frames=b["MEDIA"]["frame"]-a["MEDIA"]["frame"]
    elapsed=(b["header"]["uptime_us"]-a["header"]["uptime_us"])/1e6
    if frames<=0 or elapsed<=0:
        findings.append("audio progress stopped or uptime reset")
    elif abs(elapsed*1000-frames*1000/rate)>max_gap:
        findings.append("audio progress gap exceeds threshold")
    for section, key in (("PCM", "empty"), ("QOS", "timeouts")):
        if delta32(a[section][key], b[section][key]):
            findings.append(section + " " + key + " increased")
    if delta32(a["PCM"]["fallback"],b["PCM"]["fallback"]):
        findings.append("PCM fallback increased")
    return findings


def counter_delta(a,b,section,key):
    x,y=a.get(section,{}).get(key),b.get(section,{}).get(key)
    return delta32(x,y) if isinstance(x,int) and isinstance(y,int) else None


def render_findings(case, a, b, elapsed, args):
    f=case["findings"]
    case["environment_fps"]=delta32(a["ENV"]["updates"],b["ENV"]["updates"])/elapsed
    if case["environment_fps"]<args.min_env_fps:
        f.append("environment FPS below target")
    case["actor_fps"]={}
    for k in ("person_frames","pet_frames"):
        n=counter_delta(a,b,"SCENE",k)
        if n is not None:
            case["actor_fps"][k]=n/elapsed
            if n/elapsed<args.min_actor_fps:
                f.append(k+" FPS below target")
        else:
            f.append(k+" diagnostics missing")
    n=counter_delta(a,b,"ENV","cloud_updates")
    if n is not None:
        case["cloud_fps"]=n/elapsed
        if n/elapsed<args.min_cloud_fps:
            f.append("cloud update FPS below target")
    elif args.require_perf:
        f.append("cloud FPS diagnostics missing")
    case["deltas"]={}
    for section,keys in {
        "ENV":("skip_covered","skip_qos","skip_drain","skip_capacity","cloud_reuse","cloud_count","cloud_ms","damage_rects","damage_pixels","damage_merges"),
        "SCENE":("person_requests","pet_requests","drain_count","drain_ms","drain_errors","person_prefetch","pet_prefetch","person_prefetch_hits","pet_prefetch_hits","person_prefetch_attempts","pet_prefetch_attempts","person_offers","pet_offers","person_coalesced","pet_coalesced","person_unchanged","pet_unchanged","publish_count","publish_us","publish_pixels","publish_late_ms"),
        "CODEC":("pages","hits","reuse","base_hits","page_read_bytes","decode_count","decode_ms","worker_count","worker_ms","io_calls","io_us","io_bytes","decode_cpu_us","index_hits","index_loads","block_hits","block_loads","stream_reuse_bytes","io_seeks","qos_checks","qos_yields","qos_wait_us","warm_blocks","warm_attempts","prefetch_cancels","cache_evictions","resumed_frames","resumed_pixels","converted_pixels"),
        "UI":("frames","render_us","flushes","flush_us","bytes","pump_us"),
    }.items():
        case["deltas"][section]={k:counter_delta(a,b,section,k) for k in keys}
    for section,key in (("ENV","skip_capacity"),("SCENE","drain_errors"),("ENV","skip_drain")):
        n=case["deltas"][section][key]
        if n:
            f.append(section+" "+key+" increased")
        elif n is None and args.require_perf:
            f.append(section+" "+key+" diagnostics missing")
    if args.require_perf and any(case["deltas"]["CODEC"][k] is None for k in ("reuse","worker_ms","decode_ms","io_us","decode_cpu_us")):
        f.append("codec diagnostics missing")
    if getattr(args,"require_stream",False):
        if not b.get("CODEC",{}).get("stream_bytes") or any(case["deltas"]["CODEC"][k] is None for k in ("index_hits","index_loads","block_hits","block_loads","qos_checks","qos_yields","warm_blocks")):
            f.append("stream cache unavailable or diagnostics missing")
        if any(case["deltas"]["SCENE"][k] is None for k in ("person_prefetch","pet_prefetch","person_prefetch_hits","pet_prefetch_hits")):
            f.append("actor prefetch diagnostics missing")
    if getattr(args,"require_pipeline",False):
        for section,keys in (("SCENE",("person_offers","pet_offers","person_coalesced","pet_coalesced","person_unchanged","pet_unchanged","publish_count","publish_us","publish_pixels","publish_late_ms")),
                             ("CODEC",("cache_evictions","resumed_frames","resumed_pixels","converted_pixels"))):
            if any(case["deltas"][section][k] is None for k in keys):
                f.append(section+" pipeline diagnostics missing")
        sc=case["deltas"]["SCENE"];codec=case["deltas"]["CODEC"]
        count=sc["publish_count"]
        case["pipeline"]=dict(publish_mean_us=sc["publish_us"]/count if count and sc["publish_us"] is not None else None,
                              publish_mean_late_ms=sc["publish_late_ms"]/count if count and sc["publish_late_ms"] is not None else None,
                              resumed_pixels=codec["resumed_pixels"], cache_evictions=codec["cache_evictions"],
                              max_late_ms_since_mount=b["SCENE"].get("publish_max_late_ms"))
    if not 0<b["SCENE"]["live"]<=b["SCENE"]["peak"]<=3*1024*1024:
        f.append("scene pixel budget exceeded")


class Link:
    def __init__(self, ser, log):
        self.ser, self.log, self.parser = ser, log, Parser()
        self.fragment = b""

    def send(self, cmd):
        self.log.write("> " + cmd + "\n")
        self.log.flush()
        self.ser.write((cmd + "\r\n").encode())

    def wait(self, predicate, timeout):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            self.fragment += self.ser.readline()
            if not self.fragment.endswith(b"\n"):
                if len(self.fragment) > 8192:
                    self.fragment = b""
                    self.parser.invalid += 1
                continue
            line = self.fragment.decode(errors="replace")
            self.fragment = b""
            self.log.write(line)
            self.log.flush()
            result = predicate(line, self.parser.feed(line))
            if result is not None:
                return result
        raise TimeoutError("serial response timeout")

    def override(self, weather, period):
        w, p = WEATHER.get(weather, -1), PERIOD.get(period, 0)
        self.send(f"aster ui fairy test {weather} {period}")
        ack = f"FAIRY TEST weather={w} period={p}"
        self.wait(lambda line, _: True if line.strip().endswith(ack) else None, 5)

    def snapshot(self):
        self.send("aster ui fairy stats")
        return self.wait(lambda _, sample: sample, 5)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--port", required=True)
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--weather", choices=WEATHER, action="append")
    ap.add_argument("--period", choices=("day", "night", "both"), default="both")
    ap.add_argument("--seconds", type=float, default=5)
    ap.add_argument("--settle-timeout", type=float, default=20)
    ap.add_argument("--expect-rate", type=int, choices=(44100, 48000, 88200, 96000))
    ap.add_argument("--require-pcl3", action="store_true")
    ap.add_argument("--require-perf", action="store_true", help="Require 19j diagnostics")
    ap.add_argument("--require-pipeline", action="store_true", help="Require 19l pipeline diagnostics")
    ap.add_argument("--require-stream", action="store_true", help="Require 19k stream diagnostics")
    ap.add_argument("--screen-retries", type=int, default=2)
    ap.add_argument("--min-actor-fps", type=float, default=8)
    ap.add_argument("--min-env-fps", type=float, default=4)
    ap.add_argument("--min-cloud-fps", type=float, default=4)
    ap.add_argument("--max-progress-gap-ms", type=float, default=150)
    ap.add_argument("--track-retries", type=int, default=2)
    ap.add_argument("--output", type=Path, required=True)
    a = ap.parse_args()
    if a.seconds < 2 or a.settle_timeout < 5 or min(a.track_retries,a.screen_retries)<0 or min(a.min_actor_fps,a.min_env_fps,a.min_cloud_fps,a.max_progress_gap_ms)<0:
        ap.error("seconds >= 2, settle-timeout >= 5; thresholds and retries nonnegative")
    import serial
    a.output.parent.mkdir(parents=True, exist_ok=True)
    report = dict(schema=2, result="REVIEW", cases=[], restored=False, findings=[],
                  expected_rate=a.expect_rate, require_pcl3=a.require_pcl3, require_perf=a.require_perf,
                  thresholds=dict(actor_fps=a.min_actor_fps, environment_fps=a.min_env_fps,
                                  cloud_fps=a.min_cloud_fps, progress_gap_ms=a.max_progress_gap_ms),
                  track_change_windows=0, screen_off_windows=0, require_stream=a.require_stream, require_pipeline=a.require_pipeline)
    periods = list(PERIOD) if a.period == "both" else [a.period]
    matrix = [(w,p) for p in periods for w in (a.weather or WEATHER)]
    report["requested_cases"] = len(matrix)
    try:
        with a.output.with_suffix(".log").open("w", encoding="utf-8") as log:
            ser = serial.Serial(port=None, baudrate=a.baud, timeout=.2)
            ser.port, ser.dtr, ser.rts = a.port, False, False
            with ser:
                link = Link(ser, log)
                first = None
                try:
                    for weather, period in matrix:
                        case = dict(weather=weather, period=period, result="REVIEW", findings=[])
                        report["cases"].append(case)
                        print(f"Testing {period}/{weather}...", flush=True)
                        link.override(weather, period)
                        f=case["findings"]
                        # Allow normal automatic track transitions, but never
                        # certify a window spanning two playback sessions.
                        track_retries, screen_retries = a.track_retries, a.screen_retries
                        valid_screen=True
                        while True:
                            end=time.monotonic()+a.settle_timeout
                            while True:
                                start=link.snapshot()
                                case["start"]=start
                                if matches(start,weather,period,a.require_pcl3) and audio_ready(start,a.expect_rate,a.seconds):
                                    break
                                if time.monotonic()>=end:
                                    raise TimeoutError(f"{period}/{weather}: effect or stable audio not ready; wake screen, close panels, use long FLAC")
                                time.sleep(.5)
                            if first is None:
                                first=start
                            deadline=time.monotonic()+a.seconds
                            time.sleep(a.seconds/2)
                            mid=link.snapshot()
                            time.sleep(max(0,deadline-time.monotonic()))
                            last=link.snapshot()
                            case["mid"]=mid
                            case["end"]=last
                            valid_screen=not screen_off(start,mid,last)
                            if not valid_screen:
                                report["screen_off_windows"]+=1
                                case.setdefault("discarded_windows",[]).append(dict(start=start,mid=mid,end=last,reason="screen off"))
                                if screen_retries:
                                    screen_retries-=1
                                    print("Screen off; wake display; retrying this weather only",flush=True)
                                    continue
                                f.append("no bright-screen window after retries")
                                break
                            if a.expect_rate and len({s["MEDIA"]["session"] for s in (start,mid,last)})!=1:
                                report["track_change_windows"]+=1
                                case.setdefault("discarded_windows",[]).append(dict(start=start,end=last,reason="track changed"))
                                if track_retries:
                                    track_retries-=1
                                    print("Track changed; retrying this weather only",flush=True)
                                    continue
                                f.append("no stable track window after retries")
                            break
                        if valid_screen and not all(matches(s,weather,period,a.require_pcl3) for s in (mid,last)):
                            f.append("effect no longer applied")
                        elapsed=(last["header"]["uptime_us"]-start["header"]["uptime_us"])/1e6
                        if elapsed<=0 or any(s["THEME"]["switches"]!=first["THEME"]["switches"] for s in (start,mid,last)):
                            f.append("uptime reset or theme switched")
                        elif valid_screen:
                            render_findings(case,start,last,elapsed,a)
                        f.extend(audio_findings(start,last,a.expect_rate,a.max_progress_gap_ms))
                        case["result"] = "PASS" if not f else "REVIEW"
                        print(f"{case['result']}: {period}/{weather}", flush=True)
                        a.output.write_text(json.dumps(report, indent=2), encoding="utf-8")
                finally:
                    try:
                        link.override("auto", "auto")
                        report["restored"] = True
                    except Exception as exc:
                        report["findings"].append("restore failed: " + str(exc))
                    report["invalid_snapshots"] = link.parser.invalid
    except (Exception, KeyboardInterrupt) as exc:
        report["findings"].append(str(exc) or type(exc).__name__)
    if (report["restored"] and not report["findings"] and not report.get("invalid_snapshots")
            and len(report["cases"]) == len(matrix) and all(c["result"] == "PASS" for c in report["cases"])):
        report["result"] = "PASS"
    a.output.write_text(json.dumps(report, indent=2), encoding="utf-8")
    print(f"{report['result']}: {a.output}")
    if not report["restored"]:
        print("Override restoration not confirmed; select real weather + auto or reboot.")
    return 0 if report["result"] == "PASS" else 1


if __name__ == "__main__":
    raise SystemExit(main())
