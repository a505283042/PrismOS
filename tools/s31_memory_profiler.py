#!/usr/bin/env python3
"""Demand-driven PrismOS S31 heap/stack capture. No UI or player controls."""
import argparse
import json
import re
import statistics
import time
from collections import defaultdict
from pathlib import Path

POOLS = {"internal", "internal_dma", "psram"}
MODES = {"heap", "tasks", "tasks_live"}
STATES = {"running", "ready", "blocked", "suspended", "deleted", "unknown"}
HEAP_KEYS = ("free", "minimum", "largest", "allocated", "allocated_blocks",
             "free_blocks", "total_blocks", "largest_permille")
END_KEYS = ("uptime_us", "task_count", "scratch_bytes", "scan_us", "player_state")
STATUS = {"ok", "audio_busy", "task_limit", "no_psram", "task_count_changed",
          "trace_disabled"}


def fields(text):
    out = {}
    for token in text.split():
        if "=" not in token:
            raise ValueError("malformed field")
        k, v = token.split("=", 1)
        if not k or not v or k in out:
            raise ValueError("missing or duplicate field")
        out[k] = int(v) if k != "name_hint" and re.fullmatch(r"-?\d+", v) else v
    return out


def numbers(d, keys):
    if any(type(d.get(k)) is not int or d[k] < 0 for k in keys):
        raise ValueError("missing/invalid numeric field")


class Parser:
    def __init__(self):
        self.current = None
        self.invalid = 0

    def feed(self, line):
        pos = line.find("MEMPROF ")
        if pos < 0:
            return None
        body = line[pos + len("MEMPROF "):].strip()
        kind, _, data = body.partition(" ")
        if kind not in {"BEGIN", "HEAP", "TASK", "END"}:
            return None
        try:
            d = fields(data)
            if kind == "BEGIN":
                if self.current is not None:
                    self.invalid += 1
                self.current = None
                numbers(d, ("schema", "uptime_us", "heap_us", "trace"))
                if d["schema"] != 1 or d.get("mode") not in MODES or d["trace"] not in (0, 1):
                    raise ValueError("unknown schema")
                self.current = {"header": d, "heaps": {}, "tasks": []}
                return None
            cur = self.current
            if cur is None:
                raise ValueError("record outside snapshot")
            if kind == "HEAP":
                numbers(d, HEAP_KEYS)
                pool = d.get("pool")
                if pool not in POOLS or pool in cur["heaps"]:
                    raise ValueError("invalid heap pool")
                # Heaps are not atomic across regions. Do not assume that
                # sums of separate capability pools are disjoint.
                if d["largest"] > d["free"] or d["largest_permille"] > 1000:
                    raise ValueError("invalid contiguity")
                cur["heaps"][pool] = d
            elif kind == "TASK":
                numbers(d, ("id", "priority", "stack_min_bytes"))
                if d.get("state") not in STATES or not isinstance(d.get("name_hint"), str):
                    raise ValueError("invalid task")
                if any(t["id"] == d["id"] for t in cur["tasks"]):
                    raise ValueError("duplicate task id")
                cur["tasks"].append(d)
            elif kind == "END":
                numbers(d, END_KEYS)
                if d["uptime_us"] != cur["header"]["uptime_us"] or set(cur["heaps"]) != POOLS:
                    raise ValueError("incomplete snapshot or timestamp mismatch")
                if d.get("status") not in STATUS or d["task_count"] != len(cur["tasks"]):
                    raise ValueError("invalid status/task count")
                if d["task_count"] > 128:
                    raise ValueError("task count exceeds firmware limit")
                if cur["header"]["mode"] == "heap":
                    if d["status"] != "ok" or d["task_count"] or d["scratch_bytes"] or d["scan_us"]:
                        raise ValueError("unexpected task scan in heap mode")
                elif d["status"] == "ok":
                    if not d["task_count"] or not d["scratch_bytes"] or not cur["header"]["trace"]:
                        raise ValueError("empty successful task scan")
                elif d["task_count"]:
                    raise ValueError("partial task scan")
                cur["end"] = d
                self.current = None
                return cur
        except (TypeError, ValueError):
            self.invalid += 1
            self.current = None
        return None

    def finish(self):
        if self.current is not None:
            self.invalid += 1
            self.current = None


