#!/usr/bin/env python3
# SPDX-License-Identifier: MS-PL
"""Finds out whether every level of Ember can be won, by winning it.

    python3 Tools/play-through.py <the built game> [level...]

Plans a way through a level's map with a rough copy of the hero's movement, plays it in the real game without a
window, looks where the hero really is, and plans on from there. What won is written to Tools/Won/<level>.txt, as
the game's --input-script takes it: the test `CnaExampleEmber` plays it again. To be run anew when a level or the
hero's movement has changed.
"""
import heapq, json, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SPEED, JUMP, FALL, HOLD = 190.0, 610.0, 981.0 * 1.7, 6
LATE = 3  # Frames from a key to its picture: read, then a step of the physics, then drawn smoothly between two steps.
HALF_WIDTH, HALF_HEIGHT = 10.0, 15.0

class Level:
    def __init__(self, path):
        scene = json.loads(path.read_text())
        parts = {}
        for entity in scene['entities']: parts.setdefault(entity['name'], []).append(entity['components'])
        tiles = parts['Map'][0]['CNA.Tilemap']
        self.columns, self.rows, self.tiles = tiles['columns'], tiles['rows'], tiles['tiles']
        self.solid = set(parts['Map'][0]['CNA.TilemapCollider']['solid'])
        self.goal = parts['Gate'][0]['CNA.Transform']['position'][:2]
        self.hazards = []
        for part in parts.get('Spikes', []):
            (x, y, _), (w, h, _) = part['CNA.Transform']['position'], part['CNA.BoxCollider']['size']
            self.hazards.append((x - w / 2 - 6, y - h / 2 - 6, x + w / 2 + 6, y + h / 2))
    def blocked(self, x, y):
        for row in range(int((y - HALF_HEIGHT) // 32), int((y + HALF_HEIGHT - 0.01) // 32) + 1):
            for column in range(int((x - HALF_WIDTH) // 32), int((x + HALF_WIDTH - 0.01) // 32) + 1):
                if not (0 <= row < self.rows and 0 <= column < self.columns) or self.tiles[row * self.columns + column] in self.solid: return True
        return False
    def deadly(self, x, y): return any(l < x + HALF_WIDTH and x - HALF_WIDTH < r and t < y + HALF_HEIGHT and y - HALF_HEIGHT < b for l, t, r, b in self.hazards)
    def step(self, state, way, jumps):
        x, y, fall, ground = state
        if jumps and ground: fall = -JUMP
        for _ in range(HOLD):
            across = x + way * SPEED / 60
            if not self.blocked(across, y): x = across
            fall += FALL / 60; down = y + fall / 60; ground = False
            if self.blocked(x, down):
                if fall > 0: y = ((y + HALF_HEIGHT) // 32 + 1) * 32 - HALF_HEIGHT if (y + HALF_HEIGHT) % 32 > 0.01 else y; ground = True
                fall = 0.0
            else: y = down
            if self.deadly(x, y): return None
        return x, y, fall, ground
    def plan(self, state, eager=2.0):
        """The moves from here to the gate: (way, jumps), each for HOLD frames."""
        key = lambda s: (round(s[0] / 3), round(s[1] / 5), round(s[2] / 45), s[3])
        guess = lambda s: abs(s[0] - self.goal[0]) / (SPEED * HOLD / 60) + abs(s[1] - self.goal[1]) / 90
        queue, seen, count = [(guess(state), 0, 0, state, None)], {key(state)}, 0
        while queue:
            _, cost, _, now, path = heapq.heappop(queue)
            if abs(now[0] - self.goal[0]) < 14 and abs(now[1] - self.goal[1]) < 40:
                moves = []
                while path: path, move = path; moves.append(move)
                return moves[::-1]
            if count > 150000: break
            for way in (1, -1, 0):
                for jumps in ((False, True) if now[3] else (False,)):
                    after = self.step(now, way, jumps)
                    if after is None or key(after) in seen: continue
                    seen.add(key(after)); count += 1
                    heapq.heappush(queue, (cost + 1 + guess(after) * eager, cost + 1, count, after, (path, (way, jumps))))
        return None

def script(moves):
    lines, left, right, up = [], False, False, False
    for index, (way, jumps) in enumerate(moves + [(0, False)]):
        frame = index * HOLD + 1
        for name, was, now in (('A', left, way < 0), ('D', right, way > 0)):
            if was != now: lines.append(f"{frame} {'+' if now else '-'}{name}")
        left, right = way < 0, way > 0
        # Held until the next one, for the whole height.
        if jumps:
            if up: lines.append(f'{frame - 2} -Space')
            lines.append(f'{frame} +Space'); up = True
    if up: lines.append(f'{len(moves) * HOLD + 2} -Space')
    return '\n'.join(sorted(lines, key=lambda line: int(line.split()[0]))) + '\n'

def play(game, level, moves, frames, work):
    (work / 'keys').write_text(script(moves))
    run = subprocess.run([game, '--headless', '--lockstep', f'--frames={frames}', f'--scene=Scenes/{level}.cnascene', f'--project={ROOT / "Ember.cnaproject"}',
                          f'--input-script={work / "keys"}', f'--dump-world={work / "world"}', f'--save-directory={work / "saves"}'], capture_output=True, text=True, timeout=60)
    if run.returncode: raise SystemExit(run.stdout + run.stderr)
    return json.loads((work / 'world').read_text()), run.stdout

def main():
    game, ways = str(Path(sys.argv[1]).resolve()), ROOT / 'Tools/Won'
    ways.mkdir(exist_ok=True); lost = False
    for level in [name for name in sys.argv[2:] if name != '-v'] or ['Level1', 'Level2', 'Level3']:
        map_, moves, before = Level(ROOT / 'Scenes' / f'{level}.cnascene'), [(0, False)] * 5, None
        with tempfile.TemporaryDirectory() as directory:
            for turn in range(150):
                world, said = play(game, level, moves, len(moves) * HOLD + LATE, Path(directory))
                hero = next((entity for entity in world['entities'] if entity['name'] == 'Hero'), None)
                if hero is None or 'Gate' not in said and said.count('loaded scene') > 1: break
                x, y = hero['position'][:2]
                ground = map_.blocked(x, y + 2) and not map_.blocked(x, y - 1)
                if not ground and before == (x, y) and moves[-1] == (0, False):
                    # Round below, it rests lower on the corner of a tile than a box would.
                    y = (y + HALF_HEIGHT) // 32 * 32 - HALF_HEIGHT; ground = not map_.blocked(x, y - 1)
                before = hero['position'][0], hero['position'][1]
                if '-v' in sys.argv: print(level, len(moves) * HOLD, round(x), round(y), ground, flush=True)
                if map_.deadly(x, y): moves += [(0, False)] * 3; continue  # Hurt: until it comes back.
                plan = map_.plan((x, y - 0.5 if ground else y, 0.0, ground), 1.0 + turn % 4 * 0.5) if ground else None  # Another way each time, lest it goes to and fro for ever.
                if ground and plan is None: print(f'{level}: no way on from {x:.0f}, {y:.0f} after {len(moves) * HOLD} frames'); lost = True; break
                if plan is None: moves += [(0, False)]; continue  # In the air: until it stands.
                # On to where it stands again, some way from here: a plan may begin by hopping on the spot.
                state, taken = (x, y - 0.5, 0.0, True), []
                for move in plan:
                    state = map_.step(state, *move); taken.append(move)
                    if state[3] and len(taken) >= 5 and abs(state[0] - x) + abs(state[1] - y) > 70 or len(taken) > 40: break
                moves += taken
            else: print(f'{level}: not won in {len(moves) * HOLD} frames, at {x:.0f}, {y:.0f}'); lost = True
        if not lost:
            (ways / f'{level}.txt').write_text(script(moves)); print(f'{level}: won in {len(moves) * HOLD / 60:.1f} s')
    return 1 if lost else 0

if __name__ == '__main__': sys.exit(main())
