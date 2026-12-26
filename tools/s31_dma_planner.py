#!/usr/bin/env python3
"""Capture bounded DMA allocation phase snapshots; no audio QoS certification."""
import argparse
import json
import re
import time
from pathlib import Path

POOLS = ("internal", "dma", "psram")
METRICS = tuple(f"{pool}_{kind}" for pool in POOLS for kind in ("free", "largest", "blocks"))
FIELDS = ("seq", "phase", "session", "uptime_us", "capture_us", "result", "value") + METRICS


def fields(line, kind, required, strings=()):
    marker = f"DMA PLAN {kind} "
    if marker not in line:
        return None
    result = {}
    for token in line.split(marker, 1)[1].strip().split():
        key, sep, value = token.partition("=")
        if not sep or key in result or not value:
            raise ValueError(f"invalid {kind} token: {token}")
        result[key] = value if key in strings else int(value)
    if set(result) != set(required):
        raise ValueError(f"invalid {kind} fields: {sorted(result)}")
    if any(v < 0 for k, v in result.items() if isinstance(v, int) and k != "result"):
        raise ValueError(f"negative field in {kind}")
    return result


def parse(lines, label, expect_rate=None, expect_stack=None):
    begin = end = None
    points = []
    for line in lines:
        if "DMA PLAN BEGIN " in line:
            if begin is not None:
                raise ValueError("multiple dump headers")
            begin = fields(line, "BEGIN", ("schema", "generation", "count", "capacity", "dropped", "scratch_bytes"))
            if begin["schema"] != 1 or begin["capacity"] != 128 or not 0 < begin["count"] <= 128:
                raise ValueError("unsupported schema or count")
        elif "DMA PLAN POINT " in line:
            if begin is None or end is not None:
                raise ValueError("point outside dump")
            p = fields(line, "POINT", FIELDS, ("phase",))
            if p["seq"] != len(points) or not re.fullmatch(r"[a-z0-9_]+", p["phase"]):
                raise ValueError("invalid sequence or phase")
            if any(p[f"{pool}_largest"] > p[f"{pool}_free"] for pool in POOLS):
                raise ValueError("largest block exceeds free bytes")
            points.append(p)
        elif "DMA PLAN END " in line:
            if end is not None or begin is None:
                raise ValueError("unexpected dump end")
            end = fields(line, "END", ("generation", "count"))
    if not begin or not end or begin["generation"] != end["generation"] or begin["count"] != end["count"] or len(points) != begin["count"]:
        raise ValueError("incomplete or inconsistent dump")
    ordered = sorted(points, key=lambda p: (p["uptime_us"], p["seq"]))
    deltas = []
    for a, b in zip(ordered, ordered[1:]):
        deltas.append({"from": a["phase"], "to": b["phase"],
                       "from_seq": a["seq"], "to_seq": b["seq"],
                       "overlap": a["uptime_us"] + a["capture_us"] > b["uptime_us"],
                       **{k: b[k] - a[k] for k in METRICS}})
    required = {"media_task_before", "media_task_after", "decoder_open_after",
                "i2s_std_after", "output_open_after", "media_cleanup_after"}
    sessions = {}
    for p in points:
        if p["session"] and p["result"] == 0:
            sessions.setdefault(p["session"], set()).add(p["phase"])
    completed = sorted(s for s, phases in sessions.items() if required <= phases)
    reasons = []
    if begin["dropped"]:
        reasons.append("trace overflow")
    for phase in ("capture_start", "capture_stop"):
        if sum(p["phase"] == phase for p in points) != 1:
            reasons.append("missing or duplicate " + phase)
    if not completed:
        reasons.append("no complete successful wired playback lifecycle")
    rates = sorted({p["value"] for p in points if p["phase"] == "output_open_after" and p["result"] == 0})
    if expect_rate is not None and rates != [expect_rate]:
        reasons.append(f"expected only {expect_rate} Hz; observed {rates}")
    if any(p["result"] != 0 for p in points):
        reasons.append("one or more lifecycle operations reported an error")
    placements = [{"session": p["session"], "placement": p["phase"].removeprefix("pcm_stack_"), "bytes": p["value"]}
                  for p in points if p["phase"] in ("pcm_stack_psram", "pcm_stack_internal") and p["result"] == 0]
    watermarks = [{"session": p["session"], "minimum_free_bytes": p["value"]}
                  for p in points if p["phase"] == "pcm_stack_min" and p["result"] == 0]
    if expect_stack is not None:
        wanted = ("psram", 12288) if expect_stack == "psram" else ("internal", 8192)
        for session in completed:
            actual = [(p["placement"], p["bytes"]) for p in placements if p["session"] == session]
            marks = [p["minimum_free_bytes"] for p in watermarks if p["session"] == session]
            if not actual or any(p != wanted for p in actual):
                reasons.append(f"session {session}: expected PCM stack {wanted}; observed {actual}")
            if len(marks) != len(actual) or not marks or min(marks) < 1024 or max(marks)>wanted[1]:
                reasons.append(f"session {session}: missing or unsafe PCM exit watermarks {marks}")
    worst = {}
    for k in ("internal_free", "internal_largest", "dma_free", "dma_largest"):
        negative = [d for d in deltas if not d["overlap"] and d[k] < 0]
        worst[k] = min(negative, key=lambda d: d[k]) if negative else None
    # Match nested lifecycle boundaries independently of adjacent rows.
    intervals = []
    pending = {}
    for p in ordered:
        phase = p["phase"]
        if phase.endswith("_before"):
            pending[(p["session"], phase[:-7])] = p
        elif phase.endswith("_after"):
            a = pending.pop((p["session"], phase[:-6]), None)
            if a is not None:
                intervals.append({"phase": phase[:-6], "session": p["session"],
                                  "before_seq": a["seq"], "after_seq": p["seq"], "result": p["result"],
                                  "elapsed_us": p["uptime_us"] - a["uptime_us"],
                                  **{k: p[k] - a[k] for k in METRICS}})
    first = next((p for p in points if p["phase"] == "capture_start"), None)
    last = next((p for p in points if p["phase"] == "capture_stop"), None)
    return {"schema": 1, "label": label, "result": "REVIEW" if reasons else "CAPTURED",
            "reasons": reasons, "capture": begin, "complete_sessions": completed,
            "observed_rates": rates, "expected_rate": expect_rate,
            "expected_stack": expect_stack, "pcm_stack_placements": placements,
            "pcm_stack_watermarks": watermarks,
            "early_open_sessions": sorted({p["session"] for p in points if p["phase"] == "dma_early_open_after" and p["result"] == 0}),
            "early_primed_sessions": sorted({p["session"] for p in points if p["phase"] == "dma_early_primed"}),
            "samples": points, "adjacent_deltas": deltas, "largest_observed_drops": worst,
            "phase_intervals": intervals,
            "capture_net_delta": {k: last[k] - first[k] for k in METRICS} if first and last else None,
            "minimum_observed": {k: min(p[k] for p in points) for k in METRICS if not k.endswith("blocks")},
            "note": "Bytes; pools overlap; snapshots are not atomic across pools. Deltas include concurrent tasks and are not allocation attribution. value is phase-specific (requested bytes or rate). Configured DMA payload is not actual allocation. CAPTURED is not audio QoS PASS."}


