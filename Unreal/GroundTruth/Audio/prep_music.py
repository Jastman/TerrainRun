#!/usr/bin/env python3
"""Put Jake's kept ElevenLabs music takes into the game (2026-11-28).

For each cue folder in Audio/music_raw/ below, takes the newest .wav/.mp3/.flac that has "keep" in its name (else the newest
file), converts it to 48 kHz stereo 16-bit WAV at about -16 LUFS (ffmpeg loudnorm, -1.5 dBTP) and writes
Content/GroundTruthData/Audio/music/<name>.wav, which audio.json already points at. Nothing is sent anywhere; needs ffmpeg.

Run:  python3 -I Audio/prep_music.py   (from Unreal/GroundTruth)
"""
import pathlib
import subprocess
import sys

HERE = pathlib.Path(__file__).resolve().parent
RAW = HERE / "music_raw"
OUT = HERE.parent / "Content" / "GroundTruthData" / "Audio" / "music"

# music_raw folder -> game file (see audio.json "music")
CUES = {
    "mus_menu": "menu.wav",
    "mus_mission_petrel_waimea": "mission_petrel_waimea.wav",
    "mus_mission_lantern": "mission_lantern_zion.wav",
    "mus_mission_halcyon_lauterbrunnen": "mission_halcyon_lauterbrunnen.wav",
    "mus_recap": "outro.wav",
}
EXTS = {".wav", ".mp3", ".flac", ".m4a"}


def pick(folder: pathlib.Path):
    files = [p for p in folder.glob("*") if p.suffix.lower() in EXTS]
    if not files:
        return None
    kept = [p for p in files if "keep" in p.name.lower()]
    return max(kept or files, key=lambda p: p.stat().st_mtime)


def main() -> int:
    OUT.mkdir(parents=True, exist_ok=True)
    done = 0
    for cue, name in CUES.items():
        src = pick(RAW / cue)
        if src is None:
            print(f"-   {cue}: no take yet (music_raw/{cue}/)")
            continue
        dst = OUT / name
        cmd = ["ffmpeg", "-v", "error", "-y", "-i", str(src), "-af", "loudnorm=I=-16:TP=-1.5:LRA=11",
               "-ar", "48000", "-ac", "2", "-c:a", "pcm_s16le", str(dst)]
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode != 0:
            print(f"ERR {cue}: {r.stderr.strip()[:200]}")
            continue
        print(f"ok  {cue}: {src.name} -> music/{name}")
        done += 1
    print(f"{done} track(s) written to {OUT}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
