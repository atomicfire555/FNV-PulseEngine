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

"""Blood decal shapes for make_assets.py.

Each shape is a list of soft balls (x, y, radius) in texture widths around the centre. Nearby balls
melt into each other like liquid, which is what makes the outlines read as blood.
"""
import math
import random

# A lone ball's outline sits where the field reaches this value.
EDGE = 0.42
EDGE_PIXELS = 1.3
BORDER = 0.47  # nothing may reach the texture's edge, or the decal shows a cut


def ball_field(balls, x, y):
    total = 0.0
    for bx, by, radius in balls:
        dx = x - bx
        dy = y - by
        falloff = 1.0 - (dx * dx + dy * dy) / (4.0 * radius * radius)
        if falloff > 0.0:
            total += falloff * falloff * falloff
    return total


def wobble(seed, strength):
    """Bends the coordinates a little, so edges are never machine smooth."""
    rng = random.Random(seed)
    waves = [(rng.uniform(7.0, 19.0), rng.uniform(7.0, 19.0), rng.uniform(0.0, 6.28)) for _ in range(4)]

    def warp(x, y):
        wx = sum(math.sin(y * ky + x * kx * 0.4 + phase) for kx, ky, phase in waves) * strength * 0.25
        wy = sum(math.sin(x * kx - y * ky * 0.4 + phase) for kx, ky, phase in waves) * strength * 0.25
        return x + wx, y + wy
    return warp


def ray(balls, angle, start, length, width, rng, tip=True, decay=None):
    """A tapering run out from the centre, breaking into beads near the end."""
    distance = start
    radius = width
    bend = rng.uniform(-0.5, 0.5)
    while distance < start + length and radius > 0.004:
        wander = bend * ((distance - start) / length) ** 2 * 0.3
        balls.append((math.cos(angle + wander) * distance, math.sin(angle + wander) * distance, radius))
        distance += radius * 0.9
        radius *= decay or rng.uniform(0.86, 0.95)
    if tip:
        gap = rng.uniform(0.012, 0.04)
        bead = max(0.01, radius * rng.uniform(1.4, 2.4))
        balls.append((math.cos(angle) * (distance + gap), math.sin(angle) * (distance + gap), bead))


def flecks(balls, count, inner, outer, size_range, rng, angle_range=(0.0, 6.28)):
    for _ in range(count):
        angle = rng.uniform(*angle_range)
        distance = rng.uniform(inner, outer)
        balls.append((math.cos(angle) * distance, math.sin(angle) * distance, rng.uniform(*size_range)))


def round_drop():
    return [(0.0, 0.0, 0.36)]


def fine_dots(balls, count, spread, size_range, rng, stretch=1.0, tilt=0.0, centre=(0.0, 0.0)):
    """Dots packed toward a centre and thinning out, mostly tiny with the odd larger one."""
    low, high = size_range
    cos_tilt, sin_tilt = math.cos(tilt), math.sin(tilt)
    placed = 0
    while placed < count:
        x = rng.gauss(0.0, spread) * stretch
        y = rng.gauss(0.0, spread)
        px = centre[0] + x * cos_tilt - y * sin_tilt
        py = centre[1] + x * sin_tilt + y * cos_tilt
        radius = low + (high - low) * rng.random() ** 3
        if max(abs(px), abs(py)) + radius * 2.0 < BORDER - 0.02:
            balls.append((px, py, radius))
            placed += 1


def speckle():
    """A light fleck of spatter around a small uneven mark."""
    rng = random.Random(31)
    balls = [(0.0, 0.0, 0.07), (0.05, 0.03, 0.05), (-0.04, 0.04, 0.045)]
    fine_dots(balls, 34, 0.17, (0.008, 0.03), rng)
    return balls


def speckle_drift():
    """Spatter thrown slightly to one side, with no real centre."""
    rng = random.Random(47)
    balls = [(-0.1, 0.03, 0.05), (-0.06, -0.02, 0.04)]
    fine_dots(balls, 42, 0.15, (0.007, 0.026), rng, stretch=1.7, tilt=0.35, centre=(0.03, 0.0))
    return balls


