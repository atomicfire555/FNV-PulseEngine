#!/usr/bin/env python3
# Pulse Engine - Blood Overhaul, New Vegas port. GPL-3.0-or-later, see LICENSE.
"""Builds every mesh, texture and animation sheet the New Vegas port uses.

The shapes and animations are Pulse Engine's own generators, unchanged (blood_shapes.py,
blood_pool.py, gash.py, ink_spread.py, wall_drips.py, splat_field.py, meat_wound.py's noise). The
streak-cluster drops and the ribbon texture are ported from Pulse Engine's make_assets.py. The output
is in New Vegas' formats: NIF 20.2.0.7 (user 11, BS 34) through pyffi, DXT5 DDS with mipmaps, and the
live sheets packed one frame at a time (.pebf) for the plugin to unpack on demand.

Nothing is read from either game: the build needs no game data.

Usage: python make_assets.py <pyffi checkout> <output Data folder>
"""
import math
import os
import random
import struct
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, sys.argv[1])
from pyffi.formats.nif import NifFormat as N  # noqa: E402

import blood_pool  # noqa: E402
import blood_shapes  # noqa: E402
import fnv_formats as F  # noqa: E402
import gash  # noqa: E402
import ink_spread  # noqa: E402
import wall_drips  # noqa: E402

OUT = sys.argv[2]
MESHES = os.path.join(OUT, 'meshes', 'PulseEngine')
TEXTURES = os.path.join(OUT, 'textures', 'PulseEngine')
TEX = 'textures\\PulseEngine\\'

nif = F.Nif(N, F.VERSION, F.USER, F.USER2, F.set_bits)

# Slot counts: must match the plugin's maximums (pe_live.h).
WOUND_SLOTS, POOL_SLOTS, WALL_SLOTS, GASH_SLOTS = 16, 8, 12, 8
# Sheet sizes for a 32-bit game: Pulse Engine draws 384 (pools 512).
SOAK_SIZE, GASH_SIZE, WALL_SIZE, POOL_SIZE = 256, 256, 256, 384

# Pulse Engine's colours. Insect and glowing blood from red: must match kInsectTint / kGlowTint in
# src/pe_blood.h.
INSECT_TINT = ((1.52, 0.30, 0.30), (1.50, 0.30, 0.30), (0.65, 0.40, 0.40))
GLOW_TINT = ((0.90, 0.20, 0.20), (1.80, 0.30, 0.30), (0.35, 0.20, 0.20))
BLOODS = (('', None, 1.0), ('Insect', INSECT_TINT, 1.8), ('Glow', GLOW_TINT, 2.6))
# The decal red. Pulse Engine's (58, 3, 5) is lit by Fallout 4's brighter, wetter shading; New Vegas'
# lighting reads it near black, so it is lifted a little.
DOT_RGB = (88, 5, 8)
DOT_FULL_THICKNESS = 0.6
DOT_THIN_GLOW = 0.5
DOT_DOME_STRENGTH = 0.012
DOT_MAX_SLOPE = 0.5
GENERAL_GLOW = 0.1
GENERAL_SHADE = 0.85
STREAK_SIZE = 256
STREAK_OPACITY = 0.92
STREAK_RAISED = 0.8
POOL_DEPTH = 4.0
DROP_RGB = (92, 6, 6)
# Normal map alpha is the specular mask. Kept low: Vegas Shaders turns strong masks into pale
# sunlit blood (the DBF port's finding).
SPECULAR_MASK = 48


def tint(rgb, matrix, gain=1.0):
    r, g, b = rgb
    return tuple(min(255, int(round((m[0] * r + m[1] * g + m[2] * b) * gain))) for m in matrix)


def tint_array(rgba, matrix):
    if matrix is None:
        return rgba
    out = rgba.copy().astype(np.float32)
    rgb = rgba[..., :3].astype(np.float32)
    for row in range(3):
        out[..., row] = matrix[row][0] * rgb[..., 0] + matrix[row][1] * rgb[..., 1] + matrix[row][2] * rgb[..., 2]
    return np.clip(out + 0.5, 0, 255).astype(np.uint8)


def save_dds(rel, rgba):
    path = os.path.join(TEXTURES, rel)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    F.write_dds_dxt5(path, rgba)
    return TEX + rel.replace('/', '\\')


