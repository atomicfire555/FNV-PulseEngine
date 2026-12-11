#!/usr/bin/env python3
# Pulse Engine - Blood Overhaul, New Vegas port. GPL-3.0-or-later, see LICENSE.
"""Writes PulseEngine.esp: the records the engine needs to fly Pulse Engine's drops as real projectiles.

  PROJ  one per drop record (Pulse Engine's speeds, gravities and meshes) and blood (red, insect, glow)
  WEAP  PE_BloodDrop: the drops' source weapon. No damage, no dismemberment, silent; it only carries
        the impact data set
  IPDS  PE_DropImpacts: every material -> PE_DropNoImpact
  IPCT  PE_DropNoImpact: no decal and an empty model. The engine paints nothing itself: the plugin
        hears each landing through ShowOff NVSE's OnProjectileImpact event and places the decal
        Pulse Engine would choose (pe_proj.h)
  TXST  one per decal shape and blood, for the engine decals the plugin places
  MISC  PE_MCM: the item that lists the mod in The Mod Configuration Menu

Form IDs are fixed; src/pe_proj.h mirrors them. Record layouts follow xEdit's FNV definitions.

Usage: python make_esp.py <output folder>
"""
import os
import struct
import sys

MASTER = b'FalloutNV.esm'
MOD = 0x01000000  # our records' load-order byte: one master, so we are index 1

ID_IPCT, ID_IPDS, ID_WEAP, ID_MISC = 0x800, 0x801, 0x802, 0x803
PROJ_BASE, TXST_BASE = 0x900, 0xA00
BLOODS = ('', 'Insect', 'Glow')

# Pulse Engine's projectile records: (name, speed, gravity, mesh). Must match kProjSlots in pe_proj.h.
PROJECTILES = (
    ('FlyerSlow', 620.0, 0.8, 'DropletsHeavy'),
    ('FlyerMedium', 760.0, 0.8, 'DropletsMedium'),
    ('FlyerFast', 900.0, 0.8, 'DropletsFine'),
    ('DripHeavy', 70.0, 1.2, 'DripsHeavy'),
    ('DripFine', 110.0, 1.0, 'DripsFine'),
    ('BouncerSlow', 90.0, 1.0, 'BouncersSlow'),
    ('BouncerFast', 150.0, 1.0, 'BouncersFast'),
    ('MeleeBouncerSlow', 90.0, 1.0, 'BouncersSlow'),
    ('MeleeBouncerFast', 150.0, 1.0, 'BouncersFast'),
    ('WeaponDripThin', 190.0, 1.0, 'FountainThin'),
    ('WeaponDripFine', 260.0, 1.0, 'FountainFine'),
    ('FountainThin', 190.0, 1.0, 'FountainThin'),
    ('FountainFine', 260.0, 1.0, 'FountainFine'),
    ('StumpSlow', 70.0, 1.0, 'StumpThick'),
    ('StumpFast', 110.0, 1.0, 'StumpThick'),
    ('StumpPainter', 90.0, 1.0, 'StumpThick'),
    ('PoolPainter', 260.0, 1.0, 'StumpThick'),
    ('Splash', 100.0, 1.0, 'BouncersSlow'),
)
FLYER_RANGE = 15000.0

# Decal shapes: (stem, count, (min, max) size). Must match the order in pe_proj.h (kTxstShapes).
SHAPES = (('Dot', 3, (4.0, 14.0)), ('DotBig', 2, (40.0, 64.0)), ('Splat', 8, (36.0, 66.0)),
          ('Heavy', 4, (78.0, 120.0)), ('Stump', 4, (17.0, 34.0)))


def zstr(s):
    return (s if isinstance(s, bytes) else s.encode('ascii')) + b'\0'


def sub(tag, data):
    return tag + struct.pack('<H', len(data)) + data


def record(tag, form_id, body, flags=0):
    return tag + struct.pack('<IIIIHH', len(body), flags, form_id, 0, 15, 0) + body


def group(tag, records):
    data = b''.join(records)
    return b'GRUP' + struct.pack('<I', 24 + len(data)) + tag + struct.pack('<IHHHH', 0, 0, 0, 0, 0) + data


OBND = sub(b'OBND', b'\0' * 12)


def dodt(lo, hi, depth=16.0):
    # min/max width, min/max height, depth, shininess, parallax scale, passes, flags (alpha blending),
    # unused, colour
    return sub(b'DODT', struct.pack('<6ffBB2x4B', lo, hi, lo, hi, depth, 0.0, 0.0, 0, 0x02, 255, 255, 255, 0))


def txst_records():
    out = []
    for b, suffix in enumerate(BLOODS):
        index = 0
        for stem, count, (lo, hi) in SHAPES:
            for n in range(1, count + 1):
                fid = MOD | (TXST_BASE + b * 0x20 + index)
                body = (sub(b'EDID', zstr('PE_TX_%s%s%d' % (suffix, stem, n))) + OBND
                        + sub(b'TX00', zstr('PulseEngine\\Decals\\%s%s%d_d.dds' % (suffix, stem, n)))
                        + sub(b'TX01', zstr('PulseEngine\\Decals\\%s%d_n.dds' % (stem, n)))
                        + dodt(lo, hi) + sub(b'DNAM', struct.pack('<H', 0)))
                out.append(record(b'TXST', fid, body))
                index += 1
    return out


