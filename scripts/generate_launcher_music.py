#!/usr/bin/env python3
"""generate_launcher_music.py — Cleanroom Baroque/Gothic launcher theme generator.

Synthesizes an original Castlevania-inspired Gothic Baroque soundtrack
("Eclipse of the Crimson Spire" in D Harmonic Minor, 114 BPM, 32 bars) using
physical-modeled harpsichord plucks, cathedral pipe organ ranks, bowed dark
strings with vibrato, spectral choir formants, tubular cathedral bells,
timpani, and stereo hall reverb.

Outputs a seamless-loop stereo Ogg Vorbis track at `assets/music/launcher_theme.ogg`
tagged with LOOPSTART and LOOPLENGTH Vorbis comments.
"""

from __future__ import annotations

import math
import pathlib
import subprocess
import tempfile
import wave
import numpy as np
from scipy.signal import butter, filtfilt, lfilter

SR = 44100
BPM = 114.0
BEAT = 60.0 / BPM
BAR = 4.0 * BEAT


def midi_to_hz(midi: float) -> float:
    return 440.0 * (2.0 ** ((midi - 69.0) / 12.0))


def lowpass(sig: np.ndarray, cutoff: float, order: int = 2) -> np.ndarray:
    nyq = 0.5 * SR
    b, a = butter(order, min(cutoff / nyq, 0.98), btype="low")
    return lfilter(b, a, sig)


def bandpass(sig: np.ndarray, lo: float, hi: float, order: int = 2) -> np.ndarray:
    nyq = 0.5 * SR
    b, a = butter(order, [max(lo / nyq, 0.001), min(hi / nyq, 0.98)], btype="band")
    return lfilter(b, a, sig)


def synth_harpsichord(midi: float, dur: float, vel: float = 0.7) -> np.ndarray:
    """Bright metallic Baroque harpsichord pluck with rich upper partials."""
    n = max(1, int((dur + 0.12) * SR))
    t = np.arange(n, dtype=np.float64) / SR
    f = midi_to_hz(midi)
    sig = np.zeros(n, dtype=np.float64)
    # Plucked string harmonic spectrum (strong 2nd/3rd/4th/6th + crisp shimmer)
    harmonics = [
        (1, 1.00, 2.2),
        (2, 0.88, 3.0),
        (3, 0.62, 4.1),
        (4, 0.45, 5.2),
        (5, 0.28, 6.5),
        (6, 0.24, 7.6),
        (7, 0.14, 9.0),
        (8, 0.12, 10.5),
        (9, 0.07, 12.0),
        (11, 0.04, 15.0),
    ]
    for h, amp, dec in harmonics:
        if f * h >= 0.45 * SR:
            break
        # Slight inharmonicity characteristic of thin harpsichord wire
        fh = f * h * (1.0 + 0.00018 * h * h)
        sig += amp * np.sin(2.0 * np.pi * fh * t) * np.exp(-dec * t)

    # Crisp plectrum pluck transient (2ms filtered noise)
    rng = np.random.default_rng(int(midi * 1000 + dur * 100) & 0xFFFFFFFF)
    burst_n = min(n, int(0.006 * SR))
    burst = rng.standard_normal(burst_n) * np.exp(-np.linspace(0, 6, burst_n))
    sig[:burst_n] += 0.22 * bandpass(burst, 1800.0, 6500.0)

    # Sharp attack + natural damper release
    attack_n = min(n, max(1, int(0.0025 * SR)))
    env = np.ones(n, dtype=np.float64)
    env[:attack_n] = np.linspace(0.0, 1.0, attack_n)
    rel_start = min(n, int(dur * SR))
    if rel_start < n:
        env[rel_start:] = np.exp(-np.linspace(0.0, 9.0, n - rel_start))
    return (sig * env * vel * 0.26).astype(np.float64)


