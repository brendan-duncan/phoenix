"""Builds the guide model for the painted 3D prototype: a small northern
village on a fjord, as a binary glTF file.

    python prototypes/painted3d/make_village.py

It writes tests/data/painted3d/village.glb. The model is only a guide: the
material names tell the painter what each surface is, and the brush strokes
painted on it are what gets drawn. Meters, y up. Needs nothing but Python.
"""

import json
import math
import random
import struct
from pathlib import Path

OUT = Path(__file__).resolve().parents[2] / "tests" / "data" / "painted3d" / "village.glb"

MATERIALS = {
    "grass": (0.36, 0.47, 0.20),
    "dirt": (0.52, 0.40, 0.27),
    "shore": (0.50, 0.46, 0.38),
    "water": (0.16, 0.36, 0.44),
    "planks": (0.50, 0.33, 0.20),
    "planks_dark": (0.36, 0.25, 0.18),
    "thatch": (0.68, 0.53, 0.28),
    "shingle": (0.38, 0.33, 0.33),
    "beam": (0.30, 0.19, 0.12),
    "log": (0.45, 0.33, 0.23),
    "stone": (0.50, 0.50, 0.51),
    "rock": (0.43, 0.43, 0.46),
    "door": (0.42, 0.14, 0.10),
    "glow": (1.00, 0.72, 0.30),
    "fire": (1.00, 0.45, 0.10),
    "pine": (0.13, 0.27, 0.20),
    "leaf": (0.62, 0.42, 0.13),
    "sail_red": (0.68, 0.16, 0.12),
    "sail_cream": (0.88, 0.80, 0.64),
    "shield": (0.75, 0.58, 0.18),
    "mountain": (0.36, 0.40, 0.50),
    "sky": (0.55, 0.68, 0.85),
}
MATERIAL_INDEX = {name: i for i, name in enumerate(MATERIALS)}

rng = random.Random(7)


