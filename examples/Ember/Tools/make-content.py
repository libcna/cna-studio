#!/usr/bin/env python3
# SPDX-License-Identifier: MS-PL
"""Draws the pictures of Ember, makes its sounds and lays out its scenes. Needs Pillow.

    python3 Tools/make-content.py [assets|scenes]

Everything in Assets/Sprites and Assets/Sounds is made here and belongs to this repository. The scenes are ordinary
ones: open them in CNA Studio and go on there. Running this again with `scenes` would undo what was done to them.
"""
import math, random, sys
from pathlib import Path
from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT.parent.parent / 'tools'))
from example_content import *
begin(ROOT, 'Ember')

# --- pictures: drawn small and enlarged, so that every pixel is a square of two -------------------
def picture(name, width, height, draw, scale=2, smooth=False):
    image = Image.new('RGBA', (width, height))
    draw(ImageDraw.Draw(image), image)
    path = ROOT / 'Assets/Sprites' / name
    image.resize((width * scale, height * scale), Image.LANCZOS if smooth else Image.NEAREST).save(path, optimize=True)
    sidecar(path, 'Texture2D', 'CNA.TextureImporter', {'filterMode': 'Linear' if smooth else 'Point', 'wrapMode': 'Clamp'})

def hero(d, _):
    # 0-1 stands, 2-5 runs, 6 goes up, 7 comes down, 8 is hurt
    for f in range(9):
        x, bob = f * 16, [0, 1, 0, 1, 0, 1, -1, 0, 0][f]
        body, light = ((232, 92, 48), (255, 176, 72)) if f != 8 else ((250, 250, 250), (255, 255, 255))
        d.polygon([(x + 8, 1 + bob), (x + 11, 5 + bob), (x + 5, 5 + bob)], fill=body)          # the flame on its head
        d.point([(x + 8 + (f % 2), 0 + max(bob, 0))], fill=(255, 220, 120))
        d.ellipse((x + 3, 4 + bob, x + 12, 13 + bob), fill=body)
        d.ellipse((x + 5, 6 + bob, x + 10, 11 + bob), fill=light)
        eye = 0 if f < 2 else 1
        d.rectangle((x + 6 + eye, 7 + bob, x + 6 + eye, 8 + bob), fill=(40, 20, 30))
        d.rectangle((x + 9 + eye, 7 + bob, x + 9 + eye, 8 + bob), fill=(40, 20, 30))
        legs = [(5, 10), (5, 10), (4, 11), (6, 9), (3, 9), (6, 9), (5, 9), (4, 11), (4, 11)][f]
        for leg in legs: d.rectangle((x + leg, 13, x + leg, 14 if f == 6 else 15), fill=(120, 44, 40))

def crawler(d, _):
    for f in range(4):  # 0-1 walks, 2 is flat, 3 is unused
        x = f * 16
        if f == 2:
            d.ellipse((x + 1, 12, x + 14, 15), fill=(70, 96, 88)); continue
        d.pieslice((x + 1, 4, x + 14, 20), 180, 360, fill=(86, 124, 112))
        for k in range(3): d.line((x + 4 + k * 4, 6, x + 4 + k * 4, 11), fill=(58, 86, 80))
        d.rectangle((x + 1, 12, x + 14, 13), fill=(48, 66, 66))
        d.point([(x + 2, 9), (x + 2, 10)], fill=(255, 210, 90))
        for k in (3, 7, 11): d.point([(x + k + (f % 2), 14), (x + k + (f % 2), 15)], fill=(36, 48, 50))

def bat(d, _):
    for f in range(4):
        x, lift = f * 16, [-4, 0, 4, 0][f]
        d.polygon([(x + 7, 7), (x + 0, 7 + lift), (x + 3, 10)], fill=(92, 70, 128))
        d.polygon([(x + 9, 7), (x + 15, 7 + lift), (x + 12, 10)], fill=(92, 70, 128))
        d.ellipse((x + 5, 5, x + 10, 11), fill=(124, 96, 164))
        d.point([(x + 5, 4), (x + 10, 4)], fill=(124, 96, 164))
        d.point([(x + 6, 7), (x + 9, 7)], fill=(255, 90, 90))

def spark(d, _):
    for f in range(4):
        x, r = f * 8, [3, 2, 1, 2][f]
        d.polygon([(x + 4, 0), (x + 4 + r, 4), (x + 4, 7), (x + 4 - r, 4)], fill=(255, 214, 96))
        d.line((x + 4, 2, x + 4, 5), fill=(255, 250, 210))