def bgra_to_rgba(data, size):
    arr = np.frombuffer(data, np.uint8).reshape(size, size, 4)
    return arr[..., [2, 1, 0, 3]].copy()


def resize(rgba, size):
    if rgba.shape[0] == size:
        return rgba
    from PIL import Image
    return np.asarray(Image.fromarray(rgba, 'RGBA').resize((size, size), Image.LANCZOS)).copy()


# ---------------------------------------------------------------------------------------------
# Decal textures (Pulse Engine's dot_dds_bytes / dot_normal_bytes, as arrays)
# ---------------------------------------------------------------------------------------------
def rows_rgba(rows, size, opacity, glow=DOT_THIN_GLOW, shade=1.0):
    cov = np.array([[c for c, _ in row] for row in rows], np.float32)
    thick = np.array([[t for _, t in row] for row in rows], np.float32)
    thin = np.clip(1.0 - thick / DOT_FULL_THICKNESS, 0.0, 1.0)
    out = np.zeros((size, size, 4), np.float32)
    out[..., 0] = np.minimum(255, DOT_RGB[0] * shade * (1.0 + glow * thin))
    out[..., 1] = DOT_RGB[1] * shade
    out[..., 2] = DOT_RGB[2] * shade
    out[..., 3] = cov * opacity * 255
    return np.clip(out + 0.5, 0, 255).astype(np.uint8)


def rows_normal(rows, size, raised):
    thick = np.array([[t for _, t in row] for row in rows], np.float32)
    h = np.sqrt(np.minimum(1.0, thick / DOT_FULL_THICKNESS))
    hp = np.pad(h, 1, mode='edge')
    nx = (hp[1:-1, :-2] - hp[1:-1, 2:]) * size * DOT_DOME_STRENGTH * raised
    ny = (hp[:-2, 1:-1] - hp[2:, 1:-1]) * size * DOT_DOME_STRENGTH * raised
    length = np.hypot(nx, ny)
    scale = np.where(length > DOT_MAX_SLOPE, DOT_MAX_SLOPE / np.maximum(length, 1e-6), 1.0)
    nx, ny = nx * scale, ny * scale
    nz = np.sqrt(np.maximum(0.0, 1.0 - nx * nx - ny * ny))
    out = np.zeros((size, size, 4), np.uint8)
    out[..., 0] = np.round((nx + 1) * 127.5)
    out[..., 1] = np.round((ny + 1) * 127.5)
    out[..., 2] = np.round((nz + 1) * 127.5)
    out[..., 3] = SPECULAR_MASK
    return out


def flat_normal(size=8):
    out = np.zeros((size, size, 4), np.uint8)
    out[..., 0] = out[..., 1] = 128
    out[..., 2] = 255
    out[..., 3] = SPECULAR_MASK
    return out


# ---------------------------------------------------------------------------------------------
# Meshes
# ---------------------------------------------------------------------------------------------
def write(rel, root):
    nif.write(os.path.join(MESHES, rel), root)


def decal_nif(rel, diffuse, normal, glow=None, gloss=40.0, volatile=False, geometry=None, radius=None):
    v, n, uv, t = geometry or F.quad(-0.5, 0.5, -0.5, 0.5, 0.0, 1.0, 0.0, 1.0)
    props = [nif.pp_shader(diffuse, normal, glow=glow), nif.material('PEDecal', gloss, (0.35, 0.9, 0.2) if glow else None), nif.alpha()]
    write(rel, nif.node('PEDecal', [nif.shape('Decal', v, n, uv, t, props, volatile=volatile, radius=radius)]))


def grid(cells):
    """A flat cells x cells grid over -0.5..0.5, v running with -Y like F.quad."""
    verts, normals, uvs, tris = [], [], [], []
    for j in range(cells + 1):
        for i in range(cells + 1):
            x, y = i / cells - 0.5, j / cells - 0.5
            verts.append((x, y, 0.0))
            normals.append((0.0, 0.0, 1.0))
            uvs.append((x + 0.5, 0.5 - y))
    w = cells + 1
    for j in range(cells):
        for i in range(cells):
            a, b, c, d = j * w + i, j * w + i + 1, (j + 1) * w + i + 1, (j + 1) * w + i
            tris += [(a, b, c), (a, c, d)]
    return verts, normals, uvs, tris