def mist_stain():
    """A wide fine spray, dense in the middle and fading out to nothing."""
    rng = random.Random(64)
    balls = []
    fine_dots(balls, 170, 0.085, (0.006, 0.02), rng)
    fine_dots(balls, 150, 0.19, (0.004, 0.012), rng)
    return balls


def drift_stain():
    """A long, thin spray across the surface, heavier at one end."""
    rng = random.Random(81)
    balls = []
    fine_dots(balls, 150, 0.08, (0.005, 0.017), rng, stretch=1.9, tilt=-0.25, centre=(-0.08, 0.02))
    fine_dots(balls, 130, 0.11, (0.004, 0.012), rng, stretch=2.3, tilt=-0.25, centre=(0.06, -0.02))
    return balls


def render(balls, size, seed, wobble_strength=0.006):
    """Returns rows of (coverage, thickness) with coverage from 0 to 1."""
    # Sorting by cell keeps this quick even with hundreds of balls.
    cells = {}
    grid = 24
    for ball in balls:
        reach = 2.0 * ball[2]
        low_x = int((ball[0] - reach + 0.5) * grid)
        high_x = int((ball[0] + reach + 0.5) * grid)
        low_y = int((ball[1] - reach + 0.5) * grid)
        high_y = int((ball[1] + reach + 0.5) * grid)
        for cx in range(low_x, high_x + 1):
            for cy in range(low_y, high_y + 1):
                cells.setdefault((cx, cy), []).append(ball)

    warp = wobble(seed, wobble_strength)
    fields = []
    for row in range(size):
        field_row = []
        for column in range(size):
            x, y = warp((column + 0.5) / size - 0.5, (row + 0.5) / size - 0.5)
            nearby = cells.get((int((x + 0.5) * grid), int((y + 0.5) * grid)), ())
            edge_fade = max(0.0, min(1.0, (BORDER - max(abs(x), abs(y))) * 40.0))
            field_row.append(ball_field(nearby, x, y) * edge_fade)
        fields.append(field_row)

    # The edge is measured in pixels from the field's slope, so big and small shapes stay equally sharp.
    rows = []
    for row in range(size):
        out = []
        for column in range(size):
            field = fields[row][column]
            dx = fields[row][min(column + 1, size - 1)] - fields[row][max(column - 1, 0)]
            dy = fields[min(row + 1, size - 1)][column] - fields[max(row - 1, 0)][column]
            slope = max(1e-4, math.hypot(dx, dy) * 0.5)
            coverage = max(0.0, min(1.0, (field - EDGE) / (slope * EDGE_PIXELS) + 0.5))
            out.append((coverage, max(0.0, field - EDGE)))
        rows.append(out)
    return rows


def add_ink(buffer, size, x, y, amount):
    """Lays more blood on a pixel. Layers build up without ever passing fully solid."""
    column = int((x + 0.5) * size)
    row = int((y + 0.5) * size)
    if 0 <= column < size and 0 <= row < size:
        buffer[row][column] = 1.0 - (1.0 - buffer[row][column]) * (1.0 - amount)


def fibre(buffer, size, x, top, length, width, strength, lean, rng):
    """One hair of a run: it wanders, thins as it falls, and thins out into gaps."""
    step = 1.0 / size
    phase = rng.uniform(0.0, 6.28)
    bend = rng.uniform(0.002, 0.008)
    gap_rate = rng.uniform(14.0, 40.0)
    gap_phase = rng.uniform(0.0, 6.28)
    y = top
    while y < min(top + length, BORDER):
        progress = (y - top) / length
        centre = x + lean * (y - top) + math.sin(progress * 5.0 + phase) * bend
        fade = min(1.0, progress * 6.0) * (1.0 - progress ** 2.5)
        gaps = 0.78 + 0.22 * math.sin(y * gap_rate + gap_phase)
        amount = strength * fade * gaps
        half_width = width * (1.0 - 0.35 * progress)
        offset = -half_width
        while offset <= half_width:
            if abs(centre + offset) < BORDER:
                soft = 1.0 - (offset / max(half_width, step)) ** 2
                add_ink(buffer, size, centre + offset, y, amount * soft)
            offset += step
        y += step * 0.7


