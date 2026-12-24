# SPDX-License-Identifier: MS-PL
"""What the scripts share that made examples/Ember and examples/Beacon: sidecars, synthetic sounds, scenes."""
import json, math, random, struct, uuid, wave
from pathlib import Path

_root, _space, _game = Path(), uuid.UUID('6f0c3a52-7f3a-5d0e-9d1c-0e2b6f1a9c44'), ''
def begin(root, game, space=None):
    """Says where the project is, and what its own components are called."""
    global _root, _space, _game
    _root, _game = root, game
    if space: _space = uuid.UUID(space)
def ident(name): return str(uuid.uuid5(_space, name))

def sidecar(path, kind, importer, settings=None):
    data = {'formatVersion': 1, 'id': ident(path.name), 'type': kind, 'importer': importer}
    if settings: data['settings'] = settings
    Path(str(path) + '.cnaasset').write_text(json.dumps(data, indent=2) + '\n')

# --- sounds
RATE = 22050
def sound(name, samples, volume=0.5):
    top = max(1e-6, max(abs(s) for s in samples))
    path = _root / 'Assets/Sounds' / name
    with wave.open(str(path), 'wb') as out:
        out.setnchannels(1); out.setsampwidth(2); out.setframerate(RATE)
        out.writeframes(b''.join(struct.pack('<h', int(s / top * volume * 32767)) for s in samples))
    sidecar(path, 'SoundEffect', 'CNA.SoundEffectImporter')
def sweep(seconds, low, high, shape='square', decay=6.0):
    phase, made = 0.0, []
    for i in range(int(seconds * RATE)):
        t = i / RATE; phase += (low + (high - low) * t / seconds) / RATE
        p = phase % 1.0
        wave_ = {'square': 1.0 if p < 0.5 else -1.0, 'triangle': 4 * abs(p - 0.5) - 1, 'sine': math.sin(2 * math.pi * p)}[shape]
        made.append(wave_ * math.exp(-decay * t) * min(1.0, t * 300))
    return made
def noise(seconds, decay):
    rng, last, made = random.Random(1), 0.0, []
    for i in range(int(seconds * RATE)):
        last += (rng.uniform(-1, 1) - last) * 0.4; made.append(last * math.exp(-decay * i / RATE))
    return made
def tune(bars, tempo, chords, melody):
    """A loop without a seam: what still sounds at its end goes on at its beginning."""
    beat = int(60 / tempo * RATE); length = bars * 4 * beat; out = [0.0] * length
    def note(at, midi, beats, gain, shape):
        frequency = 440 * 2 ** ((midi - 69) / 12); seconds = beats * 60 / tempo
        for i in range(int((seconds + 0.5) * RATE)):
            t = i / RATE; p = (t * frequency) % 1.0
            v = (4 * abs(p - 0.5) - 1) if shape == 'soft' else math.sin(2 * math.pi * p) + 0.3 * math.sin(4 * math.pi * p)
            out[(int(at * beat) + i) % length] += v * gain * min(1.0, t * 60) * math.exp(-t * (1.2 if shape == 'soft' else 2.4))
    for bar in range(bars):
        chord = chords[bar % len(chords)]
        note(bar * 4, chord[0] - 12, 4, 0.5, 'soft')
        for k in range(8): note(bar * 4 + k * 0.5, chord[k % 3] + (12 if k % 4 == 3 else 0), 0.5, 0.22, 'pluck')
    for at, midi, beats in melody: note(at, midi, beats, 0.38, 'pluck')
    return out
