#!/usr/bin/env python3
"""Capture passive S31 Fairy/FLUX baseline snapshots; no playback/UI changes."""
import argparse
import json
import re
import time
from pathlib import Path

KEYS = {
    "THEME": "active ready night playing pending app fault off switches failures rollbacks",
    "BITMAP": "live owner_bytes peak allocs frees mounts unmounts errors",
    "STREAM": "reads read_bytes max_read cancels",
    "ACTOR": "slot presented state frame shown_state shown_frame paused",
    "LATENCY": "phase count total_us max_us",
    "HEAP": "internal_free internal_min internal_largest internal_blocks psram_free psram_min psram_largest psram_blocks",
    "UI": "epoch_us frames render_us render_max_us flushes flush_us bytes pump_us pump_max_us pipe_known pipe_requested pipe_enabled pipe_fault",
    "PLAYER": "result state mode rate bits position_ms duration_ms",
    "MEDIA": "result state rate endpoint error frame decoder_bytes decoder_peak",
    "PREFETCH": "valid active buffered capacity eof waits wait_max_ms error",
}
ENV_KEYS = "weather particles updates skips limit bytes"
CODEC_KEYS = "pages hits page_read_bytes scratch_limit"
SCENE_KEYS = "ready worker layered live peak frames prefetch cache_hits pressure hold_ms"
ADAPT_KEYS = "enabled active mode fps0 fps1 changes defers protect_ms hold_ms"
QOS_KEYS = "active mode percent transitions protect warning critical load_waits anim_waits anim_defers timeouts"
PCM_KEYS = "active capacity prime fill min empty empty_max_us fallback live_bytes"
I2S_KEYS = "rate desc frames apll mclk prime drain_ms dma_bytes"
CODECS = {"wav":1, "flac":2, "mp3":3}
AUDIO_FIELDS = ("codec","session","seeks","decode_calls","decode_us","decode_max_us",
                "write_calls","write_us","write_max_us","write_eagain","direct_reads","direct_us",
                "direct_max_us","index_reads","index_us","index_max_us")
PREFETCH_FIELDS = ("generation","read_count","read_us","read_max_us")
ANIM_FIELDS = ("anim_queued", "anim_hits", "anim_late")
PHASES = ("mount", "background", "open", "read_lock", "read_io", "close")
PACK_FIELDS = ("pack_live", "pack_opens", "pack_closes", "pack_seeks", "pack_seek_us", "pack_seek_max_us")
PACK_CURSOR_FIELDS = ("pack_skips", "pack_cursor_invalidations", "pack_sequential", "pack_chunk_bytes")
OPEN_PHASES = ("open_lock", "open_stat", "open_check", "open_io", "open_unlock")
SCHEMA_PHASES = {1: PHASES, 2: PHASES + OPEN_PHASES}


def fields(line):
    out = {}
    for key, value in re.findall(r"([a-zA-Z_][a-zA-Z_0-9]*)=([^\s]+)", line):
        if key in out:
            raise ValueError("Duplicate field: " + key)
        out[key] = int(value) if re.fullmatch(r"-?\d+", value) else value
    return out


class Parser:
    def __init__(self):
        self.current = None
        self.invalid = 0

    def feed(self, line):
        pos = line.find("FAIRY ")
        if pos < 0:
            return None
        line = line[pos:].strip()
        try:
            if line.startswith("FAIRY BASELINE begin "):
                if self.current is not None:
                    self.invalid += 1
                header = fields(line)
                if header.get("schema") not in SCHEMA_PHASES or not isinstance(header.get("uptime_us"), int):
                    raise ValueError("Unknown schema or timestamp")
                self.current = {"header": header, "ACTOR": {}, "LATENCY": {}}
                return None
            cur = self.current
            if cur is None:
                return None
            if line.startswith("FAIRY BASELINE end "):
                self.current = None
                if fields(line).get("uptime_us") != cur["header"]["uptime_us"]:
                    raise ValueError("Snapshot timestamp mismatch")
                if set(cur["ACTOR"]) != {"0", "1"} or set(cur["LATENCY"]) != set(SCHEMA_PHASES[cur["header"]["schema"]]):
                    raise ValueError("Incomplete actor/latency records")
                if not set(KEYS).issubset(cur):
                    raise ValueError("Incomplete snapshot")
                return cur
            kind = line.split()[1]
            if kind not in KEYS and kind not in ("I2S", "PCM", "QOS", "ADAPT", "SCENE", "ENV", "CODEC"):
                return None
            record = fields(line)
            required = I2S_KEYS if kind == "I2S" else PCM_KEYS if kind == "PCM" else QOS_KEYS if kind == "QOS" else ADAPT_KEYS if kind == "ADAPT" else SCENE_KEYS if kind == "SCENE" else ENV_KEYS if kind == "ENV" else CODEC_KEYS if kind == "CODEC" else KEYS[kind]
            if not set(required.split()).issubset(record):
                raise ValueError("Missing " + kind + " fields")
            for key in required.split():
                if key not in ("active", "phase") or kind in ("PREFETCH", "PCM", "QOS", "ADAPT"):
                    if not isinstance(record[key], int):
                        raise ValueError("Non-integer " + key)
            if kind in ("ACTOR", "LATENCY"):
                key = str(record["slot"] if kind == "ACTOR" else record["phase"])
                if key in cur[kind]:
                    raise ValueError("Repeated record")
                cur[kind][key] = record
            else:
                if kind in cur:
                    raise ValueError("Repeated record")
                cur[kind] = record
        except (ValueError, IndexError, KeyError):
            self.invalid += 1
            self.current = None
        return None


