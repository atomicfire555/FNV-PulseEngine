# Pulse Engine - Blood Overhaul
# Copyright (C) 2026 Ethnet
#
# This program is free software: you can redistribute it and/or modify it under the terms of the
# GNU General Public License as published by the Free Software Foundation, either version 3 of the
# License, or (at your option) any later version.
#
# This program is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without
# even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU
# General Public License for more details.
#
# You should have received a copy of the GNU General Public License along with this program.
# If not, see <https://www.gnu.org/licenses/>.

"""Frames of blood thrown onto a wall that swells and starts to run, and the still floor splats.

Both are drawn with splat_field: blood as a liquid field cut along a torn, noisy edge, with a heavy
core, short bending fingers, teardrop spatter and a fine mist.

Each wall frame holds four different splatters, one per quarter of the texture. The game picks one
quarter for each decal, and the plugin shuffles and mirrors the quarters per slot, so walls get
many looks. Over the animation the core swells, then runs creep down from the bottom of the core
and some drops, each at its own pace, and merge with the blood they leave. The plugin turns wall
decals so the texture's bottom faces down.
"""

import math
import random

import splat_field

SIZE = 384             # the whole frame; each quarter is half this across
QUARTER = SIZE // 2
FRAMES = 20
MARGIN = 0.04          # kept empty at a quarter's edge, so neighbours never bleed in
SWELL_END = 0.35       # the core reaches full size by this point of the animation
SWELL_START = 0.7      # and starts at this share of it

THIN = (0.34, 0.02, 0.025)     # thin blood at the edges, matching the bouncer drops' red
THICK = (0.17, 0.006, 0.01)    # heavy blood in the middle


class WallSplatter:
    def __init__(self, seed):
        rng = random.Random(seed)
        # Thrown mostly sideways at the wall; runs come down from it.
        direction = rng.choice((0.0, math.pi)) + rng.gauss(0.0, 0.6) - 0.3
        self.splatter = splat_field.Splatter(seed, 0.5, 0.36, scale=0.8, direction=direction)
        self.noise = splat_field.Noise(seed + 1000)
        self.runs = []
        sources = rng.sample(self.splatter.core, k=min(len(self.splatter.core), rng.randint(2, 4)))
        sources += [(x, y, r) for x, y, r, _, _ in rng.sample(self.splatter.drops, k=3) if r > 0.008]
        for x, y, radius in sources:
            self.runs.append((
                x + rng.uniform(-0.4, 0.4) * radius,
                y + radius * 0.6,
                max(0.007, rng.uniform(0.3, 0.5) * radius),
                rng.uniform(0.18, 0.5),
                rng.uniform(SWELL_END * 0.8, 0.65),
                rng.uniform(-0.04, 0.04),
                rng.uniform(0.0, 50.0),
            ))

    def frame(self, progress):
        field = splat_field.Field(QUARTER)
        swell = SWELL_START + (1.0 - SWELL_START) * min(1.0, progress / SWELL_END) ** 0.7
        self.splatter.lay(field, swell)
        for x, y, width, length, delay, lean, phase in self.runs:
            local = (progress - delay) / max(0.001, 1.0 - delay)
            if local <= 0.0:
                continue
            reach = length * (1.0 - (1.0 - min(1.0, local)) ** 1.7)
            # A run in a few pieces, wobbling a little, narrowing, with a bead at its tip.
            pieces = max(1, int(reach / 0.05) + 1)
            px, py, w = x, y, width
            for piece in range(pieces):
                depth = reach * (piece + 1) / pieces
                nx = x + lean * depth + 0.006 * math.sin(depth * 40.0 + phase)
                ny = y + depth
                nw = width * (1.0 - 0.35 * depth / max(length, 0.001))
                field.stroke(px, py, nx, ny, w, nw, 1.4)
                px, py, w = nx, ny, nw
            field.ball(px, py, width * 0.85, 1.6)
        return splat_field.cut(field, self.noise, MARGIN)


def frames(seed=73):
    splatters = [WallSplatter(seed + index * 7) for index in range(4)]
    result = []
    for index in range(FRAMES):
        progress = index / (FRAMES - 1)
        quarters = [splatter.frame(progress) for splatter in splatters]
        rows = []
        for row in range(SIZE):
            line = []
            for column in range(SIZE):
                alpha, thick = quarters[(row // QUARTER) * 2 + column // QUARTER]
                at = (row % QUARTER) * QUARTER + column % QUARTER
                k = thick[at]
                colour = tuple(a + (b - a) * min(1.0, k * 1.6) for a, b in zip(THIN, THICK))
                line.append(colour + (alpha[at] * (0.85 + 0.15 * min(1.0, k * 3.0)),))
            rows.append(line)
        result.append(rows)
    return result


def floor_rows(seed, size, heavy=False):
    """A still splat for a flyer landing on a floor, centred. Rows of (coverage, thickness), as
    the plain blood decals are drawn from."""
    rng = random.Random(seed)
    field = splat_field.Field(size)
    splatter = splat_field.Splatter(seed, 0.5, 0.5, scale=rng.uniform(0.8, 0.9) if heavy else rng.uniform(0.9, 1.1), heavy=heavy)
    splatter.lay(field)
    alpha, thick = splat_field.cut(field, splat_field.Noise(seed + 1000), 0.02)
    return [[(alpha[row * size + column], 0.15 + 0.85 * thick[row * size + column]) for column in range(size)] for row in range(size)]


def to_bgra(rows):
    pixels = bytearray()
    for line in rows:
        for red, green, blue, alpha in line:
            pixels += bytes((round(blue * 255), round(green * 255), round(red * 255), round(alpha * 255)))
    return bytes(pixels)