# --- scenes
class Scene:
    """@param up A 3D scene with +Y up, and what surrounds it."""
    def __init__(self, name, up=False, **environment): self.name, self.up, self.environment, self.entities = name, up, environment, []
    def add(self, name, at=(0, 0), parent=None, enabled=True, scale=1.0, turn=(0, 0, 0, 1), **components):
        """@param turn A quaternion, or degrees to the left. @param components CNA's by their names, the game's with E_ before them."""
        if isinstance(turn, (int, float)): turn = [0, round(math.sin(math.radians(turn) / 2), 6), 0, round(math.cos(math.radians(turn) / 2), 6)]
        entity = {'id': ident(f'{self.name}/{len(self.entities)}/{name}'), 'name': name}
        if parent: entity['parent'] = parent
        if not enabled: entity['enabled'] = False
        made = {'CNA.Transform': {'position': [at[0], at[1], at[2] if len(at) > 2 else 0], 'rotation': list(turn), 'scale': list(scale) if isinstance(scale, (tuple, list)) else [scale, scale, scale if self.up else 1]}}
        for kind, values in components.items():
            values = dict(values); refs = {}
            for key, value in list(values.items()):
                if isinstance(value, Asset): values[key] = ident(value); refs[key] = 'asset'
                elif isinstance(value, Entity): refs[key] = 'entity'; values[key] = str(value)
                elif isinstance(value, Choice): values[key] = str(value)
            if refs: values['$refs'] = refs
            made[(_game + '.' + kind[2:]) if kind.startswith('E_') else 'CNA.' + kind] = values
        entity['components'] = made
        self.entities.append(entity)
        return Entity(entity['id'])
    def write(self):
        scene = {'formatVersion': 2 if self.up else 1, 'sceneId': ident('scene/' + self.name), 'name': self.name}
        if self.up:
            scene['coordinates'] = 'yUp'
            scene['environment'] = {k: ident(v) if isinstance(v, Asset) else v for k, v in self.environment.items()}
            refs = {k: 'asset' for k, v in self.environment.items() if isinstance(v, Asset)}
            if refs: scene['environment']['$refs'] = refs
        scene['entities'] = self.entities
        (_root / 'Scenes' / (self.name + '.cnascene')).write_text(json.dumps(scene, indent=1) + '\n')
class Asset(str): pass
class Entity(str): pass
class Choice(str): pass

FONT, WHITE = Asset('IBMPlexSans-Regular.ttf'), [240, 232, 220, 255]
PAINT = {'plain': [92, 66, 58, 255], 'highlighted': [196, 98, 52, 255], 'pressed': [150, 70, 40, 255], 'fill': [214, 122, 62, 255]}  # Of the interface.
def text(words, size=20, align='Center', color=WHITE): return {'text': words, 'font': FONT, 'size': size, 'color': color, 'alignment': align, 'origin': 'Middle'}
def element(width, height, anchor='Center', **more): return {'size': [width, height], 'anchor': anchor, **more}
PANEL = {'texture': Asset('panel.png'), 'border': 8}
def button(scene, parent, name, words, first=False, width=260, **more):
    return scene.add(name, parent=parent, UiElement=element(width, 46, focused=first), UiImage={'texture': Asset('button.png'), 'border': 8, 'color': PAINT['plain']},
                     UiButton={'highlighted': PAINT['highlighted'], 'pressed': PAINT['pressed'], **more}, Text=text(words))
def slider(scene, parent, name, words, first=False):
    row = scene.add(name + ' Row', parent=parent, UiElement=element(300, 34), UiLayout={'direction': 'Row', 'padding': [0, 0], 'spacing': 12})
    scene.add(name + ' Label', parent=row, UiElement=element(100, 34), Text=text(words, 18, 'Left'))
    scene.add(name, parent=row, UiElement=element(188, 24, focused=first), UiSlider={'value': 0.8, 'step': 0.1, 'fill': PAINT['fill']})
def music(scene, clip): scene.add('Music', AudioSource={'clip': Asset(clip), 'playOnAwake': True, 'loop': True, 'volume': 0.7, 'group': 'Music'})
def noises(scene, parent, *names):
    for name in names: scene.add(name.capitalize() + ' Sound', parent=parent, AudioSource={'clip': Asset(name + '.wav'), 'volume': 0.8})