# Pulse Engine's streak clusters (make_assets.py), built along +Y there; here turned so the drop's
# +X runs along its velocity, the plugin's convention: (x, y, z) -> (y, -x, z).
RING_SIDES = 5
WAIST_AT, WAIST_WIDTH = 0.35, 0.5
HEAD_AT_ORIGIN = {'StumpThick'}
CLUSTERS = [
    ('DropletsFine', 1, 4, 1.6, 4.0, (0.4, 0.8), (30.0, 75.0), 3),
    ('DropletsMedium', 2, 3, 1.3, 3.0, (0.5, 1.05), (25.0, 65.0), 3),
    ('DropletsHeavy', 3, 2, 1.0, 2.0, (0.65, 1.4), (20.0, 55.0), 2),
    ('DripsHeavy', 4, 2, 0.5, 1.0, (0.6, 0.95), (9.0, 18.0), 1),
    ('DripsFine', 5, 3, 0.7, 2.0, (0.35, 0.55), (7.0, 14.0), 1),
    ('BouncersSlow', 6, 1, 0.0, 0.0, (0.4, 0.7), (4.0, 8.0), 0),
    ('BouncersFast', 7, 2, 0.8, 1.0, (0.3, 0.55), (6.0, 11.0), 0),
    ('FountainThin', 8, 1, 0.0, 0.0, (0.45, 0.72), (10.0, 20.0), 0),
    ('FountainFine', 9, 2, 0.5, 1.0, (0.3, 0.5), (8.0, 16.0), 0),
    ('StumpThick', 10, 1, 0.3, 0.5, (0.7, 1.0), (4.0, 7.0), 0),
]


TURN = [True]  # False while building the projectile meshes, which fly along +Y as in Pulse Engine


def turn(p):
    return (p[1], -p[0], p[2]) if TURN[0] else p


def streak(base, radius, length, verts, normals, uvs, tris):
    cx, cy, cz = base
    head_y = cy + length
    first = len(verts)
    verts.append(turn((cx, head_y + radius, cz))); normals.append(turn((0.0, 1.0, 0.0))); uvs.append((0.5, 0.02))
    for ring_y, ring_radius, fade in ((head_y, radius, 0.08), (head_y - length * WAIST_AT, radius * WAIST_WIDTH, 0.4)):
        for side in range(RING_SIDES):
            a = 2.0 * math.pi * side / RING_SIDES
            nx, nz = math.cos(a), math.sin(a)
            verts.append(turn((cx + nx * ring_radius, ring_y, cz + nz * ring_radius)))
            normals.append(turn((nx, 0.0, nz)))
            uvs.append((side / RING_SIDES, fade))
    verts.append(turn((cx, cy, cz))); normals.append(turn((0.0, -1.0, 0.0))); uvs.append((0.5, 0.98))
    head, front, back = first, first + 1, first + 1 + RING_SIDES
    tail = back + RING_SIDES
    for s in range(RING_SIDES):
        n = (s + 1) % RING_SIDES
        tris += [(head, front + n, front + s), (front + s, back + n, back + s), (front + s, front + n, back + n), (tail, back + s, back + n)]


def bead(center, radius, stretch, verts, normals, uvs, tris):
    cx, cy, cz = center
    first = len(verts)
    for (x, y, z), nrm in (((0.0, stretch, 0.0), (0, 1, 0)), ((radius, 0.0, 0.0), (1, 0, 0)), ((0.0, 0.0, radius), (0, 0, 1)),
                           ((-radius, 0.0, 0.0), (-1, 0, 0)), ((0.0, 0.0, -radius), (0, 0, -1)), ((0.0, -stretch, 0.0), (0, -1, 0))):
        verts.append(turn((cx + x, cy + y, cz + z)))
        normals.append(turn(tuple(float(c) for c in nrm)))
        uvs.append((0.5, 0.5))
    top, bottom = first, first + 5
    for s in range(4):
        a, b = first + 1 + s, first + 1 + (s + 1) % 4
        tris += [(top, a, b), (bottom, b, a)]


