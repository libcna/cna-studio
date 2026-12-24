#!/usr/bin/env python3
# SPDX-License-Identifier: MS-PL
"""Makes the models, pictures and sounds of Beacon and lays out its scenes. Needs Pillow and NumPy.

    python3 Tools/make-content.py [assets|scenes]

Everything it makes belongs to this repository. The scenes are ordinary ones: open them in CNA Studio and go on there.
Running this again with `scenes` would undo what was done to them.
"""
import subprocess, sys
from pathlib import Path
import numpy
from PIL import Image, ImageDraw, ImageFilter

HERE = Path(__file__).resolve().parent.parent
TOOLS = HERE.parent.parent / 'tools'
sys.dont_write_bytecode = True
sys.path.insert(0, str(TOOLS))
import example_content
from example_content import *
from example_models import *
begin(HERE, 'Beacon', '0b7e4c1a-5a0f-5b52-8c0e-3f6a7d2b9e10')
PAINT.update(plain=[38, 62, 74, 255], highlighted=[32, 132, 140, 255], pressed=[22, 100, 110, 255], fill=[64, 176, 176, 255])

# --- pictures -------------------------------------------------------------------------------------
def save(image, name, **settings):
    path = HERE / 'Assets' / name
    image.save(path, optimize=True); sidecar(path, 'Texture2D', 'CNA.TextureImporter', settings)

def grain(size, cells, seed):
    """Noise that goes on without a seam, from 0 to 1."""
    made, total = numpy.zeros((size, size)), 0
    for octave in range(5):
        n = cells * 2 ** octave
        if n > size: break
        grid = numpy.random.default_rng(seed + octave).random((n, n)); at = numpy.arange(size) * n / size
        i = at.astype(int); t = at - i; t = t * t * (3 - 2 * t); j = (i + 1) % n
        rows = grid[i] * (1 - t)[:, None] + grid[j] * t[:, None]
        made += (rows[:, i] * (1 - t) + rows[:, j] * t) / 2 ** octave; total += 1 / 2 ** octave
    return made / total
def surface(name, dark, light, cells, seed, lines=None):
    n = numpy.clip((grain(256, cells, seed) - 0.5) * 1.8 + 0.5, 0, 1)[..., None]
    pixels = numpy.array(dark) * (1 - n) + numpy.array(light) * n
    if lines is not None: pixels = pixels * lines[..., None]
    save(Image.fromarray(numpy.clip(pixels, 0, 255).astype('uint8')), f'Textures/{name}.png', wrapMode='Wrap', filterMode='Linear', generateMipmaps=True)

def sky(name, night):
    wide, high = 1024, 512
    up = numpy.linspace(1, -1, high)[:, None] * numpy.pi / 2; round_ = numpy.linspace(-numpy.pi, numpy.pi, wide, endpoint=False)[None, :]
    x, y, z = numpy.sin(round_) * numpy.cos(up), numpy.sin(up) * numpy.ones_like(round_), -numpy.cos(round_) * numpy.cos(up)
    zenith, edge, ground = ((8, 12, 34), (26, 34, 66), (6, 10, 20)) if night else ((58, 96, 150), (246, 176, 128), (60, 84, 96))
    t = numpy.clip(y, 0, 1)[..., None] ** 0.55
    pixels = numpy.array(edge) * (1 - t) + numpy.array(zenith) * t
    pixels = numpy.where(y[..., None] < 0, numpy.array(edge) * 0.6 + (numpy.array(ground) - numpy.array(edge) * 0.6) * numpy.clip(-y * 6, 0, 1)[..., None], pixels)
    sun = numpy.array(unit((0.55, 0.28, -0.78)) if not night else unit((-0.5, 0.5, -0.7)))
    near = x * sun[0] + y * sun[1] + z * sun[2]
    if night:
        rng = numpy.random.default_rng(3); stars = (rng.random((high, wide)) > 0.9985) & (y > 0.02)
        pixels[stars] = 235; pixels = pixels + (numpy.clip((near - 0.9985) * 4000, 0, 1) * 210)[..., None]
    else:
        pixels = pixels + (numpy.clip(near, 0, 1) ** 40 * 90)[..., None] * numpy.array((1, 0.8, 0.55)) + (numpy.clip((near - 0.9975) * 900, 0, 1) * 255)[..., None]
        flat = numpy.clip(y, 0.04, 1); cloud = grain(512, 6, 11)
        u = ((x / flat * 0.12) % 1 * 511).astype(int); v = ((z / flat * 0.12) % 1 * 511).astype(int)
        c = (numpy.clip((cloud[v, u] - 0.5) * 5, 0, 1) * numpy.clip((y - 0.06) * 6, 0, 1))[..., None] * 0.55
        pixels = pixels * (1 - c) + numpy.array((255, 226, 206)) * c
    save(Image.fromarray(numpy.clip(pixels, 0, 255).astype('uint8')), f'Textures/{name}.png', wrapMode='Clamp', filterMode='Linear')
    path = HERE / 'Assets/Textures' / f'{name}.cnaenv'
    path.write_text(json.dumps({'formatVersion': 1, 'name': name, 'panorama': ident(name + '.png')}, indent=2) + '\n'); sidecar(path, 'EnvironmentMap', 'CNA.EnvironmentMapImporter')

