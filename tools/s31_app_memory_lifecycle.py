#!/usr/bin/env python3
"""Passively capture opt-in S31 APP memory lifecycle records; no APP/player controls."""
import argparse
import json
import re
import time
from pathlib import Path

REQUIRED = ("before_ui_before_app", "after_ui_before_app",
            "before_ui_after_app", "after_ui_after_app_request")
TERMINAL = {"after_first_idle_pump", "remount_skipped"}
OPTIONAL = {"after_runtime_run", "after_app_mgr_state", "after_diagnostic_runtime"}
FIELDS = ("uptime_us", "internal_free", "internal_largest", "internal_blocks",
          "dma_free", "dma_largest", "psram_free", "psram_largest", "psram_blocks")


def parse_fields(body):
    out = {}
    for token in body.split():
        if "=" not in token:
            raise ValueError("malformed field")
        k, v = token.split("=", 1)
        if not k or not v or k in out:
            raise ValueError("duplicate/missing field")
        out[k] = int(v) if re.fullmatch(r"-?\d+", v) else v
    return out


class Parser:
    def __init__(self):
        self.active = None
        self.cycles = []
        self.invalid = 0

    def feed(self, line):
        pos = line.find("APP MEM ")
        if pos < 0:
            return None
        body = line[pos + len("APP MEM "):].strip()
        if body.startswith("TRACE "):
            return None
        try:
            if body.startswith("RESULT "):
                d = parse_fields(body[len("RESULT "):])
                if (self.active is None or d.get("cycle") != self.active["cycle"]
                        or type(d.get("result")) is not int or "result" in self.active):
                    raise ValueError("unmatched result")
                self.active["result"] = d["result"]
                return None
            d = parse_fields(body)
            phase = d.get("phase")
            if phase not in set(REQUIRED) | TERMINAL | OPTIONAL:
                raise ValueError("invalid phase")
            if any(type(d.get(k)) is not int or d[k] < 0 for k in ("cycle", *FIELDS)) or not d["cycle"]:
                raise ValueError("missing phase telemetry")
            if any(d[l] > d[f] for l, f in (("internal_largest", "internal_free"),
                                           ("dma_largest", "dma_free"), ("psram_largest", "psram_free"))):
                raise ValueError("invalid heap record")
            if phase == REQUIRED[0]:
                if self.active is not None:
                    self.invalid += 1
                if self.cycles:
                    last = self.cycles[-1]["phases"][-1]
                    if d["cycle"] <= last["cycle"] or d["uptime_us"] < last["uptime_us"]:
                        raise ValueError("device reboot or repeated cycle")
                self.active = {"cycle": d["cycle"], "phases": []}
            cur = self.active
            if cur is None or d["cycle"] != cur["cycle"]:
                raise ValueError("phase without matching start")
            if cur["phases"] and d["uptime_us"] < cur["phases"][-1]["uptime_us"]:
                raise ValueError("nonmonotonic phase time")
            prior = [p["phase"] for p in cur["phases"] if p["phase"] in REQUIRED]
            if phase in REQUIRED and (len(prior) >= len(REQUIRED) or phase != REQUIRED[len(prior)]):
                raise ValueError("missing or reordered required phase")
            if phase in OPTIONAL and prior != list(REQUIRED[:2]):
                raise ValueError("runtime stage outside APP")
            if phase == REQUIRED[2] and "result" not in cur:
                raise ValueError("missing app result")
            cur["phases"].append(d)
            if phase in TERMINAL:
                if prior != list(REQUIRED) or "result" not in cur:
                    raise ValueError("incomplete cycle")
                self.cycles.append(cur)
                self.active = None
                return cur
        except (ValueError, TypeError):
            self.invalid += 1
            self.active = None
        return None

    def finish(self):
        if self.active is not None:
            self.invalid += 1
            self.active = None