def mote(d, _): d.polygon([(4, 0), (7, 4), (4, 7), (1, 4)], fill=(255, 255, 255))

def lantern(d, _):
    for f in range(2):
        x = f * 16
        d.rectangle((x + 7, 6, x + 8, 31), fill=(84, 70, 64)); d.rectangle((x + 4, 30, x + 11, 31), fill=(84, 70, 64))
        d.rectangle((x + 4, 1, x + 11, 10), fill=(60, 52, 56))
        d.rectangle((x + 5, 3, x + 10, 9), fill=(255, 206, 100) if f else (52, 60, 78))
        if f: d.rectangle((x + 7, 4, x + 8, 7), fill=(255, 250, 220))

def gate(d, _):
    for f in range(2):
        x = f * 24
        d.pieslice((x, 0, x + 23, 24), 180, 360, fill=(92, 88, 104)); d.rectangle((x, 12, x + 23, 31), fill=(92, 88, 104))
        inside = (255, 226, 150) if f else (30, 28, 40)
        d.pieslice((x + 4, 4, x + 19, 24), 180, 360, fill=inside); d.rectangle((x + 4, 14, x + 19, 31), fill=inside)
        if not f:
            for k in range(6, 19, 4): d.line((x + k, 5, x + k, 31), fill=(120, 116, 132))

def tiles(d, image):
    rng = random.Random(4)
    def rock(n, base, spread=8, top=None):
        for y in range(16):
            for x in range(16):
                s = rng.randint(-spread, spread)
                image.putpixel((n * 16 + x, y), tuple(max(0, min(255, c + s)) for c in base) + (255,))
        if top:
            for x in range(16): 
                for y in range(rng.randint(2, 4)): image.putpixel((n * 16 + x, y), top + (255,))
    rock(0, (74, 66, 82), top=(112, 150, 98))                 # ground with moss
    rock(1, (66, 58, 74))                                     # rock
    for n in (2, 4, 6): rock(n, (34, 32, 46), 2)              # what is behind planks, spikes and props
    d.line((16, 8, 31, 8), fill=(50, 44, 58)); d.line((22, 0, 22, 8), fill=(50, 44, 58)); d.line((28, 8, 28, 15), fill=(50, 44, 58))
    d.rectangle((32, 0, 47, 6), fill=(140, 98, 62)); d.line((32, 0, 47, 0), fill=(182, 134, 86)); d.line((32, 6, 47, 6), fill=(92, 62, 44))   # plank
    d.line((39, 1, 39, 5), fill=(100, 68, 46))
    rock(3, (34, 32, 46), 2); d.line((48, 8, 63, 8), fill=(28, 26, 38)); d.line((52, 0, 52, 8), fill=(28, 26, 38)); d.line((60, 8, 60, 15), fill=(28, 26, 38))  # wall behind
    for k in range(4): d.polygon([(64 + k * 4, 15), (66 + k * 4, 6), (67 + k * 4, 15)], fill=(172, 178, 190))   # spikes
    rock(5, (28, 26, 38), 2)                                  # darker wall behind
    d.rectangle((102, 0, 105, 15), fill=(70, 50, 40)); d.line((102, 0, 102, 15), fill=(92, 68, 52))   # prop

def heart(d, _):
    for f in range(2):
        x, c = f * 16, (232, 76, 72) if f == 0 else (58, 54, 68)
        d.ellipse((x + 1, 2, x + 8, 9), fill=c); d.ellipse((x + 7, 2, x + 14, 9), fill=c); d.polygon([(x + 1, 7), (x + 14, 7), (x + 8, 14), (x + 7, 14)], fill=c)
        if f == 0: d.rectangle((x + 4, 4, x + 5, 5), fill=(255, 190, 180))

def panel(d, _):
    d.rounded_rectangle((0, 0, 23, 23), 5, fill=(24, 22, 34, 238), outline=(150, 112, 74, 255)); d.rounded_rectangle((2, 2, 21, 21), 4, outline=(58, 50, 62, 255))
def plate(d, _):
    d.rounded_rectangle((0, 0, 23, 23), 5, fill=(255, 255, 255, 255)); d.line((4, 22, 19, 22), fill=(190, 190, 190)); d.line((4, 23, 19, 23), fill=(150, 150, 150))
def glow(d, image):
    for y in range(64):
        for x in range(64):
            r = math.hypot(x - 31.5, y - 31.5) / 31.5
            image.putpixel((x, y), (255, 190, 110, int(150 * max(0.0, 1 - r) ** 2)))

