"""
Original score for the HALCYON rollout cutscene, generated entirely in code (numpy only): no samples, no third-party material, no licence needed.
  python make_halcyon_music.py [out.wav]          -> 48 kHz stereo 16-bit, 25.0 s (raw level; loudness-normalise with ffmpeg afterwards)

Structure (seconds on the clip's clock; hits are locked to the cuts of build_halcyon_rollout.py):
  0.0   dark hangar: low drone + slow sub pulse (heartbeat)           doors begin to slide at 0.3
  2.0   CUT to the nose: pad swells, arpeggio creeps in at 4.0, filter opens as the sun comes in
  7.0   CUT to the engine: rising riser, snare roll accelerating, arpeggio in 16ths
  10.85 engine kick: impact boom + crash
  12.1  CUT to the wheels: drums, bass, heroic lead (A minor: Am - F - C - G)
  16.2 / 18.4 / 19.8  cut hits (along the fuselage / crew / jet rolls away): crash + chord change, driving finish
  23.2 -> 25.0  fade-out
"""
import sys, wave
import numpy as np

SR = 48000
DUR = 25.0
N = int(SR * DUR)
rng = np.random.default_rng(11)
L = np.zeros(N, np.float32); R = np.zeros(N, np.float32)
WL = np.zeros(N, np.float32); WR = np.zeros(N, np.float32)             # reverb send

def mtof(m): return 440.0 * 2.0 ** ((m - 69) / 12.0)

def put(sig, t0, gain=1.0, pan=0.0, send=0.0):
    i0 = int(t0 * SR)
    if i0 >= N: return
    n = min(len(sig), N - i0)
    if n <= 0: return
    gl = gain * np.cos((pan + 1) * np.pi / 4); gr = gain * np.sin((pan + 1) * np.pi / 4)
    L[i0:i0 + n] += sig[:n] * gl; R[i0:i0 + n] += sig[:n] * gr
    if send:
        WL[i0:i0 + n] += sig[:n] * gl * send; WR[i0:i0 + n] += sig[:n] * gr * send

def lp(x, fc, order=4):
    X = np.fft.rfft(x); f = np.fft.rfftfreq(len(x), 1.0 / SR)
    return np.fft.irfft(X / (1.0 + (f / fc) ** order), len(x)).astype(np.float32)

def hp(x, fc, order=4):
    X = np.fft.rfft(x); f = np.fft.rfftfreq(len(x), 1.0 / SR); r = (f / fc) ** order
    return np.fft.irfft(X * r / (1.0 + r), len(x)).astype(np.float32)

def env(n, a, d, s, r):
    t = np.arange(n) / SR; e = np.ones(n, np.float32)
    e = np.where(t < a, t / max(a, 1e-4), np.where(t < a + d, 1 - (1 - s) * (t - a) / max(d, 1e-4), s)).astype(np.float32)
    rr = int(r * SR)
    if rr > 0 and rr < n: e[-rr:] *= np.linspace(1, 0, rr, dtype=np.float32)
    return e

def saw(f, n, detune=0.0, ph=0.0):
    t = np.arange(n) / SR
    return (2.0 * ((t * f * 2 ** (detune / 1200.0) + ph) % 1.0) - 1.0).astype(np.float32)

def square(f, n, pw=0.5):
    t = np.arange(n) / SR
    return np.where((t * f) % 1.0 < pw, 1.0, -1.0).astype(np.float32)

def sine(f, n): return np.sin(2 * np.pi * f * np.arange(n) / SR).astype(np.float32)

def noise(n): return rng.standard_normal(n).astype(np.float32) * 0.5

# ---- instruments
def pad(freqs, dur, cutoff=1400.0, a=1.2, r=1.5):
    n = int(SR * (dur + r)); s = np.zeros(n, np.float32)
    for f in freqs:
        for dt, ph in ((-9, 0.1), (0, 0.5), (8, 0.9)): s += saw(f, n, dt, ph) * 0.33
    s = lp(s / max(1, len(freqs)), cutoff) * env(n, a, 0.5, 0.85, r)
    return s

