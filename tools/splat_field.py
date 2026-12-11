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

"""Blood splatters drawn as a liquid, not as circles.

Blood is laid down as a field: heavy blobs and tapered streak strokes each add thickness, and
where they overlap they merge the way liquid does. The edge is cut where the field crosses a
threshold that is shaken by several octaves of noise, so outlines come out torn and jagged
instead of round. The same field gives the thickness: dark and heavy in the middle, thinner and
lighter toward the edges.

A splatter has a direction, the way the blood was flying: a heavy core, streaks and tendrils
thrown out mostly that way, drops pulled into teardrops pointing away from the core, and a fine
mist of specks.
"""

import math
import random

THRESHOLD = 0.32       # field value where blood begins
JAG = 0.34             # how hard the noise shakes the edge
SOFT = 0.045           # how wide the edge's antialiasing is, in field units


class Noise:
    """Smooth value noise with a few octaves, cheap enough for every pixel."""

    def __init__(self, seed):
        rng = random.Random(seed)
        self.size = 64
        self.grid = [rng.random() for _ in range(self.size * self.size)]

    def sample(self, x, y):
        n = self.size
        ix, iy = math.floor(x), math.floor(y)
        fx, fy = x - ix, y - iy
        fx, fy = fx * fx * (3 - 2 * fx), fy * fy * (3 - 2 * fy)
        ix, iy = ix % n, iy % n
        jx, jy = (ix + 1) % n, (iy + 1) % n
        g = self.grid
        top = g[iy * n + ix] * (1 - fx) + g[iy * n + jx] * fx
        bottom = g[jy * n + ix] * (1 - fx) + g[jy * n + jx] * fx
        return top * (1 - fy) + bottom * fy

    def fbm(self, u, v):
        total = 0.0
        amplitude = 0.5
        frequency = 9.0
        for _ in range(4):
            total += self.sample(u * frequency, v * frequency) * amplitude
            amplitude *= 0.5
            frequency *= 2.1
        return total / 0.9375  # back to roughly 0..1


class Field:
    def __init__(self, size):
        self.size = size
        self.data = [0.0] * (size * size)

    def _box(self, x0, y0, x1, y1, reach):
        n = self.size
        return (max(0, int((min(x0, x1) - reach) * n)), min(n, int((max(x0, x1) + reach) * n) + 2),
                max(0, int((min(y0, y1) - reach) * n)), min(n, int((max(y0, y1) + reach) * n) + 2))

    def ball(self, cx, cy, radius, strength=1.0):
        n = self.size
        lo_x, hi_x, lo_y, hi_y = self._box(cx, cy, cx, cy, radius)
        r2 = radius * radius
        for row in range(lo_y, hi_y):
            dy = (row + 0.5) / n - cy
            for column in range(lo_x, hi_x):
                dx = (column + 0.5) / n - cx
                d2 = dx * dx + dy * dy
                if d2 < r2:
                    k = 1.0 - d2 / r2
                    self.data[row * n + column] += k * k * strength

    def stroke(self, x0, y0, x1, y1, r0, r1, strength=1.0):
        """A tapered streak from (x0, y0), r0 wide, to (x1, y1), r1 wide."""
        n = self.size
        lo_x, hi_x, lo_y, hi_y = self._box(x0, y0, x1, y1, max(r0, r1))
        ax, ay = x1 - x0, y1 - y0
        length2 = ax * ax + ay * ay or 1e-9
        for row in range(lo_y, hi_y):
            py = (row + 0.5) / n - y0
            for column in range(lo_x, hi_x):
                px = (column + 0.5) / n - x0
                t = max(0.0, min(1.0, (px * ax + py * ay) / length2))
                dx, dy = px - ax * t, py - ay * t
                radius = r0 + (r1 - r0) * t
                d2 = dx * dx + dy * dy
                if d2 < radius * radius:
                    k = 1.0 - d2 / (radius * radius)
                    self.data[row * n + column] += k * k * strength