def pictures():
    surface('grass', (58, 92, 46), (124, 150, 74), 8, 1); surface('sand', (196, 170, 124), (232, 210, 164), 16, 2); surface('rock', (88, 84, 86), (146, 138, 134), 6, 3)
    rows, across = numpy.mgrid[0:256, 0:256]
    planks = numpy.where((rows % 64 < 3) | ((across + (rows // 64 % 2) * 128) % 256 < 3), 0.5, 1.0) * (0.9 + 0.1 * numpy.sin(rows * 0.9))
    surface('wood', (118, 80, 48), (166, 122, 78), 4, 4, planks)
    bricks = numpy.where((rows % 32 < 2) | ((across + (rows // 32 % 2) * 32) % 64 < 2), 0.72, 1.0)
    surface('plaster', (206, 200, 190), (238, 234, 226), 8, 5, bricks)
    sky('Evening', False); sky('Night', True)
    for name, face, rim in (('panel.png', (14, 26, 34, 232), (84, 150, 152, 255)), ('button.png', (255, 255, 255, 255), None)):
        image = Image.new('RGBA', (24, 24)); draw = ImageDraw.Draw(image); draw.rounded_rectangle((0, 0, 23, 23), 6, fill=face, outline=rim)
        save(image, 'Sprites/' + name, wrapMode='Clamp')
    image = Image.new('RGBA', (128, 128)); draw = ImageDraw.Draw(image)
    draw.polygon([(64 + 52 * math.sin(math.pi * k / 3), 64 - 52 * math.cos(math.pi * k / 3)) for k in range(6)], fill=(30, 60, 70, 255), outline=(150, 230, 226, 255), width=8)
    draw.polygon([(72, 26), (44, 70), (62, 70), (54, 104), (86, 56), (66, 56)], fill=(160, 255, 236, 255))
    save(image.resize((64, 64), Image.LANCZOS), 'Sprites/cell.png', wrapMode='Clamp')

# --- models ---------------------------------------------------------------------------------------
LOOKS = {'Grass': {'texture': '../Textures/grass.png'}, 'Sand': {'texture': '../Textures/sand.png'}, 'Rock': {'texture': '../Textures/rock.png'}, 'Wood': {'texture': '../Textures/wood.png'},
         'Wall': {'texture': '../Textures/plaster.png'}, 'Red': {'texture': '../Textures/plaster.png', 'color': (0.72, 0.16, 0.12)}, 'Leaves': {'color': (0.13, 0.27, 0.14)}, 'Dark': {'color': (0.05, 0.06, 0.08), 'metallic': 0.4, 'roughness': 0.6},
         'Metal': {'color': (0.35, 0.4, 0.44), 'metallic': 0.8, 'roughness': 0.4}, 'Light': {'color': (0.2, 0.8, 0.75), 'emissiveFactor': (0.35, 1.0, 0.9), 'roughness': 0.3}, 'Glass': {'color': (0.95, 0.85, 0.6), 'emissiveFactor': (0.35, 0.28, 0.14), 'roughness': 0.2}}
def model(name, **parts):
    path = HERE / 'Assets/Models' / (name + '.gltf')
    count = write_gltf(path, {k: p for k, p in parts.items()}, LOOKS); sidecar(path, 'Model', 'CNA.ModelImporter'); print(f'{name}: {count} triangles')

smooth = lambda a, b, x: (lambda t: t * t * (3 - 2 * t))(min(max((x - a) / (b - a), 0), 1))
LIGHTHOUSE, HUT, CAVE = (2, -24), (-22, 2), (24.2, 4)
def height(x, z):
    """Of the island over the sea, in metres."""
    round_, away = math.atan2(z, x), math.hypot(x, z)
    shore = 41 + 4 * math.sin(3 * round_ + 1) + 2.5 * math.sin(5 * round_)
    land = -3 + 4.4 * smooth(shore, shore - 13, away)
    land += 0.45 * noise(x / 7, 0, z / 7, 1) * smooth(shore, shore - 12, away)
    hill = math.hypot(x - LIGHTHOUSE[0], z - LIGHTHOUSE[1]); land += 5.2 * smooth(17, 6, hill)
    # A cliff in the east, and the cave in it.
    land += 7.5 * smooth(24, 27, x + 1.2 * noise(0, 0, z / 4, 2)) * smooth(17, 11, abs(z - 4)) * smooth(43, 36, away)
    home = math.hypot(x - HUT[0], z - HUT[1]); land += (1.6 - land) * smooth(7, 4, home)
    return land

def island():
    parts, step, reach = {'Sand': Part(4), 'Grass': Part(5), 'Rock': Part(5)}, 1.25, 48.75
    count = int(2 * reach / step); at = lambda i: -reach + i * step
    heights = [[height(at(i), at(k)) for i in range(-1, count + 2)] for k in range(-1, count + 2)]
    def corner(i, k):
        h = lambda a, b: heights[b + 1][a + 1]
        return (at(i), h(i, k), at(k)), unit((h(i - 1, k) - h(i + 1, k), 2 * step, h(i, k - 1) - h(i, k + 1)))
    for k in range(count):
        for i in range(count):
            a, b, c, d = corner(i, k), corner(i, k + 1), corner(i + 1, k + 1), corner(i + 1, k)
            if max(p[0][1] for p in (a, b, c, d)) < -2.8: continue
            for three in ((a, b, c), (a, c, d)):
                low, steep = min(p[0][1] for p in three), min(p[1][1] for p in three)
                if steep < 0.72: parts['Rock'].triangle(*(p[0] for p in three), normals=[p[1] for p in three]); continue
                # The sand ends where the ground is so high, not at the next corner.
                over = [p[0][1] - 0.75 - 0.25 * noise(p[0][0] / 2.5, 0, p[0][2] / 2.5, 9) for p in three]
                for name, sign in (('Sand', -1), ('Grass', 1)):
                    cut = []
                    for n in range(3):
                        p, q, a_, b_ = three[n], three[(n + 1) % 3], over[n] * sign, over[(n + 1) % 3] * sign
                        if a_ >= 0: cut.append(p)
                        if (a_ > 0) != (b_ > 0) and a_ != b_: t = a_ / (a_ - b_); cut.append(tuple(add(times(u, 1 - t), times(v, t)) for u, v in zip(p, q)))
                    for n in range(1, len(cut) - 1): parts[name].triangle(cut[0][0], cut[n][0], cut[n + 1][0], normals=[unit(cut[0][1]), unit(cut[n][1]), unit(cut[n + 1][1])])
    model('Island', **parts)

def boulder(seed, stretch):
    points, faces = ball(2); part = Part(2)
    points = [tuple(p[i] * stretch[i] * (1 + 0.28 * noise(*(c * 1.7 + seed * 9 for c in p), seed)) for i in range(3)) for p in points]
    for face in faces: part.triangle(*(points[i] for i in face))
    return part

def cave():
    """From a map: '#' is rock, '~' has no floor for a long way down."""
    rows, size, top = CAVE_MAP, 3.0, 4.6
    rock, floor = Part(3), Part(3)
    open_ = lambda i, k: 0 <= k < len(rows) and 0 <= i < len(rows[k]) and rows[k][i] != '#'
    deep = lambda i, k: rows[k][i] == '~'
    def shaken(p):
        # The same place moves the same way in every sheet, so they stay closed; the edge of the floor does not move.
        much = 0.45 * min(abs(p[1]), 1.0)
        return tuple(c + much * noise(p[0] * 0.8, p[1] * 0.8, p[2] * 0.8, 5 + n) for n, c in enumerate(p))
    def sheet(part, origin, right, up, cuts=4):
        for a in range(cuts):
            for b in range(cuts):
                p = [shaken(add(origin, add(times(right, (a + i) / cuts), times(up, (b + j) / cuts)))) for i, j in ((0, 0), (1, 0), (1, 1), (0, 1))]
                part.triangle(p[0], p[1], p[2]); part.triangle(p[0], p[2], p[3])
    for k, row in enumerate(rows):
        for i, c in enumerate(row):
            if c == '#': continue
            x, z, bottom = i * size, k * size, -7.0 if c == '~' else 0.0
            # The floor is walked on, so it is nearly even; walls and ceiling are not.
            sheet(floor, (x, bottom, z + size), (size, 0, 0), (0, 0, -size))
            sheet(rock, (x, top, z), (size, 0, 0), (0, 0, size))
            for di, dk, from_, right in ((0, -1, (x, 0, z), (size, 0, 0)), (0, 1, (x + size, 0, z + size), (-size, 0, 0)), (-1, 0, (x, 0, z + size), (0, 0, -size)), (1, 0, (x + size, 0, z), (0, 0, size))):
                if not open_(i + di, k + dk): low, high = bottom, top
                elif deep(i, k) and not deep(i + di, k + dk): low, high = bottom, 0.0
                else: continue
                # Cut at the floor's height in the shaft too, so that both walls have the same corners.
                for from_y, to_y in ((low, high),) if low == 0.0 or high == 0.0 else ((low, 0.0), (0.0, high)): sheet(rock, add(from_, (0, from_y, 0)), right, (0, to_y - from_y, 0))
    model('Cave', Rock=rock, Sand=floor)

def models():
    island(); cave()
    trunk, leaves = Part(1), Part(1); trunk.lathe([(-0.4, 0.2), (1.4, 0.13)], 7)
    for low, high, wide in ((0.9, 2.7, 1.25), (1.8, 3.6, 1.0), (2.7, 4.7, 0.7)): leaves.lathe([(low, wide * 0.92), (low, wide), (high, 0.0)], 9, smooth=False); leaves.lathe([(low, 0.0), (low, wide * 0.92)], 9)
    model('Pine', Wood=trunk, Leaves=leaves)
    model('Boulder', Rock=boulder(1, (1.0, 0.75, 0.9))); model('Pillar', Rock=boulder(4, (0.9, 1.7, 0.95)))
    arch, dark = Part(2), Part(2)
    for seed, (at, stretch) in enumerate((((-1.9, 1.2, 0), (0.9, 1.9, 1.0)), ((1.9, 1.2, 0), (0.95, 1.8, 1.0)), ((0, 3.3, -0.1), (2.6, 0.8, 1.1)))):
        for a, b, c in (boulder(seed + 7, stretch).indices[n:n + 3] for n in range(0, 960, 3)):
            rows = boulder_rows(seed + 7, stretch); arch.triangle(*(add(rows[i][:3], at) for i in (a, b, c)))
    dark.quad((-1.9, -0.3, -0.2), (1.9, -0.3, -0.2), (1.9, 3.2, -0.2), (-1.9, 3.2, -0.2)); model('Mouth', Rock=arch, Dark=dark)
    wall, red, metal, glass, black = Part(2), Part(2), Part(1), Part(1), Part(1)
    radius = lambda y: 2.9 - y * 0.075
    for band in range(5): (red if band % 2 else wall).lathe([(band * 2.6 - (0.6 if band == 0 else 0), radius(band * 2.6)), (band * 2.6 + 2.6, radius(band * 2.6 + 2.6))], 24)
    metal.lathe([(13.0, 1.9), (13.0, 2.9), (13.25, 2.9), (13.25, 1.2)], 24, smooth=False); glass.lathe([(13.25, 1.25), (15.0, 1.25)], 12)
    for s in range(12): metal.box((math.sin(s * math.pi / 6) * 2.75, 13.7, math.cos(s * math.pi / 6) * 2.75), (0.08, 0.9, 0.08))
    metal.lathe([(14.1, 2.72), (14.1, 2.8), (14.18, 2.8), (14.18, 2.72), (14.1, 2.72)], 24, smooth=False); red.lathe([(15.0, 1.0), (15.0, 1.7), (16.4, 0.0)], 24, smooth=False)
    black.box((0, 1.1, 2.86), (1.3, 2.2, 0.25)); metal.box((0, 2.3, 2.86), (1.7, 0.2, 0.4)); model('Lighthouse', Wall=wall, Red=red, Metal=metal, Glass=glass, Dark=black)
    wall, red, wood = Part(2), Part(2), Part(1); wall.box((0, 1.1, 0), (4.4, 2.8, 3.4)); wood.box((0.9, 1.0, 1.72), (1.0, 2.0, 0.1)); wood.box((-1.1, 1.4, 1.72), (0.9, 0.8, 0.1))
    a, b, c = 2.6, 2.1, 1.3
    for s in (1, -1): corners = [(-a, 2.4, s * b), (a, 2.4, s * b), (a, 2.4 + c, 0), (-a, 2.4 + c, 0)]; red.quad(*(corners if s > 0 else corners[::-1])); red.quad(*(tuple(add(p, (0, -0.12, 0)) for p in (corners[::-1] if s > 0 else corners))))
    for s in (1, -1): three = [(s * 2.2, 2.4, 1.7), (s * 2.2, 2.4, -1.7), (s * 2.2, 3.5, 0)]; wall.triangle(*(three if s > 0 else three[::-1]))
    model('Hut', Wall=wall, Red=red, Wood=wood)
    wall, wood, metal = Part(2), Part(1.5), Part(1); wall.lathe([(-0.5, 5.0), (12.5, 4.4)], 32, inwards=True); wall.lathe([(12.5, 0.0), (12.5, 4.5)], 32, inwards=False)
    wood.lathe([(0.0, 5.05), (0.0, 0.0)], 32); model('Tower', Wall=wall, Wood=wood)
    metal, light = Part(1), Part(1)
    for y in (-0.32, 0.26): metal.lathe([(y, 0.0), (y, 0.2), (y + 0.06, 0.2), (y + 0.06, 0.0)], 6, smooth=False)
    light.lathe([(-0.26, 0.14), (0.26, 0.14)], 6, smooth=False); model('Cell', Metal=metal, Light=light)
    metal, light, glass = Part(1), Part(1), Part(1); metal.lathe([(0.0, 0.0), (0.0, 0.8), (0.25, 0.8), (0.4, 0.5), (0.9, 0.45), (1.0, 0.7), (1.1, 0.7), (1.1, 0.0)], 12, smooth=False)
    glass.lathe([(1.1, 0.42), (1.5, 0.55), (1.9, 0.42), (1.9, 0.0)], 12); metal.lathe([(1.9, 0.0), (1.9, 0.5), (2.15, 0.0)], 12, smooth=False); model('Machine', Metal=metal, Glass=glass)
    can, dark = Part(1), Part(1); can.lathe([(0.0, 0.0), (0.0, 0.14), (0.26, 0.14), (0.34, 0.05), (0.42, 0.05), (0.42, 0.0)], 12, smooth=False); dark.box((0.16, 0.18, 0), (0.05, 0.16, 0.04)); model('OilCan', Red=can, Dark=dark)
    for name, shade in (('Explorer', '0.85,0.32,0.12'), ('Keeper', '0.16,0.42,0.52')):
        subprocess.run([sys.executable, str(TOOLS / 'make-example-robot.py'), str(HERE / 'Assets/Models' / (name + '.gltf')), shade], check=True); sidecar(HERE / 'Assets/Models' / (name + '.gltf'), 'Model', 'CNA.ModelImporter')
_rows = {}
def boulder_rows(seed, stretch):
    if seed not in _rows: _rows[seed] = boulder(seed, stretch).rows
    return _rows[seed]

def material(name, **values):
    path = HERE / 'Assets/Materials' / (name + '.cnamaterial')
    path.write_text(json.dumps({'formatVersion': 1, 'name': name, **values}, indent=1) + '\n'); sidecar(path, 'Material', 'CNA.MaterialImporter')

# --- sounds ---------------------------------------------------------------------------------------
def hiss(seconds, softness, seed, swell=0.0):
    rng, last, count = random.Random(seed), 0.0, int(seconds * RATE); made = []
    for i in range(count + RATE // 2):
        last += (rng.uniform(-1, 1) - last) * softness; made.append(last * (1 - swell + swell * math.sin(math.pi * i / count) ** 2))
    # The end goes over into the beginning.
    fade = RATE // 2
    return [made[i] * min(i / fade, 1) + (made[count + i] * (1 - i / fade) if i < fade else 0) for i in range(count)]
def sounds():
    sound('step.wav', [s * math.exp(-i / RATE * 45) for i, s in enumerate(hiss(0.12, 0.25, 1))], 0.3); sound('jump.wav', sweep(0.2, 180, 340, 'triangle', 8), 0.3)
    sound('cell.wav', sum((sweep(0.16, f, f * 1.01, 'sine', 5) for f in (523, 784, 1046, 1568)), []), 0.4); sound('talk.wav', sum((sweep(0.07, f, f * 0.9, 'triangle', 5) for f in (330, 392, 294, 349)), []), 0.35)
    sound('lever.wav', [a + b for a, b in zip(sweep(0.25, 180, 90, 'square', 14), noise_burst(0.25, 18))], 0.35); sound('door.wav', [a * 0.4 + b for a, b in zip(sweep(1.6, 60, 45, 'triangle', 1.2), hiss(1.6, 0.08, 3))], 0.5)
    sound('splash.wav', [s * math.exp(-i / RATE * 5) for i, s in enumerate(hiss(0.8, 0.5, 4))], 0.4); sound('beacon.wav', [a + 0.6 * b + 0.4 * c for a, b, c in zip(sweep(2.5, 110, 220, 'sine', 0.8), sweep(2.5, 165, 330, 'sine', 0.8), sweep(2.5, 440, 660, 'sine', 1.2))], 0.5)
    sound('sea.wav', hiss(6.0, 0.06, 5, 0.6), 0.35); sound('drip.wav', sweep(0.09, 900, 1500, 'sine', 30) + [0.0] * int(1.7 * RATE) + sweep(0.08, 1100, 1700, 'sine', 30) + [0.0] * int(2.3 * RATE), 0.3)
    sound('music-island.wav', tune(8, 72, [(50, 57, 62), (55, 59, 62), (57, 61, 64), (50, 54, 57), (47, 54, 59), (55, 59, 62), (52, 55, 59), (57, 61, 64)],
          [(0, 74, 1.5), (2, 78, 1), (3, 76, 1), (4, 74, 3), (8, 73, 1), (9, 76, 2), (12, 74, 3), (16, 71, 1.5), (18, 74, 1.5), (20, 79, 2), (22, 78, 1.5), (24, 76, 2), (27, 71, 1), (28, 73, 3)]), 0.3)
    sound('music-cave.wav', tune(4, 60, [(45, 52, 57), (43, 50, 55), (41, 48, 53), (40, 47, 52)], [(1, 69, 1), (3, 64, 1), (6, 67, 1.5), (9, 65, 1), (11, 60, 1), (14, 64, 2)]), 0.3)
def noise_burst(seconds, decay): return example_content.noise(seconds, decay)

# --- scenes ---------------------------------------------------------------------------------------
CAVE_MAP = ['#...#######..###',
            '#...#...~~~...##',
            '#.......~~~...##',
            '#...#...~~~...##',
            '#...#######..###',
            '#...#######..###',
            '################']
class Scene(example_content.Scene):
    """Its places on the window count from above, as they do in a scene whose Y goes down."""
    def add(self, name, at=(0, 0, 0), **more): return super().add(name, (at[0], -at[1]) if 'UiElement' in more else at, **more)
def shape(kind, color, material=None, shadows=True): return {'shape': kind, 'color': color, 'castShadows': shadows, **({'material': Asset(material + '.cnamaterial')} if material else {})}
def label(scene, parent, name, at, broad, tall, anchor, words, size, align="Center", **more): return scene.add(name, at, parent=parent, UiElement=element(broad, tall, anchor), Text={**text(words, size, align), **more})

def common(scene, place, clip, noise_clip, camera_at):
    """The player, the camera and all that lies on the window."""
    robot = scene.add('Explorer', place, turn=180, ModelRenderer={'model': Asset('Explorer.gltf')}, ModelAnimation={'clip': 'Idle'}, CapsuleCollider={'radius': 0.28, 'height': 1.75, 'center': [0, 0.875, 0]}, Character={'smooth': True}, E_Explorer={})
    noises(scene, robot, 'step', 'jump', 'splash', 'cell', 'talk')
    scene.add('Camera', camera_at, Camera={'projection': 'Perspective', 'fieldOfView': 55, 'nearPlane': 0.1, 'farPlane': 220, 'clearColor': [120, 150, 170, 255]}, AudioListener={}, E_OrbitCamera={'target': robot})
    music(scene, clip)
    scene.add('Around', AudioSource={'clip': Asset(noise_clip), 'playOnAwake': True, 'loop': True, 'volume': 0.6})
    hud = scene.add('Hud', UiElement=element(100, 100, stretch='Both'), E_Hud={})
    strip = scene.add('Strip', (20, 14), parent=hud, UiElement=element(780, 48, 'TopLeft'), UiImage={**PANEL, 'color': [255, 255, 255, 170]}); label(scene, strip, 'Goal', (16, 0), 750, 34, 'Left', '', 21, 'Left')
    cells = scene.add('Cells', (-20, 14), parent=hud, UiElement=element(170, 48, 'TopRight'), UiLayout={'direction': 'Row', 'padding': [0, 0], 'spacing': 8})
    for k in range(3): scene.add(f'Cell {k + 1}', parent=cells, UiElement=element(48, 48), UiImage={'texture': Asset('cell.png')})
    label(scene, hud, 'Prompt', (0, -56), 700, 36, 'Bottom', '', 22)
    talk = scene.add('Talk', (0, -40), parent=hud, enabled=False, UiElement=element(820, 130, 'Bottom'), UiImage=PANEL)
    label(scene, talk, 'Said', (0, -12), 760, 80, 'Center', '', 21, width=760); label(scene, talk, 'Next', (0, 46), 760, 24, 'Center', 'E or A', 15, color=[140, 190, 190, 255])
    pause = scene.add('Pause', parent=hud, enabled=False, UiElement=element(380, 430), UiImage=PANEL, UiLayout={'gather': 'Middle', 'spacing': 12})
    label(scene, pause, 'Pause Title', (0, 0), 300, 44, 'Center', 'Paused', 30); button(scene, pause, 'Resume', 'Go on', True); slider(scene, pause, 'volume.Music', 'Music'); slider(scene, pause, 'volume.Sounds', 'Sounds'); slider(scene, pause, 'look', 'Looking')
    scene.add('Jump Key', parent=pause, UiElement=element(300, 40), UiImage={'texture': Asset('button.png'), 'border': 8, 'color': PAINT['plain']}, UiButton={'highlighted': PAINT['highlighted'], 'pressed': PAINT['pressed']}, Text=text('', 18)); button(scene, pause, 'Leave', 'Back to the menu')
    return robot

def cell(scene, kind, at, enabled=True):
    made = scene.add(f'Power Cell', at, enabled=enabled, scale=1.3, ModelRenderer={'model': Asset('Cell.gltf')}, E_Cell={'kind': kind}, E_Usable={'prompt': 'Take the power cell', 'reach': 1.9})
    scene.add('Shine', (0, 0.2, 0), parent=made, Light={'kind': 'Point', 'color': [90, 255, 230, 255], 'intensity': 2.0, 'range': 5}); return made
def portal(scene, name, at, prompt, target, arrival, reach=2.4): return scene.add(name, at, E_Portal={'scene': f'Scenes/{target}.cnascene', 'arrival': arrival}, E_Usable={'prompt': prompt, 'reach': reach}, AudioSource={'clip': Asset('door.wav'), 'volume': 0.6})
def spot(scene, name, at, turn): scene.add(name, at, turn=turn, Tags={'tags': ['Arrival']})
def crate(scene, at, size=0.9, mass=35, still=False, turn=0):
    scene.add('Crate', add(at, (0, size / 2, 0)), scale=size, turn=turn, MeshRenderer=shape('Box', WHITE, 'Crate'), BoxCollider={'friction': 0.6}, **({} if still else {'RigidBody': {'mass': mass, 'smooth': True}}))
def scenery(scene):
    ground = scene.add('Island', ModelRenderer={'model': Asset('Island.gltf')}, ModelCollider={'friction': 0.8})
    scene.add('Sea', scale=(400, 1, 400), MeshRenderer=shape('Plane', WHITE, 'Sea', False)); scene.add('Lighthouse', (LIGHTHOUSE[0], height(*LIGHTHOUSE) - 0.1, LIGHTHOUSE[1]), ModelRenderer={'model': Asset('Lighthouse.gltf')}, ModelCollider={})
    scene.add('Hut', (HUT[0], 1.45, HUT[1]), turn=70, ModelRenderer={'model': Asset('Hut.gltf')}, ModelCollider={}); scene.add('Cave Mouth', (CAVE[0], height(CAVE[0] - 0.8, CAVE[1]) - 0.2, CAVE[1]), turn=-90, ModelRenderer={'model': Asset('Mouth.gltf')}, ModelCollider={})
    rng, placed = random.Random(8), []
    while len(placed) < 46:
        x, z = rng.uniform(-38, 38), rng.uniform(-38, 38); h = height(x, z)
        clear = min(math.hypot(x - LIGHTHOUSE[0], z - LIGHTHOUSE[1]) - 8, math.hypot(x - HUT[0], z - HUT[1]) - 6, math.hypot(x - CAVE[0], z - CAVE[1]) - 6, math.hypot(x - 10, z - 24) - 7,
                    abs(x) - 3.5 if z > -18 else 9, abs(z - 3 + x * 0.02) - 3.5)
        if h < 1.0 or clear < 0 or abs(height(x + 0.5, z) - h) > 0.3 or any(math.hypot(x - a, z - b) < 3 for a, b in placed): continue
        placed.append((x, z)); size = rng.uniform(0.85, 1.35)
        scene.add('Pine', (round(x, 2), round(h, 2), round(z, 2)), scale=round(size, 2), turn=rng.randrange(360), ModelRenderer={'model': Asset('Pine.gltf')}, CapsuleCollider={'radius': 0.24, 'height': 3.0, 'center': [0, 1.4, 0]})
    for x, z, size in ((-9, 30, 1.5), (8, 33, 1.0), (-31, 14, 1.8), (30, -14, 1.7), (-14, -30, 1.4), (19, 12, 1.2), (20, -4, 1.3), (-34, -8, 1.3)):
        scene.add('Boulder', (x, round(height(x, z), 2) + 0.1, z), scale=size, turn=(x * 37) % 360, ModelRenderer={'model': Asset('Boulder.gltf')}, ModelCollider={'convex': True})
    return ground

def sun(scene, color, intensity): scene.add('Sun', (0, 20, 0), turn=[-0.1387, 0.3112, 0.0459, 0.9390], Light={'kind': 'Directional', 'color': color, 'intensity': intensity})

def scenes():
    evening = {'ambientColor': [70, 78, 92, 255], 'environmentMap': Asset('Evening.cnaenv'), 'environmentIntensity': 0.9, 'fogEnabled': True, 'fogColor': [214, 172, 146, 255], 'fogStart': 60, 'fogEnd': 260}
    on = lambda x, z, up=0.0: (x, round(height(x, z) + up, 3), z)

    scene = Scene('Island', True, **evening); sun(scene, [255, 214, 168, 255], 2.6); scenery(scene); common(scene, on(0, 29, 0.1), 'music-island.wav', 'sea.wav', (0, 4, 34))
    for name, x, z, turn in (('Begin', 0, 29, 180), ('From Cave', 21.0, 4, -90), ('From Lighthouse', 2, -19.2, 0)): spot(scene, name, on(x, z, 0.1), turn)
    portal(scene, 'Cave Entrance', on(22.8, 4, 1.0), 'Go into the cave', 'Cave', 'From Island'); portal(scene, 'Lighthouse Door', (2, round(height(2, -21) + 1.0, 2), -20.6), 'Go into the lighthouse', 'Tower', 'From Island')
    # The first cell: on a pillar at the beach, with crates and rocks to climb.
    first = height(7.2, 24) + 0.7
    scene.add('Pillar', (11, round(first + 0.2, 2), 24), ModelRenderer={'model': Asset('Pillar.gltf')}, scale=1.25, ModelCollider={'convex': True}); scene.add('Ledge', (11, round(first + 2.25, 2), 24), scale=(2.0, 0.3, 2.0), turn=10, MeshRenderer=shape('Box', WHITE, 'Plank'), BoxCollider={})
    for step, x in enumerate((7.2, 8.3, 9.3)):
        top, foot = first + 0.8 * step, height(x, 24) - 0.3
        scene.add(f'Step {step + 1}', (x, round((top + foot) / 2, 3), 24), scale=(1.0, round(top - foot, 3), 1.6), MeshRenderer=shape('Box', WHITE, 'Crate'), BoxCollider={})
    cell(scene, 'shore', (11, round(first + 3.0, 2), 24))
    # The second lies in the cave. The third has the keeper, who would like his oil can back.
    keeper = scene.add('Keeper', on(-17.2, 4.4, 0.02), turn=90, ModelRenderer={'model': Asset('Keeper.gltf')}, ModelAnimation={'clip': 'Idle'}, CapsuleCollider={'radius': 0.3, 'height': 1.75, 'center': [0, 0.875, 0]}, Character={'smooth': True}, E_Keeper={}, E_Usable={'prompt': 'Talk to the keeper', 'reach': 2.6})
    scene.add('Oil Can', on(-20, -22, 0.02), scale=1.5, ModelRenderer={'model': Asset('OilCan.gltf')}, E_OilCan={}, E_Usable={'prompt': 'Take the oil can', 'reach': 1.9})
    crate(scene, on(-5, 25), turn=20); crate(scene, on(-6.2, 24.6), 0.7, 20, turn=50); crate(scene, on(-19, 6.4), 0.8, 25, turn=10)
    scene.write()

    scene = Scene('Cave', True, ambientColor=[84, 90, 106, 255], showSky=False, lightFromEnvironment=False)
    robot = common(scene, (5.0, 0.05, 4.5), 'music-cave.wav', 'drip.wav', (5, 3, 8)); scene.add('Lantern', (0.4, 1.3, -0.5), parent=robot, Light={'kind': 'Point', 'color': [255, 220, 170, 255], 'intensity': 2.2, 'range': 7})
    scene.add('Cave', ModelRenderer={'model': Asset('Cave.gltf'), 'castShadows': False}, ModelCollider={'friction': 0.8}); spot(scene, 'From Island', (5.0, 0.05, 4.5), 90)
    scene.add('Daylight', (3.3, 1.3, 4.5), scale=(0.1, 2.6, 2.0), MeshRenderer=shape('Box', WHITE, 'Glow', False)); scene.add('Day', (4.0, 2.0, 4.5), Light={'kind': 'Point', 'color': [255, 214, 170, 255], 'intensity': 2.2, 'range': 9})
    portal(scene, 'Way Out', (3.6, 1.0, 4.5), 'Go out', 'Island', 'From Cave', 1.6)
    # A lever on a ledge too high to jump on, and a crate to stand on.
    scene.add('Ledge', (5.0, 0.9, 16.4), scale=(3.8, 1.8, 2.6), MeshRenderer=shape('Box', WHITE, 'Stone'), BoxCollider={}); crate(scene, (5.5, 0.02, 11.0), 1.0, 30)
    door = scene.add('Door', (12.9, 1.7, 7.5), scale=(0.35, 3.4, 3.2), MeshRenderer=shape('Box', WHITE, 'Plank'), BoxCollider={}, AudioSource={'clip': Asset('door.wav')}, E_Door={'flag': 'cave.door', 'rise': 3.3})
    lever = scene.add('Lever', (5.0, 1.8, 16.9), E_Lever={'flag': 'cave.door'}, E_Usable={'prompt': 'Pull the lever', 'reach': 1.8}, AudioSource={'clip': Asset('lever.wav')}); scene.add('Base', (0, 0.1, 0), parent=lever, scale=(0.5, 0.2, 0.3), MeshRenderer=shape('Box', [70, 80, 90, 255]))
    arm = scene.add('Arm', (0, 0.15, 0), parent=lever, turn=[0.3827, 0, 0, 0.9239]); scene.add('Handle', (0, 0.4, 0), parent=arm, scale=(0.08, 0.8, 0.08), MeshRenderer=shape('Cylinder', [180, 70, 50, 255])); scene.add('Knob', (0, 0.82, 0), parent=arm, scale=0.16, MeshRenderer=shape('Sphere', [230, 190, 90, 255]))
    # The gap, and what goes over it.
    scene.add('Raft', (25.6, -0.15, 7.5), scale=(2.6, 0.3, 2.6), MeshRenderer=shape('Box', WHITE, 'Plank'), BoxCollider={'friction': 1.0}, E_Platform={'by': [6.2, 0, 0], 'seconds': 4.5, 'rest': 1.5})
    scene.add('Water', (28.5, -5.6, 7.5), scale=(12, 1, 12), MeshRenderer=shape('Plane', WHITE, 'Sea', False)); cell(scene, 'cave', (39.5, 1.0, 5.0))
    for name, at, color in (('Lamp 1', (7.5, 3.2, 12.5), [255, 186, 110, 255]), ('Lamp 2', (18.0, 3.4, 7.5), [255, 186, 110, 255]), ('Lamp 3', (28.5, 3.8, 9.5), [110, 190, 255, 255]), ('Lamp 4', (36.5, 3.4, 8.0), [255, 186, 110, 255])):
        lamp = scene.add(name, at, Light={'kind': 'Point', 'color': color, 'intensity': 6.0, 'range': 14}, E_Flicker={}); scene.add('Bulb', parent=lamp, scale=0.22, MeshRenderer=shape('Sphere', color, 'Glow', False))
    scene.add('Drops', (28.5, 4.3, 7.5), ParticleEmitter={'rate': 6, 'lifetime': 1.6, 'speed': 0.1, 'area': [7, 0, 6], 'startSize': 0.05, 'endSize': 0.05, 'startColor': [150, 200, 255, 160], 'endColor': [150, 200, 255, 60], 'gravityScale': 0.6}); scene.write()

    scene = Scene('Tower', True, ambientColor=[124, 118, 112, 255], showSky=False, lightFromEnvironment=False)
    common(scene, (0, 0.05, 3.0), 'music-island.wav', 'sea.wav', (0, 3, 4)); scene.add('Tower', ModelRenderer={'model': Asset('Tower.gltf'), 'castShadows': False}, ModelCollider={'friction': 0.8}); spot(scene, 'From Island', (0, 0.05, 1.7), 180)
    scene.add('Door', (0, 1.1, 4.88), scale=(1.4, 2.2, 0.2), MeshRenderer=shape('Box', WHITE, 'Plank')); portal(scene, 'Way Out', (0, 1.0, 4.4), 'Go out', 'Island', 'From Lighthouse', 1.7)
    for k in range(26):  # Round and up, a hand's breadth each; one is missing.
        angle = math.radians(35 + k * 17.0)
        if k == 14: continue
        scene.add(f'Stair {k + 1}', (round(math.sin(angle) * 3.6, 3), round(0.14 + k * 0.28, 3), round(math.cos(angle) * 3.6, 3)), turn=round(math.degrees(angle), 2), scale=(1.45, 0.14, 2.1), MeshRenderer=shape('Box', WHITE, 'Plank'), BoxCollider={'friction': 0.9})
    scene.add('Pole', (0, 3.6, 0), scale=(0.5, 7.2, 0.5), MeshRenderer=shape('Cylinder', WHITE, 'Stone'), CapsuleCollider={'radius': 0.5, 'height': 1.0}); scene.add('Lamp Room', (0, 7.2, 0), scale=(5.4, 0.2, 5.4), MeshRenderer=shape('Cylinder', WHITE, 'Plank'), BoxCollider={'size': [0.8, 1, 0.8]})
    scene.add('Machine', (0, 7.3, 0), ModelRenderer={'model': Asset('Machine.gltf')}, CapsuleCollider={'radius': 0.6, 'height': 2.2, 'center': [0, 1.1, 0]}, E_Machine={}, E_Usable={'prompt': 'Look at the machine', 'reach': 2.6}, AudioSource={'clip': Asset('beacon.wav')})
    for k, y in enumerate((2.6, 6.2, 10.2)): lamp = scene.add(f'Lamp {k + 1}', (0.9 if k < 2 else 0, y, 0), Light={'kind': 'Point', 'color': [255, 206, 146, 255], 'intensity': 2.4, 'range': 9}); scene.add('Bulb', parent=lamp, scale=0.2, MeshRenderer=shape('Sphere', [255, 206, 146, 255], 'Glow', False))
    scene.write()

    for name, sky_, tint in (('Menu', evening, ([255, 214, 168, 255], 2.6)), ('End', {'ambientColor': [30, 36, 54, 255], 'environmentMap': Asset('Night.cnaenv'), 'environmentIntensity': 0.8, 'fogEnabled': True, 'fogColor': [22, 30, 54, 255], 'fogStart': 50, 'fogEnd': 240}, ([150, 170, 230, 255], 0.7))):
        scene = Scene(name, True, **sky_); sun(scene, *tint); scenery(scene); music(scene, 'music-island.wav'); scene.add('Around', AudioSource={'clip': Asset('sea.wav'), 'playOnAwake': True, 'loop': True, 'volume': 0.6})
        scene.add('Camera', (0, 9, 24), turn=[-0.06, 0, 0, 0.998], Camera={'projection': 'Perspective', 'fieldOfView': 50, 'nearPlane': 0.1, 'farPlane': 260}, AudioListener={}, E_Drift={'around': [13 if name == 'Menu' else 2, 9, -14], 'distance': 34, 'height': 3.5})
        if name == 'End':
            beam = scene.add('Beam', (LIGHTHOUSE[0], round(height(*LIGHTHOUSE) + 14.0, 2), LIGHTHOUSE[1]), E_Turn={'speed': 40})
            for turn in (0, 180): arm = scene.add('Ray', parent=beam, turn=turn, Light={'kind': 'Spot', 'color': [255, 236, 190, 255], 'intensity': 6, 'range': 70, 'innerAngle': 8, 'outerAngle': 14}); scene.add('Glow', (0, 0, -9), parent=arm, scale=(0.9, 0.5, 18), MeshRenderer=shape('Box', WHITE, 'Beam', False))
        root = scene.add(name, UiElement=element(100, 100, stretch='Both'), **({'E_Menu': {}} if name == 'Menu' else {'E_Ending': {}}))
        if name == 'Menu':
            label(scene, root, 'Name', (0, 60), 800, 100, 'Top', 'Beacon', 84); label(scene, root, 'Line', (0, 150), 800, 40, 'Top', 'The light on the island has gone out', 22)
            box = scene.add('Main', (0, 130), parent=root, UiElement=element(320, 240), UiImage=PANEL, UiLayout={'gather': 'Middle', 'spacing': 12}); button(scene, box, 'Continue', 'Continue'); button(scene, box, 'New', 'New game', True); button(scene, box, 'Quit', 'Quit')
            label(scene, root, 'Keys', (0, -30), 1100, 30, 'Bottom', 'W A S D to walk, the mouse to look, Space to jump, E to use, Escape to pause', 17, color=[210, 220, 220, 255])
        else:
            box = scene.add('Panel', (0, 170), parent=root, UiElement=element(640, 230), UiImage=PANEL, UiLayout={'gather': 'Middle', 'spacing': 12})
            label(scene, box, 'End Title', (0, 0), 600, 50, 'Center', 'The light burns again', 36); label(scene, box, 'Words', (0, 0), 600, 60, 'Center', '', 20, width=600); button(scene, box, 'Leave', 'Back to the menu', True)
        scene.write()

if __name__ == '__main__':
    wanted = sys.argv[1:] or ['assets', 'scenes']
    if 'assets' in wanted:
        sidecar(HERE / 'Assets/Fonts/IBMPlexSans-Regular.ttf', 'Font', 'CNA.FontImporter'); pictures(); models(); sounds()
        material('Sea', diffuseColor=[0.05, 0.2, 0.26], metallic=0.0, roughness=0.12); material('Crate', diffuseTexture=ident('wood.png'), roughness=0.85); material('Plank', diffuseColor=[0.8, 0.72, 0.66], diffuseTexture=ident('wood.png'), roughness=0.8)
        material('Stone', diffuseTexture=ident('rock.png'), roughness=0.95); material('Glow', diffuseColor=[1, 1, 1], emissiveColor=[1.0, 0.82, 0.6], roughness=1.0); material('Beam', diffuseColor=[0, 0, 0], emissiveColor=[1.0, 0.92, 0.7], alpha=0.14, alphaMode='Blend')
    if 'scenes' in wanted: scenes()