def sub(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def dot(a, b):
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


class Part:
    """One object: its triangles by material, placed by a node."""

    def __init__(self, name, at=(0, 0, 0), turn=0.0):
        self.name = name
        self.at = at
        self.turn = turn
        self.triangles = {}

    def tri(self, material, a, b, c):
        n = cross(sub(b, a), sub(c, a))
        if dot(n, n) > 1e-12:
            self.triangles.setdefault(material, []).append((a, b, c))

    def face(self, material, points):
        for i in range(1, len(points) - 1):
            self.tri(material, points[0], points[i], points[i + 1])

    def convex(self, material, points, faces, skip=()):
        """Faces of a convex solid, turned to face outward; skip leaves out
        those buried in a joint."""
        middle = tuple(sum(p[k] for p in points) / len(points) for k in range(3))
        for index, face in enumerate(faces):
            if index in skip:
                continue
            ring = [points[i] for i in face]
            n = (0, 0, 0)
            for i in range(1, len(ring) - 1):
                m = cross(sub(ring[i], ring[0]), sub(ring[i + 1], ring[0]))
                n = (n[0] + m[0], n[1] + m[1], n[2] + m[2])
            if dot(n, sub(ring[0], middle)) < 0:
                ring.reverse()
            self.face(material, ring)

    def hexahedron(self, material, bottom, top, skip=()):
        self.convex(material, list(bottom) + list(top),
                    [(0, 1, 2, 3), (4, 5, 6, 7), (0, 1, 5, 4), (1, 2, 6, 5), (2, 3, 7, 6), (3, 0, 4, 7)], skip)

    def box(self, material, center, size):
        x, y, z = center
        w, h, d = (s / 2 for s in size)
        ring = [(x - w, z - d), (x + w, z - d), (x + w, z + d), (x - w, z + d)]
        self.hexahedron(material, [(a, y - h, b) for a, b in ring], [(a, y + h, b) for a, b in ring])

    def bar(self, material, a, b, thick, sides=4, tip=0.0):
        """A beam or pole from a to b; tip adds a point past b."""
        d = sub(b, a)
        length = math.sqrt(dot(d, d))
        d = tuple(k / length for k in d)
        up = (0, 1, 0) if abs(d[1]) < 0.9 else (1, 0, 0)
        u = cross(d, up)
        m = math.sqrt(dot(u, u))
        u = tuple(k / m for k in u)
        v = cross(d, u)
        r = thick / 2 * (1.414 if sides == 4 else 1.0)
        points = []
        for end in (a, b):
            for i in range(sides):
                t = 2 * math.pi * (i + 0.5) / sides
                points.append(tuple(end[k] + r * (math.cos(t) * u[k] + math.sin(t) * v[k]) for k in range(3)))
        faces = [tuple(range(sides))] + [(i, (i + 1) % sides, sides + (i + 1) % sides, sides + i) for i in range(sides)]
        if tip > 0:
            points.append(tuple(b[k] + d[k] * tip for k in range(3)))
            faces += [(sides + i, sides + (i + 1) % sides, 2 * sides) for i in range(sides)]
        else:
            faces.append(tuple(range(sides, 2 * sides)))
        self.convex(material, points, faces)

    def cone(self, material, base, radius, height, sides=9):
        points = [(base[0] + radius * math.cos(2 * math.pi * i / sides), base[1],
                   base[2] + radius * math.sin(2 * math.pi * i / sides)) for i in range(sides)]
        points.append((base[0], base[1] + height, base[2]))
        self.convex(material, points,
                    [tuple(range(sides))] + [(i, (i + 1) % sides, sides) for i in range(sides)])

    def blob(self, material, center, radius, rough, rings=5, sides=8):
        def at(i, j):
            theta = math.pi * i / rings
            phi = 2 * math.pi * (j % sides) / sides
            seed = random.Random(int(center[0] * 971 + center[2] * 313) * 1000 + (i * sides + j % sides if 0 < i < rings else i))
            k = 1 + rough * (seed.random() - 0.5)
            return (center[0] + radius[0] * k * math.sin(theta) * math.cos(phi),
                    center[1] + radius[1] * k * math.cos(theta),
                    center[2] + radius[2] * k * math.sin(theta) * math.sin(phi))
        for i in range(rings):
            for j in range(sides):
                for t in ((at(i, j), at(i, j + 1), at(i + 1, j + 1)), (at(i, j), at(i + 1, j + 1), at(i + 1, j))):
                    n = cross(sub(t[1], t[0]), sub(t[2], t[0]))
                    self.tri(material, *(t if dot(n, sub(t[0], center)) >= 0 else (t[0], t[2], t[1])))


parts = []


def part(name, at=(0, 0, 0), turn=0.0):
    p = Part(name, at, turn)
    parts.append(p)
    return p


def smooth(a, b, x):
    t = max(0.0, min(1.0, (x - a) / (b - a)))
    return t * t * (3 - 2 * t)


def street(z):
    """Where the middle of the street is."""
    return 1.6 * math.sin(z * 0.07)


def height(x, z):
    rolling = 0.35 * math.sin(x * 0.13 + 1) * math.cos(z * 0.11) + 0.2 * math.sin(x * 0.31 + z * 0.23)
    hill = 11 * smooth(-32, -85, x) + 8 * smooth(-58, -100, z) + 5 * smooth(58, 100, z) * smooth(20, -20, x)
    flat = 1 - 0.8 * smooth(16, 4, abs(x - street(z)))
    shore = -3.2 * smooth(24, 37, x + 2.5 * math.sin(z * 0.09))
    return rolling * flat + hill * (1 - smooth(22, 40, x)) + shore


def terrain():
    ground = part("ground")
    step = 1.6
    count = int(180 / step)
    for i in range(count):
        for j in range(count):
            x, z = -100 + i * step, -100 + j * step
            if x > 52:
                continue
            corner = [(a, height(a, b), b) for a, b in ((x, z), (x, z + step), (x + step, z + step), (x + step, z))]
            cx, cz = x + step / 2, z + step / 2
            wide = 2.6 + 0.5 * math.sin(cz * 0.6)
            on_street = abs(cx - street(cz)) < wide and -34 < cz < 62
            on_square = math.hypot(cx - 1, (cz - 4) * 1.1) < 6.5
            to_dock = abs(cz - 5) < 2 and 0 < cx < 30
            if height(cx, cz) < -0.55:
                material = "shore"
            elif on_street or on_square or to_dock:
                material = "dirt"
            else:
                material = "grass"
            ground.face(material, corner)
    water = part("water")
    for i in range(14):
        for j in range(22):
            x, z = 22 + i * 12, -130 + j * 12
            water.face("water", [(x, -0.95, z), (x, -0.95, z + 12), (x + 12, -0.95, z + 12), (x + 12, -0.95, z)])


def backdrop():
    for ring, (radius, tall, sides) in enumerate(((150, 38, 44), (215, 74, 40))):
        range_ = part("mountains_%d" % ring)
        crest = [tall * (0.45 + 0.55 * abs(math.sin(i * 1.7 + ring) * math.cos(i * 0.53))) for i in range(sides)]
        for i in range(sides):
            a, b = 2 * math.pi * i / sides, 2 * math.pi * (i + 1) / sides
            ca, cb = crest[i], crest[(i + 1) % sides]

            def at(angle, r, y):
                return (r * math.cos(angle), y, r * math.sin(angle))
            low = [at(a, radius, -3), at(b, radius, -3)]
            mid = [at(a, radius + 14, ca * 0.5), at(b, radius + 14, cb * 0.5)]
            top = [at(a, radius + 26, ca), at(b, radius + 26, cb)]
            for quad in ([low[0], low[1], mid[1], mid[0]], [mid[0], mid[1], top[1], top[0]]):
                n = cross(sub(quad[1], quad[0]), sub(quad[2], quad[0]))
                range_.face("mountain", quad if dot(n, (-quad[0][0], 40, -quad[0][2])) > 0 else quad[::-1])
    sky = part("sky")
    rings, sides, r = 8, 32, 330
    for i in range(rings):
        for j in range(sides):
            def at(i, j):
                t = -0.12 + (math.pi / 2 + 0.12) * i / rings
                p = 2 * math.pi * j / sides
                return (r * math.cos(t) * math.cos(p), r * math.sin(t), r * math.cos(t) * math.sin(p))
            quad = [at(i, j), at(i, j + 1), at(i + 1, j + 1), at(i + 1, j)]
            n = cross(sub(quad[1], quad[0]), sub(quad[2], quad[0]))
            sky.face("sky", quad if dot(n, quad[0]) < 0 else quad[::-1])


def roof(p, material, w, l, eaves, ridge, over, over_end, thick=0.28):
    """Two slabs meeting at a ridge, carried past the walls."""
    slope = (ridge - eaves) / (w / 2)
    for side in (-1, 1):
        x0, y0 = 0.0, ridge + 0.1
        x1, y1 = side * (w / 2 + over), eaves + 0.1 - slope * over
        z = l / 2 + over_end
        bottom = [(x0, y0, -z), (x1, y1, -z), (x1, y1, z), (x0, y0, z)]
        p.hexahedron(material, bottom, [(a, b + thick, c) for a, b, c in bottom], skip=(5,))
    # Crossed boards at each gable, carried up past the ridge.
    for end in (-1, 1):
        z = end * (l / 2 + over_end + 0.06)
        for side in (-1, 1):
            low = (side * (w / 2 + over), eaves - slope * over + 0.25, z)
            high = (-side * 0.75, ridge + 0.75 * slope + 0.25, z)
            p.bar("beam", low, high, 0.2)
    p.bar("beam", (0, ridge + 0.52, -l / 2 - over_end), (0, ridge + 0.52, l / 2 + over_end), 0.26)


def walls(p, material, w, l, base, eaves, ridge):
    outline = [(-w / 2, base), (w / 2, base), (w / 2, eaves), (0, ridge), (-w / 2, eaves)]
    points = [(x, y, -l / 2) for x, y in outline] + [(x, y, l / 2) for x, y in outline]
    p.convex(material, points, [(0, 1, 2, 3, 4), (5, 6, 7, 8, 9)] + [(i, (i + 1) % 5, 5 + (i + 1) % 5, 5 + i) for i in range(5)])


def house(name, x, z, turn, w, l, eaves, ridge, wall="planks", cover="thatch"):
    p = part(name, (x, height(x, z), z), turn)
    p.box("stone", (0, 0.0, 0), (w + 0.5, 1.1, l + 0.5))
    walls(p, wall, w, l, 0.5, eaves, ridge)
    roof(p, cover, w, l, eaves, ridge, 0.9, 0.8)
    for sx in (-1, 1):
        for sz in (-1, 1):
            p.bar("beam", (sx * w / 2, 0.4, sz * l / 2), (sx * w / 2, eaves, sz * l / 2), 0.3)
        p.bar("beam", (sx * (w / 2 + 0.02), eaves - 0.1, -l / 2), (sx * (w / 2 + 0.02), eaves - 0.1, l / 2), 0.22)
        for k in range(int(l // 3.4)):
            wz = (k + 0.5 - (l // 3.4) / 2) * 3.2
            p.box("glow", (sx * (w / 2 + 0.03), eaves * 0.62, wz), (0.08, 0.6, 0.6))
            p.box("beam", (sx * (w / 2 + 0.05), eaves * 0.62 + 0.38, wz), (0.16, 0.14, 0.9))
            p.box("beam", (sx * (w / 2 + 0.05), eaves * 0.62 - 0.38, wz), (0.16, 0.14, 0.9))
    front = l / 2
    p.bar("beam", (-w / 2, eaves, front + 0.03), (w / 2, eaves, front + 0.03), 0.24)
    p.box("door", (0, 1.45, front + 0.05), (1.25, 1.95, 0.12))
    for sx in (-1, 1):
        p.bar("beam", (sx * 0.75, 0.5, front + 0.08), (sx * 0.75, 2.6, front + 0.08), 0.2)
    p.bar("beam", (-0.95, 2.6, front + 0.08), (0.95, 2.6, front + 0.08), 0.22)
    p.box("stone", (0, 0.2, front + 0.75), (1.8, 0.5, 1.0))
    if ridge > 5:
        p.box("glow", (0, eaves + (ridge - eaves) * 0.38, front + 0.04), (0.6, 0.7, 0.08))
    return p


def longhouse():
    x, z = 0.0, -46.0
    p = house("great_hall", x, z, 0, 11, 22, 3.6, 10.4, "planks_dark", "shingle")
    # The porch, with its own lower roof, and carved posts.
    p.box("stone", (0, 0.15, 13.6), (7, 0.7, 5.0))
    for sx in (-1, 1):
        p.bar("log", (sx * 2.7, 0.4, 15.4), (sx * 2.7, 3.6, 15.4), 0.45, 8)
        low, high = (sx * 3.8, 3.1, 0), (0, 6.2, 0)
        bottom = [(low[0], low[1], 11), (low[0], low[1], 16.4), (high[0], high[1], 16.4), (high[0], high[1], 11)]
        p.hexahedron("shingle", bottom, [(a, b + 0.25, c) for a, b, c in bottom], skip=(4,))
        p.bar("beam", (sx * 3.8, 3.3, 16.5), (-sx * 0.7, 6.95, 16.5), 0.24)
        p.bar("beam", (sx * 5.5, 0.5, 11.02), (sx * 5.5, 3.7, 11.02), 0.4)
        # Shields on the front wall.
        for k in range(2):
            c = (sx * (3.6 + k * 1.15 - 0.3), 2.3 + 0.7, 11.12)
            p.bar("shield" if k else "door", c, (c[0], c[1], c[2] + 0.12), 0.95, 10)


def tower(x, z):
    p = part("watchtower", (x, height(x, z), z), 0.3)
    for sx in (-1, 1):
        for sz in (-1, 1):
            p.bar("log", (sx * 1.9, -0.3, sz * 1.9), (sx * 1.4, 9.4, sz * 1.4), 0.34, 6)
        for a, b in ((0.4, 3.4), (3.4, 6.4)):
            p.bar("beam", (sx * 1.85, a, -1.8), (sx * 1.65, b, 1.65), 0.16)
            p.bar("beam", (-1.8, a, sx * 1.85), (1.65, b, sx * 1.65), 0.16)
    p.box("planks", (0, 6.7, 0), (4.2, 0.25, 4.2))
    for sx in (-1, 1):
        p.box("planks", (sx * 2.0, 7.4, 0), (0.12, 1.1, 4.1))
        p.box("planks", (0, 7.4, sx * 2.0), (4.1, 1.1, 0.12))
    p.convex("thatch", [(-2.5, 9.2, -2.5), (2.5, 9.2, -2.5), (2.5, 9.2, 2.5), (-2.5, 9.2, 2.5), (0, 12.2, 0)],
             [(0, 1, 2, 3), (0, 1, 4), (1, 2, 4), (2, 3, 4), (3, 0, 4)])


def palisade():
    """The log wall round the landward side, with a gate on the street."""
    points = []
    for i in range(200):
        t = i / 199
        angle = math.radians(68 + t * 214)
        x, z = 36 * math.cos(angle) - 2, 60 * math.sin(angle) - 4
        points.append((x, z))
    run = []
    kept = 0.0
    last = points[0]
    stretch = 0
    p = part("palisade_00")
    for q in points[1:]:
        length = math.hypot(q[0] - last[0], q[1] - last[1])
        while kept < length:
            x = last[0] + (q[0] - last[0]) * kept / length
            z = last[1] + (q[1] - last[1]) * kept / length
            kept += 0.62
            if x > 20 or (z > 0 and abs(x - street(z)) < 3.4):
                continue
            y = height(x, z)
            tall = 3.1 + 0.5 * rng.random()
            p.bar("log", (x, y - 0.4, z), (x + 0.08 * (rng.random() - 0.5), y + tall, z), 0.56, 6, 0.5)
            stretch += 1
            if stretch % 14 == 0:
                p = part("palisade_%02d" % (stretch // 14))
        kept -= length
        last = q
    gz = 54.5
    gate = part("gate", (street(gz), height(street(gz), gz), gz))
    for sx in (-1, 1):
        gate.bar("log", (sx * 3.0, -0.4, 0), (sx * 3.0, 6.2, 0), 0.7, 8, 0.7)
        gate.bar("door", (sx * 1.6, 5.0, 0.42), (sx * 1.6, 5.0, 0.55), 1.0, 10)
    gate.bar("beam", (-4.2, 5.0, 0), (4.2, 5.0, 0), 0.5)
    gate.bar("beam", (-3.6, 5.9, 0), (3.6, 5.9, 0), 0.34)


def dock():
    p = part("dock")
    p.box("planks", (36, 0.35, 5), (20, 0.22, 3.2))
    p.box("planks", (45, 0.35, 11), (3.2, 0.22, 9))
    for k in range(6):
        for sz in (-1, 1):
            p.bar("log", (28 + k * 3.4, -3.4, 5 + sz * 1.7), (28 + k * 3.4, 1.1, 5 + sz * 1.7), 0.32, 6)
    for k in range(3):
        p.bar("log", (46.8, -3.4, 9 + k * 3), (46.8, 1.2, 9 + k * 3), 0.32, 6)


def longship(name, x, z, turn):
    p = part(name, (x, -0.95, z), turn)
    stations = 13
    rows = []
    for i in range(stations):
        t = -1 + 2 * i / (stations - 1)
        wide = 1.75 * (1 - abs(t) ** 2.6) + 0.06
        lift = 0.5 + 2.3 * abs(t) ** 3.4
        keel = -0.5 + 1.9 * abs(t) ** 3
        rows.append([(-wide, 0.75 + lift, t * 8), (-wide * 0.75, keel + 0.65, t * 8), (0, keel, t * 8),
                     (wide * 0.75, keel + 0.65, t * 8), (wide, 0.75 + lift, t * 8)])
    for a, b in zip(rows, rows[1:]):
        for k in range(4):
            quad = [a[k], a[k + 1], b[k + 1], b[k]]
            middle = (0, 1.2, (a[0][2] + b[0][2]) / 2)
            n = cross(sub(quad[1], quad[0]), sub(quad[2], quad[0]))
            quad = quad if dot(n, sub(quad[0], middle)) > 0 else quad[::-1]
            p.face("planks", quad)
            # The inside of the hull.
            p.face("planks_dark", quad[::-1])
        deck = [(a[0][0] * 0.95, 0.75, a[0][2]), (b[0][0] * 0.95, 0.75, b[0][2]),
                (b[4][0] * 0.95, 0.75, b[4][2]), (a[4][0] * 0.95, 0.75, a[4][2])]
        p.face("planks", deck)
    for end in (-1, 1):
        a, b, c = (0, 3.3, end * 7.95), (0, 4.6, end * 8.35), (0, 5.2, end * 7.7)
        p.bar("beam", a, b, 0.3)
        p.bar("beam", b, c, 0.3, 4, 0.4)
    for k in range(7):
        for sx in (-1, 1):
            z0 = -4.2 + k * 1.4
            t = z0 / 8
            wide = 1.75 * (1 - abs(t) ** 2.6) + 0.08
            c = (sx * wide, 1.2 + 2.3 * abs(t) ** 3.4, z0)
            p.bar(("shield", "door", "sail_cream")[k % 3], c, (c[0] + sx * 0.1, c[1], c[2]), 0.95, 10)
    p.bar("log", (0, 0.5, 0), (0, 9.6, 0), 0.26, 6)
    p.bar("beam", (-3.4, 8.6, 0.2), (3.4, 8.6, 0.2), 0.18)
    # The sail, belly forward, in stripes.
    for s in range(8):
        x0, x1 = -3.2 + s * 0.8, -2.4 + s * 0.8
        for r in range(4):
            y0, y1 = 3.2 + r * 1.32, 3.2 + (r + 1) * 1.32

            def belly(y):
                return 0.35 + 1.0 * math.sin(math.pi * (y - 3.2) / 5.4)
            bottom = [(x0, y0, belly(y0)), (x1, y0, belly(y0)), (x1, y1, belly(y1)), (x0, y1, belly(y1))]
            p.hexahedron("sail_red" if s % 2 == 0 else "sail_cream", bottom, [(a, b, c + 0.05) for a, b, c in bottom])


def pine(index, x, z, tall):
    p = part("pine_%02d" % index, (x, height(x, z) - 0.2, z), rng.random() * 6)
    p.bar("log", (0, 0, 0), (0, tall * 0.3, 0), 0.4, 6)
    for k in range(4):
        low = tall * (0.16 + 0.2 * k)
        p.cone("pine", (0, low, 0), tall * (0.24 - 0.045 * k), tall * (0.36 - 0.03 * k))


def birch(index, x, z, tall):
    p = part("birch_%02d" % index, (x, height(x, z) - 0.2, z))
    p.bar("log", (0, 0, 0), (0.2, tall * 0.6, 0), 0.3, 6)
    for k in range(4):
        a = k * 2.2 + index
        p.blob("leaf", (0.9 * math.cos(a), tall * (0.6 + 0.1 * k), 0.9 * math.sin(a)), (1.5, 1.2, 1.5), 0.3)


def props():
    fire = part("fire_pit", (1.0, height(1, 4), 4.0))
    for k in range(9):
        a = 2 * math.pi * k / 9
        fire.blob("stone", (1.15 * math.cos(a), 0.12, 1.15 * math.sin(a)), (0.32, 0.26, 0.3), 0.3, 4, 6)
    for k in range(4):
        a = math.pi * k / 4
        fire.bar("log", (-0.7 * math.cos(a), 0.15, -0.7 * math.sin(a)), (0.35 * math.cos(a), 0.75, 0.35 * math.sin(a)), 0.18, 6)
    fire.cone("fire", (0, 0.2, 0), 0.55, 1.5, 7)

    for i, (x, z) in enumerate(((5.2, 11), (5.9, 11.7), (-5, -5), (-5.6, -4.2), (27, 8), (27.8, 8.6), (5.0, -14), (-4.6, 17.5))):
        barrel = part("barrel_%02d" % i, (x, height(x, z), z), i)
        barrel.bar("planks", (0, 0, 0), (0, 0.5, 0), 0.78, 9)
        barrel.bar("planks", (0, 0.5, 0), (0, 1.0, 0), 0.78, 9)
        barrel.bar("beam", (0, 0.42, 0), (0, 0.56, 0), 0.85, 9)
    for i, (x, z) in enumerate(((26.4, 2.4), (27.6, 2.0), (26.9, 1.0), (-5.4, 9.4), (5.8, -4.5))):
        crate = part("crate_%02d" % i, (x, height(x, z) + 0.42, z), i * 0.7)
        crate.box("planks", (0, 0, 0), (0.95, 0.9, 0.95))
    cart = part("cart", (-5.0, height(-5, 25), 25), 0.5)
    cart.box("planks", (0, 0.95, 0), (1.5, 0.14, 2.6))
    for sx in (-1, 1):
        cart.box("planks", (sx * 0.72, 1.25, 0), (0.1, 0.5, 2.6))
        cart.bar("beam", (sx * 0.85, 0.6, 0), (sx * 1.0, 0.6, 0), 1.2, 12)
        cart.bar("beam", (sx * 0.5, 0.95, 1.2), (sx * 0.4, 0.5, 3.2), 0.12)
    for k in range(5):
        cart.blob("thatch", (0.35 * math.cos(k * 2.1), 1.35 + 0.1 * k, -0.9 + 0.42 * k), (0.55, 0.42, 0.5), 0.3, 4, 7)
    rune = part("rune_stone", (-4.4, height(-4.4, -20), -20), 0.5)
    rune.hexahedron("rock", [(-0.8, -0.3, -0.35), (0.8, -0.3, -0.35), (0.8, -0.3, 0.35), (-0.8, -0.3, 0.35)],
                    [(-0.55, 2.6, -0.2), (0.35, 3.1, -0.2), (0.35, 3.1, 0.2), (-0.55, 2.6, 0.2)])
    rack = part("fish_rack", (22, height(22, 14), 14), 0.3)
    for sz in (-1, 1):
        for sx in (-1, 1):
            rack.bar("log", (sx * 0.8, 0, sz * 2.2), (-sx * 0.1, 2.3, sz * 2.2), 0.14, 5)
    rack.bar("log", (0, 2.2, -2.6), (0, 2.2, 2.6), 0.14, 5)
    for k in range(9):
        rack.box("sail_cream", (0, 1.8, -2.0 + k * 0.5), (0.08, 0.7, 0.2))
    for i in range(26):
        while True:
            x, z = rng.uniform(-60, 33), rng.uniform(-60, 60)
            if abs(x - street(z)) > 19 and (abs(z - 5) > 6 or x < 0):
                break
        size = rng.uniform(0.5, 1.5) * (1.4 if x > 22 else 1)
        rock = part("rock_%02d" % i, (x, height(x, z), z))
        rock.blob("rock", (0, 0.15 * size, 0), (size * 1.2, size * 0.8, size), 0.45, 5, 7)


def trees():
    placed = []
    index = 0
    tries = 0
    while index < 74 and tries < 5000:
        tries += 1
        x, z = rng.uniform(-88, 14), rng.uniform(-92, 76)
        inside = ((x + 2) / 42) ** 2 + ((z + 4) / 66) ** 2
        if inside < 1 or (abs(x - street(z)) < 7 and z > 0):
            continue
        # Clear of the end of the flight.
        if math.hypot(x + 36, z - 24) < 13:
            continue
        if any(math.hypot(x - a, z - b) < 4.2 for a, b in placed):
            continue
        placed.append((x, z))
        pine(index, x, z, rng.uniform(8, 14))
        index += 1
    for i, (x, z) in enumerate(((-22, 8), (-21, -20), (19, -24), (-23, 34), (20, 30))):
        birch(i, x, z, rng.uniform(6, 7.5))


def village():
    side = math.pi / 2
    for i, (x, z, turn, w, l, eaves, ridge, wall, cover) in enumerate((
            (-12.5, 38, side, 6, 9, 2.6, 6.2, "planks", "thatch"),
            (12.5, 40, -side, 6.4, 9, 2.7, 6.6, "planks_dark", "shingle"),
            (-13.0, 24, side + 0.1, 6.2, 10, 2.6, 6.4, "planks_dark", "thatch"),
            (13.0, 25, -side - 0.08, 6, 9, 2.6, 6.2, "planks", "thatch"),
            (-13.5, 9, side - 0.06, 6.8, 10, 2.8, 7.0, "planks", "shingle"),
            (14.0, 14.5, -side, 5.6, 9, 2.5, 5.9, "planks_dark", "thatch"),
            (-12.5, -6, side, 6, 9, 2.6, 6.2, "planks", "thatch"),
            (13.0, -6, -side + 0.08, 6.4, 10, 2.7, 6.6, "planks", "shingle"),
            (-12.5, -20.5, side + 0.12, 6.2, 9, 2.6, 6.4, "planks_dark", "thatch"),
            (12.5, -20, -side - 0.1, 6, 9, 2.6, 6.2, "planks", "thatch"),
            (22.5, -13, 0.3, 5, 7, 2.4, 5.4, "planks_dark", "thatch"),
            (-24.5, 17, 0.2, 5, 7, 2.4, 5.4, "planks", "thatch"))):
        house("house_%02d" % i, x, z, turn, w, l, eaves, ridge, wall, cover)
    longhouse()
    tower(19.5, 46)


def write():
    binary = bytearray()
    views, accessors, meshes, nodes = [], [], [], []
    count = 0
    for p in parts:
        primitives = []
        for material, triangles in p.triangles.items():
            index, vertices, order = {}, [], []
            for triangle in triangles:
                for v in triangle:
                    key = tuple(round(k, 4) for k in v)
                    if key not in index:
                        index[key] = len(vertices)
                        vertices.append(key)
                    order.append(index[key])
            count += len(triangles)
            while len(binary) % 4:
                binary.append(0)
            views.append({"buffer": 0, "byteOffset": len(binary), "byteLength": len(vertices) * 12, "target": 34962})
            for v in vertices:
                binary += struct.pack("<3f", *v)
            accessors.append({"bufferView": len(views) - 1, "componentType": 5126, "count": len(vertices), "type": "VEC3",
                              "min": [min(v[k] for v in vertices) for k in range(3)],
                              "max": [max(v[k] for v in vertices) for k in range(3)]})
            wide = len(vertices) > 65535
            views.append({"buffer": 0, "byteOffset": len(binary), "byteLength": len(order) * (4 if wide else 2), "target": 34963})
            binary += struct.pack("<%d%s" % (len(order), "I" if wide else "H"), *order)
            accessors.append({"bufferView": len(views) - 1, "componentType": 5125 if wide else 5123, "count": len(order), "type": "SCALAR"})
            primitives.append({"attributes": {"POSITION": len(accessors) - 2}, "indices": len(accessors) - 1,
                               "material": MATERIAL_INDEX[material]})
        meshes.append({"name": p.name, "primitives": primitives})
        node = {"name": p.name, "mesh": len(meshes) - 1, "translation": [round(k, 4) for k in p.at]}
        if p.turn:
            node["rotation"] = [0, math.sin(p.turn / 2), 0, math.cos(p.turn / 2)]
        nodes.append(node)
    while len(binary) % 4:
        binary.append(0)
    gltf = {
        "asset": {"version": "2.0", "generator": "Phoenix make_village.py"},
        "scene": 0,
        "scenes": [{"nodes": list(range(len(nodes)))}],
        "nodes": nodes,
        "meshes": meshes,
        "materials": [{"name": name, "pbrMetallicRoughness": {"baseColorFactor": [*map(light, color), 1], "metallicFactor": 0}}
                      for name, color in MATERIALS.items()],
        "accessors": accessors,
        "bufferViews": views,
        "buffers": [{"byteLength": len(binary)}],
    }
    text = json.dumps(gltf, separators=(",", ":")).encode()
    text += b" " * (-len(text) % 4)
    OUT.parent.mkdir(parents=True, exist_ok=True)
    with open(OUT, "wb") as f:
        f.write(struct.pack("<4sII", b"glTF", 2, 12 + 8 + len(text) + 8 + len(binary)))
        f.write(struct.pack("<I4s", len(text), b"JSON") + text)
        f.write(struct.pack("<I4s", len(binary), b"BIN\0") + binary)
    print("%s: %d objects, %d triangles, %d KB" % (OUT, len(parts), count, OUT.stat().st_size // 1024))


def light(share):
    """A screen's share of a color as the share of light glTF files give."""
    return share / 12.92 if share <= 0.04045 else ((share + 0.055) / 1.055) ** 2.4


if __name__ == "__main__":
    terrain()
    backdrop()
    village()
    palisade()
    dock()
    longship("longship", 41, 16.5, 0.15)
    longship("longship_far", 62, -26, 0.9)
    props()
    trees()
    write()
