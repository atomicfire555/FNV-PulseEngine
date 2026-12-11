"""New Vegas file formats for the asset build: DXT5 DDS with mipmaps and Fallout 3 / New Vegas NIFs
(20.2.0.7, user 11, BS 34) through pyffi.

Taken from the Dynamic Bloodpool Framework New Vegas port's tools (make_assets.py, spray_assets.py,
GPL-3.0), which are known to load and render in game, including under Vegas Shaders.
"""
import math
import os
import struct

import numpy as np

VERSION, USER, USER2 = 0x14020007, 11, 34


def _mips(rgba):
    mips = [rgba]
    while mips[-1].shape[0] > 1 and mips[-1].shape[1] > 1:
        m = mips[-1].astype(np.float32)
        m = (m[0::2, 0::2] + m[1::2, 0::2] + m[0::2, 1::2] + m[1::2, 1::2]) / 4.0
        mips.append(np.clip(m + 0.5, 0, 255).astype(np.uint8))
    return mips


def _to565(c):
    c = c.astype(np.int32)
    return ((c[..., 0] >> 3) << 11) | ((c[..., 1] >> 2) << 5) | (c[..., 2] >> 3)


def _from565(v):
    r = ((v >> 11) & 31) * 255 // 31
    g = ((v >> 5) & 63) * 255 // 63
    b = (v & 31) * 255 // 31
    return np.stack([r, g, b], -1).astype(np.int32)