def cluster(name, seed, streaks, across, along, radius_range, length_range, beads):
    rng = random.Random(seed)
    verts, normals, uvs, tris = [], [], [], []
    for _ in range(streaks):
        base = (rng.uniform(-across, across), rng.uniform(0.0, along), rng.uniform(-across, across))
        radius = rng.uniform(*radius_range)
        length = rng.uniform(*length_range)
        if name in HEAD_AT_ORIGIN:
            base = (base[0], -base[1] - length - radius, base[2])
        streak(base, radius, length, verts, normals, uvs, tris)
        for _ in range(beads):
            at = rng.uniform(0.15, 0.7)
            drift = radius * 1.5 + across * 0.3
            centre = (base[0] + rng.uniform(-drift, drift), base[1] + length * at, base[2] + rng.uniform(-drift, drift))
            bead(centre, radius * rng.uniform(0.35, 0.6), radius * rng.uniform(1.5, 3.0), verts, normals, uvs, tris)
    return verts, normals, uvs, tris


# Pulse Engine's ribbon (make_assets.py ribbon_thickness), unchanged.
RIBBON_LENGTH, RIBBON_WIDTH, RIBBON_SEGMENTS = 80.0, 9.0, 24


def ribbon_thickness(width=512, height=64, seed=5):
    rng = random.Random(seed)
    waves = [(rng.uniform(0.05, 0.35), rng.uniform(0, math.tau), rng.uniform(0.3, 1.0)) for _ in range(6)]

    def wobble(x, offset=0.0):
        return sum(a * math.sin(f * x + p + offset) for f, p, a in waves) / sum(a for _, _, a in waves)

    drips = []
    x = rng.uniform(2.0, 5.0)
    while x < RIBBON_LENGTH * 0.85:
        side = rng.choice((-1.0, 1.0))
        reach = rng.uniform(0.3, 0.75) * RIBBON_WIDTH * 0.5 * (1.0 - 0.4 * x / RIBBON_LENGTH)
        drips.append((x, side, reach, rng.uniform(0.28, 0.45), rng.uniform(0.55, 0.95)))
        x += rng.uniform(1.8, 5.0)
    bead_phase = rng.uniform(0, math.tau)
    rows = []
    for row in range(height):
        y = ((row + 0.5) / height - 0.5) * RIBBON_WIDTH
        line = []
        for column in range(width):
            x = (column + 0.5) / width * RIBBON_LENGTH
            along = x / RIBBON_LENGTH
            centre = 0.45 * wobble(x, 1.0)
            half = RIBBON_WIDTH * 0.24 * (1.0 - 0.5 * along) * (1.0 + 0.35 * wobble(x))
            thick = max(0.0, 1.0 - ((y - centre) / max(half, 0.05)) ** 2)
            if along > 0.3:
                pinch = 0.5 + 0.5 * math.sin(x * 0.55 + bead_phase + 2.0 * wobble(x, 2.0))
                thick *= 1.0 - min(1.0, (along - 0.3) * 2.5) * (1.0 - pinch ** 0.6)
            for dx0, side, reach, stem, bulb in drips:
                dx = x - dx0
                if abs(dx) > bulb + 0.2:
                    continue
                dy = (y - centre) * side
                if dy < 0.0:
                    continue
                if dy < reach:
                    w = stem * (1.0 - 0.45 * dy / max(reach, 0.01))
                    thick = max(thick, 0.55 * max(0.0, 1.0 - (dx / w) ** 2))
                d = math.hypot(dx, (dy - reach) * 0.85) / bulb
                thick = max(thick, max(0.0, 1.0 - d * d))
            line.append(thick)
        rows.append(line)
    return rows


# ---------------------------------------------------------------------------------------------
# Live sheets: "PEBF", size, frames, offsets, then each frame's runs (see pe_live.h LoadSheet)
# ---------------------------------------------------------------------------------------------
def pack_frame(bgra):
    import array
    import itertools
    pixels = array.array('I')
    pixels.frombytes(bgra)
    out = bytearray()
    literal = array.array('I')

    def flush():
        if literal:
            out.extend(struct.pack('<I', len(literal)))
            out.extend(literal.tobytes())
            del literal[:]

    for value, group in itertools.groupby(pixels):
        count = sum(1 for _ in group)
        if count >= 3:
            flush()
            out.extend(struct.pack('<II', 0x80000000 | count, value))
        else:
            literal.extend([value] * count)
    flush()
    return bytes(out)


