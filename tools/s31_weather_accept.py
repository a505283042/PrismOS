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
    return (th["active"] == "prism.scene" and not th["app"] and not th["fault"]
            and all(sc.get(k) == 1 for k in ("ready", "worker", "layered"))
            and e.get("test_weather") == WEATHER[weather]
            and e.get("test_period") == PERIOD[period]
            and e.get("weather") == e.get("applied_weather") == WEATHER[weather]
            and e.get("night") == e.get("applied_night") == int(period == "night")
            and 0 <= e.get("particles", -1) <= e.get("limit", -1)
            and e.get("updates", 0) > 0
            and (not pcl3 or (e.get("cloud_mask") == 3 and e.get("cloud_slots", 0) > 0
                              and e.get("cloud_bytes", 0) > 0)))


def audio_findings(a, b, rate):
    if not rate:
        return []
    findings = []
    for s in (a, b):
        p, m, pcm, qos = s["PLAYER"], s["MEDIA"], s.get("PCM", {}), s.get("QOS", {})
        if not (p["rate"] == m["rate"] == rate and p["bits"] == 24 and p["state"] == m["state"] == 2
                and not p["result"] and not m["result"] and not m["error"]
                and m.get("codec") == 2 and isinstance(m.get("session"), int)
                and pcm.get("active") == qos.get("active") == 1):
            findings.append("expected active 24-bit FLAC, PCM and QoS")
    if findings:
        return findings
    if a["MEDIA"]["session"] != b["MEDIA"]["session"] or a["MEDIA"].get("seeks") != b["MEDIA"].get("seeks"):
        findings.append("audio session/seek changed")
    if b["MEDIA"]["frame"] <= a["MEDIA"]["frame"]:
        findings.append("audio progress stopped")
    for section, key in (("PCM", "empty"), ("QOS", "timeouts")):
        if delta32(a[section][key], b[section][key]):
            findings.append(section + " " + key + " increased")
    return findings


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
    ap.add_argument("--output", type=Path, required=True)
    a = ap.parse_args()
    if a.seconds < 2 or a.settle_timeout < 5:
        ap.error("seconds >= 2, settle-timeout >= 5")
    import serial
    a.output.parent.mkdir(parents=True, exist_ok=True)
    report = dict(schema=1, result="REVIEW", cases=[], restored=False, findings=[],
                  expected_rate=a.expect_rate, require_pcl3=a.require_pcl3)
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
                        end = time.monotonic() + a.settle_timeout
                        while True:
                            start = link.snapshot()
                            case["start"] = start
                            if matches(start, weather, period, a.require_pcl3):
                                break
                            if time.monotonic() >= end:
                                raise TimeoutError(f"{period}/{weather}: effect not applied; close panels and check environment resources")
                            time.sleep(.5)
                        if first is None:
                            first = start
                        time.sleep(a.seconds)
                        last = link.snapshot()
                        case["end"] = last
                        f = case["findings"]
                        if not matches(last, weather, period, a.require_pcl3):
                            f.append("effect no longer applied")
                        elapsed = (last["header"]["uptime_us"] - start["header"]["uptime_us"])/1e6
                        if elapsed <= 0 or last["THEME"]["switches"] != first["THEME"]["switches"]:
                            f.append("uptime reset or theme switched")
                        else:
                            case["environment_fps"] = delta32(start["ENV"]["updates"], last["ENV"]["updates"])/elapsed
                            if case["environment_fps"] <= 0:
                                f.append("environment did not update")
                            case["actor_fps"] = {}
                            for k in ("person_frames", "pet_frames"):
                                x,y = start["SCENE"].get(k),last["SCENE"].get(k)
                                if isinstance(x,int) and isinstance(y,int) and y>=x:
                                    case["actor_fps"][k] = (y-x)/elapsed
                        f.extend(audio_findings(first, last, a.expect_rate))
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