class Splatter:
    """The pieces of one splatter, in 0..1 texture coordinates around (cx, cy)."""

    def __init__(self, seed, cx, cy, scale=1.0, direction=None, heavy=False):
        rng = random.Random(seed)
        mass = 1.25 if heavy else 1.0  # a heavy splat: more, bigger lumps and more fingers
        self.rng_seed = seed
        theta = direction if direction is not None else rng.uniform(0.0, 6.283)
        self.theta = theta
        s = scale
        # A lumpy core: many overlapping masses, stretched along the direction of travel.
        self.core = []
        for _ in range(rng.randint(12, 18) if heavy else rng.randint(6, 11)):
            offset = rng.gauss(0.02, 0.06) * s
            side = rng.gauss(0.0, 0.04) * s
            self.core.append((cx + math.cos(theta) * offset - math.sin(theta) * side,
                              cy + math.sin(theta) * offset + math.cos(theta) * side,
                              rng.uniform(0.045, 0.095) * s * mass))
        # Fingers thrown out of the core, short and thick, bending as they go, mostly forward.
        self.tendrils = []
        for _ in range(rng.randint(11, 17) if heavy else rng.randint(7, 13)):
            angle = theta + rng.gauss(0.0, 0.8) if rng.random() < 0.8 else rng.uniform(0.0, 6.283)
            along = math.cos(angle - theta)
            length = rng.uniform(0.04, 0.12) * (1.0 + 0.7 * max(0.0, along)) * s
            x, y = cx + math.cos(angle) * 0.04 * s, cy + math.sin(angle) * 0.04 * s
            width = rng.uniform(0.022, 0.04) * s
            pieces = rng.randint(2, 3)
            for piece in range(pieces):
                angle += rng.gauss(0.0, 0.35)
                step = length / pieces
                nx, ny = x + math.cos(angle) * step, y + math.sin(angle) * step
                end_width = width * rng.uniform(0.45, 0.7)
                self.tendrils.append((x, y, nx, ny, width, end_width, None))
                x, y, width = nx, ny, end_width
            if rng.random() < 0.6:
                gap = rng.uniform(0.008, 0.03) * s
                self.tendrils.append((x, y, x, y, 0.0, 0.0, (x + math.cos(angle) * gap, y + math.sin(angle) * gap, rng.uniform(0.007, 0.016) * s)))
        self.drops = []
        for _ in range(rng.randint(45, 80) if heavy else rng.randint(25, 55)):
            angle = theta + rng.gauss(0.0, 1.0)
            distance = rng.uniform(0.12, 0.42) * s
            x, y = cx + math.cos(angle) * distance, cy + math.sin(angle) * distance
            radius = rng.uniform(0.004, 0.015) * s
            tail = radius * rng.uniform(1.5, 4.0) if rng.random() < 0.6 else 0.0
            self.drops.append((x, y, radius, angle, tail))
        self.mist = [(cx + math.cos(a) * d, cy + math.sin(a) * d, rng.uniform(0.0018, 0.0045) * s)
                     for a, d in ((theta + rng.gauss(0.0, 1.3), rng.uniform(0.05, 0.47) * s) for _ in range(rng.randint(60, 120)))]

    def lay(self, field, swell=1.0):
        for x, y, radius in self.core:
            field.ball(x, y, radius * swell, 1.3)
        for sx, sy, ex, ey, r0, r1, tip in self.tendrils:
            ex2 = sx + (ex - sx) * (0.8 + 0.2 * swell)
            ey2 = sy + (ey - sy) * (0.8 + 0.2 * swell)
            if r0 > 0.0:
                field.stroke(sx, sy, ex2, ey2, r0, r1, 1.2)
            if tip:
                field.ball(tip[0], tip[1], tip[2], 1.4)
        for x, y, radius, angle, tail in self.drops:
            field.ball(x, y, radius, 1.5)
            if tail:
                # The tail points back toward where the blood came from.
                field.stroke(x, y, x - math.cos(angle) * tail, y - math.sin(angle) * tail, radius * 0.7, radius * 0.15, 1.2)
        for x, y, radius in self.mist:
            field.ball(x, y, radius, 1.6)


def cut(field, noise, margin=0.0):
    """Coverage and thickness, 0..1, from a field: a jagged edge and thicker toward the middle."""
    n = field.size
    alpha = [0.0] * (n * n)
    thick = [0.0] * (n * n)
    for row in range(n):
        v = (row + 0.5) / n
        if v < margin or v > 1.0 - margin:
            continue
        for column in range(n):
            value = field.data[row * n + column]
            if value <= 0.0:
                continue
            u = (column + 0.5) / n
            if u < margin or u > 1.0 - margin:
                continue
            # The noise moves the edge in and out a long way, tearing it, and nicks it finely.
            coarse = noise.fbm(u, v)
            fine = noise.sample(u * 61.0 + 17.0, v * 61.0 + 5.0)
            shaken = value * (0.55 + 0.9 * coarse) + (fine - 0.5) * JAG
            a = max(0.0, min(1.0, (shaken - THRESHOLD) / SOFT + 0.5))
            if a > 0.0:
                alpha[row * n + column] = a
                thick[row * n + column] = max(0.0, min(1.0, (value - THRESHOLD) / 1.4))
    return alpha, thick