def splat_head(balls, x, y, radius, rng, lumps=7):
    """Where the drop hit: an uneven wet mark with a broken edge and a spray of fine flecks."""
    balls.append((x, y, radius * 0.6))
    for _ in range(lumps):
        angle = rng.uniform(0.0, 6.28)
        reach = radius * rng.uniform(0.3, 0.75)
        balls.append((x + math.cos(angle) * reach, y + math.sin(angle) * reach, radius * rng.uniform(0.2, 0.42)))

    # Short rounded nubs where the blood pushed outward. Spikes here read as a cartoon.
    for _ in range(lumps + 4):
        angle = rng.uniform(0.0, 6.28)
        reach = radius * rng.uniform(0.85, 1.15)
        balls.append((x + math.cos(angle) * reach, y + math.sin(angle) * reach, radius * rng.uniform(0.06, 0.13)))

    for _ in range(int(radius * 320)):
        angle = rng.uniform(0.0, 6.28)
        reach = radius * (1.25 + rng.expovariate(1.0) * 0.7)
        fx = x + math.cos(angle) * reach
        fy = y + math.sin(angle) * reach
        fleck = 0.005 + 0.016 * rng.random() ** 3
        if max(abs(fx), abs(fy)) + fleck * 2.0 < BORDER - 0.02:
            balls.append((fx, fy, fleck))


def messy_big(buffer, size, rng):
    balls = []
    splat_head(balls, 0.0, 0.0, 0.2, rng, lumps=10)
    splat_head(balls, 0.09, 0.08, 0.07, rng, lumps=4)
    return balls


def messy_double(buffer, size, rng):
    balls = []
    splat_head(balls, -0.11, -0.05, 0.15, rng, lumps=8)
    splat_head(balls, 0.14, 0.09, 0.12, rng, lumps=7)
    return balls


def messy_angled(buffer, size, rng):
    """Hit at a slant: the mass thrown to one side, breaking up as it goes."""
    balls = []
    splat_head(balls, -0.14, 0.03, 0.16, rng, lumps=8)
    splat_head(balls, 0.06, -0.02, 0.09, rng, lumps=6)
    splat_head(balls, 0.2, -0.06, 0.05, rng, lumps=4)
    return balls


def messy_cluster(buffer, size, rng):
    """Several drops landing together."""
    balls = []
    for x, y, radius in ((-0.15, -0.13, 0.1), (0.13, -0.15, 0.08), (0.02, 0.05, 0.13), (-0.19, 0.17, 0.065), (0.2, 0.16, 0.075)):
        splat_head(balls, x, y, radius, rng, lumps=6)
    return balls


def messy_wide(buffer, size, rng):
    balls = []
    splat_head(balls, 0.0, 0.0, 0.16, rng, lumps=7)
    for angle in (0.3, 1.5, 2.6, 3.7, 5.0):
        reach = rng.uniform(0.14, 0.2)
        splat_head(balls, math.cos(angle) * reach, math.sin(angle) * reach, rng.uniform(0.06, 0.09), rng, lumps=4)
    return balls


def messy_torn(buffer, size, rng):
    """A broken mark: heavy patches with bare wall showing between them."""
    balls = []
    for angle in (0.5, 1.9, 3.1, 4.4, 5.6):
        reach = rng.uniform(0.11, 0.18)
        splat_head(balls, math.cos(angle) * reach, math.sin(angle) * reach, rng.uniform(0.07, 0.1), rng, lumps=5)
    return balls


def messy_spray(buffer, size, rng):
    """A smaller heart with a heavy burst of flecks."""
    balls = []
    splat_head(balls, 0.0, 0.0, 0.13, rng, lumps=8)
    fine_dots(balls, 90, 0.17, (0.007, 0.03), rng)
    return balls


def messy_heavy(buffer, size, rng):
    balls = []
    splat_head(balls, -0.03, 0.02, 0.22, rng, lumps=12)
    return balls


