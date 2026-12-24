#!/usr/bin/env python3
# SPDX-License-Identifier: MS-PL
"""Finds out whether Beacon can be won, by winning it.

    python3 Tools/play-through.py <the built game> [part...] [-v]

Walks from place to place in the real game without a window: looks where the explorer stands, turns the camera, walks
on, looks again. It is played in three parts, and each goes on from the game that the one before has saved. The keys
are written to Tools/Won/<part>.txt, as the game's --input-script takes them, and the saved game a part begins with to
Tools/Won/<part>.json: the test `CnaExampleBeacon` plays them again. To be run anew when a scene or the explorer's
movement has changed.
"""
import heapq, json, math, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SPEED, TURN = 3.4 / 60, 0.0025 * (0.4 + 1.6 * 0.4)  # Metres a frame, radians for a step of the mouse.

class Player:
    def __init__(self, game, folder, saved, talks):
        self.game, self.folder, self.saved, self.talks = game, Path(folder), saved, talks
        self.keys, self.frame, self.marks = [], 1, []
    def key(self, what): self.keys.append(f'{self.frame} {what}')
    def wait(self, frames): self.frame += round(frames)
    def tap(self, key, held=3): self.key('+' + key); self.wait(held); self.key('-' + key); self.wait(3)
    def look(self):
        script, saves = self.folder / 'keys', self.folder / 'saves'
        script.write_text('\n'.join(self.keys) + '\n')
        saves.mkdir(exist_ok=True)
        for old in saves.glob('*'): old.unlink()
        if self.saved: (saves / 'save.json').write_text(self.saved)
        run = subprocess.run([self.game, f'--project={ROOT}/Beacon.cnaproject', '--headless', '--lockstep', f'--frames={self.frame}', f'--input-script={script}', f'--save-directory={saves}',
                              f'--dump-world={self.folder}/world.json'], capture_output=True, text=True)
        if run.returncode: sys.exit(run.stdout + run.stderr)
        self.log = [line for line in run.stdout.splitlines() if 'loaded scene' in line]
        self.world = {}
        for entity in json.loads((self.folder / 'world.json').read_text())['entities']: self.world.setdefault(entity['name'], []).append(entity)
        return self
    def scene(self): return self.log[-1].split("'")[1]
    def at(self, name='Explorer'): return self.world[name][0]['position']
    def text(self, name): return self.world[name][0]['components']['CNA.Text']['text']
    def heading(self):
        x, y, z, w = self.world['Camera'][0]['rotation']
        return math.atan2(-2 * (x * z + w * y), -(1 - 2 * (x * x + y * y)))
    def face(self, x, z):
        """From where it was seen last."""
        px, _, pz = self.at(); turn = math.remainder(math.atan2(x - px, z - pz) - self.heading(), 2 * math.pi)
        self.key(f'~{-turn / TURN:.2f},0'); self.wait(2); return math.hypot(x - px, z - pz)
    def go(self, x, z, near=0.35, most=12, height=None):
        for _ in range(most):
            self.look(); away = math.hypot(x - self.at()[0], z - self.at()[2])
            if self.talks: print(f'  {self.frame:5} {self.scene():7} at {self.at()[0]:6.2f} {self.at()[1]:5.2f} {self.at()[2]:6.2f}, {away:5.2f} to {x}, {z}', flush=True)
            if away < near: return
            away = self.face(x, z); self.key('+W'); self.wait(max(2, min((away - near * 0.4) / SPEED, 150))); self.key('-W'); self.wait(8)
        sys.exit(f'stuck in {self.scene()} at {self.at()} on the way to {x}, {z}')
    def leap(self, x, z, before=0, held=None):
        """Jumps towards a place, @p before frames after having begun to walk."""
        self.look(); away = self.face(x, z)
        if self.talks: print(f'  {self.frame:5} {self.scene():7} at {self.at()[0]:6.2f} {self.at()[1]:5.2f} {self.at()[2]:6.2f}, a leap to {x:.2f}, {z:.2f}', flush=True)
        self.key('+W'); self.wait(1 + before); self.key('+Space'); self.wait(3); self.key('-Space')
        self.wait(max(4, held if held is not None else away / SPEED - before)); self.key('-W'); self.wait(45)
    def use(self, prompt):
        self.look()
        if prompt not in self.text('Prompt'): sys.exit(f"at {self.at()} in {self.scene()} there is '{self.text('Prompt')}' to be done, not '{prompt}'")
        self.tap('E'); self.wait(6)
    def talk(self):
        for _ in range(12):
            if not self.look().world['Talk'][0]['active']: return
            self.wait(12); self.tap('E'); self.wait(12)
    def arrive(self, scene):
        self.wait(75)
        if self.look().scene() != scene: sys.exit(f'{scene} was to follow, and it is {self.scene()}')
    def walk(self, x, z, near=0.5):
        """Over the island, round what stands there."""
        self.look(); blocks = [(e['position'][0], e['position'][2], r + 0.55) for name, r in (('Pine', 0.35), ('Boulder', 1.9), ('Pillar', 1.6), ('Hut', 3.0), ('Lighthouse', 2.9), ('Crate', 0.7), ('Keeper', 0.4), ('Step 1', 0.9), ('Step 2', 0.9), ('Step 3', 0.9)) for e in self.world.get(name, [])]
        free = lambda a, b: math.hypot(a, b) < 33 and not (a > 21.5 and abs(b - 4) < 16 and not (abs(b - 4) < 1.3 and a < 23.5)) and all(math.hypot(a - q, b - w) > r or math.hypot(a - x, b - z) < near + 0.6 for q, w, r in blocks)
        begin, goal = (round(self.at()[0]), round(self.at()[2])), (round(x), round(z)); queue, before = [(0, 0, begin, None)], {}
        while queue:
            _, cost, here, origin = heapq.heappop(queue)
            if here in before: continue
            before[here] = origin
            if here == goal: break
            for dx, dz in ((1, 0), (-1, 0), (0, 1), (0, -1), (1, 1), (1, -1), (-1, 1), (-1, -1)):
                there = (here[0] + dx, here[1] + dz)
                if there not in before and (free(*there) or there == goal): heapq.heappush(queue, (cost + math.hypot(dx, dz) + math.hypot(there[0] - goal[0], there[1] - goal[1]), cost + math.hypot(dx, dz), there, here))
        if goal not in before: sys.exit(f'no way to {x}, {z}')
        path, here = [], goal
        while here != begin: path.append(here); here = before[here]
        clear = lambda a, b: all(free(a[0] + (b[0] - a[0]) * t / 40, a[1] + (b[1] - a[1]) * t / 40) for t in range(41))
        path.reverse(); here = begin
        while path:
            last = max((n for n in range(len(path)) if clear(here, path[n])), default=0)
            here = path[last]; path = path[last + 1:]
            if path: self.go(*here, near=0.6)
        self.go(x, z, near)

