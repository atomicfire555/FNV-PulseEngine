# Pulse Engine - Blood Overhaul, New Vegas port. GPL-3.0-or-later, see LICENSE.
"""The four burst sounds, synthesised (no samples), each at five loudness levels.

Pulse Engine plays one sound each time a burst of a kind starts. New Vegas' play-by-path call takes
no volume, so the INI volume picks one of the five levels (pe_sounds.h):
  Sound\\PulseEngine\\<Event>_<20|40|60|80|100>.wav

  ShotBouncerSpawn    bouncers from a bullet hit: a short wet slap
  MeleeBouncerSpawn   bouncers from a melee blow: a heavier squelch
  DeathStreamSpawn    a killed actor starts to bleed out: a slow, oozing gurgle
  StumpStreamSpawn    a cut limb starts to spurt: a pressured hiss into a gurgle
"""
import os

import numpy as np

import sound_synth as S


def shot_bouncers(rng):
    return S.splat(rng, True)


def melee_bouncers(rng):
    dur = 0.32
    x = S.squelch(dur, 1500, 380, rng, 4.0, 5) * S.env(dur, 0.002, 0.09)
    slap = S.splat(rng, True)
    x[: len(slap)] += 0.6 * slap[: len(x)]
    x += 0.5 * S.sine_sweep(dur, 160, 70, 5) * S.env(dur, 0.001, 0.05)
    return S.fit(x, 0.8)


def death_stream(rng):
    dur = 1.3
    t = S._t(dur)
    x = S.squelch(dur, 700, 260, rng, 6.0, 14) * (S.env(dur, 0.05, 0.6) * (0.75 + 0.25 * np.sin(2 * np.pi * 2.1 * t)))
    x = S.lowpass(x, 2200)
    return S.fit(x, 0.7)


def stump_stream(rng):
    dur = 1.1
    n = rng.standard_normal(len(S._t(dur)))
    hiss = S.highpass(n, 1800) * S.env(dur, 0.005, 0.18)
    gurgle = S.squelch(dur, 900, 300, rng, 5.0, 10) * S.env(dur, 0.08, 0.45)
    return S.fit(0.35 * hiss + gurgle, 0.75)


EVENTS = (('ShotBouncerSpawn', shot_bouncers), ('MeleeBouncerSpawn', melee_bouncers),
          ('DeathStreamSpawn', death_stream), ('StumpStreamSpawn', stump_stream))


def build(out):
    folder = os.path.join(out, 'sound', 'PulseEngine')
    for i, (name, make) in enumerate(EVENTS):
        x = make(np.random.default_rng(100 + i))
        for level in (20, 40, 60, 80, 100):
            S.write_wav(os.path.join(folder, '%s_%d.wav' % (name, level)), x * (level / 100.0))
    print('sounds: %d events x 5 levels' % len(EVENTS))