def pictures():
    picture('hero.png', 144, 16, hero); picture('crawler.png', 64, 16, crawler); picture('bat.png', 64, 16, bat)
    picture('spark.png', 32, 8, spark, 2); picture('mote.png', 8, 8, mote, 1); picture('lantern.png', 32, 32, lantern); picture('gate.png', 48, 32, gate)
    picture('tiles.png', 112, 16, tiles); picture('heart.png', 32, 16, heart); picture('panel.png', 24, 24, panel, 1)
    picture('button.png', 24, 24, plate, 1); picture('glow.png', 64, 64, glow, 4, True)
    icon = Image.open(ROOT / 'Assets/Sprites/hero.png').crop((0, 0, 32, 32)).resize((256, 256), Image.NEAREST)
    icon.save(ROOT / 'Assets/Sprites/title.png', optimize=True); sidecar(ROOT / 'Assets/Sprites/title.png', 'Texture2D', 'CNA.TextureImporter', {'filterMode': 'Point', 'wrapMode': 'Clamp'})

# --- sounds ---------------------------------------------------------------------------------------
def sounds():
    sound('jump.wav', sweep(0.16, 260, 620, 'square', 9), 0.25); sound('spark.wav', sweep(0.07, 900, 920, 'square', 8) + sweep(0.18, 1340, 1350, 'square', 14), 0.25)
    sound('stomp.wav', [a + b for a, b in zip(sweep(0.18, 240, 70, 'triangle', 12), noise(0.18, 22))], 0.5)
    sound('hurt.wav', sweep(0.4, 420, 90, 'square', 6), 0.3); sound('gate.wav', sum((sweep(0.14, f, f, 'triangle', 5) for f in (523, 659, 784, 1046)), []), 0.4)
    sound('lantern.wav', [a + b for a, b in zip(sweep(0.6, 520, 780, 'sine', 5), sweep(0.6, 784, 1170, 'sine', 5))], 0.4)
    sound('music-menu.wav', tune(4, 76, [(57, 60, 64), (53, 57, 60), (48, 52, 55), (55, 59, 62)], [(0, 76, 1), (1.5, 74, .5), (2, 72, 2), (4, 72, 1), (6, 69, 2), (8, 67, 1), (9, 72, 1), (10, 76, 2), (12, 74, 3)]), 0.4)
    sound('music-mine.wav', tune(8, 116, [(50, 53, 57), (50, 53, 57), (46, 50, 53), (48, 52, 55), (50, 53, 57), (43, 46, 50), (45, 49, 52), (45, 49, 52)],
          [(0, 74, .5), (.5, 77, .5), (1, 81, 1), (3, 79, .5), (3.5, 77, .5), (4, 76, 1), (5, 74, 2), (8, 74, 1), (9, 77, 1), (10, 79, 1.5), (12, 76, 2), (16, 81, 1), (17, 82, .5), (17.5, 81, .5), (18, 77, 2), (20, 79, 1), (21, 74, 2), (24, 73, 1), (25, 76, 1), (26, 81, 2), (28, 76, 2)]), 0.4)

