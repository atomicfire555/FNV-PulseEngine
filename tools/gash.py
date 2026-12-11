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

"""Frames of a melee laceration: a torn cut that bleeds, soaks the skin around it and runs.

A gash is one long slash across the middle of the texture, sometimes with a shorter one beside it,
drawn as a ragged stroke with a dark, deep middle. Over the animation fresh blood wells along the
cut and soaks outward, mostly below it, then runs creep down from its lower edge and merge with the
blood they leave. Body decals draw each pixel fully or not at all, so coverage is cut hard at the
edge. The plugin turns the texture so its bottom faces down, then tilts the cut a little.
"""

import math
import random

import splat_field

SIZE = 384
FRAMES = 24
CUT = (0.07, 0.004, 0.008)       # the open, dark inside of the cut
FRESH = (0.62, 0.06, 0.06)       # newly welled blood
SOAKED = (0.34, 0.022, 0.027)    # blood that has sat a while
RUN = (0.55, 0.05, 0.05)
SOAK_START = 0.12                 # the soak begins welling here...
SOAK_END = 0.6                    # ...and reaches full size here
RUNS_FROM = 0.3                   # runs start after this point


class Gash:
    def __init__(self, seed):
        rng = random.Random(seed)
        self.slashes = []
        for index in range(rng.choice((1, 1, 2))):
            length = rng.uniform(0.42, 0.62) * (1.0 if index == 0 else 0.55)
            y = 0.42 + (0.0 if index == 0 else rng.choice((-1, 1)) * rng.uniform(0.05, 0.08))
            x0 = 0.5 - length / 2 + rng.uniform(-0.04, 0.04)
            points = []
            for step in range(9):
                t = step / 8
                points.append((x0 + length * t, y + rng.gauss(0.0, 0.006) + 0.02 * math.sin(t * 3.0 + rng.uniform(0, 6))))
            self.slashes.append((points, rng.uniform(0.024, 0.034) * (1.0 if index == 0 else 0.7)))
        self.runs = []
        for points, width in self.slashes:
            for _ in range(rng.randint(2, 5)):
                x, y = points[rng.randint(2, 6)]
                self.runs.append((x + rng.uniform(-0.02, 0.02), y + width, rng.uniform(0.008, 0.016),
                                  rng.uniform(0.15, 0.4), rng.uniform(RUNS_FROM, 0.7), rng.uniform(0.0, 50.0)))
        self.noise = splat_field.Noise(seed + 2000)

    def slash(self, field, scale_width, strength):
        for points, width in self.slashes:
            for index in range(len(points) - 1):
                t0 = index / (len(points) - 1)
                t1 = (index + 1) / (len(points) - 1)
                w0 = width * scale_width * math.sin(math.pi * max(0.05, t0)) ** 0.6
                w1 = width * scale_width * math.sin(math.pi * min(0.95, t1)) ** 0.6
                field.stroke(points[index][0], points[index][1], points[index + 1][0], points[index + 1][1], w0, w1, strength)

    def frame(self, progress):
        # The cut itself.
        cut = splat_field.Field(SIZE)
        self.slash(cut, 1.0, 1.6)
        cut_alpha, _ = splat_field.cut(cut, self.noise, 0.02)
        # Blood welling along it and soaking out, more below than above.
        soak = splat_field.Field(SIZE)
        welling = max(0.0, min(1.0, (progress - SOAK_START) / (SOAK_END - SOAK_START)))
        self.slash(soak, 1.4 + 2.6 * welling ** 0.7, 1.3)
        for points, width in self.slashes:
            for x, y in points[1:-1]:
                soak.ball(x, y + width * (0.6 + 1.6 * welling), width * (0.8 + 2.2 * welling), 1.0 * welling)
        for x, y, width, length, delay, phase in self.runs:
            local = (progress - delay) / max(0.001, 1.0 - delay)
            if local <= 0.0:
                continue
            reach = length * (1.0 - (1.0 - min(1.0, local)) ** 1.7)
            pieces = max(1, int(reach / 0.04) + 1)
            px, py, w = x, y, width
            for piece in range(pieces):
                depth = reach * (piece + 1) / pieces
                nx = x + 0.005 * math.sin(depth * 45.0 + phase)
                nw = width * (1.0 - 0.3 * depth / max(length, 0.001))
                soak.stroke(px, py, nx, y + depth, w, nw, 1.5)
                px, py, w = nx, y + depth, nw
            soak.ball(px, py, width * 0.9, 1.6)
        soak_alpha, soak_thick = splat_field.cut(soak, self.noise, 0.02)
        rows = []
        for row in range(SIZE):
            line = []
            for column in range(SIZE):
                at = row * SIZE + column
                if cut_alpha[at] > 0.5:
                    line.append(CUT + (1.0,))
                elif soak_alpha[at] > 0.5:
                    k = min(1.0, soak_thick[at] * 1.4)
                    colour = tuple(a + (b - a) * k * (0.4 + 0.6 * welling) for a, b in zip(FRESH, SOAKED))
                    line.append(colour + (1.0,))
                else:
                    line.append((0.0, 0.0, 0.0, 0.0))
            rows.append(line)
        return rows


def frames(seed=91):
    gash = Gash(seed)
    return [gash.frame(index / (FRAMES - 1)) for index in range(FRAMES)]


def to_bgra(rows):
    pixels = bytearray()
    for line in rows:
        for red, green, blue, alpha in line:
            pixels += bytes((round(blue * 255), round(green * 255), round(red * 255), round(alpha * 255)))
    return bytes(pixels)
