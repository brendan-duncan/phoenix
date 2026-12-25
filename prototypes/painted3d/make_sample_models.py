"""Builds the models of the two 3D samples: the villagers that walk through
the painted village, and a small lighthouse on a rock.

    python prototypes/painted3d/make_sample_models.py

It writes prototypes/painted3d/models/*.glb. As with the village, the
materials' names say what each surface is, and the paint is what gets drawn.
Meters, y up, facing z. Needs nothing but Python.
"""

import json
import math
import struct
from pathlib import Path

from make_village import Part, light

OUT = Path(__file__).resolve().parent / "models"


class Node:
    """A part on a joint, with what hangs from it."""

    def __init__(self, name, at=(0, 0, 0), under=None):
        self.name = name
        self.at = at
        self.part = Part(name)
        self.under = under


def rings(part, levels, sides=8, turn=0.5, cap=True):
    """A round solid through levels from the bottom up: (material, y, rx, rz)
    or (material, y, rx, rz, cx, cz), the material being that of the band above."""
    def point(level, i):
        _, y, rx, rz, cx, cz = (*level, 0, 0)[:6]
        a = 2 * math.pi * (i + turn) / sides
        return (cx + rx * math.sin(a), y, cz + rz * math.cos(a))
    for low, high in zip(levels, levels[1:]):
        for i in range(sides):
            part.face(low[0], [point(low, i), point(low, i + 1), point(high, i + 1), point(high, i)])
    if cap:
        part.face(levels[-1][0], [point(levels[-1], i) for i in range(sides)])
        part.face(levels[0][0], [point(levels[0], i) for i in reversed(range(sides))])


def about_x(degrees):
    a = math.radians(degrees) / 2
    return (math.sin(a), 0, 0, math.cos(a))


def about_y(degrees):
    a = math.radians(degrees) / 2
    return (0, math.sin(a), 0, math.cos(a))


# --- Villagers ---------------------------------------------------------------

THIGH = 0.45
SHIN = 0.42
ANKLE = 0.08
HIPS = 0.888
REACH = 0.30     # how far before and behind the hips a foot is down
DOWN = 0.6       # for how much of a round it is


def leg(z, y):
    """The turns of a thigh and a shin that bring the ankle to z ahead of the
    hip and y under it, with the knee ahead."""
    far = min(math.hypot(z, y), THIGH + SHIN - 1e-4)
    knee = math.acos(max(-1, min(1, (THIGH ** 2 + SHIN ** 2 - far ** 2) / (2 * THIGH * SHIN))))
    at_hip = math.acos(max(-1, min(1, (THIGH ** 2 + far ** 2 - SHIN ** 2) / (2 * THIGH * far))))
    ahead = math.atan2(z, y)
    return -math.degrees(ahead + at_hip), 180 - math.degrees(knee)


def walk():
    """A round of two steps, a meter on, in a second."""
    count = 32
    times = [k / count for k in range(count + 1)]
    out = {}
    hips = []
    for t in times:
        hips.append((0, HIPS + 0.012 * math.cos(4 * math.pi * (t - DOWN / 4)), 0))
    out["hips", "translation"] = hips
    for side, shift in (("l", 0.0), ("r", 0.5)):
        thigh, shin, foot, upper, fore = [], [], [], [], []
        for k, t in enumerate(times):
            p = (t + shift) % 1.0
            if p < DOWN:
                z, y, pitch = REACH * (1 - 2 * p / DOWN), 0.0, 0.0
            else:
                q = (p - DOWN) / (1 - DOWN)
                z = REACH * (-math.cos(math.pi * q))
                y = 0.10 * math.sin(math.pi * q)
                pitch = 26 * math.sin(math.pi * min(1, q * 1.6)) - 12 * math.sin(math.pi * q) * q
            a, b = leg(z, hips[k][1] - ANKLE - y)
            thigh.append(about_x(a))
            shin.append(about_x(b))
            foot.append(about_x(pitch - a - b))
            swing = -math.cos(2 * math.pi * (p - 0.04))
            upper.append(about_x(-22 * swing + 4))
            fore.append(about_x(-22 - 12 * swing))
        out["thigh_" + side, "rotation"] = thigh
        out["shin_" + side, "rotation"] = shin
        out["foot_" + side, "rotation"] = foot
        out["upper_" + side, "rotation"] = upper
        out["fore_" + side, "rotation"] = fore
    out["torso", "rotation"] = [about_y(5 * math.cos(2 * math.pi * t)) for t in times]
    out["head", "rotation"] = [about_y(-4 * math.cos(2 * math.pi * t)) for t in times]
    return "Walk", times, out