def bc3_encode(img):
    """DXT5 / BC3 encode an HxWx4 uint8 image (any size; padded to 4x4 blocks)."""
    h, w, _ = img.shape
    ph, pw = (h + 3) // 4 * 4, (w + 3) // 4 * 4
    pad = np.zeros((ph, pw, 4), np.uint8)
    pad[:h, :w] = img
    if ph != h: pad[h:, :w] = img[-1:, :]
    if pw != w: pad[:, w:] = pad[:, w - 1:w]
    bh, bw = ph // 4, pw // 4
    blocks = pad.reshape(bh, 4, bw, 4, 4).transpose(0, 2, 1, 3, 4).reshape(bh, bw, 16, 4).astype(np.int32)

    # alpha: 8-value mode (a0 > a1)
    a = blocks[..., 3]
    a0 = a.max(-1); a1 = a.min(-1)
    a0 = np.where(a0 == a1, np.minimum(a0 + 1, 255), a0)
    a1 = np.where(a0 == a1, a1 - 1, a1).clip(0, 255)
    pal_a = np.stack([a0, a1] + [((7 - k) * a0 + k * a1) // 7 for k in range(1, 7)], -1)  # code 0..7
    ai = np.abs(a[..., :, None] - pal_a[..., None, :]).argmin(-1)
    abits = np.zeros(ai.shape[:2], np.uint64)
    for i in range(16):
        abits |= ai[..., i].astype(np.uint64) << np.uint64(3 * i)

    # colour: 4-colour mode, bounding-box endpoints inset slightly
    rgb = blocks[..., :3]
    mx = rgb.max(-2); mn = rgb.min(-2)
    inset = (mx - mn) // 16
    c0 = _to565((mx - inset).clip(0, 255)); c1 = _to565((mn + inset).clip(0, 255))
    swap = c0 < c1
    c0, c1 = np.where(swap, c1, c0), np.where(swap, c0, c1)
    same = c0 == c1
    e0, e1 = _from565(c0), _from565(c1)
    pal_c = np.stack([e0, e1, (2 * e0 + e1) // 3, (e0 + 2 * e1) // 3], -2)  # bh,bw,4,3
    d = ((rgb[..., :, None, :] - pal_c[..., None, :, :]) ** 2).sum(-1)
    ci = d.argmin(-1)
    ci = np.where(same[..., None], 0, ci)
    cbits = np.zeros(ci.shape[:2], np.uint64)
    for i in range(16):
        cbits |= ci[..., i].astype(np.uint64) << np.uint64(2 * i)

    out = np.zeros((bh, bw, 16), np.uint8)
    out[..., 0] = a0; out[..., 1] = a1
    for k in range(6):
        out[..., 2 + k] = ((abits >> np.uint64(8 * k)) & np.uint64(0xFF)).astype(np.uint8)
    out[..., 8] = c0 & 0xFF; out[..., 9] = c0 >> 8
    out[..., 10] = c1 & 0xFF; out[..., 11] = c1 >> 8
    for k in range(4):
        out[..., 12 + k] = ((cbits >> np.uint64(8 * k)) & np.uint64(0xFF)).astype(np.uint8)
    return out.tobytes()


def bc3_decode(data, w, h):
    """Reference decoder (used to verify the encoder)."""
    bw, bh = (w + 3) // 4, (h + 3) // 4
    b = np.frombuffer(data[:bw * bh * 16], np.uint8).reshape(bh, bw, 16).astype(np.int64)
    a0, a1 = b[..., 0], b[..., 1]
    pal_a = np.stack([a0, a1] + [((7 - k) * a0 + k * a1) // 7 for k in range(1, 7)], -1)
    abits = sum(b[..., 2 + k].astype(np.uint64) << np.uint64(8 * k) for k in range(6))
    c0 = b[..., 8] | (b[..., 9] << 8); c1 = b[..., 10] | (b[..., 11] << 8)
    e0, e1 = _from565(c0), _from565(c1)
    pal_c = np.stack([e0, e1, (2 * e0 + e1) // 3, (e0 + 2 * e1) // 3], -2)
    cbits = sum(b[..., 12 + k].astype(np.uint64) << np.uint64(8 * k) for k in range(4))
    img = np.zeros((bh * 4, bw * 4, 4), np.int64)
    for i in range(16):
        ai = ((abits >> np.uint64(3 * i)) & np.uint64(7)).astype(np.int64)
        ci = ((cbits >> np.uint64(2 * i)) & np.uint64(3)).astype(np.int64)
        y, x = divmod(i, 4)
        img[y::4, x::4, 3] = np.take_along_axis(pal_a, ai[..., None], -1)[..., 0]
        img[y::4, x::4, :3] = np.take_along_axis(pal_c, ci[..., None, None].repeat(3, -1), -2)[..., 0, :]
    return img[:h, :w].astype(np.uint8)


def write_dds_dxt5(path, rgba):
    """DXT5 DDS with a full mip chain (the format vanilla New Vegas textures use)."""
    h, w, _ = rgba.shape
    mips = _mips(rgba)
    DDSD_CAPS, DDSD_HEIGHT, DDSD_WIDTH, DDSD_PIXELFORMAT, DDSD_MIPMAPCOUNT, DDSD_LINEARSIZE = 0x1, 0x2, 0x4, 0x1000, 0x20000, 0x80000
    flags = DDSD_CAPS | DDSD_HEIGHT | DDSD_WIDTH | DDSD_PIXELFORMAT | DDSD_MIPMAPCOUNT | DDSD_LINEARSIZE
    linear = max(1, (w + 3) // 4) * max(1, (h + 3) // 4) * 16
    header = struct.pack('<4sIIIIIII44x', b'DDS ', 124, flags, h, w, linear, 0, len(mips))
    header += struct.pack('<II4sIIIII', 32, 0x4, b'DXT5', 0, 0, 0, 0, 0)  # DDPF_FOURCC
    header += struct.pack('<IIII4x', 0x1000 | 0x8 | 0x400000, 0, 0, 0)
    assert len(header) == 128
    with open(path, 'wb') as f:
        f.write(header)
        for m in mips:
            f.write(bc3_encode(m))


def set_bits(bitstruct, value):
    """Sets a pyffi bit struct from an int (every field is one bit, LSB first)."""
    for i, attr in enumerate(bitstruct._get_filtered_attribute_list()):
        setattr(bitstruct, attr.name, (value >> i) & 1)



class Nif:
    def __init__(self, N, version, user, user2, set_bits):
        self.N, self.V, self.U, self.U2, self.set_bits = N, version, user, user2, set_bits

    def node(self, name, children=(), billboard=False):
        N = self.N
        n = N.NiNode()
        n.name = name.encode('ascii')
        n.flags = 14
        n.scale = 1.0
        n.rotation.set_identity()
        n.num_children = len(children)
        n.children.update_size()
        for i, c in enumerate(children):
            n.children[i] = c
        return n

    def write(self, path, root):
        N = self.N
        nif = N.Data(version=self.V, user_version=self.U, user_version_2=self.U2)
        nif.roots = [root]
        nif.header.export_info.creator = b'PulseEngine-NV make_assets.py'
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, 'wb') as f:
            nif.write(f)

    def shape(self, name, verts, normals, uvs, tris, props, volatile=False, colors=None, tangents=True, radius=None):
        N = self.N
        data = N.NiTriShapeData()
        nv = len(verts)
        data.num_vertices = nv
        data.has_vertices = True
        data.vertices.update_size()
        for i, (x, y, z) in enumerate(verts):
            data.vertices[i].x, data.vertices[i].y, data.vertices[i].z = x, y, z
        data.has_normals = True
        data.normals.update_size()
        for i, (x, y, z) in enumerate(normals):
            data.normals[i].x, data.normals[i].y, data.normals[i].z = x, y, z
        data.has_vertex_colors = True
        data.vertex_colors.update_size()
        for i, c in enumerate(data.vertex_colors):
            col = colors[i] if colors else (1.0, 1.0, 1.0, 1.0)
            c.r, c.g, c.b, c.a = col
        data.num_uv_sets = 1
        data.uv_sets.update_size()
        for i, (uu, vv) in enumerate(uvs):
            data.uv_sets[0][i].u, data.uv_sets[0][i].v = uu, vv
        cx = sum(v[0] for v in verts) / nv; cy = sum(v[1] for v in verts) / nv; cz = sum(v[2] for v in verts) / nv
        data.center.x, data.center.y, data.center.z = cx, cy, cz
        data.radius = radius if radius else max(math.sqrt((x - cx) ** 2 + (y - cy) ** 2 + (z - cz) ** 2) for x, y, z in verts) * 1.05
        data.consistency_flags = 0x8000 if volatile else 0x4000  # CT_VOLATILE / CT_STATIC
        data.keep_flags = 0
        data.compress_flags = 0
        data.num_triangles = len(tris)
        data.num_triangle_points = len(tris) * 3
        data.has_triangles = True
        data.triangles.update_size()
        for i, (a, b, c) in enumerate(tris):
            data.triangles[i].v_1, data.triangles[i].v_2, data.triangles[i].v_3 = a, b, c
        shape = N.NiTriShape()
        shape.name = name.encode('ascii')
        shape.flags = 14
        shape.scale = 1.0
        shape.rotation.set_identity()
        shape.data = data
        shape.num_properties = len(props)
        shape.properties.update_size()
        for i, p in enumerate(props):
            shape.properties[i] = p
        if tangents:
            tsd = N.NiBinaryExtraData()
            tsd.name = b'Tangent space (binormal & tangent vectors)'
            tsd.binary_data = b''.join(struct.pack('<fff', 1.0, 0.0, 0.0) for _ in range(nv)) + \
                b''.join(struct.pack('<fff', 0.0, 1.0, 0.0) for _ in range(nv))
            shape.num_extra_data_list = 1
            shape.extra_data_list.update_size()
            shape.extra_data_list[0] = tsd
        return shape

    def pp_shader(self, diffuse, normal, glow=None, alpha=True, zwrite=False):
        N = self.N
        ts = N.BSShaderTextureSet()
        ts.num_textures = 6
        ts.textures.update_size()
        ts.textures[0] = diffuse.encode('ascii')
        ts.textures[1] = normal.encode('ascii')
        if glow:
            ts.textures[2] = glow.encode('ascii')
        sh = N.BSShaderPPLightingProperty()
        sh.shader_type = 1
        if alpha:
            f1 = (1 << 0) | (1 << 3) | (1 << 6) | (1 << 19) | (1 << 26) | (1 << 30) | (1 << 31)  # as the pools (decal flag included)
        else:
            f1 = (1 << 0) | (1 << 30) | (1 << 31)  # specular, shadow map, zbuffer test
        if glow:
            f1 |= (1 << 29)
        self.set_bits(sh.shader_flags, f1)
        self.set_bits(sh.shader_flags_2, (1 << 5) | (1 if zwrite else 0))
        sh.environment_map_scale = 1.0
        sh.texture_clamp_mode = 3
        sh.texture_set = ts
        return sh

    def nolight_shader(self, texture):
        N = self.N
        sh = N.BSShaderNoLightingProperty()
        sh.shader_type = 33  # SHADER_NOLIGHTING
        self.set_bits(sh.shader_flags, (1 << 3) | (1 << 31))  # vertex alpha, zbuffer test
        self.set_bits(sh.shader_flags_2, 1 << 5)               # vertex colours
        sh.environment_map_scale = 1.0
        sh.texture_clamp_mode = 3
        sh.file_name = texture.encode('ascii')
        sh.falloff_start_angle = 1.0
        sh.falloff_stop_angle = 0.0
        sh.falloff_start_opacity = 1.0
        sh.falloff_stop_opacity = 1.0
        return sh

    def material(self, name, gloss, emissive=None, alpha=1.0):
        N = self.N
        m = N.NiMaterialProperty()
        m.name = name.encode('ascii')
        m.specular_color.r = m.specular_color.g = m.specular_color.b = 1.0
        if emissive:
            m.emissive_color.r, m.emissive_color.g, m.emissive_color.b = emissive
        m.glossiness = gloss
        m.alpha = alpha
        m.emit_multi = 1.0
        return m

    def alpha(self, flags=4845, threshold=4):
        a = self.N.NiAlphaProperty()
        a.flags = flags
        a.threshold = threshold
        return a

    def double_sided(self):
        s = self.N.NiStencilProperty()
        s.flags = 19840  # draw both faces (the value vanilla double-sided meshes use)
        s.stencil_ref = 0
        s.stencil_mask = 0xFFFFFFFF
        return s


def quad(x0, x1, y0, y1, u0, u1, v0, v1):
    """Quad in the XY plane facing +Z. v runs with -Y (pool convention)."""
    verts = [(x0, y0, 0.0), (x1, y0, 0.0), (x1, y1, 0.0), (x0, y1, 0.0)]
    uvs = [(u0, v1), (u1, v1), (u1, v0), (u0, v0)]
    tris = [(0, 1, 2), (0, 2, 3)]
    normals = [(0.0, 0.0, 1.0)] * 4
    return verts, normals, uvs, tris


