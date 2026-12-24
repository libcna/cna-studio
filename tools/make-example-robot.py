#!/usr/bin/env python3
# SPDX-License-Identifier: MS-PL
"""Writes examples/Walker/Assets/Models/Robot.gltf: a figure with a skeleton, three animations and eyes
that can take on two shapes, "Blink" and "Wide".

It is made here rather than drawn, so that the example has no licence but the repository's own.
Usage: tools/make-example-robot.py [path [red,green,blue of its shell]]
"""
import base64
import json
import math
import pathlib
import struct
import sys

# name, parent, offset from the parent. Everybody looks along +Z, as glTF has it.
JOINTS = [
    ("Hips", None, (0, 1.0, 0)),
    ("Spine", "Hips", (0, 0.2, 0)),
    ("Head", "Spine", (0, 0.5, 0)),
    ("ArmLeft", "Spine", (0.255, 0.34, 0)), ("ForearmLeft", "ArmLeft", (0, -0.32, 0)), ("HandLeft", "ForearmLeft", (0, -0.32, 0)),
    ("ArmRight", "Spine", (-0.255, 0.34, 0)), ("ForearmRight", "ArmRight", (0, -0.32, 0)), ("HandRight", "ForearmRight", (0, -0.32, 0)),
    ("LegLeft", "Hips", (0.13, -0.04, 0)), ("ShinLeft", "LegLeft", (0, -0.45, 0)), ("FootLeft", "ShinLeft", (0, -0.43, 0)),
    ("LegRight", "Hips", (-0.13, -0.04, 0)), ("ShinRight", "LegRight", (0, -0.45, 0)), ("FootRight", "ShinRight", (0, -0.43, 0)),
]
INDEX = {name: i for i, (name, _, _) in enumerate(JOINTS)}


def place(name):
    _, parent, offset = JOINTS[INDEX[name]]
    base = place(parent) if parent else (0, 0, 0)
    return tuple(a + b for a, b in zip(base, offset))


class Mesh:
    def __init__(self):
        self.positions, self.normals, self.joints, self.weights, self.indices = [], [], [], [], []

    def tube(self, rings, sides=20):
        """Rings from the top down: centre, (radius across, radius deep), {joint: weight}."""
        first = len(self.positions)
        for i, ((x, y, z), (rx, rz), follows) in enumerate(rings):
            above, below = rings[max(i - 1, 0)], rings[min(i + 1, len(rings) - 1)]
            height = above[0][1] - below[0][1]
            slope = ((below[1][0] - above[1][0]) / height) if height else 0
            for s in range(sides):
                a = 2 * math.pi * s / sides
                n = (math.sin(a) / max(rx, 1e-3), slope / max(rx, 1e-3), math.cos(a) / max(rz, 1e-3))
                if rx < 1e-3:
                    n = (0, 1 if i == 0 else -1, 0)
                length = math.sqrt(sum(c * c for c in n))
                self.positions.append((x + math.sin(a) * rx, y, z + math.cos(a) * rz))
                self.normals.append(tuple(c / length for c in n))
                names = list(follows.items()) + [("Hips", 0.0)] * (4 - len(follows))
                self.joints.append(tuple(INDEX[n] for n, _ in names))
                self.weights.append(tuple(w for _, w in names))
        for ring in range(len(rings) - 1):
            for s in range(sides):
                a, b = first + ring * sides + s, first + ring * sides + (s + 1) % sides
                self.indices += [a, a + sides, b + sides, a, b + sides, b]

    def ball(self, centre, radii, joint, steps=12):
        self.tube([((centre[0], centre[1] + math.cos(math.pi * i / steps) * radii[1], centre[2]),
                    (math.sin(math.pi * i / steps) * radii[0], math.sin(math.pi * i / steps) * radii[2]), {joint: 1.0}) for i in range(steps + 1)])

    def limb(self, upper, lower, end, thick, thin):
        """From one joint over the next to the end; round the middle one the skin bends."""
        a, b, c = place(upper), place(lower), place(end)
        rings = [((a[0], a[1] + thick, a[2]), (0, 0), {upper: 1.0}), ((a[0], a[1] + thick * 0.7, a[2]), (thick * 0.7, thick * 0.7), {upper: 1.0})]
        for i in range(17):
            t = i / 16 * 2
            y = a[1] + (b[1] - a[1]) * t if t <= 1 else b[1] + (c[1] - b[1]) * (t - 1)
            share = min(max((t - 0.8) / 0.4, 0), 1)
            share = share * share * (3 - 2 * share)
            radius = thick + (thin - thick) * t / 2
            follows = {upper: 1.0} if share == 0 else {lower: 1.0} if share == 1 else {upper: 1 - share, lower: share}
            rings.append(((a[0], y, a[2]), (radius, radius), follows))
        rings.append(((c[0], c[1] - thin * 0.6, c[2]), (0, 0), {lower: 1.0}))
        self.tube(rings)


def turn(axis, degrees):
    half = math.radians(degrees) / 2
    return tuple(math.sin(half) if axis == a else 0.0 for a in "xyz") + (math.cos(half),)