def arp_note(m, dur, cutoff, gain=1.0):
    n = int(SR * dur); f = mtof(m)
    s = saw(f, n, -6) * 0.5 + saw(f, n, 7, 0.3) * 0.5 + square(f * 2, n) * 0.12
    return lp(s, cutoff) * env(n, 0.003, 0.09, 0.25, 0.03) * gain

def lead_note(m, dur, vib=1.0, cutoff=5200.0):
    n = int(SR * (dur + 0.25)); t = np.arange(n) / SR; f = mtof(m) * (1 + 0.0045 * vib * np.sin(2 * np.pi * 5.5 * t) * np.minimum(1, t / 0.4))
    ph = np.cumsum(f) / SR
    s = (2 * ((ph) % 1) - 1) * 0.5 + (2 * ((ph * 1.004) % 1) - 1) * 0.5 + (2 * ((ph * 0.5) % 1) - 1) * 0.35
    s = np.tanh(2.2 * s) * 0.6
    return lp(s.astype(np.float32), cutoff) * env(n, 0.03, 0.15, 0.8, 0.25)

def sub(f, dur, gain=1.0):
    n = int(SR * dur); t = np.arange(n) / SR
    return (np.sin(2 * np.pi * f * t) + 0.25 * np.sin(4 * np.pi * f * t)) * env(n, 0.005, 0.1, 0.8, 0.08) * gain

def bass_note(m, dur, gain=1.0):
    n = int(SR * dur); f = mtof(m)
    s = lp(saw(f, n) * 0.7 + square(f, n) * 0.3, 420) + sine(f, n) * 0.8
    return s.astype(np.float32) * env(n, 0.004, 0.08, 0.7, 0.05) * gain

def kick(gain=1.0):
    n = int(SR * 0.32); t = np.arange(n) / SR
    f = 42 + 110 * np.exp(-t * 28); ph = 2 * np.pi * np.cumsum(f) / SR
    return (np.sin(ph) * np.exp(-t * 9) + 0.2 * hp(noise(n), 2500) * np.exp(-t * 90)) * gain

def snare(gain=1.0):
    n = int(SR * 0.3); t = np.arange(n) / SR
    return (hp(noise(n), 1400) * np.exp(-t * 18) * 0.9 + np.sin(2 * np.pi * 190 * t) * np.exp(-t * 28) * 0.6) * gain

def hat(gain=1.0, open_=False):
    n = int(SR * (0.35 if open_ else 0.06)); t = np.arange(n) / SR
    return hp(noise(n), 7000) * np.exp(-t * (9 if open_ else 70)) * gain

def tom(f0, gain=1.0):
    n = int(SR * 0.4); t = np.arange(n) / SR
    f = f0 * (1 + 0.8 * np.exp(-t * 18)); ph = 2 * np.pi * np.cumsum(f) / SR
    return np.sin(ph) * np.exp(-t * 7) * gain

def crash(dur=3.0, gain=1.0):
    n = int(SR * dur); t = np.arange(n) / SR
    return hp(noise(n), 3500) * np.exp(-t * 1.6) * np.minimum(1, t / 0.01) * gain

def boom(gain=1.0):
    n = int(SR * 2.6); t = np.arange(n) / SR
    f = 28 + 70 * np.exp(-t * 4.5); ph = 2 * np.pi * np.cumsum(f) / SR
    return (np.sin(ph) * np.exp(-t * 1.3) * 1.0 + lp(noise(n), 400) * np.exp(-t * 3) * 0.8) * gain

def riser(t0, t1, gain=1.0):
    n = int(SR * (t1 - t0)); t = np.arange(n) / SR; u = t / (t1 - t0)
    x = noise(n); out = np.zeros(n, np.float32)
    blocks = 24                                                          # cutoff sweeps up in blocks (cheap time-varying filter)
    for b in range(blocks):
        i0, i1 = b * n // blocks, (b + 1) * n // blocks
        fc = 300 * (14000 / 300) ** ((b + 0.5) / blocks)
        out[i0:i1] = lp(x[i0:i1], fc, 2)
    tone = saw(mtof(45) * (1 + 3 * u ** 2), n) * 0.25
    return (out * 1.5 + lp(tone, 2500)) * (u ** 2.2) * gain