def synth_organ(midi: float, dur: float, vel: float = 0.65,
                pedals: bool = False) -> np.ndarray:
    """Cathedral pipe organ with 16'/8'/4'/2-2/3' ranks and soft chiff."""
    n = max(1, int((dur + 0.18) * SR))
    t = np.arange(n, dtype=np.float64) / SR
    f = midi_to_hz(midi)
    if pedals:
        ranks = [(0.5, 0.85), (1.0, 1.0), (2.0, 0.48), (3.0, 0.18), (4.0, 0.10)]
    else:
        ranks = [(1.0, 1.0), (2.0, 0.65), (3.0, 0.28), (4.0, 0.22), (6.0, 0.10), (8.0, 0.06)]
    sig = np.zeros(n, dtype=np.float64)
    for ratio, amp in ranks:
        fr = f * ratio
        if fr >= 0.45 * SR:
            continue
        # Subtle pipe wind drift
        phase = 2.0 * np.pi * fr * t + 0.004 * np.sin(2.0 * np.pi * 4.7 * t + ratio)
        sig += amp * (np.sin(phase) + 0.16 * np.sin(2.0 * phase))

    # Gentle attack & release envelope
    att = min(n, int(0.045 * SR))
    rel = min(n, int(0.16 * SR))
    env = np.ones(n, dtype=np.float64)
    env[:att] = 0.5 * (1.0 - np.cos(np.linspace(0.0, np.pi, att)))
    rel_start = max(att, min(n - 1, int(dur * SR)))
    tail = n - rel_start
    if tail > 0:
        env[rel_start:] = np.exp(-np.linspace(0.0, 6.5, tail))
    return lowpass(sig * env * vel * 0.20, 4200.0 if not pedals else 900.0)


def synth_strings(midi: float, dur: float, vel: float = 0.72,
                  solo: bool = False) -> np.ndarray:
    """Expressive dark romantic bowed string voice with delayed vibrato."""
    n = max(1, int((dur + 0.25) * SR))
    t = np.arange(n, dtype=np.float64) / SR
    f = midi_to_hz(midi)

    # Delayed expressive vibrato (5.6 Hz, ramps in over 0.22s)
    vib_depth = (0.0065 if solo else 0.0045) * np.clip((t - 0.08) / 0.24, 0.0, 1.0)
    vib = np.sin(2.0 * np.pi * 5.6 * t) * vib_depth

    detunes = [-0.0038, -0.0012, 0.0013, 0.0039] if not solo else [-0.0018, 0.0, 0.0019]
    sig = np.zeros(n, dtype=np.float64)
    for idx, d in enumerate(detunes):
        fi = f * (1.0 + d)
        inst_phase = 2.0 * np.pi * np.cumsum(fi * (1.0 + vib)) / SR + idx * 1.1
        # Band-limited warm sawtooth sum (first 11 harmonics)
        voice = np.zeros(n, dtype=np.float64)
        for h in range(1, 12):
            if fi * h >= 0.45 * SR:
                break
            w = (1.0 / (h ** 1.08)) * (1.0 if h % 2 == 1 else 0.85)
            voice += w * np.sin(h * inst_phase)
        sig += voice / len(detunes)

    # Violin/cello wooden body warmth filter
    sig = lowpass(sig, 3400.0 if solo else 2400.0, order=2)

    att = min(n, int((0.065 if solo else 0.14) * SR))
    env = np.ones(n, dtype=np.float64)
    env[:att] = 0.5 * (1.0 - np.cos(np.linspace(0.0, np.pi, att)))
    rel_start = max(att, min(n - 1, int(dur * SR)))
    tail = n - rel_start
    if tail > 0:
        env[rel_start:] = np.exp(-np.linspace(0.0, 5.5, tail))
    return sig * env * vel * (0.28 if solo else 0.20)


def synth_choir(midi: float, dur: float, vel: float = 0.40) -> np.ndarray:
    """Ethereal Gothic cathedral choir 'ooh/aah' pad using dual-formant filtering."""
    n = max(1, int((dur + 0.45) * SR))
    t = np.arange(n, dtype=np.float64) / SR
    f = midi_to_hz(midi)
    raw = np.zeros(n, dtype=np.float64)
    for idx, d in enumerate([-0.0045, 0.0, 0.0048]):
        fi = f * (1.0 + d)
        vib = 0.003 * np.sin(2.0 * np.pi * (4.8 + idx * 0.25) * t + idx)
        ph = 2.0 * np.pi * np.cumsum(fi * (1.0 + vib)) / SR
        for h in range(1, 10):
            if fi * h >= 0.45 * SR:
                break
            raw += (1.0 / h) * np.sin(h * ph)
    raw /= 3.0
    # Cathedral vowel formants ("ooh/ah": ~420 Hz and ~950 Hz)
    f1 = bandpass(raw, 280.0, 560.0, order=2) * 1.1
    f2 = bandpass(raw, 780.0, 1280.0, order=2) * 0.65
    sig = f1 + f2
    att = min(n, int(0.35 * SR))
    env = np.ones(n, dtype=np.float64)
    env[:att] = 0.5 * (1.0 - np.cos(np.linspace(0.0, np.pi, att)))
    rel_start = max(att, min(n - 1, int(dur * SR)))
    if rel_start < n:
        env[rel_start:] = np.exp(-np.linspace(0.0, 4.5, n - rel_start))
    return sig * env * vel * 0.34