def both(p, q):
    """First q, then p."""
    px, py, pz, pw = p
    qx, qy, qz, qw = q
    return (pw * qx + px * qw + py * qz - pz * qy, pw * qy - px * qz + py * qw + pz * qx, pw * qz + px * qy - py * qx + pz * qw, pw * qw - px * qx - py * qy - pz * qz)


def idle(t):
    s = math.sin(2 * math.pi * t)
    return {"Spine": turn("x", 1.5 + 1.5 * s), "Head": turn("x", -1.5 * s), "ArmLeft": turn("z", 7 + 1.5 * s), "ArmRight": turn("z", -7 - 1.5 * s),
            "ForearmLeft": turn("x", -12), "ForearmRight": turn("x", -12)}, (0, 1.0 + 0.004 * s, 0)


def walk(t):
    pose = {"Spine": both(turn("y", 6 * math.sin(2 * math.pi * t)), turn("x", 5)), "Head": turn("x", -4)}
    for side, phase in (("Left", 0.0), ("Right", 0.5)):
        swing = math.sin(2 * math.pi * (t + phase))
        lift = max(0.0, math.cos(2 * math.pi * (t + phase)))
        outwards = 6 if side == "Left" else -6
        pose["Leg" + side] = turn("x", -28 * swing - 10 * lift)
        pose["Shin" + side] = turn("x", 8 + 50 * lift)
        pose["Foot" + side] = turn("x", 14 * swing - 12 * lift)
        pose["Arm" + side] = both(turn("z", outwards), turn("x", 30 * swing))
        pose["Forearm" + side] = turn("x", -28 + 14 * swing)
    return pose, (0, 0.985 + 0.02 * math.cos(4 * math.pi * t), 0)


def wave(t):
    up = min(1.0, 5 * t, 5 * (1 - t))
    up = up * up * (3 - 2 * up)
    pose, hips = idle(0)
    pose["ArmRight"] = turn("z", -7 - 128 * up)
    pose["ForearmRight"] = both(turn("z", up * (-20 + 28 * math.sin(2 * math.pi * 3 * t))), turn("x", -12 * (1 - up)))
    pose["Head"] = turn("z", 6 * up)
    return pose, hips


def blink(t):
    """How far the eyes are shut in the idle animation: once, for a moment."""
    return max(0.0, 1 - abs(t - 0.7) / 0.04)


class File:
    def __init__(self):
        self.data, self.views, self.accessors = bytearray(), [], []

    def add(self, rows, code, kind, component, bounds=False):
        flat = [v for row in rows for v in (row if isinstance(row, (tuple, list)) else (row,))]
        self.data += b"\0" * (-len(self.data) % 4)
        self.views.append({"buffer": 0, "byteOffset": len(self.data), "byteLength": len(flat) * struct.calcsize(code)})
        self.data += struct.pack("<%d%s" % (len(flat), code), *flat)
        accessor = {"bufferView": len(self.views) - 1, "componentType": component, "count": len(rows), "type": kind}
        if bounds:
            columns = list(zip(*[row if isinstance(row, (tuple, list)) else (row,) for row in rows]))
            single = [struct.unpack("<f", struct.pack("<f", v))[0] for v in [min(c) for c in columns] + [max(c) for c in columns]]
            accessor["min"], accessor["max"] = single[:len(columns)], single[len(columns):]
        self.accessors.append(accessor)
        return len(self.accessors) - 1


