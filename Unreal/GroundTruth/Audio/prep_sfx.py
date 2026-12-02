#!/usr/bin/env python3
"""Prepare the ElevenLabs-generated Ground Truth sound effects for Unreal import.

Reads Audio/elevenlabs_raw/<event>/*.mp3 (one folder per event id), trims leading and
trailing silence, normalises the peak to -3 dBFS, converts to 48 kHz mono 16-bit WAV and
writes Audio/elevenlabs_wav/<event>.wav plus Audio/audio_manifest.json (event id, source
file, prompt, length, peak before/after). Nothing is sent anywhere; it only needs ffmpeg.

Run:  python3 -I Audio/prep_sfx.py   (from Unreal/GroundTruth)
"""
import json
import math
import shutil
import struct
import subprocess
import sys
import wave
from pathlib import Path

ROOT = Path(__file__).resolve().parent
RAW = ROOT / "elevenlabs_raw"
OUT = ROOT / "elevenlabs_wav"
MANIFEST = ROOT / "audio_manifest.json"
TARGET_PEAK_DB = -3.0

# Prompts exactly as sent to ElevenLabs text-to-sound-effects on 2026-11-09 (review session).
PROMPTS = {
    "ui_move": ("Single soft UI cursor tick, very short clean digital click with a tiny pitched blip, futuristic cockpit interface, subtle, dry, no reverb, no music", 0.5),
    "ui_confirm": ("UI confirm sound, warm two-note rising chime, clean glassy synth, satisfying and positive, short, cockpit interface selection, dry, no music", 0.8),
    "ui_back": ("UI back button sound, single short falling tick, soft descending blip, clean digital interface, dry, no music", 0.5),
    "ui_error": ("UI not allowed sound, dull low short tick, muted soft thud with a slight downward blip, interface error, understated, dry, no music", 0.5),
    "autolaunch_tick": ("Single short UI button click sound, crisp and clean, tiny pitched click, game menu, no reverb, no music", 0.5),  # 3rd attempt; the 1st and 2nd ("Single quiet metronome tick...", "Sharp single click...") came back almost silent
    "gate_pass": ("Game checkpoint gate passed, bright rewarding chime, clean glassy bell with a quick sparkle tail, satisfying and energetic, single hit, no music", 1.0),
    "gate_bullseye": ("Perfect bullseye bonus layer, shimmering rising sparkle, magical glassy shimmer sweep upward, short, to be layered over a chime, no music", 1.0),
    "radar_beep": ("Radar warning beep, soft two-tone electronic beep, short, clear but not harsh, cockpit threat alert, dry, no music", 0.5),
    "lock_acquired": ("Missile lock style alarm, sustained low ominous warning tone, steady pulsing, clearly bad, cockpit warning, no music", 1.0),
    "break_lock": ("Relief sound, falling release sweep, soft descending whoosh with a gentle tone settling, danger over, short, no music", 0.8),
    "relay_reached": ("Mission complete motif, rising three-note synth chime, triumphant but clean, short, game objective reached, no drums, no voices", 1.5),
    "debrief_tick": ("Single short UI button click sound, crisp and clean, tiny pitched click, game menu, no reverb, no music", 0.5),  # 2nd attempt; the 1st ("Score counting tick...") was mostly hiss
    "boost_cue": ("Speed boost whoosh, quick rising pitch sweep of rushing air with a light turbine surge, short, no music", 1.0),
    "slow_cue": ("Slowing down cue, quick falling pitch sweep of air easing off with a light turbine spool-down, short, no music", 1.0),
    # Target Acquisition Sequence events (added 2026-11-09)
    "acquire_start": ("Tactical target acquisition warning, rising electronic swell with a sharp pulsing alert tone at the end, high-tech cockpit, tense and urgent but not harsh, no voice, no music", 1.5),
    "acquire_input_ok": ("Target lock confirmation ping, single clean bright electronic ping with a short laser zap tail, satisfying, high-tech, dry, no music", 1.0),
    "acquire_fail": ("Signal glitch failure, digital static burst with a descending power-down sweep, corrupted data feel, short, no voice, no music", 1.0),
    "acquire_success": ("Target data acquired success hit, powerful cinematic impact with a bright rising shimmer and a short whoosh of release, triumphant, high-tech, no voice, no music", 2.0),
    "scan_wave": ("Sonar scan wave sweeping outward, expanding electronic ripple with a low sub sweep and a high shimmering trail, futuristic radar scan, no voice, no music", 3.0),
    "data_tag_pop": ("Small holographic data tag popping up, quick soft blip with a tiny rising chirp, clean futuristic interface, dry, no music", 0.5),
}


# Longest useful length per event (the generator cannot go below about 0.5 s).
MAX_LEN = {"data_tag_pop": 0.25, "ui_move": 0.09, "ui_back": 0.12, "ui_error": 0.16, "autolaunch_tick": 0.08,
           "debrief_tick": 0.06, "radar_beep": 0.18, "ui_confirm": 0.6}