def delta32(a, b):
    return (b - a) & 0xffffffff


def summarize(samples, invalid, args):
    findings = []
    intervals = []
    for sample in samples:
        if getattr(args,"expect_app",None) and bool(sample["THEME"]["app"]) != (args.expect_app=="foreground"):
            findings.append("unexpected APP foreground state")
        if getattr(args,"require_stable_scene",False):
            scene=sample.get("SCENE")
            if not scene or not scene["ready"] or not scene["layered"] or not scene["worker"] or not 0<scene["live"]<=scene["peak"]<=3*1024*1024:
                findings.append("stable layered scene absent or pixel budget exceeded")
        if getattr(args,"require_scene_released",False):
            scene=sample.get("SCENE")
            if not scene or scene["ready"] or scene["worker"] or scene["live"]:
                findings.append("scene worker or pixel surfaces not released")
    min_switches = getattr(args,"min_switches",None)
    require_app_entry = getattr(args,"require_app_entry",False)
    switch_count = delta32(samples[0]["THEME"]["switches"],samples[-1]["THEME"]["switches"]) if len(samples)>=2 else 0
    app_entries = sum(not a["THEME"]["app"] and bool(b["THEME"]["app"]) for a,b in zip(samples,samples[1:]))
    if min_switches is not None and switch_count < min_switches:
        findings.append("requested number of theme switches not observed")
    if require_app_entry and not app_entries:
        findings.append("APP entry not observed (leave the APP open across a sample)")
    if (min_switches is not None or require_app_entry) and samples and samples[-1]["THEME"].get("preparing",0):
        findings.append("theme preparation still pending at capture end")
    i2s_clock = getattr(args, "expect_i2s_clock", None)
    i2s_desc = getattr(args, "expect_i2s_dma_desc", None)
    i2s_frames = getattr(args, "expect_i2s_dma_frames", None)
    i2s_required = any(v is not None for v in (i2s_clock, i2s_desc, i2s_frames))
    i2s_profiles = [s.get("I2S") for s in samples]
    i2s_profile = None
    if i2s_profiles and all(p is not None for p in i2s_profiles):
        if all(p == i2s_profiles[0] for p in i2s_profiles):
            i2s_profile = i2s_profiles[0]
        elif i2s_required:
            findings.append("native I2S profile changed during capture")
        for sample, p in zip(samples, i2s_profiles):
            if p["rate"]:
                capacity = p["desc"] * p["frames"]
                if (p["rate"] not in (32000, 44100, 48000, 88200, 96000)
                        or (p["desc"], p["frames"]) not in ((8,128),(12,256),(16,256),(26,256))
                        or p["apll"] not in (0,1)
                        or p["mclk"] != (128 if p["rate"] >= 88200 and not p["apll"] else 256)
                        or (p["rate"] < 88200 and (p["apll"] or p["desc"] != 8))
                        or p["prime"] != capacity * 3 // 4
                        or p["dma_bytes"] != capacity * 8
                        or p["drain_ms"] != capacity * 1000 // p["rate"] + 2):
                    findings.append("invalid I2S profile")
            elif any(p[k] for k in I2S_KEYS.split()):
                findings.append("inactive I2S profile must be zero")
            if i2s_required and (not p["rate"] or p["rate"] != sample["MEDIA"]["rate"] or sample["MEDIA"]["endpoint"] != 1):
                findings.append("expected active native wired I2S at media rate")
            if i2s_clock is not None and p["apll"] != int(i2s_clock == "apll"):
                findings.append("expected I2S clock not observed")
            if i2s_desc is not None and p["desc"] != i2s_desc:
                findings.append("expected I2S DMA descriptor count not observed")
            if i2s_frames is not None and p["frames"] != i2s_frames:
                findings.append("expected I2S DMA frame count not observed")
    elif i2s_required:
        findings.append("native I2S profile diagnostics required")
    pcm_expected = getattr(args, "expect_pcm_buffer_kib", None)
    pcm_empty_limit = getattr(args, "max_pcm_empty_events", None)
    pcm_records = [s.get("PCM") for s in samples]
    pcm_summary = None
    if pcm_records and all(p is not None for p in pcm_records):
        pcm_same_session = len({s["MEDIA"].get("session") for s in samples}) == 1 and all("session" in s["MEDIA"] for s in samples)
        pcm_summary = {"capacity_frames": pcm_records[-1]["capacity"],
                       "sampled_min_fill_frames": min(p["fill"] for p in pcm_records),
                       "session_min_frames": min(p["min"] for p in pcm_records),
                       "empty_events_delta": delta32(pcm_records[0]["empty"], pcm_records[-1]["empty"]) if pcm_same_session else None,
                       "empty_max_us": max(p["empty_max_us"] for p in pcm_records),
                       "max_live_bytes": max(p["live_bytes"] for p in pcm_records)}
        for p in pcm_records:
            if p["active"] not in (0,1) or p["fallback"] not in (0,1) or not 0 <= p["fill"] <= p["capacity"] or not 0 <= p["min"] <= p["capacity"]:
                findings.append("invalid PCM buffer counters")
            if p["active"] and (p["prime"] != p["capacity"]*3//4 or p["live_bytes"] != p["capacity"]*8+4096):
                findings.append("PCM buffer accounting mismatch")
            if not p["active"] and (p["live_bytes"] or p["fill"]):
                findings.append("inactive PCM buffer retains resources")
            if pcm_expected is not None and (not p["active"] or p["fallback"] or p["capacity"] != pcm_expected*1024//8):
                findings.append("expected PCM buffer not active")
        if pcm_empty_limit is not None and (pcm_summary["empty_events_delta"] is None or pcm_summary["empty_events_delta"] > pcm_empty_limit):
            findings.append("PCM empty event limit exceeded or session changed")
    elif pcm_expected is not None or pcm_empty_limit is not None:
        findings.append("PCM buffer diagnostics required")
    qos = [s.get("QOS") for s in samples]
    qos_summary = None
    if qos and all(p is not None for p in qos):
        counts = ("transitions","protect","warning","critical","load_waits","anim_waits","anim_defers","timeouts")
        qos_summary = {k: delta32(qos[0][k], qos[-1][k]) for k in counts}
        qos_summary["sampled_min_percent"] = min((p["percent"] for p in qos if p["active"]),default=None)
        qos_summary["sampled_modes"] = sorted({p["mode"] for p in qos})
        for p in qos:
            if p["active"] not in (0,1) or not 0 <= p["mode"] <= 3 or not 0 <= p["percent"] <= 100:
                findings.append("invalid audio QoS watermarks")
            if not p["active"] and (p["mode"] or p["percent"]):
                findings.append("inactive PCM QoS not released")
        if getattr(args,"require_audio_qos",False) and not all(p["active"] for p in qos):
            findings.append("expected active PCM QoS not observed")
        if getattr(args,"require_audio_qos",False) and qos_summary["timeouts"]:
            findings.append("audio QoS resource wait timed out")
    elif getattr(args,"require_audio_qos",False):
        findings.append("audio QoS diagnostics required")
    adapt = [s.get("ADAPT") for s in samples]
    adaptive_summary = None
    if adapt and all(p is not None for p in adapt):
        adaptive_summary = {
            "enabled": all(p["enabled"] == 1 for p in adapt),
            "sampled_active_modes": sorted({p["mode"] for p in adapt if p["active"]}),
            "sampled_active_fps": [sorted({p[f"fps{k}"] for p in adapt if p["active"]}) for k in range(2)],
            "changes": delta32(adapt[0]["changes"],adapt[-1]["changes"]),
            "defers": delta32(adapt[0]["defers"],adapt[-1]["defers"]),
            "protect_ms": adapt[-1]["protect_ms"]-adapt[0]["protect_ms"],
            "hold_ms": adapt[-1]["hold_ms"]-adapt[0]["hold_ms"],
        }
        for sample,p in zip(samples,adapt):
            if (p["enabled"] not in (0,1) or p["active"] not in (0,1) or not 0<=p["mode"]<=3
                    or any(not 0<=p[k]<=20 for k in ("fps0","fps1"))):
                findings.append("invalid adaptive animation record")
            if p["active"] and (not p["enabled"] or not sample["THEME"]["ready"]):
                findings.append("adaptive controller active without mounted scene")
            if not p["active"] and (p["mode"] or p["fps0"] or p["fps1"]):
                findings.append("inactive adaptive controller retains pacing state")
            if p["mode"]==1 and max(p["fps0"],p["fps1"])>6:
                findings.append("adaptive protect cadence exceeds 6 fps")
            if p["mode"]>=2 and (p["fps0"] or p["fps1"]):
                findings.append("adaptive hold has nonzero target fps")
        if adaptive_summary["protect_ms"]<0 or adaptive_summary["hold_ms"]<0:
            findings.append("adaptive cumulative time reset")
        if getattr(args,"require_adaptive_animation",False) and not adaptive_summary["enabled"]:
            findings.append("adaptive animation not enabled")
    elif getattr(args,"require_adaptive_animation",False):
        findings.append("adaptive animation diagnostics required")
    media_errors = {}
    for sample in samples:
        m=sample["MEDIA"]
        if m["error"]:
            key=(m.get("session"),m["error"],m.get("error_stage"))
            media_errors[key]={k:m.get(k) for k in ("session","error","error_stage","alloc_fail_reason","alloc_fail_bytes","alloc_fail_live")}
    schemas = {s["header"]["schema"] for s in samples}
    split = schemas == {2}
    audio_diag = bool(samples) and all(all(type(s["MEDIA"].get(k)) is int for k in AUDIO_FIELDS) for s in samples)
    prefetch_diag = bool(samples) and all(all(type(s["PREFETCH"].get(k)) is int for k in PREFETCH_FIELDS) for s in samples)
    steady_required = (getattr(args,"steady_audio",False) or getattr(args,"max_progress_gap_ms",None) is not None
                       or getattr(args,"max_interval_progress_gap_ms",None) is not None)
    if steady_required and not audio_diag:
        findings.append("session-scoped audio diagnostics required")
    pack = bool(samples) and all(all(type(s["STREAM"].get(k)) is int for k in PACK_FIELDS) for s in samples)
    if getattr(args,"require_pack",False) and not pack:
        findings.append("PRAP diagnostics required")
    cursor = pack and all(all(type(s["STREAM"].get(k)) is int for k in PACK_CURSOR_FIELDS) for s in samples)
    require_sequential = getattr(args,"require_sequential_pack",False)
    expected_chunk = getattr(args,"expect_frame_chunk_kib",None)
    if (require_sequential or expected_chunk is not None) and not cursor:
        findings.append("PRAP cursor diagnostics required")
    if cursor:
        modes={s["STREAM"]["pack_sequential"] for s in samples}
        chunks={s["STREAM"]["pack_chunk_bytes"] for s in samples}
        if len(modes)!=1 or not modes.issubset({0,1}) or len(chunks)!=1 or not chunks.issubset({8192,16384,32768}):
            findings.append("PRAP cursor mode or chunk changed/invalid")
        if require_sequential and modes!={1}:
            findings.append("expected sequential PRAP mode")
        if expected_chunk is not None and chunks!={expected_chunk*1024}:
            findings.append("expected animation chunk size not observed")
        if any(s["STREAM"]["max_read"]>s["STREAM"]["pack_chunk_bytes"] for s in samples):
            findings.append("animation read exceeded chunk bound")
    if len(schemas)>1:
        findings.append("snapshot schema changed; do not compare mixed firmware")
    if getattr(args,"require_split",False) and not split:
        findings.append("schema 2 split-open diagnostics required")
    split_totals = {phase: {"count": 0, "total_us": 0} for phase in ("open",)+OPEN_PHASES}
    split_seconds = 0.0
    split_valid = split
    for i, s in enumerate(samples):
        th, bm, stream, player, pre = (s[k] for k in ("THEME", "BITMAP", "STREAM", "PLAYER", "PREFETCH"))
        prefix = f"sample {i+1}: "
        if th.get("preparing",0) not in (0,1):
            findings.append(prefix+"invalid theme preparation flag")
        if pack:
            if delta32(stream["pack_closes"],stream["pack_opens"])!=stream["pack_live"] or stream["pack_live"] not in (0,2):
                findings.append(prefix+"pack handle accounting mismatch")
            if not th["ready"] and stream["pack_live"]:
                findings.append(prefix+"unmounted Fairy still holds pack handles")
            if (getattr(args,"require_pack",False) or require_sequential) and stream["pack_live"]!=2:
                findings.append(prefix+"expected two mounted animation packs")
        if bm["live"] != bm["owner_bytes"]:
            findings.append(prefix + "bitmap accounting mismatch")
        if not th["ready"] and (bm["live"] or th["pending"] or bm["allocs"] != bm["frees"]):
            findings.append(prefix + "unmounted Fairy still holds resources")
        if stream["max_read"] > 32768:
            findings.append(prefix + "stream read budget exceeded")
        if th["fault"] or s["UI"]["pipe_fault"]:
            findings.append(prefix + "display fault")
        if args.expect_theme and th["active"] != args.expect_theme:
            findings.append(prefix + "unexpected theme")
        if args.expect_rate is not None and (player["result"] or player["state"] != 2 or player["rate"] != args.expect_rate):
            findings.append(prefix + "expected playing sample rate not observed")
        if getattr(args,"expect_idle",False) and (player["result"] or player["state"] not in (0,4)):
            findings.append(prefix + "expected stopped player not observed")
        if getattr(args,"expect_codec",None) and (s["MEDIA"]["result"] or s["MEDIA"].get("codec")!=CODECS[args.expect_codec]):
            findings.append(prefix+"expected media codec not observed")
        if steady_required and (player["result"] or player["state"]!=2 or s["MEDIA"]["result"] or s["MEDIA"]["state"]!=2):
            findings.append(prefix+"continuous playback not observed")
        if getattr(args,"expect_prefetch",False) and not (pre["valid"] and pre["active"] and pre["capacity"] and not pre["eof"]):
            findings.append(prefix + "expected active non-EOF audio prefetch not observed")
        if pre["valid"] and pre["active"] and pre["error"]:
            findings.append(prefix + "prefetch I/O error")
        if s["MEDIA"]["result"] == 0 and s["MEDIA"]["error"]:
            findings.append(prefix + "media error (may predate capture)")
    for a, b in zip(samples, samples[1:]):
        elapsed = (b["header"]["uptime_us"] - a["header"]["uptime_us"]) / 1e6
        if elapsed <= 0:
            findings.append("device uptime reset or duplicate timestamp; interval skipped")
            split_valid=False
            continue
        r = {"seconds": elapsed,"from_theme":a["THEME"]["active"],"to_theme":b["THEME"]["active"],
             "from_app":a["THEME"]["app"],"to_app":b["THEME"]["app"],
             "preparing":bool(a["THEME"].get("preparing") or b["THEME"].get("preparing")),
             "theme_switches":delta32(a["THEME"]["switches"],b["THEME"]["switches"])}
        if audio_diag:
            x,y=a["MEDIA"],b["MEDIA"]
            if (x["rate"]>0 and y["frame"]>=x["frame"] and x["state"]==y["state"]==2
                    and not x["result"] and not y["result"]
                    and all(x[k]==y[k] for k in ("session","seeks","codec","rate","endpoint"))):
                gap=elapsed*1000-(y["frame"]-x["frame"])*1000/x["rate"]
                r["pcm_progress_gap_ms"]=gap
                max_gap=getattr(args,"max_interval_progress_gap_ms",None)
                if max_gap is not None and abs(gap)>max_gap:
                    findings.append("interval software PCM progress gap exceeds requested limit")
        for k in ("failures", "rollbacks"):
            if delta32(a["THEME"][k], b["THEME"][k]):
                findings.append("theme " + k + " increased")
        if delta32(a["BITMAP"]["errors"], b["BITMAP"]["errors"]):
            findings.append("Fairy errors increased")
        sa,sb=a.get("SCENE",{}),b.get("SCENE",{})
        if (a["THEME"]["active"]==b["THEME"]["active"]=="prism.scene"
                and a["THEME"]["switches"]==b["THEME"]["switches"]
                and all(s.get("ready") and s.get("worker") for s in (sa,sb))
                and all(isinstance(s.get(k),int) for s in (sa,sb) for k in ("person_frames","pet_frames"))
                and all(sb[k]>=sa[k] for k in ("person_frames","pet_frames"))):
            r["actor_present_fps"] = [(sb[k]-sa[k])/elapsed for k in ("person_frames","pet_frames")]
            r["actor_fps_source"]="scene"
        elif "prism.scene" in (a["THEME"]["active"],b["THEME"]["active"]):
            r["actor_present_fps"] = [None,None]
            r["actor_fps_source"]="unavailable"
        else:
            r["actor_present_fps"] = [delta32(a["ACTOR"][str(k)]["presented"], b["ACTOR"][str(k)]["presented"])/elapsed for k in range(2)]
            r["actor_fps_source"]="legacy"
        r["stream_bytes_per_s"] = delta32(a["STREAM"]["read_bytes"], b["STREAM"]["read_bytes"])/elapsed
        if a["header"]["schema"] != b["header"]["schema"]:
            findings.append("snapshot schema changed; interval skipped")
            continue
        phase_deltas = {}
        for phase in SCHEMA_PHASES[a["header"]["schema"]]:
            x,y=a["LATENCY"][phase],b["LATENCY"][phase]
            n=delta32(x["count"],y["count"])
            total=y["total_us"]-x["total_us"]
            phase_deltas[phase] = {"count": n, "total_us": total}
            r[phase+"_avg_us"]=total/n if n and total>=0 else None
        if split:
            overall=phase_deltas["open"]
            sub={p: phase_deltas[p] for p in OPEN_PHASES}
            counts_ok=all(v["count"]==overall["count"] for p,v in sub.items() if p!="open_io")
            counts_ok=counts_ok and sub["open_io"]["count"]<=overall["count"]
            sum_ok=(overall["total_us"]==sum(v["total_us"] for v in sub.values())
                    and all(v["total_us"]>=0 and (v["count"] or not v["total_us"]) for v in (overall,*sub.values())))
            r["open_split_us"]={p:v["total_us"] for p,v in sub.items()}
            if not counts_ok or not sum_ok:
                split_valid=False
                findings.append("open split counters inconsistent; breakdown withheld")
            else:
                split_seconds+=elapsed
                for p in split_totals:
                    for key in ("count","total_us"):
                        split_totals[p][key]+=phase_deltas[p][key]
        if a["UI"]["epoch_us"] == b["UI"]["epoch_us"]:
            x,y=a["UI"],b["UI"]
            frames=delta32(x["frames"],y["frames"])
            flushes=delta32(x["flushes"],y["flushes"])
            r.update(ui_render_fps=frames/elapsed,
                     ui_render_avg_us=(y["render_us"]-x["render_us"])/frames if frames else None,
                     ui_flush_avg_us=(y["flush_us"]-x["flush_us"])/flushes if flushes else None,
                     ui_pixel_bytes_per_s=(y["bytes"]-x["bytes"])/elapsed)
        else:
            findings.append("UI perf epoch changed; UI interval omitted")
        intervals.append(r)
    active = [s["PREFETCH"] for s in samples if s["PREFETCH"]["valid"] and s["PREFETCH"]["active"] and s["PREFETCH"]["capacity"] and not s["PREFETCH"]["eof"]]
    breakdown=None
    if split_valid and len(samples)>=2 and split_seconds>0:
        total=split_totals["open"]["total_us"]
        breakdown={"seconds": split_seconds,"attempts":split_totals["open"]["count"],
                   "file_open_attempts":split_totals["open_io"]["count"],
                   "total_us":total,
                   "busy_percent":100*total/(split_seconds*1e6),
                   "phases":{p:{**v,"avg_us":v["total_us"]/v["count"] if v["count"] else None,
                               "share_percent":100*v["total_us"]/total if total else None}
                             for p,v in split_totals.items() if p!="open"}}
        if getattr(args,"require_split",False) and args.expect_theme=="fairy" and not breakdown["attempts"] and not getattr(args,"require_pack",False):
            findings.append("no frame-open attempts during Fairy capture")
    pack_breakdown=None
    if pack and len(samples)>=2:
        a,b=samples[0]["STREAM"],samples[-1]["STREAM"]
        seeks=delta32(a["pack_seeks"],b["pack_seeks"])
        us=b["pack_seek_us"]-a["pack_seek_us"]
        pack_breakdown={"handles":b["pack_live"],"opens":delta32(a["pack_opens"],b["pack_opens"]),
                        "closes":delta32(a["pack_closes"],b["pack_closes"]),
                        "seeks":seeks,"seek_us":us,"seek_avg_us":us/seeks if seeks and us>=0 else None}
        if us<0 or (not seeks and us):
            findings.append("pack seek counter reset or inconsistent")
        skips=delta32(a["pack_skips"],b["pack_skips"]) if cursor else 0
        if cursor:
            requests=seeks+skips
            pack_breakdown.update(skips=skips,position_requests=requests,
                seek_avoided_percent=100*skips/requests if requests else None,
                cursor_invalidations=delta32(a["pack_cursor_invalidations"],b["pack_cursor_invalidations"]),
                sequential=b["pack_sequential"],chunk_bytes=b["pack_chunk_bytes"])
            if not b["pack_sequential"] and skips:
                findings.append("PRAP skips observed while sequential mode disabled")
        if (getattr(args,"require_pack",False) or require_sequential) and (not (seeks+skips) or pack_breakdown["opens"] or pack_breakdown["closes"] or
            not breakdown or breakdown["attempts"]):
            findings.append("packed steady-state requires positioning without file opens/closes or legacy preparations")
        if require_sequential and not skips:
            findings.append("no redundant PRAP seeks skipped")
    animation_prefetch = None
    if len(samples)>=2 and all(all(type(s["STREAM"].get(k)) is int for k in ANIM_FIELDS) for s in samples):
        first,last=samples[0]["STREAM"],samples[-1]["STREAM"]
        animation_prefetch={k:delta32(first[k],last[k]) for k in ANIM_FIELDS}
    if getattr(args,"require_anim_prefetch",False) and (not animation_prefetch or
            not animation_prefetch["anim_queued"] or not animation_prefetch["anim_hits"]):
        findings.append("active animation prefetch with on-time presents required")
    audio_breakdown=None
    if audio_diag and len(samples)>=2:
        a,b=samples[0],samples[-1]
        x,y=a["MEDIA"],b["MEDIA"]
        keys=("session","seeks","codec","rate","endpoint")
        stable=all(all(s["MEDIA"][k]==x[k] for k in keys) and
                   s["MEDIA"]["state"]==2 and s["PLAYER"]["state"]==2 and
                   not s["MEDIA"]["result"] and not s["PLAYER"]["result"]
                   for s in samples) and x["rate"]>0
        elapsed=(b["header"]["uptime_us"]-a["header"]["uptime_us"])/1000
        stable=stable and elapsed>0 and all(v["MEDIA"]["frame"]>=u["MEDIA"]["frame"]
                    for u,v in zip(samples,samples[1:]))
        if stable:
            progress=(y["frame"]-x["frame"])*1000/x["rate"]
            audio_breakdown={"session":x["session"],"codec":x["codec"],"rate":x["rate"],
                "elapsed_ms":elapsed,"accepted_pcm_ms":progress,"progress_gap_ms":elapsed-progress}
            for prefix,count_key in (("decode","decode_calls"),("write","write_calls"),
                                     ("direct","direct_reads"),("index","index_reads")):
                count=delta32(x[count_key],y[count_key])
                us=y[prefix+"_us"]-x[prefix+"_us"]
                if us<0 or (not count and us):
                    findings.append("inconsistent "+prefix+" timing counters")
                audio_breakdown[prefix]={"calls":count,"total_us":us,"avg_us":us/count if count and us>=0 else None,
                                          "session_max_us":y[prefix+"_max_us"]}
            audio_breakdown["write_eagain"]=delta32(x["write_eagain"],y["write_eagain"])
            limit=getattr(args,"max_progress_gap_ms",None)
            if limit is not None and abs(elapsed-progress)>limit:
                findings.append("software PCM progress gap exceeds requested limit")
            if prefetch_diag and all(s["PREFETCH"]["active"] and s["PREFETCH"]["generation"]==a["PREFETCH"]["generation"] for s in samples):
                p,q=a["PREFETCH"],b["PREFETCH"]
                count=delta32(p["read_count"],q["read_count"])
                us=delta32(p["read_us"],q["read_us"])
                audio_breakdown["prefetch"]={"generation":q["generation"],"reads":count,"read_us":us,
                    "read_avg_us":us/count if count else None,"generation_max_us":q["read_max_us"],
                    "waits":delta32(p["waits"],q["waits"]),"generation_wait_max_ms":q["wait_max_ms"]}
            elif steady_required and getattr(args,"expect_prefetch",False):
                findings.append("prefetch generation changed or diagnostics unavailable")
        elif steady_required:
            findings.append("media session, seek, endpoint, or playback state changed; progress not comparable")
    return {"schema": 1, "transition_summary":{"theme_switches":switch_count,"app_entries_sampled":app_entries,
                "max_abs_interval_progress_gap_ms":max((abs(r["pcm_progress_gap_ms"]) for r in intervals if "pcm_progress_gap_ms" in r),default=None),
                "last_prepare_us":samples[-1]["THEME"].get("prepare_us") if samples else None,
                "last_commit_us":samples[-1]["THEME"].get("commit_us") if samples else None},
            "pcm_buffer": pcm_summary, "audio_qos": qos_summary, "adaptive_animation": adaptive_summary, "media_errors": list(media_errors.values()), "i2s_profile": i2s_profile, "animation_prefetch": animation_prefetch, "audio_breakdown": audio_breakdown, "snapshot_schemas": sorted(schemas), "open_breakdown": breakdown, "pack_breakdown": pack_breakdown, "label": args.label, "result": "CAPTURED" if len(samples)>=2 and not invalid and not findings else "REVIEW",
            "samples": samples, "invalid_records": invalid, "findings": sorted(set(findings)),
            "intervals": intervals,
            "summary": {"sample_count": len(samples), "sampled_prefetch_min_percent": min((100*s["buffered"]/s["capacity"] for s in active), default=None),
                        "sampled_internal_free_min": min((s["HEAP"]["internal_free"] for s in samples),default=None),
                        "sampled_psram_free_min": min((s["HEAP"]["psram_free"] for s in samples),default=None)},
            "limitations": ["CAPTURED is not audio QoS PASS.", "Prefetch is compressed audio, not PCM/DMA fill or underrun. Software accepted PCM progress is not DAC playback.",
                            "UI render FPS is LVGL render completions, not panel TE or actor FPS.",
                            "UI latency max and heap low-water fields are boot/epoch lifetime; audio maxima are session/generation lifetime; sampled minimum is not continuous.",
                            "Serial output can perturb the measured workload; do not run UI bench concurrently."]}


def capture(args, parser, samples):
    import serial
    with args.output.with_suffix(".log").open("w", encoding="utf-8") as log:
        ser = serial.Serial(port=None, baudrate=args.baud, timeout=0.2)
        ser.port = args.port
        ser.dtr = False
        ser.rts = False
        ser.open()
        try:
            fragment = b""
            start = time.monotonic()
            for i in range(int(args.seconds / args.interval) + 1):
                wait = start + i*args.interval - time.monotonic()
                if wait > 0:
                    time.sleep(wait)
                ser.write(b"aster ui fairy stats\r\n")
                deadline = time.monotonic() + args.timeout
                while time.monotonic() < deadline:
                    raw = ser.readline()
                    if not raw:
                        continue
                    fragment += raw
                    if not fragment.endswith(b"\n"):
                        if len(fragment)>8192:
                            fragment=b""
                            parser.invalid+=1
                        continue
                    line = fragment.decode("utf-8", errors="replace")
                    fragment = b""
                    log.write(line)
                    log.flush()
                    s = parser.feed(line)
                    if s is not None:
                        samples.append(s)
                        print(f"sample {len(samples)}: {s['THEME']['active']} rate={s['PLAYER']['rate']} live={s['BITMAP']['live']}", flush=True)
                        break
                else:
                    raise RuntimeError("No complete FAIRY BASELINE response; check firmware, console port and screen/device state")
        finally:
            ser.close()


def main():
    p=argparse.ArgumentParser(description=__doc__)
    src=p.add_mutually_exclusive_group(required=True)
    src.add_argument("--port")
    src.add_argument("--log",type=Path,help="Parse existing captured serial log instead")
    p.add_argument("--baud",type=int,default=115200)
    p.add_argument("--seconds",type=float,default=60)
    p.add_argument("--interval",type=float,default=5)
    p.add_argument("--timeout",type=float,default=8)
    p.add_argument("--label",default="baseline")
    p.add_argument("--expect-theme",choices=("flux","fairy","prism.scene"))
    p.add_argument("--expect-app",choices=("launcher","foreground"))
    p.add_argument("--require-stable-scene",action="store_true")
    p.add_argument("--require-scene-released",action="store_true")
    expected=p.add_mutually_exclusive_group()
    expected.add_argument("--expect-rate",type=int)
    expected.add_argument("--expect-idle",action="store_true")
    p.add_argument("--require-pack",action="store_true",help="Require two persistent PRAP handles and no legacy frame opens")
    p.add_argument("--require-sequential-pack",action="store_true",help="Require sequential PRAP mode and at least one avoided seek")
    p.add_argument("--expect-frame-chunk-kib",type=int,choices=(8,16,32),help="Verify configured maximum animation frame read size")
    p.add_argument("--require-anim-prefetch",action="store_true",help="Require queued async actor requests and on-time presents in the interval")
    p.add_argument("--require-split",action="store_true",help="Require schema 2 and consistent open-phase data")
    p.add_argument("--expect-prefetch",action="store_true",help="Require active non-EOF compressed audio prefetch in every sample")
    p.add_argument("--expect-codec",choices=tuple(CODECS))
    p.add_argument("--steady-audio",action="store_true",help="Require one continuously playing session without seek/route changes")
    p.add_argument("--max-progress-gap-ms",type=float,help="Optional absolute software PCM progress discrepancy threshold; not DMA underrun")
    p.add_argument("--min-switches",type=int,help="Require at least N successful theme switches in the capture")
    p.add_argument("--require-app-entry",action="store_true",help="Require a sampled launcher-to-APP transition")
    p.add_argument("--max-interval-progress-gap-ms",type=float,help="Absolute PCM progress discrepancy limit for each sample interval")
    p.add_argument("--expect-i2s-clock",choices=("apll","default"))
    p.add_argument("--expect-i2s-dma-desc",type=int,choices=(8,12,16,26))
    p.add_argument("--expect-i2s-dma-frames",type=int,choices=(128,256))
    p.add_argument("--require-adaptive-animation",action="store_true",help="Require enabled adaptive animation telemetry; does not force audio pressure")
    p.add_argument("--require-audio-qos",action="store_true",help="Require active PCM QoS telemetry and no resource timeout during capture")
    p.add_argument("--expect-pcm-buffer-kib",type=int,choices=(128,256,384,512))
    p.add_argument("--max-pcm-empty-events",type=int,help="Maximum software PCM starvation events during one session; not DAC underruns")
    p.add_argument("--output",type=Path,required=True)
    a=p.parse_args()
    if a.max_progress_gap_ms is not None and a.max_progress_gap_ms<0:p.error("Progress gap limit must be nonnegative")
    if a.max_interval_progress_gap_ms is not None and a.max_interval_progress_gap_ms<0:p.error("Interval progress gap limit must be nonnegative")
    if a.min_switches is not None and a.min_switches<1:p.error("Minimum switches must be positive")
    if a.max_pcm_empty_events is not None and a.max_pcm_empty_events<0:p.error("PCM empty limit must be nonnegative")
    if a.interval<2 or a.seconds<a.interval or a.timeout<=0:
        p.error("Require seconds >= interval >= 2 and timeout > 0")
    a.output.parent.mkdir(parents=True,exist_ok=True)
    parser=Parser()
    samples=[]
    error=None
    try:
        if a.log:
            for line in a.log.read_text(encoding="utf-8",errors="replace").splitlines():
                s=parser.feed(line)
                if s is not None:
                    samples.append(s)
        else:
            capture(a,parser,samples)
    except Exception as exc:
        error=str(exc)
    if parser.current is not None:
        parser.invalid+=1
    report=summarize(samples,parser.invalid,a)
    if error:
        report["result"]="INCOMPLETE"
        report["capture_error"]=error
    a.output.write_text(json.dumps(report,indent=2)+"\n",encoding="utf-8")
    print(f"{report['result']}: {a.output}")
    return 0 if report["result"]=="CAPTURED" else 1


if __name__=="__main__":
    raise SystemExit(main())