def main():
    shell, dark, light = Mesh(), Mesh(), Mesh()
    hips, spine = place("Hips"), place("Spine")
    body = [(0.62, 0.0, 0.0, 1.0), (0.60, 0.09, 0.07, 1.0), (0.52, 0.19, 0.12, 1.0), (0.40, 0.23, 0.145, 1.0), (0.25, 0.21, 0.14, 1.0), (0.12, 0.185, 0.13, 0.8), (0.0, 0.175, 0.125, 0.5), (-0.12, 0.185, 0.13, 0.15),
            (-0.22, 0.2, 0.14, 0.0), (-0.32, 0.16, 0.12, 0.0), (-0.36, 0.0, 0.0, 0.0)]
    shell.tube([((0, spine[1] + y, 0), (x, z), {"Spine": 1.0} if w == 1 else {"Hips": 1.0} if w == 0 else {"Spine": w, "Hips": 1 - w}) for y, x, z, w in body])
    head = place("Head")
    shell.ball((0, head[1] + 0.28, 0), (0.17, 0.2, 0.17), "Head")
    dark.tube([((0, head[1] + 0.14, 0), (0.07, 0.07), {"Head": 1.0}), ((0, head[1] - 0.02, 0), (0.08, 0.08), {"Head": 0.4, "Spine": 0.6})])
    for x in (0.065, -0.065):
        light.ball((x, head[1] + 0.31, 0.145), (0.035, 0.045, 0.035), "Head", 8)
    for side in ("Left", "Right"):
        dark.limb("Arm" + side, "Forearm" + side, "Hand" + side, 0.075, 0.055)
        dark.limb("Leg" + side, "Shin" + side, "Foot" + side, 0.105, 0.075)
        x, y, z = place("Hand" + side)
        shell.ball((x, y - 0.05, z), (0.065, 0.085, 0.07), "Hand" + side, 8)
        x, y, z = place("Foot" + side)
        shell.ball((x, y - 0.02, z + 0.06), (0.085, 0.055, 0.16), "Foot" + side, 8)

    file = File()
    primitives = []
    eye = head[1] + 0.31
    shapes = [[(0, (eye - y) * 0.92, 0) for _, y, _ in light.positions], [((x - (0.065 if x > 0 else -0.065)) * 0.4, (y - eye) * 0.45, 0) for x, y, _ in light.positions]]
    for material, mesh in enumerate((shell, dark, light)):
        primitives.append({"attributes": {"POSITION": file.add(mesh.positions, "f", "VEC3", 5126, True), "NORMAL": file.add(mesh.normals, "f", "VEC3", 5126),
                                          "JOINTS_0": file.add(mesh.joints, "B", "VEC4", 5121), "WEIGHTS_0": file.add(mesh.weights, "f", "VEC4", 5126)},
                           "indices": file.add(mesh.indices, "H", "SCALAR", 5123), "material": material})
    primitives[2]["targets"] = [{"POSITION": file.add(rows, "f", "VEC3", 5126, True)} for rows in shapes]
    binds = [(1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0) + tuple(-c for c in place(name)) + (1,) for name, _, _ in JOINTS]
    skin = {"joints": list(range(len(JOINTS))), "inverseBindMatrices": file.add(binds, "f", "MAT4", 5126)}

    animations = []
    for name, pose, seconds in (("Idle", idle, 3.0), ("Walk", walk, 1.0), ("Wave", wave, 2.4)):
        count = 25 if name != "Wave" else 41
        times = file.add([seconds * i / (count - 1) for i in range(count)], "f", "SCALAR", 5126, True)
        frames = [pose(i / (count - 1)) for i in range(count)]
        animation = {"name": name, "channels": [], "samplers": []}

        def track(node, path, rows, kind):
            animation["samplers"].append({"input": times, "output": file.add(rows, "f", kind, 5126), "interpolation": "LINEAR"})
            animation["channels"].append({"sampler": len(animation["samplers"]) - 1, "target": {"node": node, "path": path}})
        track(INDEX["Hips"], "translation", [hips_at for _, hips_at in frames], "VEC3")
        for joint in frames[0][0]:
            track(INDEX[joint], "rotation", [turns[joint] for turns, _ in frames], "VEC4")
        if name == "Idle":
            moments = [0.0, 0.66, 0.7, 0.74, 1.0]
            animation["samplers"].append({"input": file.add([seconds * m for m in moments], "f", "SCALAR", 5126, True), "output": file.add([v for m in moments for v in (blink(m), 0.0)], "f", "SCALAR", 5126), "interpolation": "LINEAR"})
            animation["channels"].append({"sampler": len(animation["samplers"]) - 1, "target": {"node": len(JOINTS) + 1, "path": "weights"}})
        animations.append(animation)

    nodes = [{"name": name, "translation": offset, "children": [INDEX[n] for n, p, _ in JOINTS if p == name]} for name, _, offset in JOINTS]
    for node in nodes:
        if not node["children"]:
            del node["children"]
    nodes += [{"name": "Robot", "mesh": 0, "skin": 0}, {"name": "Eyes", "mesh": 1, "skin": 0}]
    shade = tuple(float(c) for c in sys.argv[2].split(",")) if len(sys.argv) > 2 else (0.85, 0.32, 0.12)
    paint = [("Shell", shade, 0.1, 0.45, (0, 0, 0)), ("Joints", (0.12, 0.14, 0.17), 0.6, 0.5, (0, 0, 0)), ("Eyes", (0.7, 0.95, 1.0), 0.0, 0.3, (0.5, 0.9, 1.0))]
    document = {
        "asset": {"version": "2.0", "generator": "CNA Studio tools/make-example-robot.py"}, "scene": 0, "scenes": [{"nodes": [INDEX["Hips"], len(nodes) - 2, len(nodes) - 1]}], "nodes": nodes,
        "meshes": [{"name": "Robot", "primitives": primitives[:2]}, {"name": "Eyes", "primitives": primitives[2:], "extras": {"targetNames": ["Blink", "Wide"]}}], "skins": [skin], "animations": animations,
        "materials": [{"name": n, "pbrMetallicRoughness": {"baseColorFactor": (*c, 1), "metallicFactor": m, "roughnessFactor": r}, "emissiveFactor": e} for n, c, m, r, e in paint],
        "accessors": file.accessors, "bufferViews": file.views,
        "buffers": [{"byteLength": len(file.data), "uri": "data:application/octet-stream;base64," + base64.b64encode(bytes(file.data)).decode()}]}
    target = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else pathlib.Path(__file__).resolve().parent.parent / "examples/Walker/Assets/Models/Robot.gltf")
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_text(json.dumps(document, separators=(",", ":")) + "\n")
    print(target, target.stat().st_size, "bytes,", sum(len(m.positions) for m in (shell, dark, light)), "vertices")


main()