# --- scenes ---------------------------------------------------------------------------------------
LEGEND = {'#': 1, '=': 2, '^': 4, '|': 6}
def level(name, title, following, rows, hint):
    scene = Scene(name)
    width, height = max(map(len, rows)), len(rows)
    rows = [row.ljust(width, '.') for row in rows]
    rng = random.Random(name)
    tiles = []
    for y, row in enumerate(rows):
        for x, c in enumerate(row):
            tile = LEGEND.get(c, 5 if rng.random() < 0.25 else 3)
            if c == '#' and y > 0 and rows[y - 1][x] not in '#=': tile = 0
            tiles.append(tile)
    middle = lambda x, y: (x * 32 + 16, y * 32 + 16)
    scene.add('Map', Tilemap={'tileSet': Asset('tiles.png'), 'tileWidth': 32, 'tileHeight': 32, 'sheetColumns': 7, 'columns': width, 'rows': height, 'tiles': tiles}, TilemapCollider={'solid': [0, 1, 2]})
    hero_id = None
    for y, row in enumerate(rows):
        for x, c in enumerate(row):
            if c == 'P':
                hero_id = scene.add('Hero', middle(x, y), SpriteRenderer={'texture': Asset('hero.png'), 'origin': [16, 16], 'layerDepth': 0.3},
                    SpriteAnimation={'sheet': Asset('hero.png'), 'frameWidth': 32, 'frameHeight': 32, 'sheetColumns': 9, 'frames': [0, 1], 'framesPerSecond': 3},
                    CapsuleCollider={'radius': 10, 'height': 30}, Character={'stepHeight': 6, 'gravityScale': 1.7, 'smooth': True}, E_Hero={})
                noises(scene, hero_id, 'jump', 'hurt', 'stomp', 'spark')
                scene.add('Glow', parent=hero_id, SpriteRenderer={'texture': Asset('glow.png'), 'origin': [128, 128], 'layerDepth': 0.6})
                scene.add('Trail', (0, 10), parent=hero_id, ParticleEmitter={'texture': Asset('mote.png'), 'rate': 0, 'lifetime': 0.5, 'speed': 60, 'angle': 80, 'startSize': 7, 'endSize': 1, 'startColor': [255, 170, 80, 255], 'endColor': [255, 60, 30, 0], 'gravityScale': 0.2, 'layerDepth': 0.35})
            elif c == 'o': scene.add('Spark', middle(x, y), SpriteRenderer={'texture': Asset('spark.png'), 'origin': [8, 8], 'layerDepth': 0.4},
                    SpriteAnimation={'sheet': Asset('spark.png'), 'frameWidth': 16, 'frameHeight': 16, 'sheetColumns': 4, 'frames': [0, 1, 2, 3], 'framesPerSecond': 8}, SphereCollider={'radius': 12, 'trigger': True}, E_Spark={})
            elif c == 'c': scene.add('Crawler', middle(x, y), SpriteRenderer={'texture': Asset('crawler.png'), 'origin': [16, 16], 'layerDepth': 0.35},
                    SpriteAnimation={'sheet': Asset('crawler.png'), 'frameWidth': 32, 'frameHeight': 32, 'sheetColumns': 4, 'frames': [0, 1], 'framesPerSecond': 6}, BoxCollider={'size': [24, 20, 20], 'center': [0, 5, 0], 'trigger': True}, E_Crawler={})
            elif c == 'b': scene.add('Bat', middle(x, y), SpriteRenderer={'texture': Asset('bat.png'), 'origin': [16, 16], 'layerDepth': 0.35},
                    SpriteAnimation={'sheet': Asset('bat.png'), 'frameWidth': 32, 'frameHeight': 32, 'sheetColumns': 4, 'frames': [0, 1, 2, 3], 'framesPerSecond': 10}, SphereCollider={'radius': 10, 'trigger': True}, E_Bat={})
            elif c == 'L':
                post = scene.add('Lantern', (x * 32 + 16, y * 32), SpriteRenderer={'texture': Asset('lantern.png'), 'sourceRectangle': [0, 0, 32, 64], 'origin': [16, 32], 'layerDepth': 0.5}, BoxCollider={'size': [28, 64, 20], 'trigger': True}, E_Lantern={})
                scene.add('Light', (0, -20), parent=post, enabled=False, SpriteRenderer={'texture': Asset('glow.png'), 'origin': [128, 128], 'layerDepth': 0.6}); noises(scene, post, 'lantern')
            elif c == 'G':
                door = scene.add('Gate', (x * 32 + 16, y * 32), SpriteRenderer={'texture': Asset('gate.png'), 'sourceRectangle': [0, 0, 48, 64], 'origin': [24, 32], 'layerDepth': 0.5}, BoxCollider={'size': [20, 64, 20], 'trigger': True}, E_Gate={'next': following})
                noises(scene, door, 'gate')
            elif c == '^' and (x == 0 or row[x - 1] != '^'):
                run = len(row[x:]) - len(row[x:].lstrip('^'))
                scene.add('Spikes', ((x + run / 2) * 32, y * 32 + 24), BoxCollider={'size': [run * 32 - 12, 14, 20], 'trigger': True}, Tags={'tags': ['Hazard']})
    scene.add('Camera', (320, height * 16), Camera={'clearColor': [20, 18, 28, 255], 'orthographicSize': 480, 'projection': 'Orthographic'}, E_Follow={'target': hero_id, 'low': [0, 0], 'high': [width * 32, height * 32]})
    scene.add('Hint', (48, 56), Text={**text(hint, 18, 'Left', [170, 160, 150, 255]), 'width': 420, 'origin': 'Top', 'layerDepth': 0.8})
    music(scene, 'music-mine.wav')
    hud = scene.add('Hud', UiElement=element(100, 100, stretch='Both'), E_Hud={'title': title})
    hearts = scene.add('Hearts', (16, 14), parent=hud, UiElement=element(130, 36, 'TopLeft'), UiLayout={'direction': 'Row', 'padding': [0, 0], 'spacing': 6})
    for k in range(3): scene.add(f'Heart {k + 1}', parent=hearts, UiElement=element(36, 36), UiImage={'texture': Asset('heart-full.png')})
    row = scene.add('Score', (-16, 14), parent=hud, UiElement=element(200, 36, 'TopRight'), Text=text('0', 24, 'Right'))
    scene.add('Title', (0, -40), parent=hud, UiElement=element(600, 60), Text=text(title, 40))
    pause = scene.add('Pause', parent=hud, enabled=False, UiElement=element(360, 380), UiImage=PANEL, UiLayout={'gather': 'Middle', 'spacing': 12})
    scene.add('Pause Title', parent=pause, UiElement=element(300, 44), Text=text('Paused', 30))
    button(scene, pause, 'Resume', 'Go on', True); slider(scene, pause, 'volume.Music', 'Music'); slider(scene, pause, 'volume.Sounds', 'Sounds')
    button(scene, pause, 'Again', 'Begin the level again'); button(scene, pause, 'Leave', 'Back to the menu')
    lost = scene.add('Lost', parent=hud, enabled=False, UiElement=element(360, 240), UiImage=PANEL, UiLayout={'gather': 'Middle', 'spacing': 12})
    scene.add('Lost Title', parent=lost, UiElement=element(300, 60), Text=text('The ember went out', 28)); button(scene, lost, 'Again', 'Light it again', True); button(scene, lost, 'Leave', 'Back to the menu')
    scene.write()