def summarize(parser, expected, label, error=None):
    rows = []
    for cycle in parser.cycles:
        first, last = cycle["phases"][0], cycle["phases"][-1]
        completed = last["phase"] == "after_first_idle_pump"
        rows.append({
            "cycle": cycle["cycle"], "result": cycle["result"],
            "terminal": last["phase"],
            "first_pump_delta_bytes": {k: last[k] - first[k] for k in
                                       ("internal_free", "dma_free", "psram_free",
                                        "internal_largest", "dma_largest")} if completed else None,
            "before_app": {k: first[k] for k in FIELDS},
            "terminal_heap": {k: last[k] for k in FIELDS},
            "phase_min_bytes": {k: min(p[k] for p in cycle["phases"]) for k in
                                ("internal_free", "dma_free", "psram_free", "dma_largest")},
        })
    n = sum(r["terminal"] == "after_first_idle_pump" for r in rows)
    review = any(r["result"] != 0 or r["terminal"] != "after_first_idle_pump" for r in rows)
    markers = [r for r in rows if r["terminal"] == "after_first_idle_pump"]
    drift = None
    if len(markers) >= 2:
        drift = {k: markers[-1]["before_app"][k] - markers[0]["before_app"][k]
                 for k in ("internal_free", "dma_free", "psram_free")}
    return {
        "schema": 1, "label": label,
        "result": "INCOMPLETE" if parser.invalid or error or n < expected else
                  "REVIEW" if review else "CAPTURED",
        "expected_cycles": expected, "completed_cycles": n,
        "invalid_records": parser.invalid, "capture_error": error,
        "cycle_summaries": rows, "pre_app_drift_bytes": drift, "cycles": parser.cycles,
        "limitations": [
            "Before/after measurements are passive sequential pool snapshots, not allocation ownership.",
            "First launcher idle pump is not guaranteed to be a fully settled theme or background worker.",
            "Internal DMA overlaps internal RAM; do not sum both pools.",
            "APP exit does not imply firmware-owned music playback has stopped.",
            "A CAPTURED result means complete successful lifecycle records, not proof of no memory leak.",
            "Trace timing itself can affect performance; perform independent Audio QoS acceptance with trace disabled.",
        ],
    }


def capture(args, parser):
    import serial
    ser = serial.Serial(port=None, baudrate=args.baud, timeout=0.2)
    ser.port = args.port
    ser.dtr = False
    ser.rts = False
    log_path = args.output.with_suffix(".log")
    if log_path == args.output:
        raise ValueError("output must not use .log suffix")
    with log_path.open("w", encoding="utf-8") as log:
        ser.open()
        try:
            time.sleep(0.25)
            ser.reset_input_buffer()
            ser.write(b"aster ui memory lifecycle on\r\n")
            deadline = time.monotonic() + args.timeout
            enabled = False
            fragment = b""
            while time.monotonic() < deadline:
                chunk = ser.readline()
                if not chunk:
                    continue
                fragment += chunk
                if not fragment.endswith(b"\n"):
                    if len(fragment) > 16384:
                        parser.invalid += 1
                        fragment = b""
                    continue
                line = fragment.decode("utf-8", errors="replace")
                fragment = b""
                log.write(line)
                log.flush()
                if not enabled:
                    if "APP MEM TRACE enabled=1" in line:
                        enabled = True
                        print("READY: manually open and exit the APP on the device.", flush=True)
                    continue
                cycle = parser.feed(line)
                if cycle is not None:
                    print(f"cycle {cycle['cycle']}: {cycle['phases'][-1]['phase']} "
                          f"result={cycle['result']}", flush=True)
                    if sum(c["phases"][-1]["phase"] == "after_first_idle_pump"
                           for c in parser.cycles) >= args.cycles:
                        return
            raise RuntimeError("capture timeout; verify the console, trace flag and APP transitions")
        finally:
            try:
                ser.write(b"aster ui memory lifecycle off\r\n")
                ser.flush()
                off_deadline = time.monotonic() + 3
                off_confirmed = False
                while time.monotonic() < off_deadline:
                    raw = ser.readline()
                    if not raw:
                        continue
                    line = raw.decode("utf-8", errors="replace")
                    log.write(line)
                    if "APP MEM TRACE enabled=0" in line:
                        off_confirmed = True
                        break
                if not off_confirmed:
                    raise RuntimeError("trace-OFF acknowledgement missing; run 'aster ui memory lifecycle off' manually")
            finally:
                ser.close()


def main():
    p = argparse.ArgumentParser(description=__doc__)
    src = p.add_mutually_exclusive_group(required=True)
    src.add_argument("--port")
    src.add_argument("--log", type=Path)
    p.add_argument("--cycles", type=int, default=3)
    p.add_argument("--timeout", type=float, default=180)
    p.add_argument("--baud", type=int, default=115200)
    p.add_argument("--label", default="app-lifecycle")
    p.add_argument("--output", type=Path, required=True)
    a = p.parse_args()
    if not 1 <= a.cycles <= 20 or a.timeout <= 0:
        p.error("require 1..20 cycles and a positive timeout")
    a.output.parent.mkdir(parents=True, exist_ok=True)
    parser, error = Parser(), None
    try:
        if a.log:
            for line in a.log.read_text(encoding="utf-8", errors="replace").splitlines():
                parser.feed(line)
        else:
            capture(a, parser)
    except (Exception, KeyboardInterrupt) as exc:
        error = str(exc) or type(exc).__name__
    parser.finish()
    report = summarize(parser, a.cycles, a.label, error)
    a.output.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(f"{report['result']}: {a.output}")
    return 0 if report["result"] == "CAPTURED" else 1


if __name__ == "__main__":
    raise SystemExit(main())