def summarize(samples, invalid, label, error=None, baseline=None):
    heaps = {}
    for p in sorted(POOLS):
        rows = [s["heaps"][p] for s in samples]
        if rows:
            heaps[p] = {
                "free_min_bytes": min(x["free"] for x in rows),
                "free_median_bytes": statistics.median(x["free"] for x in rows),
                "free_last_bytes": rows[-1]["free"],
                "boot_min_bytes": min(x["minimum"] for x in rows),
                "largest_min_bytes": min(x["largest"] for x in rows),
                "largest_permille_min": min(x["largest_permille"] for x in rows),
                "allocated_blocks_delta": rows[-1]["allocated_blocks"] - rows[0]["allocated_blocks"],
            }
    # Each task snapshot is independent. Never join numeric task IDs across
    # boot sessions or mistake a name hint for verified identity.
    stack_snapshots = []
    for s in samples:
        if s["header"]["mode"] != "heap":
            rows = sorted(s["tasks"], key=lambda t: t["stack_min_bytes"])
            stack_snapshots.append({
                "uptime_us": s["header"]["uptime_us"],
                "status": s["end"]["status"],
                "scan_us": s["end"]["scan_us"],
                "task_count": len(rows),
                "critical_under_512": [t for t in rows if t["stack_min_bytes"] < 512],
                "warning_under_1024": [t for t in rows if 512 <= t["stack_min_bytes"] < 1024],
                "tasks_sorted": rows,
            })
    refusal = [s["end"]["status"] for s in samples if s["end"]["status"] != "ok"]
    report = {"schema": 1, "label": label,
              "result": "INCOMPLETE" if error or invalid or not samples else
                        "REVIEW" if refusal else "CAPTURED",
              "invalid_records": invalid, "sample_count": len(samples),
              "capture_error": error, "refusals": refusal, "heaps": heaps,
              "stack_snapshots": stack_snapshots, "samples": samples,
              "limitations": [
                  "Largest/free is an address-contiguity indicator, not a true fragmentation ratio.",
                  "Internal_DMA overlaps internal; never sum capability pool totals.",
                  "Heap pools are captured before task scratch allocation, not atomically across pools.",
                  "Task stack minima are historical byte watermarks of currently enumerated tasks, not configured stack sizes.",
                  "Task name hints are best-effort; unknown names are reported by task ID.",
                  "A live stack scan may delay audio; this tool does not measure hardware underruns.",
                  "Stack thresholds are review hints, not proof of safe stack resizing.",
              ]}
    if baseline is not None:
        if baseline.get("schema") != 1 or baseline.get("result") != "CAPTURED":
            raise ValueError("baseline must be a complete memory profiler capture")
        deltas = {}
        for p, h in heaps.items():
            old = baseline.get("heaps", {}).get(p, {})
            deltas[p] = {k: h[k] - old[k] for k in
                         ("free_min_bytes", "free_median_bytes", "largest_min_bytes")
                         if type(old.get(k)) in (int, float)}
        report["baseline_delta_bytes"] = deltas
        report["baseline_label"] = baseline.get("label")
    return report


def capture(args, parser, samples):
    import serial
    ser = serial.Serial(port=None, baudrate=args.baud, timeout=0.2)
    ser.port = args.port
    ser.dtr = False
    ser.rts = False
    mode = args.mode or "heap"
    command = f"aster ui memory {mode}"
    if args.name:
        command += " " + args.name
    with args.output.with_suffix(".log").open("w", encoding="utf-8") as log:
        ser.open()
        try:
            time.sleep(0.25)
            ser.reset_input_buffer()
            for i in range(args.samples):
                if i:
                    time.sleep(args.interval)
                ser.write((command + "\r\n").encode("ascii"))
                deadline = time.monotonic() + args.timeout
                fragment = b""
                while time.monotonic() < deadline:
                    chunk = ser.readline()
                    if not chunk:
                        continue
                    fragment += chunk
                    if not fragment.endswith(b"\n"):
                        if len(fragment) > 8192:
                            parser.invalid += 1
                            fragment = b""
                        continue
                    line = fragment.decode("utf-8", errors="replace")
                    fragment = b""
                    log.write(line)
                    log.flush()
                    s = parser.feed(line)
                    if s is not None:
                        if s["header"]["mode"] != mode.replace("-", "_"):
                            raise RuntimeError("unexpected response mode")
                        samples.append(s)
                        h = s["heaps"]["internal"]
                        print(f"sample {i+1}: internal={h['free']} largest={h['largest']} "
                              f"tasks={s['end']['task_count']} status={s['end']['status']}", flush=True)
                        break
                else:
                    raise RuntimeError("no complete MEMPROF response; check firmware and COM port")
        finally:
            ser.close()


def main():
    p = argparse.ArgumentParser(description=__doc__)
    source = p.add_mutually_exclusive_group(required=True)
    source.add_argument("--port")
    source.add_argument("--log", type=Path)
    p.add_argument("--mode", choices=("heap", "tasks", "tasks-live"))
    p.add_argument("--name", help="Optional known FreeRTOS task-name hint")
    p.add_argument("--samples", type=int, default=1)
    p.add_argument("--interval", type=float, default=3)
    p.add_argument("--timeout", type=float, default=12)
    p.add_argument("--baud", type=int, default=115200)
    p.add_argument("--label", default="memory")
    p.add_argument("--baseline", type=Path)
    p.add_argument("--output", type=Path, required=True)
    a = p.parse_args()
    mode = a.mode or "heap"
    if not 1 <= a.samples <= 200 or a.interval < 3 or a.timeout <= 0:
        p.error("require 1..200 samples, interval >= 3 s, timeout > 0")
    if mode != "heap" and a.samples != 1:
        p.error("stack scans are single-shot; only heap mode supports repeated samples")
    if a.name and (not a.port or mode == "heap" or not re.fullmatch(r"[A-Za-z0-9_.-]{1,31}", a.name)):
        p.error("--name is only for a task scan, with a simple task name")
    if a.log and a.samples != 1:
        p.error("--samples only applies to the serial capture")
    if mode == "tasks-live":
        print("WARNING: one explicit live stack scan may briefly affect audio.")
    a.output.parent.mkdir(parents=True, exist_ok=True)
    parser, samples, error = Parser(), [], None
    baseline = None
    try:
        if a.baseline:
            baseline = json.loads(a.baseline.read_text(encoding="utf-8"))
            if baseline.get("schema") != 1 or baseline.get("result") != "CAPTURED":
                raise ValueError("baseline must be a complete memory profiler capture")
        if a.log:
            for line in a.log.read_text(encoding="utf-8", errors="replace").splitlines():
                s = parser.feed(line)
                if s is not None:
                    if a.mode and s["header"]["mode"] != mode.replace("-", "_"):
                        raise ValueError("log response mode differs from --mode")
                    samples.append(s)
        else:
            capture(a, parser, samples)
    except Exception as exc:
        error = str(exc)
    parser.finish()
    report = summarize(samples, parser.invalid, a.label, error, baseline if not error else None)
    a.output.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(f"{report['result']}: {a.output}")
    return 0 if report["result"] == "CAPTURED" else 1


if __name__ == "__main__":
    raise SystemExit(main())