def synth_bell(midi: float, vel: float = 0.45) -> np.ndarray:
    """Resonant Gothic cathedral tubular bell toll."""
    dur = 3.2
    n = int(dur * SR)
    t = np.arange(n, dtype=np.float64) / SR
    f = midi_to_hz(midi)
    partials = [
        (0.50, 0.42, 0.7),
        (1.00, 1.00, 1.0),
        (1.19, 0.48, 1.4),
        (2.00, 0.55, 1.9),
        (2.76, 0.30, 2.8),
        (3.00, 0.24, 3.2),
        (4.07, 0.14, 4.5),
    ]
    sig = np.zeros(n, dtype=np.float64)
    for ratio, amp, dec in partials:
        if f * ratio >= 0.45 * SR:
            continue
        sig += amp * np.sin(2.0 * np.pi * f * ratio * t) * np.exp(-dec * t)
    att = int(0.004 * SR)
    sig[:att] *= np.linspace(0.0, 1.0, att)
    return sig * vel * 0.18


def synth_timpani(midi: float, vel: float = 0.55) -> np.ndarray:
    """Deep orchestral kettle drum hit with realistic membrane pitch drop."""
    dur = 0.85
    n = int(dur * SR)
    t = np.arange(n, dtype=np.float64) / SR
    f0 = midi_to_hz(midi)
    freq = f0 * (1.0 + 0.18 * np.exp(-28.0 * t))
    ph = 2.0 * np.pi * np.cumsum(freq) / SR
    sig = (np.sin(ph) * np.exp(-4.2 * t)
           + 0.42 * np.sin(1.50 * ph) * np.exp(-7.5 * t)
           + 0.20 * np.sin(1.98 * ph) * np.exp(-11.0 * t))
    att = int(0.005 * SR)
    sig[:att] *= np.linspace(0.0, 1.0, att)
    return lowpass(sig, 520.0) * vel * 0.42


def add_stereo(buf_l: np.ndarray, buf_r: np.ndarray, sig: np.ndarray,
               start_sec: float, pan: float = 0.0) -> None:
    """Mix mono signal into stereo buffers with constant-power panning [-1..1]."""
    idx = int(round(start_sec * SR))
    if idx >= len(buf_l):
        return
    if idx < 0:
        sig = sig[-idx:]
        idx = 0
    end = min(len(buf_l), idx + len(sig))
    take = end - idx
    if take <= 0:
        return
    ang = (pan + 1.0) * (math.pi * 0.25)
    buf_l[idx:end] += sig[:take] * math.cos(ang)
    buf_r[idx:end] += sig[:take] * math.sin(ang)


def apply_cathedral_reverb(left: np.ndarray, right: np.ndarray,
                           wet: float = 0.28) -> tuple[np.ndarray, np.ndarray]:
    """Lush stereo Schroeder/Moorer cathedral hall reverb."""
    def comb_bank(x: np.ndarray, delays_ms: list[float], decays: list[float]) -> np.ndarray:
        out = np.zeros_like(x)
        for d_ms, g in zip(delays_ms, decays):
            d = int(d_ms * SR / 1000.0)
            b = np.zeros(d + 1, dtype=np.float64)
            b[d] = 1.0
            a = np.zeros(d + 1, dtype=np.float64)
            a[0] = 1.0
            a[d] = -g
            out += lfilter(b, a, x)
        return out / len(delays_ms)

    def allpass(x: np.ndarray, d_ms: float, g: float = 0.5) -> np.ndarray:
        d = int(d_ms * SR / 1000.0)
        b = np.zeros(d + 1, dtype=np.float64)
        b[0] = -g
        b[d] = 1.0
        a = np.zeros(d + 1, dtype=np.float64)
        a[0] = 1.0
        a[d] = -g
        return lfilter(b, a, x)

    mono_in = 0.5 * (left + right)
    rev_l = comb_bank(0.65 * left + 0.35 * mono_in, [31.3, 41.9, 53.7, 67.1], [0.78, 0.75, 0.72, 0.68])
    rev_r = comb_bank(0.65 * right + 0.35 * mono_in, [33.1, 44.3, 56.9, 71.3], [0.78, 0.75, 0.72, 0.68])
    rev_l = allpass(allpass(rev_l, 5.1, 0.52), 11.7, 0.45)
    rev_r = allpass(allpass(rev_r, 5.9, 0.52), 12.9, 0.45)
    rev_l = lowpass(rev_l, 3200.0, order=2)
    rev_r = lowpass(rev_r, 3200.0, order=2)
    return left * (1.0 - 0.15 * wet) + rev_l * wet, right * (1.0 - 0.15 * wet) + rev_r * wet


