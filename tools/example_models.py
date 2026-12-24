# SPDX-License-Identifier: MS-PL
"""Meshes as the example scripts make them, and a writer of glTF for them. Counter-clockwise is the outside, +Y is up."""
import base64, json, math, random, struct

def add(a, b): return tuple(x + y for x, y in zip(a, b))
def sub(a, b): return tuple(x - y for x, y in zip(a, b))
def times(a, k): return tuple(x * k for x in a)
def cross(a, b): return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])
def unit(a):
    size = math.sqrt(sum(x * x for x in a)) or 1.0
    return times(a, 1 / size)

def noise(x, y, z, seed=0):
    """Between -1 and 1, smooth, the same for the same place."""
    def at(i, j, k):
        h = (i * 374761393 + j * 668265263 + k * 2147483647 + seed * 1274126177) & 0xffffffff
        h = ((h ^ (h >> 13)) * 1274126177) & 0xffffffff
        return ((h ^ (h >> 16)) & 0xffff) / 32767.5 - 1
    i, j, k = math.floor(x), math.floor(y), math.floor(z)
    ease = lambda t: t * t * (3 - 2 * t)
    u, v, w = ease(x - i), ease(y - j), ease(z - k)
    mix = lambda a, b, t: a + (b - a) * t
    return mix(mix(mix(at(i, j, k), at(i + 1, j, k), u), mix(at(i, j + 1, k), at(i + 1, j + 1, k), u), v),
               mix(mix(at(i, j, k + 1), at(i + 1, j, k + 1), u), mix(at(i, j + 1, k + 1), at(i + 1, j + 1, k + 1), u), v), w)

class Part:
    """Triangles of one material. Texture coordinates come from the place, `scale` units to a picture."""
    def __init__(self, scale=2.0): self.rows, self.indices, self.known, self.scale = [], [], {}, scale
    def vertex(self, p, n, uv):
        key = tuple(round(v, 4) for v in (*p, *n, *uv))
        if key not in self.known: self.known[key] = len(self.rows); self.rows.append(key)
        return self.known[key]
    def triangle(self, a, b, c, normals=None, uvs=None):
        flat = unit(cross(sub(b, a), sub(c, a)))
        if uvs is None:
            across = max(range(3), key=lambda i: abs(flat[i]))
            pick = {0: lambda p: (p[2], -p[1]), 1: lambda p: (p[0], p[2]), 2: lambda p: (p[0], -p[1])}[across]
            uvs = [times(pick(p), 1 / self.scale) for p in (a, b, c)]
        for p, n, uv in zip((a, b, c), normals or (flat,) * 3, uvs): self.indices.append(self.vertex(p, n, uv))
    def quad(self, a, b, c, d, uvs=None):
        self.triangle(a, b, c, uvs=uvs and (uvs[0], uvs[1], uvs[2])); self.triangle(a, c, d, uvs=uvs and (uvs[0], uvs[2], uvs[3]))
    def box(self, centre, size):
        x, y, z = (s / 2 for s in size)
        p = lambda i, j, k: add(centre, (i * x, j * y, k * z))
        for a, b, c, d in (((-1, -1, 1), (1, -1, 1), (1, 1, 1), (-1, 1, 1)), ((1, -1, -1), (-1, -1, -1), (-1, 1, -1), (1, 1, -1)), ((1, -1, 1), (1, -1, -1), (1, 1, -1), (1, 1, 1)),
                           ((-1, -1, -1), (-1, -1, 1), (-1, 1, 1), (-1, 1, -1)), ((-1, 1, 1), (1, 1, 1), (1, 1, -1), (-1, 1, -1)), ((-1, -1, -1), (1, -1, -1), (1, -1, 1), (-1, -1, 1))):
            self.quad(p(*a), p(*b), p(*c), p(*d))
    def lathe(self, rings, sides=16, inwards=False, smooth=True):
        """Rings (height, radius) from below, round the Y axis."""
        at = lambda y, r, s: (math.sin(2 * math.pi * s / sides) * r, y, math.cos(2 * math.pi * s / sides) * r)
        for (y0, r0), (y1, r1) in zip(rings, rings[1:]):
            slope = (r0 - r1) / (y1 - y0) if y1 != y0 else 0
            for s in range(sides):
                corners = [at(y0, r0, s), at(y0, r0, s + 1), at(y1, r1, s + 1), at(y1, r1, s)]
                normals = [unit((c[0], slope * max(r0, r1), c[2])) if y1 != y0 else (0, 1 if r1 < r0 else -1, 0) for c in (at(0, max(r0, r1), k) for k in (s, s + 1, s + 1, s))]
                round_ = 2 * math.pi * max(r0, r1) / self.scale
                uvs = [(round_ * s / sides, -y0 / self.scale), (round_ * (s + 1) / sides, -y0 / self.scale), (round_ * (s + 1) / sides, -y1 / self.scale), (round_ * s / sides, -y1 / self.scale)]
                if y1 == y0: uvs = [times((c[0], c[2]), 1 / self.scale) for c in corners]
                for t in ((0, 1, 2), (0, 2, 3)):
                    if len({corners[i] for i in t}) < 3: continue
                    if inwards: t = t[::-1]
                    ns = [times(normals[i], -1 if inwards else 1) for i in t] if smooth else None
                    self.triangle(*(corners[i] for i in t), normals=ns, uvs=[uvs[i] for i in t])