def standing(name, length, arms, elbows, look):
    """On both feet, breathing."""
    count = 24
    times = [length * k / count for k in range(count + 1)]
    turn = [2 * math.pi * k / count for k in range(count + 1)]
    out = {("hips", "translation"): [(0, 0.95, 0)] * (count + 1)}
    for side, late in (("l", 0.0), ("r", 0.7)):
        for joint in ("thigh_", "shin_", "foot_"):
            out[joint + side, "rotation"] = [(0, 0, 0, 1)] * (count + 1)
        out["upper_" + side, "rotation"] = [about_x(arms + 3 * math.sin(t + late)) for t in turn]
        out["fore_" + side, "rotation"] = [about_x(elbows + 5 * math.sin(2 * t + late)) for t in turn]
    out["torso", "rotation"] = [about_x(2 + 1.2 * math.sin(2 * t)) for t in turn]
    out["head", "rotation"] = [about_y(look * math.sin(t)) for t in turn]
    return name, times, out


def villager(file, cloth, trousers, hair, *, cloak=None, beard=False, long_skirt=False, cap=None):
    hips = Node("hips", (0, 0.95, 0))
    torso = Node("torso", (0, 0.06, 0), hips)
    head = Node("head", (0, 0.56, 0.01), torso)
    nodes = [hips, torso, head]
    hem = -0.72 if long_skirt else -0.30
    flare = 1.5 if long_skirt else 1.0
    rings(hips.part, [(cloth, hem, 0.23 * flare, 0.20 * flare), (cloth, 0.0, 0.18, 0.14), (cloth, 0.10, 0.165, 0.125)], 9)
    rings(torso.part, [("leather", -0.02, 0.18, 0.14), ("leather", 0.05, 0.18, 0.14)], 9)
    rings(torso.part, [(cloth, 0.04, 0.165, 0.125), (cloth, 0.30, 0.20, 0.145), (cloth, 0.47, 0.215, 0.13), (cloth, 0.55, 0.09, 0.08)], 9)
    rings(torso.part, [("skin", 0.53, 0.055, 0.055), ("skin", 0.60, 0.05, 0.05)], 6)
    if cloak:
        rings(torso.part, [(cloak, -0.55, 0.30, 0.10, 0, -0.17), (cloak, 0.10, 0.24, 0.08, 0, -0.12),
                           (cloak, 0.45, 0.235, 0.13, 0, -0.03), (cloak, 0.57, 0.12, 0.11, 0, -0.01)], 9)
    head.part.blob("skin", (0, 0.13, 0.01), (0.10, 0.135, 0.11), 0.05, 6, 9)
    head.part.blob(hair, (0, 0.17, -0.03), (0.115, 0.125, 0.11), 0.1, 5, 9)
    head.part.box("skin", (0, 0.115, 0.125), (0.03, 0.045, 0.035))
    for side in (-1, 1):
        head.part.box("eye", (side * 0.038, 0.15, 0.108), (0.018, 0.024, 0.02))
    if beard:
        head.part.blob(hair, (0, 0.035, 0.075), (0.08, 0.10, 0.055), 0.15, 5, 8)
    if long_skirt:
        head.part.bar(hair, (0, 0.12, -0.12), (0.02, -0.22, -0.17), 0.07, 6)
    if cap:
        rings(head.part, [(cap, 0.17, 0.125, 0.13), (cap, 0.25, 0.115, 0.12), (cap, 0.34, 0.03, 0.03)], 9)
    for name, side in (("l", 1), ("r", -1)):
        upper = Node("upper_" + name, (side * 0.235, 0.47, 0), torso)
        rings(upper.part, [(cloth, -0.28, 0.05, 0.05), (cloth, 0.0, 0.065, 0.065), (cloth, 0.05, 0.04, 0.04)], 7)
        fore = Node("fore_" + name, (0, -0.27, 0), upper)
        rings(fore.part, [(cloth, -0.21, 0.047, 0.047), (cloth, 0.03, 0.05, 0.05)], 7)
        fore.part.blob("skin", (0, -0.26, 0.01), (0.036, 0.06, 0.045), 0.1, 4, 7)
        thigh = Node("thigh_" + name, (side * 0.095, 0, 0), hips)
        rings(thigh.part, [(trousers, -THIGH, 0.06, 0.06), (trousers, 0.02, 0.085, 0.085)], 7)
        shin = Node("shin_" + name, (0, -THIGH, 0), thigh)
        rings(shin.part, [("leather", -SHIN, 0.05, 0.055), ("leather", -0.2, 0.066, 0.07), (trousers, -0.18, 0.058, 0.06), (trousers, 0.03, 0.06, 0.06)], 7)
        foot = Node("foot_" + name, (0, -SHIN, 0), shin)
        foot.part.hexahedron("leather", [(-0.05, -ANKLE, -0.075), (0.05, -ANKLE, -0.075), (0.045, -ANKLE, 0.19), (-0.045, -ANKLE, 0.19)],
                             [(-0.045, 0.03, -0.065), (0.045, 0.03, -0.065), (0.03, -0.035, 0.16), (-0.03, -0.035, 0.16)])
        nodes += [upper, fore, thigh, shin, foot]
    write(file, nodes, {
        "wool_blue": (0.20, 0.34, 0.52), "wool_red": (0.66, 0.20, 0.15), "wool_green": (0.30, 0.42, 0.20), "wool_cream": (0.82, 0.74, 0.58),
        "wool_brown": (0.40, 0.28, 0.19), "wool_gold": (0.80, 0.58, 0.20), "leather": (0.33, 0.21, 0.13), "skin": (0.88, 0.64, 0.50),
        "eye": (0.10, 0.08, 0.10), "hair_red": (0.68, 0.32, 0.11), "hair_fair": (0.88, 0.70, 0.34), "hair_dark": (0.24, 0.16, 0.12),
    }, [walk(), standing("Stand", 4.0, 4, -14, 9), standing("Warm hands", 3.0, -46, -30, 5)])