def backdrop(scene, seed):
    rng = random.Random(seed); columns, rows = 30, 15
    scene.add('Wall', (-480, -240), Tilemap={'tileSet': Asset('tiles.png'), 'tileWidth': 32, 'tileHeight': 32, 'sheetColumns': 7, 'columns': columns, 'rows': rows,
              'tiles': [0 if y == 13 else 1 if y > 13 else 6 if x in (5, 24) else 5 if rng.random() < 0.3 else 3 for y in range(rows) for x in range(columns)]})
    scene.add('Glow', (-250, 120), scale=2.0, SpriteRenderer={'texture': Asset('glow.png'), 'origin': [128, 128], 'layerDepth': 0.6})
    scene.add('Sparks', (-250, 150), ParticleEmitter={'texture': Asset('mote.png'), 'rate': 14, 'lifetime': 2.5, 'speed': 60, 'angle': 40, 'area': [60, 0, 0], 'startSize': 10, 'endSize': 2, 'startColor': [255, 190, 90, 255], 'endColor': [255, 60, 30, 0], 'gravityScale': -0.02, 'layerDepth': 0.4})
    scene.add('Ember', (-250, 112), scale=0.5, SpriteRenderer={'texture': Asset('title.png'), 'origin': [128, 128], 'layerDepth': 0.3})
    scene.add('Camera', Camera={'clearColor': [20, 18, 28, 255], 'orthographicSize': 480, 'projection': 'Orthographic'})

def menu():
    scene = Scene('Menu'); backdrop(scene, 1); music(scene, 'music-menu.wav')
    root = scene.add('Menu', UiElement=element(100, 100, stretch='Both'), E_Menu={})
    scene.add('Name', (0, 60), parent=root, UiElement=element(700, 100, 'Top'), Text=text('Ember', 84, color=[255, 178, 92, 255]))
    scene.add('Line', (0, 160), parent=root, UiElement=element(700, 40, 'Top'), Text=text('Bring the light back into the mine', 22))
    main = scene.add('Main', (150, 90), parent=root, UiElement=element(320, 290), UiImage=PANEL, UiLayout={'gather': 'Middle', 'spacing': 12})
    button(scene, main, 'Continue', 'Continue'); button(scene, main, 'New', 'New game', True); button(scene, main, 'Settings', 'Settings'); button(scene, main, 'Quit', 'Quit')
    settings = scene.add('Settings Panel', (150, 90), parent=root, enabled=False, UiElement=element(360, 290), UiImage=PANEL, UiLayout={'gather': 'Middle', 'spacing': 14})
    slider(scene, settings, 'volume.Music', 'Music', True); slider(scene, settings, 'volume.Sounds', 'Sounds')
    scene.add('shake', parent=settings, UiElement=element(300, 30), UiToggle={'on': True, 'mark': [214, 122, 62, 255]}, Text=text('Shake the picture', 18, 'Left'))
    scene.add('player', parent=settings, UiElement=element(300, 40), UiImage={'color': [14, 12, 20, 255]}, UiTextInput={'maximumLength': 16}, Text=text('Your name', 18, 'Left'))
    button(scene, settings, 'Back', 'Back')
    scene.write()