# ---- arrangement
CHORDS = [(0.0, "Am"), (10.85, "F"), (12.1, "Am"), (14.1, "F"), (16.2, "C"), (18.4, "G"), (19.8, "Am"), (21.9, "F"), (23.5, "C"), (DUR, None)]
TONES = {"Am": [57, 60, 64, 69], "F": [53, 57, 60, 65], "C": [48, 52, 55, 60], "G": [55, 59, 62, 67]}      # A3 C4 E4 A4 ...
ROOT = {"Am": 33, "F": 29, "C": 36, "G": 31}                                                                # A1 F1 C2 G1
BEAT = 0.5

def chord_at(t):
    for (a, c), (b, _) in zip(CHORDS[:-1], CHORDS[1:]):
        if a <= t < b: return c, a, b
    return "C", 23.5, DUR

# pad + sub drone, chord by chord
for (a, c), (b, _) in zip(CHORDS[:-1], CHORDS[1:]):
    tones = TONES[c]
    lvl = 0.10 if a < 2.0 else (0.16 if a < 12.1 else 0.22)
    put(pad([mtof(m - 12) for m in tones[:3]] + [mtof(tones[3])], b - a, 700 if a < 2 else (1500 if a < 12.1 else 2600)), a, lvl, 0, 0.5)
put(sub(mtof(33), 10.8, 0.55) * np.linspace(0.3, 1.0, int(SR * 10.8)).astype(np.float32), 0.0, 0.5)                   # the hangar's low drone

# heartbeat pulse 0.3 .. 12.1, growing
t = 0.3
while t < 12.1:
    u = t / 12.1
    put(kick(1.0) * (0.12 + 0.35 * u ** 1.5) if False else sub(46, 0.28, 1.0) * (0.25 + 0.7 * u), t, 0.45, 0, 0.1)
    if t > 7.0: put(sub(46, 0.2, 1.0), t + BEAT / 2, 0.35, 0, 0.1)
    t += BEAT

# arpeggio: creeps in at 4.0 (8ths, dark), 16ths from 7.0, filter opens
t = 4.0
while t < DUR - 1.2:
    c, ca, cb = chord_at(t); tones = TONES[c] + [m + 12 for m in TONES[c]]
    step = 0.25 if t < 7.0 else 0.125
    k = int(round((t - 4.0) / step))
    m = tones[[0, 1, 2, 3, 4, 3, 2, 1][k % 8]]
    cutoff = 700 + 5200 * min(1.0, max(0.0, (t - 4.0) / 8.0))
    g = (0.10 + 0.12 * min(1, (t - 4.0) / 8.0)) * (1.0 if t < 12.1 else 0.85) * (1.0 if t < 23.0 else max(0.0, (DUR - t) / 2.0))
    put(arp_note(m + 12, step * 1.5, cutoff), t, g, -0.4 if k % 2 else 0.4, 0.35)
    t += step

# riser + snare roll into the engine kick, impact, crash
put(riser(7.0, 10.85), 7.0, 0.55, 0, 0.3)
t = 8.4; gap = 0.25
while t < 10.85:
    u = (t - 8.4) / 2.45
    put(snare(1.0), t, 0.10 + 0.42 * u, 0.0, 0.25)
    gap = 0.25 - 0.19 * u ** 1.2; t += gap
for k, tt in enumerate((10.40, 10.52, 10.64, 10.76)): put(tom([180, 150, 120, 95][k], 1.0), tt, 0.4, -0.5 + 0.3 * k, 0.2)
put(boom(1.0), 10.85, 0.9, 0, 0.35); put(crash(3.2), 10.85, 0.45, 0, 0.5); put(kick(1.0), 10.85, 0.9)
put(crash(2.0), 12.1, 0.38, 0, 0.5)

# drive: from the wheel shot (12.1) to the end
def drums(t0, t1, density=1.0):
    t = t0
    while t < t1 - 1e-6:
        beat = int(round((t - t0) / BEAT))
        put(kick(1.0), t, 0.80)
        if beat % 2 == 1: put(snare(1.0), t, 0.55, 0.0, 0.3)
        put(hat(1.0), t + BEAT / 2, 0.20, 0.3)
        if density > 0.5: put(hat(1.0), t, 0.12, -0.3); put(kick(1.0), t + BEAT * 0.75, 0.35) if beat % 4 == 3 else None
        t += BEAT