def puddle(balls, x, y, width, height, rng, lobes=9):
    """Blood that has settled: a broad flat body whose edge swells in soft, shallow curves."""
    for _ in range(14):
        angle = rng.uniform(0.0, 6.28)
        reach = rng.uniform(0.0, 0.6)
        balls.append((x + math.cos(angle) * width * reach, y + math.sin(angle) * height * reach, min(width, height) * 0.5))

    # Wide, overlapping swells only. Anything narrow out here starts to read as a splat.
    for index in range(lobes):
        angle = 6.283 * index / lobes + rng.uniform(-0.25, 0.25)
        reach = rng.uniform(0.72, 1.0)
        balls.append((x + math.cos(angle) * width * reach, y + math.sin(angle) * height * reach,
                      min(width, height) * rng.uniform(0.26, 0.4)))


def thrown_clump(balls, x, y, spread, count, rng):
    """A knot of droplets thrown out together, with one or two fat ones among them."""
    fine_dots(balls, count, spread, (0.006, 0.022), rng, centre=(x, y))
    balls.append((x + rng.gauss(0.0, spread * 0.5), y + rng.gauss(0.0, spread * 0.5), rng.uniform(0.024, 0.04)))


def pool_with_clumps(buffer, size, rng):
    """A small pool with knots of blood thrown off all around it."""
    balls = []
    puddle(balls, 0.0, 0.0, 0.17, 0.15, rng, lobes=8)
    for angle in (0.4, 1.7, 3.0, 4.5, 5.5):
        reach = rng.uniform(0.28, 0.35)
        thrown_clump(balls, math.cos(angle) * reach, math.sin(angle) * reach, 0.045, 14, rng)
    fine_dots(balls, 24, 0.2, (0.005, 0.014), rng)
    return balls


def pool_with_fan(buffer, size, rng):
    """A pool off to one side, with the mess all thrown the other way."""
    balls = []
    puddle(balls, -0.17, 0.03, 0.16, 0.14, rng, lobes=8)
    for index in range(7):
        angle = -0.7 + index * 0.23 + rng.uniform(-0.08, 0.08)
        reach = rng.uniform(0.2, 0.5)
        thrown_clump(balls, -0.17 + math.cos(angle) * reach, 0.03 + math.sin(angle) * reach, 0.03, 9, rng)
    return balls


def pool_with_patches(buffer, size, rng):
    """A pool among small wet marks and a fine spray."""
    balls = []
    puddle(balls, 0.02, 0.0, 0.16, 0.13, rng, lobes=8)
    for x, y, radius in ((-0.28, -0.16, 0.055), (0.24, -0.25, 0.045), (-0.25, 0.25, 0.05), (0.3, 0.2, 0.05)):
        splat_head(balls, x, y, radius, rng, lumps=5)
    fine_dots(balls, 60, 0.21, (0.005, 0.016), rng)
    return balls


def three_puddles(buffer, size, rng):
    """Three small pools that have gathered close together."""
    balls = []
    puddle(balls, -0.14, -0.1, 0.12, 0.1, rng, lobes=7)
    puddle(balls, 0.15, -0.06, 0.1, 0.09, rng, lobes=6)
    puddle(balls, 0.0, 0.17, 0.11, 0.09, rng, lobes=7)
    fine_dots(balls, 22, 0.22, (0.005, 0.014), rng)
    return balls


def render_streak(painter, size, seed, depth=1.0):
    """Returns rows of (coverage, thickness), like render() does for soft balls."""
    buffer = [[0.0] * size for _ in range(size)]
    balls = painter(buffer, size, random.Random(seed))

    # A light blur, so the fibres read as wet paint instead of a pixel pattern.
    soft = [[0.0] * size for _ in range(size)]
    for row in range(size):
        for column in range(size):
            total = 0.0
            for dy, dx, weight in ((0, 0, 4.0), (0, 1, 2.0), (0, -1, 2.0), (1, 0, 2.0), (-1, 0, 2.0), (1, 1, 1.0), (1, -1, 1.0), (-1, 1, 1.0), (-1, -1, 1.0)):
                total += buffer[min(size - 1, max(0, row + dy))][min(size - 1, max(0, column + dx))] * weight
            soft[row][column] = total / 16.0

    # The wet shapes sit on top of the film.
    wet = render(balls, size, seed, 0.004)
    return [
        [(max(cover, min(1.0, ink * 1.25)), max(thickness * depth, ink * 0.12)) for ink, (cover, thickness) in zip(film, shapes)]
        for film, shapes in zip(soft, wet)
    ]
