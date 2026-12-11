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

"""Frames of a blood pool spreading out from under a corpse.

Every pixel gets an arrival time, as for the wound soak, but the shape is a puddle: a few broad
lobes where the floor lets the blood run further, a slightly wavy edge, and no fibres. The blood
is deepest and darkest where it has pooled longest, with a thin darker line at the edge, the way
a liquid's meniscus catches the light. Floor decals can blend, so the edge is soft.
"""

import math

import meat_wound

SIZE = 512
FRAMES = 24
RADIUS = 0.37        # of the texture, once the pool has finished spreading; lobes reach further
START = 0.08         # how far it has already spread in the first frame
EDGE_SOFTNESS = 0.025

# Floor decals come out lighter than their texture, so these sit around the bouncer drops'
# colour (58, 3, 5 of 255), which reads right on the floor.
DEEP = (0.13, 0.006, 0.01)     # thick, pooled blood in the middle
SHALLOW = (0.27, 0.014, 0.02)  # thin blood near the edge
RIM = (0.19, 0.009, 0.014)     # the line where the edge rises
OPACITY = 0.94

# Blood reflects little: a high specular mirrors a clear sky over the red and reads as oil.
# Matched to vanilla's ground blood (Decals\Blood_Splatter_Drip06_s/_n), measured inside the
# blood: specular 0.53 (0.24 to 0.75), smoothness 0.60 (0.32 to 0.80), and a flat surface.
# A flat sheet catches light as one wet sheen; ripples each catch their own and turn it white.
WET_SPECULAR = 0.53
WET_SMOOTHNESS = 0.60
WET_VARIATION = 0.25  # how far specular and smoothness wander across the blood, either way
# Ripples catch a nearby light each on its own; too deep, and together they whiten the blood.
WET_RELIEF = 0.06
# Wall drips: thin smears, nearly flat and duller still.
WALL_SPECULAR = 0.53
WALL_SMOOTHNESS = 0.60
WALL_RELIEF = 0.06


def arrival_map(seed):
    """Broad, smooth lobes from a few slow waves around the pool, plus a faint wobble."""
    import random
    rng = random.Random(seed)
    waves = [(count, rng.uniform(0.0, 6.283), weight) for count, weight in ((2, 0.07), (3, 0.1), (4, 0.06), (7, 0.03))]
    wobble = meat_wound.value_noise(seed + 1)
    arrival = []
    for row in range(SIZE):
        line = []
        for column in range(SIZE):
            x = (column + 0.5) / SIZE - 0.5
            y = (row + 0.5) / SIZE - 0.5
            distance = math.hypot(x, y)
            if distance > RADIUS * 1.45:
                line.append(9.0)
                continue
            angle = math.atan2(y, x)
            reach = 1.0 + sum(weight * math.sin(count * angle + phase) for count, phase, weight in waves)
            reach *= 0.97 + 0.06 * wobble(x * 3.0 + 2.0, y * 3.0 + 2.0)
            line.append(distance / RADIUS / reach)
        arrival.append(line)
    return arrival


def front_at(progress):
    """Fast at first while the body empties, then slowing as the pool thins out."""
    return START + (1.0 - START) * (1.0 - (1.0 - progress) ** 1.8)


def mix(a, b, amount):
    return tuple(p + (q - p) * amount for p, q in zip(a, b))


def frame_pixels(arrival, progress):
    front = front_at(progress)
    rows = []
    for row in range(SIZE):
        line = []
        for column in range(SIZE):
            reached = arrival[row][column]
            if reached >= front + EDGE_SOFTNESS:
                line.append((0.0, 0.0, 0.0, 0.0))
                continue
            depth = max(0.0, 1.0 - reached / max(front, 0.001))
            colour = mix(SHALLOW, DEEP, depth ** 0.55)
            rim = math.exp(-((front - reached) / 0.03) ** 2)
            colour = mix(colour, RIM, rim * 0.6)
            alpha = OPACITY * max(0.0, min(1.0, (front + EDGE_SOFTNESS - reached) / (2.0 * EDGE_SOFTNESS)))
            line.append(colour + (alpha,))
        rows.append(line)
    return rows


def frames(seed=57):
    arrival = arrival_map(seed)
    return [frame_pixels(arrival, index / (FRAMES - 1)) for index in range(FRAMES)]


def wet_maps(seed=57, relief=None, specular=None, smoothness=None):
    """A nearly flat normal map with faint ripples, and a glassy gloss map, as BGRA bytes."""
    relief = WET_RELIEF if relief is None else relief
    specular = WET_SPECULAR if specular is None else specular
    smoothness = WET_SMOOTHNESS if smoothness is None else smoothness
    patches = meat_wound.value_noise(seed + 11)
    sheen = [[patches((column / SIZE) * 6.0, (row / SIZE) * 6.0) for column in range(SIZE)] for row in range(SIZE)]
    ripples = meat_wound.value_noise(seed + 5)
    heights = [[ripples((column / SIZE) * 18.0, (row / SIZE) * 18.0) for column in range(SIZE)] for row in range(SIZE)]
    normal = bytearray()
    gloss = bytearray()
    for row in range(SIZE):
        for column in range(SIZE):
            left = heights[row][max(0, column - 1)]
            right = heights[row][min(SIZE - 1, column + 1)]
            up = heights[max(0, row - 1)][column]
            down = heights[min(SIZE - 1, row + 1)][column]
            nx, ny = (left - right) * relief, (up - down) * relief
            length = math.sqrt(nx * nx + ny * ny + 1.0)
            normal += bytes((round((1.0 / length + 1.0) * 127.5), round((ny / length + 1.0) * 127.5), round((nx / length + 1.0) * 127.5), 255))
            # As vanilla's: wetter and drier patches, specular and smoothness rising together.
            wander = (sheen[row][column] - 0.5) * 2.0 * WET_VARIATION
            gloss += bytes((0, round(min(1.0, max(0.0, smoothness + wander)) * 255), round(min(1.0, max(0.0, specular + wander)) * 255), 255))
    return bytes(normal), bytes(gloss)


def to_bgra(rows):
    pixels = bytearray()
    for line in rows:
        for red, green, blue, alpha in line:
            pixels += bytes((round(blue * 255), round(green * 255), round(red * 255), round(alpha * 255)))
    return bytes(pixels)
