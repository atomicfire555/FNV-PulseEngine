"""Sound synthesis helpers from the Dynamic Bloodpool Framework New Vegas port (tools/make_sounds.py, GPL-3.0)."""
import math
import os
import struct

import numpy as np

SR = 44100


def _t(dur):
    return np.arange(int(SR * dur)) / SR


def env(dur, attack, decay):
    t = _t(dur)
    a = np.clip(t / max(attack, 1e-4), 0, 1)
    return a * np.exp(-np.maximum(t - attack, 0) / max(decay, 1e-4))


def biquad_bp(x, f, q):
    """Band-pass with per-sample centre frequency f (array or scalar)."""
    f = np.broadcast_to(np.asarray(f, dtype=np.float64), x.shape)
    y = np.zeros_like(x)
    x1 = x2 = y1 = y2 = 0.0
    for i in range(len(x)):
        w = 2 * math.pi * min(f[i], SR * 0.45) / SR
        alpha = math.sin(w) / (2 * q)
        cw = math.cos(w)
        a0 = 1 + alpha
        b0, b2 = alpha / a0, -alpha / a0
        a1, a2 = -2 * cw / a0, (1 - alpha) / a0
        yi = b0 * x[i] + b2 * x2 - a1 * y1 - a2 * y2
        x2, x1 = x1, x[i]
        y2, y1 = y1, yi
        y[i] = yi
    return y


def lowpass(x, fc):
    a = math.exp(-2 * math.pi * fc / SR)
    y = np.zeros_like(x)
    acc = 0.0
    for i in range(len(x)):
        acc = (1 - a) * x[i] + a * acc
        y[i] = acc
    return y


def highpass(x, fc):
    return x - lowpass(x, fc)


def sine_sweep(dur, f0, f1, curve=3.0):
    t = _t(dur)
    f = f1 + (f0 - f1) * np.exp(-t * curve / dur)
    return np.sin(2 * math.pi * np.cumsum(f) / SR)


def reverb(x, wet=0.25, size=1.0):
    out = np.zeros(len(x) + int(SR * 0.8 * size))
    out[:len(x)] = x
    dry = out.copy()
    acc = np.zeros_like(out)
    for d, g in ((1557, 0.78), (1617, 0.77), (1491, 0.79), (1422, 0.76)):
        d = int(d * size)
        buf = np.zeros_like(out)
        for i in range(len(out)):
            buf[i] = dry[i] + (g * buf[i - d] if i >= d else 0.0)
        acc += buf
    acc /= 4
    for d, g in ((225, 0.5), (556, 0.5)):
        y = np.zeros_like(acc)
        for i in range(len(acc)):
            xd = acc[i - d] if i >= d else 0.0
            yd = y[i - d] if i >= d else 0.0
            y[i] = -g * acc[i] + xd + g * yd
        acc = y
    return dry * (1 - wet) + lowpass(acc, 3500) * wet


def fit(x, peak):
    m = np.max(np.abs(x))
    if m > 0:
        x = x / m * peak
    fade = min(len(x), int(SR * 0.004))
    x[-fade:] *= np.linspace(1, 0, fade)
    return x


def write_wav(path, x):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    data = np.clip(x * 32767, -32768, 32767).astype('<i2').tobytes()
    with open(path, 'wb') as f:
        f.write(b'RIFF' + struct.pack('<I', 36 + len(data)) + b'WAVE')
        f.write(b'fmt ' + struct.pack('<IHHIIHH', 16, 1, 1, SR, SR * 2, 2, 16))
        f.write(b'data' + struct.pack('<I', len(data)) + data)


def squelch(dur, f0, f1, rng, q=4.0, bubbles=6):
    """Wet flesh: noise through a resonant band-pass sweeping down, with bubbly amplitude modulation."""
    t = _t(dur)
    n = rng.standard_normal(len(t))
    f = f1 + (f0 - f1) * np.exp(-t * 4 / dur)
    y = biquad_bp(n, f, q)
    am = np.ones_like(t)
    for _ in range(bubbles):
        c = rng.uniform(0.0, dur * 0.8)
        w = rng.uniform(0.006, 0.02)
        am += rng.uniform(0.5, 1.6) * np.exp(-((t - c) / w) ** 2)
    return y * am


def splat(rng, big):
    dur = 0.2 if big else 0.09
    t = _t(dur)
    n = rng.standard_normal(len(t))
    tick = highpass(n, 2500) * env(dur, 0.0005, 0.004)
    wet = biquad_bp(n, rng.uniform(2200, 4200) if not big else rng.uniform(900, 1600), 2.0) * env(dur, 0.001, 0.02 if not big else 0.05)
    pat = sine_sweep(dur, 320 if not big else 180, 120, 6) * env(dur, 0.001, 0.012 if not big else 0.03)
    x = 0.5 * tick + wet + 0.6 * pat
    if big:
        x += 0.7 * squelch(dur, 1300, 450, rng, 5, 3) * env(dur, 0.002, 0.05)
    return fit(x, 0.45 if not big else 0.6)