def end():
    scene = Scene('End'); backdrop(scene, 2); music(scene, 'music-menu.wav')
    root = scene.add('End', UiElement=element(100, 100, stretch='Both'), E_Ending={})
    box = scene.add('Panel', (150, 0), parent=root, UiElement=element(520, 300), UiImage=PANEL, UiLayout={'gather': 'Middle', 'spacing': 14})
    scene.add('End Title', parent=box, UiElement=element(460, 60), Text=text('The mine is lit again', 36, color=[255, 178, 92, 255]))
    scene.add('Words', parent=box, UiElement=element(460, 90), Text=text('', 20)); button(scene, box, 'Leave', 'Back to the menu', True, opens='Scenes/Menu.cnascene')
    scene.write()

ONE = ['################################################################',
       '#..............................................................#',
       '#..............................................................#',
       '#..............................................................#',
       '#...............................o.o............................#',
       '#..............................=====.................o.........#',
       '#..................................................=====.......#',
       '#................o.o.....................o.....................#',
       '#...............=====.......===.........###....................#',
       '#.......................................###.................G..#',
       '#..........o..................o........####....o..o............#',
       '#.........===............c....................=====.......######',
       '#.P................L..######.........c....#...........c..#######',
       '######################....########################.#############',
       '######################^^^^########################^#############']
TWO = ['####################################################################',
       '#..............|...........................|.......................#',
       '#..............|...........................|.......................#',
       '#......o.o.....|............o..............|.........o.o.o.........#',
       '#.....=====....|...........===.....b.......|........=======........#',
       '#..............|...........................|.......................#',
       '#...........=======...........................===...............G..#',
       '#.................................o...................b............#',
       '#..===..................===......====.....L..............==..#######',
       '#..........o...................................####..........#######',
       '#.........===........#.......==......#########.####....o.....#######',
       '#................#...#.....o.........#########.####...===....#######',
       '#.P....c.........#...#...======......#########.####..........#######',
       '##################...##..............#########^####^^^^^^^^^^#######',
       '##################^^^##^^^^^^^^^^^^^^###############################']
THREE = ['################################################',
         '#.................o..........................G.#',
         '#..............=======..............b..........#',
         '#..........................o.......=============',
         '#.......===...............===..................#',
         '#...o............................===...........#',
         '#..===................................===......#',
         '#..........b............................o......#',
         '#.......====........c..o.......c......=====....#',
         '#.............==================...............#',
         '#...==.............|......|.................o..#',
         '#..................|......|...............====.#',
         '#.......===........|......|......==............#',
         '#.............o....|..o...|..........===.......#',
         '#.P..........====..|.c..c.|..L......=......c...#',
         '################################..##############',
         '################################^^##############']

if __name__ == '__main__':
    wanted = sys.argv[1:] or ['assets', 'scenes']
    sidecar(ROOT / 'Assets/Fonts/IBMPlexSans-Regular.ttf', 'Font', 'CNA.FontImporter')
    if 'assets' in wanted:
        pictures(); sounds()
        whole = Image.open(ROOT / 'Assets/Sprites/heart.png')
        for k, name in enumerate(('heart-full.png', 'heart-empty.png')):
            whole.crop((k * 32, 0, k * 32 + 32, 32)).save(ROOT / 'Assets/Sprites' / name); sidecar(ROOT / 'Assets/Sprites' / name, 'Texture2D', 'CNA.TextureImporter', {'filterMode': 'Point', 'wrapMode': 'Clamp'})
        for left in ('heart.png', 'heart.png.cnaasset'): (ROOT / 'Assets/Sprites' / left).unlink()
    if 'scenes' in wanted:
        menu(); end()
        level('Level1', 'The upper galleries', 'Scenes/Level2.cnascene', ONE, 'Arrows or A and D to walk, Space to jump. A longer press jumps higher. Jump on a beetle, and gather the sparks.')
        level('Level2', 'The old works', 'Scenes/Level3.cnascene', TWO, 'A lantern you have lit is where you come back to.')
        level('Level3', 'The shaft', 'Scenes/End.cnascene', THREE, 'Up, and out.')