# --- A lighthouse ------------------------------------------------------------

def lighthouse():
    """Each thing on it is an object, so that One Object keeps a brush to it."""
    nodes = []

    def thing(name, at=(0, 0, 0)):
        nodes.append(Node(name, at))
        return nodes[-1].part

    def rough(i, level):
        return 1 + 0.10 * math.sin(i * 2.4 + level * 1.3) + 0.07 * math.sin(i * 5.1 + level * 2.9)
    sides = 16
    rock = thing("rock")
    levels = [(-1.2, 5.6), (0.1, 5.0), (0.75, 4.35), (1.25, 3.55)]

    def edge(k, i):
        y, r = levels[k]
        a = 2 * math.pi * i / sides
        r *= rough(i % sides, k)
        return (r * math.sin(a), y + 0.12 * math.sin((i % sides) * 1.9 + k), r * math.cos(a))
    for k in range(len(levels) - 1):
        for i in range(sides):
            rock.face("rock", [edge(k, i), edge(k, i + 1), edge(k + 1, i + 1), edge(k + 1, i)])
    top = thing("grass")
    for i in range(sides):
        inner = [(p[0] * 0.55, 1.42, p[2] * 0.55) for p in (edge(3, i), edge(3, i + 1))]
        top.face("grass", [edge(3, i), edge(3, i + 1), inner[1], inner[0]])
        top.face("grass", [inner[0], inner[1], (0, 1.46, 0)])

    foot, head, low, high = 1.2, 6.6, 1.25, 0.82
    for k in range(5):
        a, b = k / 5, (k + 1) / 5
        color = "white" if k % 2 == 0 else "red"
        band = thing("band_%d" % (k + 1))
        rings(band, [(color, foot + (head - foot) * t, low + (high - low) * t, low + (high - low) * t) for t in (a, b)], 18, cap=False)
    rings(thing("balcony"), [("iron", 6.55, 0.85, 0.85), ("iron", 6.7, 1.2, 1.2), ("iron", 6.85, 1.2, 1.2)], 14)
    rings(thing("lamp"), [("lamp", 6.85, 0.62, 0.62), ("lamp", 7.75, 0.62, 0.62)], 12)
    cap = thing("cap")
    rings(cap, [("red", 7.72, 0.92, 0.92), ("red", 7.95, 0.72, 0.72), ("red", 8.6, 0.07, 0.07)], 14)
    cap.blob("iron", (0, 8.7, 0), (0.12, 0.12, 0.12), 0, 5, 8)
    door = thing("door")
    door.hexahedron("wood", [(-0.36, 1.35, 1.05), (0.36, 1.35, 1.05), (0.36, 1.35, 1.36), (-0.36, 1.35, 1.36)],
                    [(-0.36, 2.5, 0.95), (0.36, 2.5, 0.95), (0.36, 2.5, 1.28), (-0.36, 2.5, 1.28)])
    for k, (y, turn) in enumerate(((3.45, 0.0), (4.55, 2.2), (5.6, 4.3))):
        r = low + (high - low) * (y - foot) / (head - foot)
        window = thing("window_%d" % (k + 1))
        across, out = (math.cos(turn), -math.sin(turn)), (math.sin(turn), math.cos(turn))
        ring = [(s * 0.17 * across[0] + d * out[0], s * 0.17 * across[1] + d * out[1]) for s, d in ((-1, r - 0.2), (1, r - 0.2), (1, r + 0.06), (-1, r + 0.06))]
        window.hexahedron("glass", [(x, y - 0.26, z) for x, z in ring], [(x, y + 0.26, z) for x, z in ring])

    house = thing("house", (2.35, 1.2, 0.5))
    house.box("white", (0, 0.55, 0), (1.5, 1.4, 1.9))
    roof = thing("house_roof", (2.35, 1.2, 0.5))
    for s in (-1, 1):
        slab = [(s * 0.98, 1.08, -1.12), (s * 0.98, 1.08, 1.12), (0, 1.95, 1.12), (0, 1.95, -1.12)]
        roof.hexahedron("slate", [(x, y, z) for x, y, z in slab], [(x, y + 0.14, z) for x, y, z in slab])
    for s in (-1, 1):
        gable = [(-0.75, 1.24, s * 0.95), (0.75, 1.24, s * 0.95), (0, 1.9, s * 0.95)]
        house.face("white", gable if s > 0 else gable[::-1])
    house.box("wood", (0, 0.35, 0.96), (0.44, 0.9, 0.08))
    house.box("glass", (0.76, 0.55, 0.1), (0.06, 0.42, 0.42))
    roof.box("brick", (0.32, 1.95, -0.5), (0.3, 0.75, 0.3))
    for k, (x, z, r) in enumerate(((-2.2, 1.5, 0.55), (-2.5, -0.7, 0.42), (0.9, -2.3, 0.5))):
        thing("bush_%d" % (k + 1), (x, 1.35, z)).blob("leaf", (0, 0.25, 0), (r, r * 0.8, r), 0.25, 5, 9)
    write("lighthouse", nodes, {
        "rock": (0.42, 0.40, 0.47), "grass": (0.42, 0.60, 0.26), "white": (0.95, 0.92, 0.85), "red": (0.80, 0.21, 0.17),
        "iron": (0.20, 0.23, 0.32), "lamp": (1.00, 0.83, 0.36), "wood": (0.35, 0.22, 0.17), "glass": (0.24, 0.42, 0.55),
        "slate": (0.34, 0.41, 0.55), "brick": (0.66, 0.34, 0.25), "leaf": (0.25, 0.48, 0.27),
    }, [])