def capture(port, baud, seconds, raw, auto_stop=False):
    import serial
    with serial.Serial(port=None, baudrate=baud, timeout=0.2) as ser:
        ser.port = port
        ser.dtr = False
        ser.rts = False
        ser.open()
        time.sleep(0.25)
        ser.reset_input_buffer()
        buf = bytearray()
        lines = []
        def command(action):
            ser.write(f"aster ui dma-plan {action}\r\n".encode("ascii"))
            ser.flush()
        def read():
            chunk = ser.read(ser.in_waiting or 1)
            buf.extend(chunk)
            while b"\n" in buf:
                row, _, tail = buf.partition(b"\n")
                buf[:] = tail
                line = row.decode("utf-8", errors="replace").rstrip("\r")
                lines.append(line)
                raw.write(line + "\n")
                raw.flush()
            if len(buf) > 65536:
                raise ValueError("serial line exceeds 64 KiB")
        def await_line(marker, timeout=15):
            i = len(lines)
            deadline = time.monotonic() + timeout
            while time.monotonic() < deadline:
                read()
                for line in lines[i:]:
                    if marker in line:
                        return line
                    if "APP command result=" in line:
                        match = re.search(r"APP command result=(-?\d+)", line)
                        if match and int(match[1]):
                            raise RuntimeError(line)
                i = len(lines)
            raise TimeoutError(f"no response: {marker}")
        def stop_player():
            command("player-stop")
            response = await_line("DMA PLAN PLAYER stop_result=")
            if not response.endswith("stop_result=0"):
                raise RuntimeError(response)
            deadline = time.monotonic() + 15
            while time.monotonic() < deadline:
                command("player-state")
                line = await_line("DMA PLAN PLAYER state=", 3)
                state = int(line.rsplit("state=", 1)[1])
                if state in (0, 4, 5):
                    if state == 5: raise RuntimeError("player entered ERROR")
                    return
                time.sleep(0.25)
            raise TimeoutError("player did not stop")
        owned = False
        stopped = False
        try:
            if auto_stop:
                stop_player()
                time.sleep(2)
            command("start")
            await_line("DMA PLAN CONTROL state=recording")
            owned = True
            print(f"Recording {seconds}s. Start playback now; " +
                  ("the tool will stop local playback automatically." if auto_stop else
                   "stop music at least 5s before capture ends."), flush=True)
            deadline = time.monotonic() + seconds
            while time.monotonic() < deadline - (5 if auto_stop else 0):
                read()
            if auto_stop:
                stop_player()
                # Let the FreeRTOS idle task reclaim dynamic stacks after join.
                settle = time.monotonic() + 5
                while time.monotonic() < settle:
                    read()
                # Poll again after the idle grace; info reaps a finished worker.
                command("player-state")
                line = await_line("DMA PLAN PLAYER state=", 3)
                if int(line.rsplit("state=", 1)[1]) not in (0, 4):
                    raise RuntimeError("local playback restarted or failed during settle")
            command("stop")
            await_line("DMA PLAN CONTROL state=stopped")
            stopped = True
            command("dump")
            await_line("DMA PLAN END ", 30)
            return lines[:]
        finally:
            if owned:
                try:
                    if not stopped:
                        command("stop")
                        await_line("DMA PLAN CONTROL state=stopped")
                    command("clear")
                    await_line("DMA PLAN CONTROL state=cleared")
                except (OSError, RuntimeError, TimeoutError, ValueError) as e:
                    print(f"Recorder cleanup not confirmed: {e}; use aster ui dma-plan status/stop/clear manually.", flush=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    source = ap.add_mutually_exclusive_group(required=True)
    source.add_argument("--port")
    source.add_argument("--log", type=Path)
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--seconds", type=int, default=45)
    ap.add_argument("--label", required=True)
    ap.add_argument("--expect-rate", type=int)
    ap.add_argument("--expect-stack", choices=("psram", "internal-8k"), help="require actual placement and exit watermark")
    ap.add_argument("--auto-stop", action="store_true", help="explicitly stop local wired playback before/after capture")
    ap.add_argument("--output", type=Path, required=True)
    args = ap.parse_args()
    if args.seconds < 10:
        ap.error("--seconds must be at least 10")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    try:
        if args.log:
            lines = args.log.read_text(encoding="utf-8", errors="replace").splitlines()
        else:
            raw_path = args.output.with_suffix(".serial.txt")
            with raw_path.open("w", encoding="utf-8") as raw:
                lines = capture(args.port, args.baud, args.seconds, raw, args.auto_stop)
        report = parse(lines, args.label, args.expect_rate, args.expect_stack)
        if args.auto_stop:
            # A complete media cleanup is not enough: require successful join too.
            joined = {p["session"] for p in report["samples"] if p["phase"] == "media_task_joined" and p["result"] == 0}
            if not set(report["complete_sessions"]) & joined:
                report["reasons"].append("no completed session with observed task join")
                report["result"] = "REVIEW"
        args.output.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
        print(f"{report['result']}: {args.output}")
        return 0 if report["result"] == "CAPTURED" else 2
    except (ValueError, OSError, RuntimeError, TimeoutError, ImportError) as e:
        print(f"ERROR: {e}")
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
