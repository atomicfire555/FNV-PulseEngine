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

"""Frames for the live wound decals: a soak and a dripper.

Every wound decal is DECAL_UNITS across. A soaker bleeds outward like ink dropped on paper and
stays small, SOAK_UNITS across when done. A dripper, used for the shot that kills, soaks a little
and then sends a run of blood down the body. The plugin turns the dripper's frames so the run
points down, so here it always runs toward the bottom of the texture.

Every pixel of the soak gets an arrival time: when the spreading blood reaches it. Blood reaches
nearby pixels first and soaks along uneven fibres, so the front grows fast and then slows, with a
ragged edge and a few fingers running ahead.
"""

import math

import meat_wound

SIZE = 384
FRAMES = 32
DECAL_UNITS = 14.0     # must match the slot records in make_esp.py
SOAK_UNITS = 3.6       # across, once a soak has finished spreading (in game, times WOUND_SCALE)
HOLE_UNITS = 0.95      # across, the dark bullet hole
RUN_UNITS = 6.2        # how far a dripper's run reaches below the hole
RUN_WIDTH_UNITS = 0.6
DRIP_SOAK = 1.25       # a dripper's soak, as a share of a soaker's

STAIN_RADIUS = SOAK_UNITS / DECAL_UNITS / 2.0   # of the texture
HOLE_RADIUS = HOLE_UNITS / DECAL_UNITS / 2.0
START = 0.5            # how far the soak has already reached in the first frame
NOISE_SCALE = 0.46 / STAIN_RADIUS  # keeps the soak's texture the same at any size

SOAKED = (0.36, 0.025, 0.03)  # long-soaked blood near the hole
FRESH = (0.66, 0.07, 0.07)    # thin, newly arrived blood
FRONT = (0.46, 0.035, 0.04)   # the darker line along the moving edge
HOLE = (0.1, 0.006, 0.01)

# Matched to vanilla's body hit (Decals\BloodDecalHit01, which uses its colour as its gloss map and
# has no normal map), measured inside the blood: specular 0.72 and smoothness 0.17, a broad soft
# sheen rather than tight highlights. Only a trace of ripples, for a little depth.
WET_SPECULAR = 0.72
WET_SMOOTHNESS = 0.17
WET_RELIEF = 0.25


def arrival_map(seed, radius):
    """For each pixel, how far through the spread the blood reaches it. Above 1: never."""
    coarse = meat_wound.value_noise(seed)
    fine = meat_wound.value_noise(seed + 1)
    fingers = meat_wound.value_noise(seed + 2)
    arrival = []
    limit = radius * 1.6
    for row in range(SIZE):
        line = []
        for column in range(SIZE):
            x = (column + 0.5) / SIZE - 0.5
            y = (row + 0.5) / SIZE - 0.5
            distance = math.hypot(x, y)
            if distance > limit:
                line.append(9.0)
                continue
            angle = math.atan2(y, x)
            nx, ny = x * NOISE_SCALE, y * NOISE_SCALE
            reach = 0.8 + 0.4 * fingers(math.cos(angle) * 1.6 + 2.0, math.sin(angle) * 1.6 + 2.0)
            reach *= 0.88 + 0.24 * coarse(nx * 6.0 + 3.0, ny * 6.0 + 3.0) + 0.04 * (fine(nx * 24.0, ny * 24.0) - 0.5)
            # Noise can stray outside its range far from the middle; keep the reach sensible.
            reach = min(1.3, max(0.6, reach))
            line.append(distance / radius / reach)
        arrival.append(line)
    return arrival


def front_at(progress):
    """How far the blood has reached at a point in the animation: fast at first, then slower."""
    return START + (1.0 - START) * (1.0 - (1.0 - progress) ** 2.2)


def mix(a, b, amount):
    return tuple(p + (q - p) * amount for p, q in zip(a, b))


def soak_colour(reached, front):
    soak = 1.0 - reached / max(front, 0.001)
    colour = mix(FRESH, SOAKED, min(1.0, soak * 1.6) ** 0.8)
    edge = math.exp(-((front - reached) / 0.035) ** 2)
    return mix(colour, FRONT, edge * 0.7)