def compose_launcher_theme() -> tuple[np.ndarray, np.ndarray, int, int]:
    """Compose 32-bar Gothic Baroque theme in D Harmonic Minor (4-bar intro + 28-bar loop)."""
    total_bars = 32
    loop_start_bar = 4
    loop_bars = total_bars - loop_start_bar  # 28 bars seamless loop
    # Render 2 extra bars of tail for reverb wrap-around into loop_start_bar
    render_sec = (total_bars + 2) * BAR
    n_total = int(round(render_sec * SR))
    buf_l = np.zeros(n_total, dtype=np.float64)
    buf_r = np.zeros(n_total, dtype=np.float64)

    # Chord dictionary (MIDI): (bass, organ_voicing, harpsichord_arp_8ths)
    CHORDS = {
        "Dm":   (38, [50, 53, 57, 62], [50, 57, 62, 65, 69, 65, 62, 57]),
        "C":    (36, [48, 52, 55, 60], [48, 55, 60, 64, 67, 64, 60, 55]),
        "Bb":   (34, [46, 50, 53, 58], [46, 53, 58, 62, 65, 62, 58, 53]),
        "Gm":   (43, [55, 58, 62, 67], [55, 58, 62, 67, 70, 67, 62, 58]),
        "A7":   (45, [45, 52, 55, 61], [45, 52, 57, 61, 64, 61, 57, 52]),
        "F":    (41, [53, 57, 60, 65], [53, 57, 60, 65, 69, 65, 60, 57]),
        "Eb":   (39, [51, 55, 58, 63], [51, 55, 58, 63, 67, 63, 58, 55]),
        "Edim": (40, [52, 55, 58, 64], [52, 55, 58, 61, 64, 61, 58, 55]),
        "DmA":  (45, [45, 50, 53, 57], [45, 50, 57, 62, 65, 62, 57, 50]),
    }

    progression = [
        # Bars 0..3: Solo Harpsichord + distant bell Intro
        "Dm", "Bb", "Gm", "A7",
        # Bars 4..11: Section A — Haunting Gothic Violin + Organ
        "Dm", "C", "Bb", "A7",
        "Dm", "Gm", "Edim", "A7",
        # Bars 12..19: Section B — Dramatic Baroque Surge + Choir + Timpani
        "Gm", "Dm", "Eb", "A7",
        "Bb", "F", "Gm", "A7",
        # Bars 20..27: Section A' — Soaring Climactic Reprise (octave lead + full reeds)
        "Dm", "C", "Bb", "A7",
        "Gm", "DmA", "Edim", "A7",
        # Bars 28..31: Atmospheric Gothic Cadence -> seamless turnaround into Bar 4
        "Bb", "Gm", "A7", "Dm",
    ]
    assert len(progression) == total_bars

    # 1. Driving Baroque Harpsichord accompaniment across all 32 bars
    for bar_i, cname in enumerate(progression):
        bass, voicing, arp = CHORDS[cname]
        t0 = bar_i * BAR
        is_intense = (12 <= bar_i <= 27)
        if is_intense:
            # 16th-note Baroque harpsichord figuration
            pattern = arp + arp[::-1]
            step = BEAT * 0.25
            for k, note in enumerate(pattern):
                vel = 0.66 if (k % 4 == 0) else (0.52 if k % 2 == 0 else 0.42)
                pan = -0.28 + 0.56 * ((note - 45) / 28.0)
                pan = max(-0.45, min(0.45, pan))
                add_stereo(buf_l, buf_r, synth_harpsichord(note, step * 1.6, vel),
                           t0 + k * step, pan)
        else:
            # Elegant 8th-note Gothic arpeggio
            step = BEAT * 0.5
            for k, note in enumerate(arp):
                vel = 0.68 if (k % 4 == 0) else 0.50
                pan = -0.25 + 0.50 * ((note - 45) / 28.0)
                pan = max(-0.4, min(0.4, pan))
                add_stereo(buf_l, buf_r, synth_harpsichord(note, step * 1.9, vel),
                           t0 + k * step, pan)

        # Harpsichord bass anchor on beats 1 and 3
        add_stereo(buf_l, buf_r, synth_harpsichord(bass + 12, BEAT * 1.8, 0.58), t0, -0.22)
        add_stereo(buf_l, buf_r, synth_harpsichord(bass + 12, BEAT * 1.6, 0.48), t0 + 2 * BEAT, -0.18)

        # 2. Cathedral Pipe Organ chords & deep bass pedal (enters bar 2 softly, full at bar 4)
        if bar_i >= 2:
            org_vel = 0.34 if bar_i < 4 else (0.58 if is_intense else 0.46)
            add_stereo(buf_l, buf_r, synth_organ(bass, BAR * 0.98, org_vel * 0.95, pedals=True), t0, 0.0)
            for idx, v_note in enumerate(voicing):
                v_pan = -0.35 + 0.70 * (idx / max(1, len(voicing) - 1))
                add_stereo(buf_l, buf_r, synth_organ(v_note, BAR * 0.97, org_vel * 0.52), t0, v_pan)

        # 3. Ethereal Cathedral Choir swells in B-section, Climax & Cadence
        if bar_i >= 12:
            c_vel = 0.44 if bar_i < 28 else 0.32
            for idx, v_note in enumerate(voicing[1:]):
                c_pan = -0.42 if idx == 0 else (0.42 if idx == 2 else 0.0)
                add_stereo(buf_l, buf_r, synth_choir(v_note + 12, BAR * 0.95, c_vel), t0, c_pan)

        # 4. Orchestral Timpani pulse in B-section & Climax
        if 12 <= bar_i <= 27:
            add_stereo(buf_l, buf_r, synth_timpani(bass, 0.52), t0, -0.15)
            add_stereo(buf_l, buf_r, synth_timpani(bass, 0.34), t0 + 2.5 * BEAT, 0.15)
            if bar_i in (15, 19, 23, 27):
                add_stereo(buf_l, buf_r, synth_timpani(bass, 0.40), t0 + 3.0 * BEAT, -0.10)
                add_stereo(buf_l, buf_r, synth_timpani(bass, 0.46), t0 + 3.5 * BEAT, 0.10)

    # 5. Cathedral Tubular Bell tolls on key dramatic downbeats
    bell_events = [
        (0, 62, 0.48),   # D4 intro toll
        (4, 62, 0.52),   # Section A entrance
        (12, 67, 0.50),  # Section B Gm toll
        (20, 74, 0.54),  # Climax D5 toll
        (28, 70, 0.42),  # Cadence Bb4
        (31, 62, 0.45),  # Final Dm resolution
    ]
    for b_bar, b_midi, b_vel in bell_events:
        add_stereo(buf_l, buf_r, synth_bell(b_midi, b_vel), b_bar * BAR, 0.25 if b_bar % 8 == 0 else -0.25)

    # 6. Original Soaring D-Harmonic-Minor Gothic Violin Lead Melody
    # Tuple format: (start_beat_from_0, midi_note, duration_beats, velocity)
    melody = [
        # Section A (bars 4..11, beats 16..48)
        (16.0, 74, 1.5, 0.78), (17.5, 77, 0.5, 0.74), (18.0, 81, 1.5, 0.84), (19.5, 79, 0.5, 0.75),
        (20.0, 77, 1.0, 0.78), (21.0, 76, 1.0, 0.76), (22.0, 79, 1.5, 0.80), (23.5, 76, 0.5, 0.72),
        (24.0, 74, 1.5, 0.82), (25.5, 70, 0.5, 0.74), (26.0, 74, 1.0, 0.78), (27.0, 77, 1.0, 0.80),
        (28.0, 76, 2.0, 0.82), (30.0, 73, 1.5, 0.78), (31.5, 74, 0.5, 0.72),

        (32.0, 74, 1.5, 0.80), (33.5, 77, 0.5, 0.76), (34.0, 81, 1.0, 0.85), (35.0, 82, 1.0, 0.86),
        (36.0, 79, 1.5, 0.84), (37.5, 77, 0.5, 0.76), (38.0, 74, 1.5, 0.80), (39.5, 70, 0.5, 0.74),
        (40.0, 73, 1.0, 0.80), (41.0, 76, 1.0, 0.82), (42.0, 79, 1.0, 0.84), (43.0, 76, 1.0, 0.80),
        (44.0, 73, 2.5, 0.82), (46.5, 74, 0.5, 0.74), (47.0, 76, 1.0, 0.78),

        # Section B (bars 12..19, beats 48..80) — Dramatic Baroque ascent & harmonic minor tension
        (48.0, 79, 1.5, 0.86), (49.5, 82, 0.5, 0.84), (50.0, 86, 1.5, 0.90), (51.5, 82, 0.5, 0.82),
        (52.0, 81, 1.5, 0.86), (53.5, 77, 0.5, 0.78), (54.0, 74, 2.0, 0.80),
        (56.0, 75, 1.5, 0.84), (57.5, 79, 0.5, 0.82), (58.0, 82, 1.5, 0.86), (59.5, 79, 0.5, 0.80),
        (60.0, 81, 1.5, 0.88), (61.5, 79, 0.5, 0.82), (62.0, 76, 1.0, 0.82), (63.0, 73, 1.0, 0.80),

        (64.0, 74, 1.5, 0.86), (65.5, 77, 0.5, 0.82), (66.0, 82, 1.5, 0.88), (67.5, 81, 0.5, 0.84),
        (68.0, 81, 1.5, 0.86), (69.5, 77, 0.5, 0.80), (70.0, 72, 1.5, 0.78), (71.5, 77, 0.5, 0.80),
        (72.0, 79, 1.0, 0.84), (73.0, 82, 1.0, 0.88), (74.0, 81, 1.0, 0.86), (75.0, 79, 1.0, 0.84),
        (76.0, 81, 2.0, 0.90), (78.0, 85, 1.5, 0.88), (79.5, 86, 0.5, 0.86),

        # Section A' Climax (bars 20..27, beats 80..112) — Octave double lead
        (80.0, 86, 1.5, 0.90), (81.5, 89, 0.5, 0.88), (82.0, 93, 1.5, 0.92), (83.5, 91, 0.5, 0.86),
        (84.0, 89, 1.0, 0.88), (85.0, 88, 1.0, 0.86), (86.0, 91, 1.5, 0.90), (87.5, 88, 0.5, 0.84),
        (88.0, 86, 1.5, 0.90), (89.5, 82, 0.5, 0.84), (90.0, 86, 1.0, 0.88), (91.0, 89, 1.0, 0.90),
        (92.0, 88, 2.0, 0.90), (94.0, 85, 1.5, 0.86), (95.5, 86, 0.5, 0.84),

        (96.0, 82, 1.5, 0.88), (97.5, 79, 0.5, 0.82), (98.0, 86, 1.5, 0.90), (99.5, 82, 0.5, 0.84),
        (100.0, 81, 1.5, 0.88), (101.5, 77, 0.5, 0.82), (102.0, 86, 1.5, 0.88), (103.5, 81, 0.5, 0.82),
        (104.0, 82, 1.0, 0.86), (105.0, 81, 1.0, 0.86), (106.0, 79, 1.0, 0.84), (107.0, 76, 1.0, 0.82),
        (108.0, 73, 2.0, 0.86), (110.0, 76, 1.0, 0.82), (111.0, 79, 1.0, 0.82),

        # Atmospheric Gothic Cadence (bars 28..31, beats 112..128)
        (112.0, 77, 2.0, 0.78), (114.0, 74, 2.0, 0.74),
        (116.0, 79, 2.0, 0.76), (118.0, 76, 2.0, 0.72),
        (120.0, 73, 2.5, 0.74), (122.5, 74, 0.5, 0.68), (123.0, 76, 1.0, 0.70),
        (124.0, 74, 3.8, 0.76),
    ]

    for beat_pos, midi_n, dur_beats, vel in melody:
        t_sec = beat_pos * BEAT
        dur_sec = dur_beats * BEAT
        # Solo dark violin lead (slightly right of center)
        add_stereo(buf_l, buf_r, synth_strings(midi_n, dur_sec, vel, solo=True), t_sec, 0.14)
        # Warm octave-below cello/viola doubling during climax (bars 20..27)
        if beat_pos >= 80.0 and beat_pos < 112.0:
            add_stereo(buf_l, buf_r, synth_strings(midi_n - 12, dur_sec, vel * 0.68, solo=False),
                       t_sec, -0.22)
        elif beat_pos >= 48.0 and beat_pos < 80.0:
            # Subtle harmonic third/sixth string support in B-section
            add_stereo(buf_l, buf_r, synth_strings(midi_n - 12, dur_sec, vel * 0.42, solo=False),
                       t_sec, -0.20)

    # Apply stereo cathedral hall reverb
    wet_l, wet_r = apply_cathedral_reverb(buf_l, buf_r, wet=0.30)

    # Wrap reverb tail past bar 32 seamlessly onto LOOPSTART (bar 4) so the
    # 28-bar loop repeats with zero seam, zero click, and continuous ambience!
    loop_start_frame = int(round(loop_start_bar * BAR * SR))
    loop_end_frame = int(round(total_bars * BAR * SR))
    loop_len_frames = loop_end_frame - loop_start_frame

    tail_len = min(n_total - loop_end_frame, loop_len_frames)
    if tail_len > 0:
        fade_out = np.linspace(1.0, 0.0, tail_len)
        wet_l[loop_start_frame:loop_start_frame + tail_len] += wet_l[loop_end_frame:loop_end_frame + tail_len] * fade_out
        wet_r[loop_start_frame:loop_start_frame + tail_len] += wet_r[loop_end_frame:loop_end_frame + tail_len] * fade_out

    out_l = wet_l[:loop_end_frame]
    out_r = wet_r[:loop_end_frame]

    # Tiny 12ms fade-in at frame 0 (first launch)
    fi = min(len(out_l), int(0.012 * SR))
    ramp = np.linspace(0.0, 1.0, fi)
    out_l[:fi] *= ramp
    out_r[:fi] *= ramp

    # Gentle soft-clip mastering + normalize to -1.5 dBFS
    peak = max(float(np.max(np.abs(out_l))), float(np.max(np.abs(out_r))), 1e-6)
    gain = 0.84 / peak
    out_l = np.tanh(out_l * gain * 1.08) * 0.88
    out_r = np.tanh(out_r * gain * 1.08) * 0.88

    return out_l, out_r, loop_start_frame, loop_len_frames