def ipct():
    data = struct.pack('<fIffII', 0.0, 0, 15.0, 0.0, 2, 1)  # no decal data, silent
    body = sub(b'EDID', zstr('PE_DropNoImpact')) + sub(b'MODL', zstr('PulseEngine\\Empty.nif')) + sub(b'DATA', data)
    return record(b'IPCT', MOD | ID_IPCT, body)


def ipds():
    body = sub(b'EDID', zstr('PE_DropImpacts')) + sub(b'DATA', struct.pack('<12I', *([MOD | ID_IPCT] * 12)))
    return record(b'IPDS', MOD | ID_IPDS, body)


def weap():
    data = struct.pack('<iifhB', 0, 1, 0.0, 0, 1)
    dnam = bytearray(204)
    struct.pack_into('<Iff', dnam, 0, 3, 1.0, 0.0)              # pistol (ballistic), anim mult, reach
    struct.pack_into('<BBBB', dnam, 12, 0x80, 255, 1, 0)        # non-playable, default grip, ammo use
    struct.pack_into('<I', dnam, 36, MOD | (PROJ_BASE + 0))     # projectile
    struct.pack_into('<BBBB', dnam, 40, 0, 255, 1, 0)           # VATS chance, attack anim, projectile count
    struct.pack_into('<II', dnam, 52, 3, 0x40)                  # on hit: no dismember / explode; not used in normal combat
    struct.pack_into('<ff', dnam, 60, 1.0, 1.0)                 # attack anim mult, fire rate
    struct.pack_into('<f', dnam, 88, 1.0)                       # attack shots / sec
    struct.pack_into('<f', dnam, 92, 1.0)                       # reload time
    struct.pack_into('<i', dnam, 104, 41)                       # skill: Guns
    struct.pack_into('<i', dnam, 120, -1)                       # resist type: none
    struct.pack_into('<I', dnam, 164, 255)                      # power attack override: default
    crdt = struct.pack('<H2xfB3xI', 0, 0.0, 0, 0)
    body = (sub(b'EDID', zstr('PE_BloodDrop')) + OBND + sub(b'FULL', zstr('Blood'))
            + sub(b'MODL', zstr('PulseEngine\\Empty.nif')) + sub(b'ETYP', struct.pack('<i', 2))
            + sub(b'INAM', struct.pack('<I', MOD | ID_IPDS))
            + sub(b'DATA', data) + sub(b'DNAM', bytes(dnam)) + sub(b'CRDT', crdt) + sub(b'VNAM', struct.pack('<I', 2)))
    return record(b'WEAP', MOD | ID_WEAP, body)


def proj_records():
    out = []
    for b, suffix in enumerate(BLOODS):
        for slot, (name, speed, gravity, mesh) in enumerate(PROJECTILES):
            data = bytearray(84)
            struct.pack_into('<HHfff', data, 0, 0, 1, gravity, speed, FLYER_RANGE)  # missile
            struct.pack_into('<I', data, 64, MOD | ID_WEAP)                         # default weapon source
            body = (sub(b'EDID', zstr('PE_Proj_%s%s' % (suffix, name))) + OBND
                    + sub(b'MODL', zstr('PulseEngine\\Projectiles\\%s%s.nif' % (suffix, mesh)))
                    + sub(b'DATA', bytes(data)) + sub(b'NAM1', b'\0') + sub(b'VNAM', struct.pack('<I', 2)))
            out.append(record(b'PROJ', MOD | (PROJ_BASE + b * 0x20 + slot), body))
    return out


def misc():
    body = (sub(b'EDID', zstr('PE_MCM')) + OBND + sub(b'FULL', zstr('Pulse Engine - Blood Overhaul'))
            + sub(b'DATA', struct.pack('<if', 1, 0.0)))
    return record(b'MISC', MOD | ID_MISC, body)


def build(out_dir):
    groups = [
        group(b'TXST', txst_records()),
        group(b'MISC', [misc()]),
        group(b'WEAP', [weap()]),
        group(b'PROJ', proj_records()),
        group(b'IPCT', [ipct()]),
        group(b'IPDS', [ipds()]),
    ]
    records = len(txst_records()) + 1 + 1 + len(proj_records()) + 1 + 1
    hedr = struct.pack('<fiI', 1.34, records + len(groups), 0xA80)
    header_body = (sub(b'HEDR', hedr) + sub(b'CNAM', zstr('atomicfire555 (Pulse Engine by Ethnet)'))
                   + sub(b'SNAM', zstr('Pulse Engine - Blood Overhaul, New Vegas port: blood drop projectiles, decals and the MCM entry. Needs PulseEngine.dll and ShowOff NVSE.'))
                   + sub(b'MAST', zstr(MASTER)) + sub(b'DATA', b'\0' * 8))
    data = record(b'TES4', 0, header_body) + b''.join(groups)
    os.makedirs(out_dir, exist_ok=True)
    path = os.path.join(out_dir, 'PulseEngine.esp')
    with open(path, 'wb') as f:
        f.write(data)
    print('esp: %s, %d records, %d bytes' % (path, records, len(data)))


if __name__ == '__main__':
    build(sys.argv[1])