def ball(steps=1):
    """Corners and triangles of a sphere of triangles all alike."""
    g = (1 + math.sqrt(5)) / 2
    points = [unit(p) for p in ((-1, g, 0), (1, g, 0), (-1, -g, 0), (1, -g, 0), (0, -1, g), (0, 1, g), (0, -1, -g), (0, 1, -g), (g, 0, -1), (g, 0, 1), (-g, 0, -1), (-g, 0, 1))]
    faces = [(0, 11, 5), (0, 5, 1), (0, 1, 7), (0, 7, 10), (0, 10, 11), (1, 5, 9), (5, 11, 4), (11, 10, 2), (10, 7, 6), (7, 1, 8), (3, 9, 4), (3, 4, 2), (3, 2, 6), (3, 6, 8), (3, 8, 9), (4, 9, 5), (2, 4, 11), (6, 2, 10), (8, 6, 7), (9, 8, 1)]
    for _ in range(steps):
        cut, made = {}, []
        def middle(a, b):
            key = (min(a, b), max(a, b))
            if key not in cut: cut[key] = len(points); points.append(unit(add(points[a], points[b])))
            return cut[key]
        for a, b, c in faces:
            ab, bc, ca = middle(a, b), middle(b, c), middle(c, a)
            made += [(a, ab, ca), (b, bc, ab), (c, ca, bc), (ab, bc, ca)]
        faces = made
    return points, faces

def write_gltf(path, parts, materials):
    """@param parts {material: Part}. @param materials {material: glTF of it without its name}, with `texture` for a picture beside it."""
    data, views, accessors, images = bytearray(), [], [], []
    def put(values, code, kind, component, count, bounds=None):
        data.extend(b'\0' * (-len(data) % 4))
        views.append({'buffer': 0, 'byteOffset': len(data), 'byteLength': len(values) * struct.calcsize(code)}); data.extend(struct.pack(f'<{len(values)}{code}', *values))
        accessors.append({'bufferView': len(views) - 1, 'componentType': component, 'count': count, 'type': kind, **(bounds or {})})
        return len(accessors) - 1
    single = lambda v: struct.unpack('<f', struct.pack('<f', v))[0]
    primitives, made = [], []
    for name, part in parts.items():
        if not part.indices: continue
        columns = list(zip(*(row[:3] for row in part.rows)))
        bounds = {'min': [single(min(c)) for c in columns], 'max': [single(max(c)) for c in columns]}
        count, wide = len(part.rows), len(part.rows) > 65535
        primitives.append({'attributes': {'POSITION': put([v for r in part.rows for v in r[:3]], 'f', 'VEC3', 5126, count, bounds), 'NORMAL': put([v for r in part.rows for v in r[3:6]], 'f', 'VEC3', 5126, count),
                                          'TEXCOORD_0': put([v for r in part.rows for v in r[6:]], 'f', 'VEC2', 5126, count)},
                           'indices': put(part.indices, 'I' if wide else 'H', 'SCALAR', 5125 if wide else 5123, len(part.indices)), 'material': len(made)})
        look = dict(materials[name]); picture = look.pop('texture', None)
        look = {'name': name, 'pbrMetallicRoughness': {'baseColorFactor': [*look.pop('color', (1, 1, 1)), 1], 'metallicFactor': look.pop('metallic', 0), 'roughnessFactor': look.pop('roughness', 0.9)}, **look}
        if picture:
            if picture not in images: images.append(picture)
            look['pbrMetallicRoughness']['baseColorTexture'] = {'index': images.index(picture)}
        made.append(look)
    document = {'asset': {'version': '2.0', 'generator': 'CNA Studio tools/example_models.py'}, 'scene': 0, 'scenes': [{'nodes': [0]}], 'nodes': [{'name': path.stem, 'mesh': 0}],
                'meshes': [{'name': path.stem, 'primitives': primitives}], 'materials': made, 'accessors': accessors, 'bufferViews': views,
                'buffers': [{'byteLength': len(data), 'uri': 'data:application/octet-stream;base64,' + base64.b64encode(bytes(data)).decode()}]}
    if images: document.update(images=[{'uri': i} for i in images], textures=[{'source': k} for k in range(len(images))])
    path.write_text(json.dumps(document, separators=(',', ':')) + '\n')
    return sum(len(p.indices) // 3 for p in parts.values())
