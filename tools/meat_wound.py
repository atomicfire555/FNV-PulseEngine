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

"""A bullet wound for bodies, built from the game's own meatcap gore textures.

Reads the MeatcapGore01 colour and normal maps from the texture archive, decodes them, and shapes
them into a round wound: a pit, a ring of raw flesh with wet blood running over it, and a soaked
edge fading into whatever was hit. A gloss map makes the wet parts catch the light.
"""
import math
import random
import struct
import zlib

MEAT_ARCHIVE = "Fallout4 - Textures1.ba2"
MEAT_COLOUR = "Textures\\Gore\\MeatcapGore01_d.DDS"
MEAT_NORMAL = "Textures\\Gore\\MeatcapGore01_n.DDS"
DXGI_BC1 = 71
DXGI_BC5 = 83

# Radii of the wound's parts, in texture widths.
PIT = 0.08
FLESH = 0.24
STAIN = 0.34

# Pushes the meatcap toward the bright, wet red of a fresh stump. Lighter than before, because
# many wounds together on dark clothing read as black.
FLESH_TINT = (1.55, 0.92, 0.92)

# Fresh blood running over the flesh: its colour, and how much of the flesh it covers.
FILM_COLOUR = (0.36, 0.025, 0.03)
FILM_COVER = 0.3

# Gloss map values, as (specular strength, smoothness) from 0 to 1.
GLOSS_FILM = (0.95, 0.95)
GLOSS_FLESH = (0.5, 0.6)
GLOSS_PIT = (0.5, 0.7)
GLOSS_STAIN = (0.75, 0.85)


def read_texture(archive_path, wanted):
    """Returns (width, height, DXGI format, top mip bytes) from a DX10 texture archive."""
    with open(archive_path, "rb") as archive:
        magic, _, kind, count, names_offset = struct.unpack("<4sI4sIQ", archive.read(24))
        if magic != b"BTDX" or kind != b"DX10":
            raise ValueError(f"{archive_path} is not a texture archive")
        records = []
        for _ in range(count):
            header = struct.unpack("<I4sIBBHHHBBH", archive.read(24))
            chunks = [struct.unpack("<QIIHHI", archive.read(24)) for _ in range(header[4])]
            records.append((header, chunks))
        archive.seek(names_offset)
        names = archive.read()

        position = 0
        for header, chunks in records:
            length = struct.unpack_from("<H", names, position)[0]
            name = names[position + 2:position + 2 + length].decode("latin1")
            position += 2 + length
            if name.lower() != wanted.lower():
                continue
            offset, packed, unpacked = chunks[0][0], chunks[0][1], chunks[0][2]
            archive.seek(offset)
            data = archive.read(packed or unpacked)
            data = zlib.decompress(data) if packed else data
            return header[7], header[6], header[9], data
    raise ValueError(f"{wanted} not found in {archive_path}")