def island(play):
    play.wait(30); play.tap('Enter'); play.arrive('Island')
    # The cell on the rock.
    play.walk(5.6, 24); play.go(6.1, 24, 0.15)
    for x in (7.2, 8.3, 9.3, 10.9): play.leap(x, 24)
    play.use('Take the power cell'); play.go(11, 20.5, 0.6)
    play.walk(-15.5, 4.8); play.use('Talk'); play.talk()
    play.walk(-19.2, -21); play.use('Take the oil can'); play.walk(-15.5, 4.8); play.use('Talk'); play.talk()
    play.walk(21.2, 4); play.use('Go into the cave'); play.arrive('Cave')

def cave(play):
    play.wait(30); play.tap('Enter'); play.arrive('Cave')
    # The crate to the ledge, and up.
    play.go(5.5, 9.6, 0.12); play.go(5.5, 13.4, 0.3); play.go(5.5, 12.9, 0.3); play.leap(5.5, 14.6, 4); play.leap(5.2, 16.0)
    play.use('Pull the lever'); play.go(8.6, 15.5, 0.6); play.go(9.5, 7.5); play.go(22.9, 7.5, 0.25)
    raft(play, 25.6); play.leap(25.8, 7.5)
    raft(play, 31.8); play.leap(34.6, 7.5); play.go(38.6, 5.4); play.use('Take the power cell')
    play.go(34.1, 7.5, 0.25); raft(play, 31.8); play.leap(31.6, 7.5); raft(play, 25.6); play.leap(22.6, 7.5)
    play.go(9.5, 7.5); play.go(4.6, 4.5); play.use('Go out'); play.arrive('Island')

def lighthouse(play):
    play.wait(30); play.tap('Enter'); play.arrive('Island')
    play.walk(2, -18.6); play.use('Go into the lighthouse'); play.arrive('Tower')
    step = lambda k: (3.7 * math.sin(math.radians(35 + 17 * k)), 3.7 * math.cos(math.radians(35 + 17 * k)))
    play.go(1.9, 3.6, 0.2)
    for k in range(0, 14): play.go(*step(k), 0.35)
    play.leap(*step(15.1), 6)
    for k in range(16, 26): play.go(*step(k), 0.35)
    play.go(1.8, -0.4, 0.4); play.use('Look at the machine'); play.wait(230); play.arrive('End')
    play.wait(120); play.tap('Enter'); play.arrive('Menu')

def raft(play, x):
    """Waits until the raft lies at @p x, and will lie there for a while."""
    for _ in range(80):
        first = play.look().at('Raft')[0]
        if abs(first - x) < 0.02: play.wait(4); return
        play.wait(45)
    sys.exit('the raft does not come')

PARTS = {'Island': (island, 'Cave'), 'Cave': (cave, 'Lighthouse'), 'Lighthouse': (lighthouse, None)}
if __name__ == '__main__':
    game, *wanted = [a for a in sys.argv[1:] if a != '-v']
    for name in wanted or PARTS:
        play_part, following = PARTS[name]
        before = ROOT / 'Tools/Won' / (name + '.json')
        with tempfile.TemporaryDirectory() as folder:
            play = Player(str(Path(game).resolve()), folder, before.read_text() if before.exists() else None, '-v' in sys.argv)
            play_part(play)
            before.parent.mkdir(exist_ok=True)
            before.with_suffix('.txt').write_text('\n'.join(play.keys) + f'\n# {play.frame} frames\n')
            if following: (before.parent / (following + '.json')).write_text((Path(folder) / 'saves/save.json').read_text())
            print(f'{name} is won in {play.frame / 60:.0f} seconds')