def write_sheet(name, frames_rgba):
    size = frames_rgba[0].shape[0]
    packed = [pack_frame(np.ascontiguousarray(f[..., [2, 1, 0, 3]]).tobytes()) for f in frames_rgba]
    offsets = [0]
    for p in packed:
        offsets.append(offsets[-1] + len(p))
    path = os.path.join(TEXTURES, 'Live', name + '.pebf')
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'wb') as f:
        f.write(b'PEBF' + struct.pack('<II', size, len(frames_rgba)) + struct.pack('<%dI' % len(offsets), *offsets))
        for p in packed:
            f.write(p)
    print('  sheet %s: %d frames of %d, %d KB' % (name, len(frames_rgba), size, os.path.getsize(path) // 1024))


def frames_of(bgra_frames, native, size):
    return [resize(bgra_to_rgba(f, native), size) for f in bgra_frames]


def main():
    os.makedirs(MESHES, exist_ok=True)
    write('Root.nif', nif.node('PERoot'))
    write('Empty.nif', nif.node('PEEmpty'))

    # Drops ----------------------------------------------------------------------------------
    drop_normal = save_dds('Drops/Drop_n.dds', flat_normal())
    for suffix, matrix, gain in BLOODS:
        rgb = DROP_RGB if matrix is None else tint(DROP_RGB, matrix, gain * 0.6)
        tex = np.zeros((16, 16, 4), np.uint8)
        tex[..., :3] = rgb
        tex[..., 3] = 255
        diffuse = save_dds('Drops/Drop%s_d.dds' % suffix, tex)
        for name, *params in CLUSTERS:
            v, n, uv, t = cluster(name, *params)
            props = [nif.pp_shader(diffuse, drop_normal, glow=diffuse if suffix == 'Glow' else None, alpha=False, zwrite=True),
                     nif.material('PEDrop', 70.0, (0.35, 0.9, 0.2) if suffix == 'Glow' else None)]
            write('Drops/%s%s.nif' % (suffix, name), nif.node('PEDrop', [nif.shape('Drop', v, n, uv, t, props)]))
    # The same clusters as projectile meshes for PulseEngine.esp: the engine flies a projectile along
    # its model's +Y, Pulse Engine's own orientation.
    TURN[0] = False
    for suffix, matrix, gain in BLOODS:
        diffuse = TEX + 'Drops\\Drop%s_d.dds' % suffix
        for name, *params in CLUSTERS:
            v, n, uv, t = cluster(name, *params)
            props = [nif.pp_shader(diffuse, drop_normal, glow=diffuse if suffix == 'Glow' else None, alpha=False, zwrite=True),
                     nif.material('PEDrop', 70.0, (0.35, 0.9, 0.2) if suffix == 'Glow' else None)]
            write('Projectiles/%s%s.nif' % (suffix, name), nif.node('PEProjectile', [nif.shape('Drop', v, n, uv, t, props)]))
    TURN[0] = True
    print('drops: %d meshes, and as many projectile meshes' % (len(CLUSTERS) * len(BLOODS)))

    # Decals ---------------------------------------------------------------------------------
    shapes = []  # (stem, index, rows, size, opacity, raised, glow, shade)
    dots = (
        (blood_shapes.round_drop, 128, 0.0, 1.0, 1.0),
        (blood_shapes.speckle, 128, 0.004, 0.85, 0.35),
        (blood_shapes.speckle_drift, 128, 0.004, 0.85, 0.35),
    )
    for i, (shape, size, wob, opacity, raised) in enumerate(dots):
        shapes.append(('Dot', i + 1, blood_shapes.render(shape(), size, i, wob), size, opacity, raised, GENERAL_GLOW, GENERAL_SHADE))
    for i, shape in enumerate((blood_shapes.mist_stain, blood_shapes.drift_stain)):
        shapes.append(('DotBig', i + 1, blood_shapes.render(shape(), 256, 3 + i, 0.002), 256, 0.8, 0.25, GENERAL_GLOW, GENERAL_SHADE))
    for i in range(8):
        shapes.append(('Splat', i + 1, wall_drips.floor_rows(211 + i, STREAK_SIZE), STREAK_SIZE, STREAK_OPACITY, STREAK_RAISED, DOT_THIN_GLOW, 1.0))
    for i in range(4):
        shapes.append(('Heavy', i + 1, wall_drips.floor_rows(331 + i, STREAK_SIZE, heavy=True), STREAK_SIZE, STREAK_OPACITY, STREAK_RAISED, DOT_THIN_GLOW, 1.0))
    for i, painter in enumerate((blood_shapes.pool_with_clumps, blood_shapes.pool_with_fan, blood_shapes.pool_with_patches, blood_shapes.three_puddles)):
        shapes.append(('Stump', i + 1, blood_shapes.render_streak(painter, STREAK_SIZE, 9 + i, POOL_DEPTH), STREAK_SIZE, STREAK_OPACITY, STREAK_RAISED, GENERAL_GLOW, GENERAL_SHADE))
    for stem, index, rows, size, opacity, raised, glow, shade in shapes:
        red = rows_rgba(rows, size, opacity, glow, shade)
        normal = save_dds('Decals/%s%d_n.dds' % (stem, index), rows_normal(rows, size, raised))
        for suffix, matrix, _ in BLOODS:
            diffuse = save_dds('Decals/%s%s%d_d.dds' % (suffix, stem, index), tint_array(red, matrix))
            decal_nif('Decals/%s%s%d.nif' % (suffix, stem, index), diffuse, normal, glow=diffuse if suffix == 'Glow' else None)
    print('decals: %d shapes in %d bloods' % (len(shapes), len(BLOODS)))

    # Live decals ----------------------------------------------------------------------------
    print('live sheets:')
    soak = frames_of([ink_spread.to_bgra(r) for r in ink_spread.soak_frames()], ink_spread.SIZE, SOAK_SIZE)
    drip = frames_of([ink_spread.to_bgra(r) for r in ink_spread.drip_frames()], ink_spread.SIZE, SOAK_SIZE)
    pool = frames_of([blood_pool.to_bgra(r) for r in blood_pool.frames()], blood_pool.SIZE, POOL_SIZE)
    wall = frames_of([wall_drips.to_bgra(r) for r in wall_drips.frames()], wall_drips.SIZE, WALL_SIZE)
    cuts = frames_of([gash.to_bgra(r) for r in gash.frames()], gash.SIZE, GASH_SIZE)
    for name, frames in (('Soak', soak), ('Drip', drip), ('Pool', pool), ('Wall', wall), ('Gash', cuts)):
        write_sheet(name, frames)
    # The wet maps, with the specular mask kept low.
    def wet(normal_bgra, native, size):
        rgba = resize(bgra_to_rgba(normal_bgra, native), size)
        rgba[..., 3] = SPECULAR_MASK
        return rgba
    soak_n, _ = ink_spread.wet_maps()
    wound_normal = save_dds('Live/Soak_n.dds', wet(soak_n, ink_spread.SIZE, SOAK_SIZE))
    save_dds('Live/Gash_n.dds', wet(soak_n, ink_spread.SIZE, GASH_SIZE))
    pool_n, _ = blood_pool.wet_maps()
    pool_normal = save_dds('Live/Pool_n.dds', wet(pool_n, blood_pool.SIZE, POOL_SIZE))
    wall_n, _ = blood_pool.wet_maps(61, blood_pool.WALL_RELIEF, blood_pool.WALL_SPECULAR, blood_pool.WALL_SMOOTHNESS)
    wall_normal = save_dds('Live/Wall_n.dds', wet(wall_n, blood_pool.SIZE, WALL_SIZE))
    # Each slot's own file. The plugin swaps in a live texture of its own; until then (or if it
    # cannot) the file shows the finished mark, so nothing is ever missing.
    for i in range(WOUND_SLOTS):
        diffuse = save_dds('Live/Wound%02d_d.dds' % i, soak[-1])
        decal_nif('Decals/LiveWound%02d.nif' % i, diffuse, wound_normal, volatile=True, geometry=grid(8), radius=1.6)
    for i in range(GASH_SLOTS):
        save_dds('Live/Gash%02d_d.dds' % i, cuts[-1])
    for i in range(POOL_SLOTS):
        diffuse = save_dds('Live/Pool%02d_d.dds' % i, pool[-1])
        decal_nif('Decals/LivePool%02d.nif' % i, diffuse, pool_normal, gloss=60.0, volatile=True, geometry=grid(8), radius=0.8)
    for i in range(WALL_SLOTS):
        diffuse = save_dds('Live/Wall%02d_d.dds' % i, wall[-1])
        decal_nif('Decals/LiveWall%02d.nif' % i, diffuse, wall_normal, gloss=50.0)
    print('live slots: %d wounds, %d pools, %d walls, %d gashes' % (WOUND_SLOTS, POOL_SLOTS, WALL_SLOTS, GASH_SLOTS))

    # Water splash: surface blood, a soft ragged blob --------------------------------------------
    size = 128
    yy, xx = np.mgrid[0:size, 0:size]
    u, v = (xx + 0.5) / size * 2 - 1, (yy + 0.5) / size * 2 - 1
    r, ang = np.sqrt(u * u + v * v), np.arctan2(v, u)
    rng = np.random.default_rng(11)
    wob = sum(a * np.sin(k * ang + rng.random() * 6.283) for k, a in ((3, 0.08), (5, 0.06), (9, 0.04), (14, 0.02)))
    alpha = np.clip((0.78 + wob - r) / 0.25, 0, 1) ** 1.5
    splash_n = save_dds('Water/Splash_n.dds', flat_normal())
    for suffix, matrix, gain in BLOODS:
        rgb = (70, 3, 4) if matrix is None else tint((70, 3, 4), matrix, gain * 0.7)
        tex = np.zeros((size, size, 4), np.uint8)
        tex[..., :3] = rgb
        tex[..., 3] = np.clip(alpha * 0.9 * 255, 0, 255).astype(np.uint8)
        diffuse = save_dds('Water/Splash%s_d.dds' % suffix, tex)
        decal_nif('Water/Splash%s.nif' % suffix, diffuse, splash_n, glow=diffuse if suffix == 'Glow' else None, gloss=80.0)

    # Ribbon: a strip the plugin bends along the blade's path every frame -------------------------
    rows = ribbon_thickness()
    thick = np.array(rows, np.float32)
    along = (np.arange(thick.shape[1]) + 0.5) / thick.shape[1]
    fade = np.where(along < 0.3, 1.0, np.maximum(0.0, 1.0 - (along - 0.3) / 0.7) ** 0.9)[None, :]
    ralpha = np.clip((thick - 0.04) / 0.22, 0, 1) * fade
    shade = 1.0 - 0.3 * np.minimum(1.0, thick)
    ribbon_n = save_dds('Ribbon/Ribbon_n.dds', flat_normal())
    verts, normals, uvs, tris = [], [], [], []
    for i in range(RIBBON_SEGMENTS):
        for side in (0.0, 1.0):
            verts.append((0.0, float(i), side))
            normals.append((0.0, 0.0, 1.0))
            uvs.append((i / (RIBBON_SEGMENTS - 1), side))
    for i in range(RIBBON_SEGMENTS - 1):
        a = i * 2
        tris += [(a, a + 1, a + 2), (a + 1, a + 3, a + 2)]
    for suffix, matrix, gain in BLOODS:
        rgb = np.array(DROP_RGB if matrix is None else tint(DROP_RGB, matrix, gain * 0.6), np.float32)
        tex = np.zeros(thick.shape + (4,), np.uint8)
        tex[..., :3] = np.clip(rgb[None, None, :] * shade[..., None], 0, 255).astype(np.uint8)
        tex[..., 3] = np.clip(ralpha * 255, 0, 255).astype(np.uint8)
        diffuse = save_dds('Ribbon/Ribbon%s_d.dds' % suffix, tex)
        props = [nif.pp_shader(diffuse, ribbon_n, glow=diffuse if suffix == 'Glow' else None), nif.material('PERibbon', 60.0, (0.35, 0.9, 0.2) if suffix == 'Glow' else None),
                 nif.alpha(), nif.double_sided()]
        write('Ribbon%s.nif' % suffix, nif.node('PERibbon', [nif.shape('Ribbon', verts, normals, uvs, tris, props, volatile=True, tangents=False, radius=200.0)]))
    print('water, ribbon: done')

    import make_sounds
    make_sounds.build(OUT)
    import make_esp
    make_esp.build(OUT)
    print('assets written to', OUT)


if __name__ == '__main__':
    main()