def decode_bc1(data, width, height):
    """Rows of (r, g, b) floats from BC1 blocks."""
    pixels = [[(0.0, 0.0, 0.0)] * width for _ in range(height)]
    blocks_wide = width // 4
    for index in range(width * height // 16):
        c0, c1, bits = struct.unpack_from("<HHI", data, index * 8)
        colours = [(((c >> 11) & 31) / 31.0, ((c >> 5) & 63) / 63.0, (c & 31) / 31.0) for c in (c0, c1)]
        if c0 > c1:
            colours.append(tuple((2 * a + b) / 3 for a, b in zip(colours[0], colours[1])))
            colours.append(tuple((a + 2 * b) / 3 for a, b in zip(colours[0], colours[1])))
        else:
            colours.append(tuple((a + b) / 2 for a, b in zip(colours[0], colours[1])))
            colours.append((0.0, 0.0, 0.0))
        bx, by = index % blocks_wide * 4, index // blocks_wide * 4
        for pixel in range(16):
            pixels[by + pixel // 4][bx + pixel % 4] = colours[(bits >> (pixel * 2)) & 3]
    return pixels


def decode_bc4(block):
    a0, a1 = block[0], block[1]
    bits = int.from_bytes(block[2:8], "little")
    if a0 > a1:
        values = [a0, a1] + [((7 - i) * a0 + i * a1) / 7 for i in range(1, 7)]
    else:
        values = [a0, a1] + [((5 - i) * a0 + i * a1) / 5 for i in range(1, 5)] + [0, 255]
    return [values[(bits >> (pixel * 3)) & 7] / 255.0 for pixel in range(16)]


def decode_bc5(data, width, height):
    """Rows of unit normals (x, y, z) from BC5 blocks holding x and y."""
    normals = [[(0.0, 0.0, 1.0)] * width for _ in range(height)]
    blocks_wide = width // 4
    for index in range(width * height // 16):
        red = decode_bc4(data[index * 16:index * 16 + 8])
        green = decode_bc4(data[index * 16 + 8:index * 16 + 16])
        bx, by = index % blocks_wide * 4, index // blocks_wide * 4
        for pixel in range(16):
            nx, ny = red[pixel] * 2.0 - 1.0, green[pixel] * 2.0 - 1.0
            normals[by + pixel // 4][bx + pixel % 4] = (nx, ny, math.sqrt(max(0.0, 1.0 - nx * nx - ny * ny)))
    return normals


def value_noise(seed):
    rng = random.Random(seed)
    grid = [[rng.random() for _ in range(33)] for _ in range(33)]

    def sample(x, y, frequency):
        gx, gy = (x + 0.5) * frequency, (y + 0.5) * frequency
        ix, iy = int(gx) % 32, int(gy) % 32
        fx, fy = gx - int(gx), gy - int(gy)
        fx, fy = fx * fx * (3 - 2 * fx), fy * fy * (3 - 2 * fy)
        top = grid[iy][ix] * (1 - fx) + grid[iy][ix + 1] * fx
        bottom = grid[iy + 1][ix] * (1 - fx) + grid[iy + 1][ix + 1] * fx
        return top * (1 - fy) + bottom * fy

    return lambda x, y: sample(x, y, 7.0) * 0.6 + sample(x, y, 17.0) * 0.4


def smoothstep(edge0, edge1, value):
    t = max(0.0, min(1.0, (value - edge0) / (edge1 - edge0)))
    return t * t * (3 - 2 * t)


def mix(a, b, t):
    return tuple(x + (y - x) * t for x, y in zip(a, b))


def build(data_folder, size, seed):
    """Returns rows of (r, g, b, a), rows of unit normals and rows of (specular, gloss)."""
    width, height, fmt, data = read_texture(data_folder / MEAT_ARCHIVE, MEAT_COLOUR)
    if fmt != DXGI_BC1:
        raise ValueError(f"unexpected meat colour format {fmt}")
    meat = decode_bc1(data, width, height)
    nwidth, nheight, nfmt, ndata = read_texture(data_folder / MEAT_ARCHIVE, MEAT_NORMAL)
    if nfmt != DXGI_BC5:
        raise ValueError(f"unexpected meat normal format {nfmt}")
    meat_normals = decode_bc5(ndata, nwidth, nheight)

    noise = value_noise(seed)
    film_noise = value_noise(seed + 50)
    colour_rows, normal_rows, gloss_rows = [], [], []
    for row in range(size):
        colours, normals, glosses = [], [], []
        for column in range(size):
            x = (column + 0.5) / size - 0.5
            y = (row + 0.5) / size - 0.5
            distance = math.hypot(x, y) * (1.0 + (noise(x, y) - 0.5) * 0.35)

            # The raw flesh is the meatcap texture itself, read across the wound.
            u, v = x * 0.8 + 0.5, y * 0.8 + 0.5
            flesh = tuple(min(1.0, c * t) for c, t in zip(meat[int(v * (height - 1))][int(u * (width - 1))], FLESH_TINT))
            meat_normal = meat_normals[int(v * (nheight - 1))][int(u * (nwidth - 1))]

            # Liquid blood pools in patches, more of it toward the pit it runs out of.
            wet = smoothstep(0.62 - FILM_COVER * 0.3, 0.7 - FILM_COVER * 0.3, film_noise(x, y) + (FLESH - distance) * 0.6)

            if distance < PIT:
                depth = distance / PIT
                colour = mix(tuple(c * (0.15 + 0.5 * depth) for c in flesh), FILM_COLOUR, 0.3 * depth)
                slope = depth ** 2 * 0.45
                angle = math.atan2(y, x)
                normal = (-math.cos(angle) * slope, -math.sin(angle) * slope, 1.0)
                gloss = GLOSS_PIT
                alpha = 1.0
            elif distance < FLESH:
                across = (distance - PIT) / (FLESH - PIT)
                raw = tuple(c * (0.85 + 0.3 * across) for c in flesh)
                colour = mix(raw, FILM_COLOUR, wet * 0.85)
                # Liquid smooths the surface it covers.
                normal = mix(meat_normal, (0.0, 0.0, 1.0), wet * 0.8)
                gloss = mix(GLOSS_FLESH, GLOSS_FILM, wet)
                alpha = 1.0
            else:
                across = min(1.0, (distance - FLESH) / (STAIN - FLESH))
                colour = tuple(c * (1.0 - 0.25 * across) for c in FILM_COLOUR)
                normal = (meat_normal[0] * (1.0 - across) * 0.3, meat_normal[1] * (1.0 - across) * 0.3, 1.0)
                gloss = GLOSS_STAIN
                alpha = max(0.0, 1.0 - across) ** 0.8

            alpha *= max(0.0, min(1.0, (0.47 - max(abs(x), abs(y))) * 40.0))
            length = math.sqrt(sum(c * c for c in normal))
            colours.append((colour[0], colour[1], colour[2], alpha))
            normals.append(tuple(c / length for c in normal))
            glosses.append(gloss)
        colour_rows.append(colours)
        normal_rows.append(normals)
        gloss_rows.append(glosses)
    return colour_rows, normal_rows, gloss_rows