# --- glTF --------------------------------------------------------------------

def write(name, nodes, materials, clips):
    binary = bytearray()
    views, accessors, meshes, out = [], [], [], []
    index_of = {material: i for i, material in enumerate(materials)}

    def store(values, kind, width):
        """Numbers in a view and an accessor of their own."""
        while len(binary) % 4:
            binary.append(0)
        flat = [v for value in values for v in (value if isinstance(value, (tuple, list)) else (value,))]
        packed = struct.pack("<%d%s" % (len(flat), "f" if kind == 5126 else "H"), *flat)
        views.append({"buffer": 0, "byteOffset": len(binary), "byteLength": len(packed)})
        binary.extend(packed)
        accessor = {"bufferView": len(views) - 1, "componentType": kind, "count": len(values), "type": ("SCALAR", "", "VEC3", "VEC4")[width - 1]}
        if width in (1, 3) and kind == 5126:
            accessor["min"] = [min(flat[k::width]) for k in range(width)]
            accessor["max"] = [max(flat[k::width]) for k in range(width)]
        accessors.append(accessor)
        return len(accessors) - 1

    for node in nodes:
        primitives = []
        for material, triangles in node.part.triangles.items():
            known, vertices, order = {}, [], []
            for triangle in triangles:
                for v in triangle:
                    key = tuple(round(k, 4) for k in v)
                    if key not in known:
                        known[key] = len(vertices)
                        vertices.append(key)
                    order.append(known[key])
            primitives.append({"attributes": {"POSITION": store(vertices, 5126, 3)}, "indices": store(order, 5123, 1), "material": index_of[material]})
        entry = {"name": node.name, "translation": [round(k, 4) for k in node.at]}
        if primitives:
            meshes.append({"name": node.name, "primitives": primitives})
            entry["mesh"] = len(meshes) - 1
        below = [i for i, other in enumerate(nodes) if other.under is node]
        if below:
            entry["children"] = below
        out.append(entry)
    animations = []
    for title, times, tracks in clips:
        when = store([round(t, 5) for t in times], 5126, 1)
        samplers, channels = [], []
        for (joint, path), values in tracks.items():
            samplers.append({"input": when, "output": store([tuple(round(v, 5) for v in value) for value in values], 5126, len(values[0]))})
            channels.append({"sampler": len(samplers) - 1, "target": {"node": next(i for i, n in enumerate(nodes) if n.name == joint), "path": path}})
        animations.append({"name": title, "samplers": samplers, "channels": channels})
    while len(binary) % 4:
        binary.append(0)
    gltf = {
        "asset": {"version": "2.0", "generator": "Phoenix make_sample_models.py"},
        "scene": 0,
        "scenes": [{"nodes": [i for i, node in enumerate(nodes) if node.under is None]}],
        "nodes": out,
        "meshes": meshes,
        "materials": [{"name": m, "pbrMetallicRoughness": {"baseColorFactor": [*map(light, color), 1], "metallicFactor": 0}} for m, color in materials.items()],
        "accessors": accessors,
        "bufferViews": views,
        "buffers": [{"byteLength": len(binary)}],
    }
    if animations:
        gltf["animations"] = animations
    text = json.dumps(gltf, separators=(",", ":")).encode()
    text += b" " * (-len(text) % 4)
    OUT.mkdir(exist_ok=True)
    path = OUT / (name + ".glb")
    with open(path, "wb") as f:
        f.write(struct.pack("<4sII", b"glTF", 2, 12 + 8 + len(text) + 8 + len(binary)))
        f.write(struct.pack("<I4s", len(text), b"JSON") + text)
        f.write(struct.pack("<I4s", len(binary), b"BIN\0") + binary)
    print("%s: %d objects, %d triangles, %d KB" % (path, len(nodes), sum(len(t) for n in nodes for t in n.part.triangles.values()), path.stat().st_size // 1024))


if __name__ == "__main__":
    villager("villager_blue", "wool_blue", "wool_brown", "hair_red", cloak="wool_brown", beard=True, cap="leather")
    villager("villager_red", "wool_red", "wool_brown", "hair_fair", cloak="wool_cream", long_skirt=True)
    villager("villager_green", "wool_green", "wool_brown", "hair_dark", beard=True, cloak="wool_gold")
    villager("villager_gold", "wool_gold", "wool_brown", "hair_fair", cap="wool_red")
    lighthouse()