drums(12.1, 23.2)
for tt, g in ((16.2, 0.30), (18.4, 0.34), (19.8, 0.50)): put(crash(2.2), tt, g, 0.1, 0.5); put(tom(95, 1.0), tt, 0.5, 0, 0.2)
put(boom(1.0), 19.8, 0.45, 0, 0.3)

# bass: driving 8ths from 12.1
t = 12.1
while t < 23.4:
    c, a, b = chord_at(t)
    put(bass_note(ROOT[c] + (12 if int(round((t - 12.1) / 0.25)) % 4 == 3 else 0), 0.24), t, 0.55 * (1.0 if t < 22.5 else max(0.0, (23.4 - t))), -0.05)
    t += BEAT / 2
# mid-range power chord stabs on every chord change (guitar-ish: distorted saws)
for (a, c) in CHORDS[2:-1]:
    tones = TONES[c]; n = int(SR * min(1.8, 2.0)); s = np.zeros(n, np.float32)
    for m in (tones[0], tones[1] + 0, tones[3]):
        for dt in (-7, 6): s += saw(mtof(m), n, dt, 0.2)
    s = lp(np.tanh(1.8 * s / 6.0) * 0.8, 3200) * env(n, 0.005, 0.25, 0.4, 0.4)
    put(s, a, 0.30, 0.0, 0.3)

# heroic lead: phrases scaled to each chord segment from the wheel shot on
PHR = {"Am": [(0.0, 0.42, 76), (0.45, 0.15, 74), (0.62, 0.38, 72)], "F": [(0.0, 0.4, 77), (0.42, 0.15, 76), (0.6, 0.4, 72)],
       "C": [(0.0, 0.3, 79), (0.32, 0.18, 76), (0.52, 0.48, 84)], "G": [(0.0, 0.4, 83), (0.42, 0.2, 81), (0.64, 0.36, 79)]}
for (a, c), (b, _) in zip(CHORDS[2:-1], CHORDS[3:]):
    if a >= 23.0: break
    for (fs, fd, m) in PHR.get(c, []):
        d = fd * (b - a); ph_ = lead_note(m + (12 if a >= 19.8 and c == "Am" else 0), d, 1.0 if d > 0.5 else 0.3)
        put(ph_, a + fs * (b - a), 0.26 * (1.0 if a < 21.9 else 0.8), 0.15, 0.45)

# glue: stereo reverb on the send bus (synthetic exponential-decay noise, decorrelated L/R)
def ir(seed, sec=2.4):
    r = np.random.default_rng(seed); n = int(SR * sec); t = np.arange(n) / SR
    x = r.standard_normal(n) * np.exp(-t * 2.4); x = hp(x.astype(np.float32), 180, 2); return lp(x, 6500, 2)
def conv(x, h):
    n = len(x) + len(h) - 1; m = 1 << (n - 1).bit_length()
    return np.fft.irfft(np.fft.rfft(x, m) * np.fft.rfft(h, m), m)[:len(x)].astype(np.float32)
L += conv(WL, ir(1)) * 0.06; R += conv(WR, ir(2)) * 0.06

# master: gentle compression via tanh, high-pass rumble guard, fade-out
mx = np.maximum(np.abs(L).max(), np.abs(R).max()); L /= mx; R /= mx
L = np.tanh(1.5 * L) / np.tanh(1.5); R = np.tanh(1.5 * R) / np.tanh(1.5)
fade = np.ones(N, np.float32); f0 = int(23.2 * SR); fade[f0:] = np.cos(np.linspace(0, np.pi / 2, N - f0)) ** 2
fade[:int(0.05 * SR)] *= np.linspace(0, 1, int(0.05 * SR))
L *= fade * 0.9; R *= fade * 0.9
out = sys.argv[1] if len(sys.argv) > 1 else "halcyon_rollout_music_raw.wav"
pcm = (np.clip(np.stack([L, R], 1), -1, 1) * 32767).astype("<i2")
with wave.open(out, "wb") as w:
    w.setnchannels(2); w.setsampwidth(2); w.setframerate(SR); w.writeframes(pcm.tobytes())
print("wrote", out, "%.1f s" % (N / SR), "peak %.2f" % max(abs(pcm).max() / 32767, 0))