# The generator returns near-silent files for very short ticks (three attempts each), so these events reuse the
# ui_move click with a different pitch and volume set at runtime (audio_events.json).
ALIASES = {"autolaunch_tick": "ui_move", "debrief_tick": "ui_move"}


def run(cmd):
    return subprocess.run(cmd, capture_output=True, text=True)


TICKS = {"ui_move", "ui_back", "ui_error", "autolaunch_tick", "debrief_tick", "radar_beep"}
SR = 48000


def decode(src):
    """mp3 -> 48 kHz mono signed 16-bit samples."""
    r = subprocess.run(["ffmpeg", "-hide_banner", "-loglevel", "error", "-i", str(src), "-ar", str(SR), "-ac", "1",
                        "-f", "s16le", "-"], capture_output=True)
    n = len(r.stdout) // 2
    return list(struct.unpack("<%dh" % n, r.stdout[: n * 2]))


def db(x):
    return -120.0 if x <= 0 else 20.0 * math.log10(x)


def trim_and_normalise(samples, event):
    """Cut to the audible part (relative to this file's own loudness), cap the length, fade, peak -3 dBFS."""
    win = int(SR * 0.004)
    env = []
    for i in range(0, len(samples), win):
        seg = samples[i:i + win]
        env.append(db(math.sqrt(sum(v * v for v in seg) / len(seg)) / 32768.0))
    top = max(env)
    on_th = top - (8 if event in TICKS else 30)
    off_th = top - 45
    first = next(i for i, e in enumerate(env) if e >= on_th)
    last = max(i for i, e in enumerate(env) if e >= off_th)
    start = max(0, first * win - int(SR * 0.003))
    end = min(len(samples), (last + 1) * win)
    cap = MAX_LEN.get(event)
    if cap:
        end = min(end, start + int(SR * cap))
    out = [float(v) for v in samples[start:end]]
    n = len(out)
    fin = min(int(SR * 0.002), n // 4)
    fout = min(int(SR * 0.04), int(n * 0.3))
    for i in range(fin):
        out[i] *= i / fin
    for i in range(fout):
        out[n - 1 - i] *= i / fout
    peak = max(abs(v) for v in out) or 1.0
    gain = (32768.0 * 10 ** (TARGET_PEAK_DB / 20.0)) / peak
    return [int(max(-32768, min(32767, round(v * gain)))) for v in out], start / SR, end / SR


def write_wav(path, samples):
    with wave.open(str(path), "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(SR)
        w.writeframes(struct.pack("<%dh" % len(samples), *samples))


def main():
    OUT.mkdir(exist_ok=True)
    manifest = []
    for event, (prompt, requested) in PROMPTS.items():
        files = sorted((RAW / event).glob("*.mp3"), key=lambda f: f.stat().st_mtime)
        if not files:
            print(f"MISSING {event}", file=sys.stderr)
            continue
        src = files[-1]
        raw = decode(src)
        raw_peak = round(db(max(abs(v) for v in raw) / 32768.0), 1)
        if raw_peak < -40:
            print(f"SILENT {event}: raw peak {raw_peak} dB, regenerate", file=sys.stderr)
            continue
        samples, t0, t1 = trim_and_normalise(raw, event)
        dst = OUT / f"{event}.wav"
        write_wav(dst, samples)
        manifest.append({
            "event": event,
            "source_mp3": str(src.relative_to(ROOT)),
            "wav": str(dst.relative_to(ROOT)),
            "provider": "ElevenLabs text-to-sound-effects",
            "generated": "2026-11-09",
            "prompt": prompt,
            "requested_seconds": requested,
            "raw_seconds": round(len(raw) / SR, 3),
            "kept_from_to_seconds": [round(t0, 3), round(t1, 3)],
            "trimmed_seconds": round(len(samples) / SR, 3),
            "peak_db_raw": raw_peak,
            "peak_db_after_normalise": TARGET_PEAK_DB,
            "audited_by_ear": False,
        })
        print(f"{event:16s} raw {len(raw)/SR:.2f}s -> keep {t0:.3f}..{t1:.3f}s ({len(samples)/SR:.3f}s)  raw peak {raw_peak} dB")
    by_event = {m["event"]: m for m in manifest}
    for event, target in ALIASES.items():
        if target in by_event:
            m = dict(by_event[target])
            m.update({"event": event, "alias_of": target,
                      "note": "generated ticks for this event came back near-silent; reuses the click of " + target})
            shutil.copyfile(ROOT / by_event[target]["wav"], OUT / f"{event}.wav")
            m["wav"] = str((OUT / f"{event}.wav").relative_to(ROOT))
            manifest.append(m)
            print(f"{event:16s} alias of {target}")
    MANIFEST.write_text(json.dumps(manifest, indent=2) + "\n")
    print(f"wrote {MANIFEST.relative_to(ROOT.parent)} ({len(manifest)} events)")


if __name__ == "__main__":
    main()