class Run:
    """One trickle of blood: where it is at each depth below the hole, and how wide."""

    def __init__(self, seed, start, length, width, lean):
        self.wobble = meat_wound.value_noise(seed)
        self.start = start
        self.length = length
        self.width = width
        self.lean = lean

    def centre(self, depth):
        return self.lean * depth + (self.wobble(depth * 14.0, 1.5) - 0.5) * 0.02

    def covers(self, x, depth, reach):
        """Whether the pixel at (x, depth) is in the run when its tip has reached a_reach."""
        if depth < 0.0 or depth > reach + self.width * 1.4:
            return False
        if depth <= reach:
            taper = 1.0 - 0.45 * depth / max(self.length, 0.001)
            if abs(x - self.centre(depth)) < self.width * taper:
                return True
        # The bead gathering at the run's tip.
        return math.hypot(x - self.centre(reach), depth - reach) < self.width * 1.35


def frame_pixels(arrival, progress, runs=()):
    """One frame as rows of (red, green, blue, alpha) in 0..1."""
    front = front_at(progress)
    rows = []
    for row in range(SIZE):
        line = []
        for column in range(SIZE):
            x = (column + 0.5) / SIZE - 0.5
            y = (row + 0.5) / SIZE - 0.5
            if math.hypot(x, y) < HOLE_RADIUS:
                line.append(HOLE + (1.0,))
                continue
            reached = arrival[row][column]
            if reached <= front:
                line.append(soak_colour(reached, front) + (1.0,))
                continue
            pixel = (0.0, 0.0, 0.0, 0.0)
            for run in runs:
                local = (progress - run.start) / (1.0 - run.start)
                if local <= 0.0:
                    continue
                reach = run.length * (1.0 - (1.0 - local) ** 1.6)
                if run.covers(x, y, reach):
                    # Darker where it has run longest, fresh and bright at the moving tip.
                    age = 1.0 - min(1.0, max(0.0, y) / max(reach, 0.001))
                    pixel = mix(FRESH, SOAKED, age * 0.7) + (1.0,)
                    break
            line.append(pixel)
        rows.append(line)
    return rows


def soak_frames(seed=31):
    arrival = arrival_map(seed, STAIN_RADIUS)
    return [frame_pixels(arrival, index / (FRAMES - 1)) for index in range(FRAMES)]


def drip_frames(seed=41):
    """A smaller soak with a main run and a thinner one that starts later."""
    arrival = arrival_map(seed, STAIN_RADIUS * DRIP_SOAK)
    length = RUN_UNITS / DECAL_UNITS
    width = RUN_WIDTH_UNITS / DECAL_UNITS / 2.0
    runs = (
        Run(seed + 10, 0.05, length, width, 0.04),
        Run(seed + 11, 0.35, length * 0.55, width * 0.6, -0.12),
    )
    return [frame_pixels(arrival, index / (FRAMES - 1), runs) for index in range(FRAMES)]


def wet_maps(seed=31):
    """A normal map and a gloss map for the wet blood, as BGRA bytes: soft ripples everywhere,
    so highlights wander over the blood the way they do on something slimy."""
    ripples = meat_wound.value_noise(seed + 5)
    heights = [[ripples((column / SIZE) * 30.0, (row / SIZE) * 30.0) for column in range(SIZE)] for row in range(SIZE)]
    normal = bytearray()
    gloss = bytearray()
    for row in range(SIZE):
        for column in range(SIZE):
            left = heights[row][max(0, column - 1)]
            right = heights[row][min(SIZE - 1, column + 1)]
            up = heights[max(0, row - 1)][column]
            down = heights[min(SIZE - 1, row + 1)][column]
            nx, ny = (left - right) * WET_RELIEF, (up - down) * WET_RELIEF
            length = math.sqrt(nx * nx + ny * ny + 1.0)
            normal += bytes((round((1.0 / length + 1.0) * 127.5), round((ny / length + 1.0) * 127.5), round((nx / length + 1.0) * 127.5), 255))
            gloss += bytes((0, round(WET_SMOOTHNESS * 255), round(WET_SPECULAR * 255), 255))
    return bytes(normal), bytes(gloss)


def to_bgra(rows):
    pixels = bytearray()
    for line in rows:
        for red, green, blue, alpha in line:
            pixels += bytes((round(blue * 255), round(green * 255), round(red * 255), round(alpha * 255)))
    return bytes(pixels)