def main() -> int:
    repo_root = pathlib.Path(__file__).resolve().parent.parent
    out_ogg = repo_root / "assets" / "music" / "launcher_theme.ogg"
    out_ogg.parent.mkdir(parents=True, exist_ok=True)

    print("Synthesizing 'Eclipse of the Crimson Spire' (D Harmonic Minor, 114 BPM, 32 bars)...")
    left, right, loop_start, loop_len = compose_launcher_theme()

    interleaved = np.empty(len(left) * 2, dtype=np.int16)
    interleaved[0::2] = np.clip(left * 32767.0, -32768.0, 32767.0).astype(np.int16)
    interleaved[1::2] = np.clip(right * 32767.0, -32768.0, 32767.0).astype(np.int16)

    with tempfile.TemporaryDirectory() as tmpdir:
        wav_path = pathlib.Path(tmpdir) / "launcher_theme.wav"
        with wave.open(str(wav_path), "wb") as wf:
            wf.setnchannels(2)
            wf.setsampwidth(2)
            wf.setframerate(SR)
            wf.writeframes(interleaved.tobytes())

        cmd = [
            "ffmpeg", "-y", "-hide_banner", "-loglevel", "error",
            "-i", str(wav_path),
            "-c:a", "libvorbis", "-q:a", "5",
            "-metadata", "TITLE=Eclipse of the Crimson Spire (AriaRecomp Launcher Theme)",
            "-metadata", "ARTIST=AriaRecomp Cleanroom Audio",
            "-metadata", f"LOOPSTART={loop_start}",
            "-metadata", f"LOOPLENGTH={loop_len}",
            str(out_ogg),
        ]
        subprocess.run(cmd, check=True)

    dur = len(left) / SR
    size_kb = out_ogg.stat().st_size / 1024.0
    print(f"Wrote {out_ogg} ({dur:.2f}s, {size_kb:.1f} KiB, LOOPSTART={loop_start}, LOOPLENGTH={loop_len})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
