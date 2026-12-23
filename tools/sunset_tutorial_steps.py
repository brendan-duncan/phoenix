"""Make the step pictures for website/tutorial-sunset.html.

    python tools/sunset_tutorial_steps.py [group ...]

Opens the finished tutorial file, clears one layer at a time and draws it
again in the order the tutorial teaches, saving a picture after each step.
Each redrawn layer is compared with the finished file. The groups are sky,
towers, viaduct, walls and street; name some to make only those. The finished file
is never saved.
"""
from io import BytesIO
from math import cos, sin, pi
from pathlib import Path
from random import Random
import os
import subprocess
import sys
import tempfile

from PIL import Image, ImageChops, ImageDraw, ImageFont, ImageStat

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "python"))
import phoenix
from phoenix.illustration import PaintLayer, project

OUT = ROOT / "website" / "assets" / "tutorials" / "sunset"
SCENE = OUT / "sunset-over-the-viaduct.phx"
ORDER = ["Amber sky", "Sun and distant roofs", "Salt air", "Elevated railway", "Train Ink Color", "Train Ink",
         "West balconies", "East balconies", "Hatching", "Screen Tone", "Newsprint"]
INK, ROSE, GOLD, PLUM = "#180F29", "#EA3C62", "#FFDA53", "#4A2154"
FULL = (0, 0, 1280, 560)


class Recorder(PaintLayer):
    """Collects a building's polygons instead of drawing them."""
    def __init__(self):
        self.shapes = []

    def polygon(self, points, fill, stroke="none", width=1):
        self.shapes.append((list(points), fill, stroke, width))


def building(corners, floors, windows, **style):
    """A building's polygons, each with the part it is and its floor and window."""
    made = Recorder()
    made.building(corners, floors=floors, windows=windows, **style)
    tags = [("wall", 0, 0), ("dark edge", 0, 0), ("light edge", 0, 0)]
    for j in range(floors):
        tags += [("band", j, 0), ("cornice", j, 0)]
        for i in range(windows):
            tags += [(part, j, i) for part in ("shade", "frame", "pane", "pane", "ledge")]
        if j % 2:
            tags += [("slab", j, 0), ("rail", j, 0)] + [("post", j, i) for i in range(windows * 4 + 1)]
    assert len(tags) == len(made.shapes)
    return list(zip(tags, made.shapes))


class Studio:
    def __init__(self, session):
        self.s = session
        self.doc = session.open(str(SCENE))
        self.layers = {layer.name: layer for layer in self.doc.timelines[0].layers}
        self.tmp = Path(tempfile.mkdtemp())

    def show(self, top, *hide):
        """Show the layers from the bottom up to one of them."""
        last = ORDER.index(top)
        for i, name in enumerate(ORDER):
            self.layers[name].visible = i <= last and name not in hide

    def clear(self, name, mode="vector"):
        # All at once: deleting hundreds of shapes one by one takes minutes.
        self.layers[name].visible = True
        self.s.jsfl(f"""
            var doc = fl.getDocumentDOM(), line = doc.getTimeline();
            var at = line.findLayerIndex({name!r})[0];
            line.setSelectedLayers(at);
            line.setSelectedFrames([at, 0, 1]);
            doc.selectNone();
            doc.selection = line.layers[at].frames[0].elements;
            doc.deleteSelection();""")
        if len(self.layers[name].frames[0].elements):
            raise SystemExit(f"{name} was not cleared")
        return PaintLayer(self.s, name, mode, create=False)

    def render(self, width=1280):
        path = self.tmp / "frame.png"
        if width == 1280:
            self.s.export_png(self.doc, path, 0)
        else:
            # Enlarged, from a copy: export_png keeps to the stage's size.
            copy = self.tmp / "copy.phx"
            self.s.save(self.doc, copy, copy=True)
            command = [phoenix.find_phoenix(), "render", str(copy), "--range", "1-1", "--size",
                       f"{width}x{round(width * 560 / 1280)}", "--out", str(path)]
            env = dict(os.environ, QT_QPA_PLATFORM="offscreen")
            if subprocess.run(command, capture_output=True, env=env).returncode:
                print("Render failed; trying once more", flush=True)
                subprocess.run(command, check=True, env=env)
            path = self.tmp / "frame0001.png"
        with Image.open(BytesIO(path.read_bytes())) as image:
            return image.convert("RGB")

    def save(self, name, box=FULL, marks=None, width=900):
        """Save the part of the stage in box (x, y, width, height). marks draws notes on it."""
        x, y, w, h = box
        k = min(8192, max(1280, round(1280 * width / w))) / 1280
        image = self.render(round(1280 * k)).crop([round(v * k) for v in (x, y, x + w, y + h)])
        image = image.resize((width, round(width * h / w)), Image.LANCZOS)
        if marks:
            marks(Notes(image, x, y, width / w))
        image.save(OUT / f"step-{name}.webp", quality=88, method=6)
        print("step-" + name, image.size, flush=True)

    def check(self, name, before):
        """The redrawn layer has to match the finished file."""
        off = max(ImageStat.Stat(ImageChops.difference(before, self.render())).mean)
        print(f"{name}: mean difference {off:.3f}", flush=True)
        if off > .6:
            raise SystemExit(f"{name} no longer matches {SCENE.name}")


class Notes:
    """Labels and lines over a picture, placed in stage coordinates."""
    def __init__(self, image, x, y, k):
        self.d, self.x, self.y, self.k = ImageDraw.Draw(image), x, y, k
        self.font = ImageFont.truetype("consolab.ttf", 27)

    def at(self, p):
        return ((p[0] - self.x) * self.k, (p[1] - self.y) * self.k)

    def line(self, *points, arrow=False, color="#20142e", width=5):
        pts = [self.at(p) for p in points]
        self.d.line(pts, fill="#fff8e9", width=width + 5, joint="curve")
        self.d.line(pts, fill=color, width=width, joint="curve")
        if arrow:
            (a, b), (x, y) = pts[-2:]
            n = max(1e-6, ((x - a) ** 2 + (y - b) ** 2) ** .5)
            u, v = (x - a) / n, (y - b) / n
            self.d.polygon([(x + 12 * u, y + 12 * v), (x - 14 * u - 13 * v, y - 14 * v + 13 * u),
                            (x - 14 * u + 13 * v, y - 14 * v - 13 * u)], fill=color, outline="#fff8e9")

    def dot(self, p):
        x, y = self.at(p)
        self.d.ellipse([x - 9, y - 9, x + 9, y + 9], fill=GOLD, outline="#20142e", width=4)

    def label(self, p, text, anchor="mm", dx=0, dy=0):
        x, y = self.at(p)
        box = self.d.textbbox((x + dx, y + dy), text, font=self.font, anchor=anchor)
        self.d.rectangle([box[0] - 8, box[1] - 6, box[2] + 8, box[3] + 6], fill="#fff8e9", outline="#20142e", width=2)
        self.d.text((x + dx, y + dy), text, font=self.font, fill="#20142e", anchor=anchor)


def sky(st):
    st.show("Amber sky")
    before = st.render()
    rng = Random(267)
    art = st.clear("Amber sky", "hybrid")
    art.polygon([(0, 0), (1280, 0), (1280, 560), (0, 560)], "#FFDE80")
    st.save("sky-1")
    for i in range(6):
        y = 41 * i - 84
        path = [(-20, y + 140), (420, y), (880, y - 50), (1290, y - 260)]
        if i == 5:
            st.save("sky-2", marks=lambda n: n.line((40, 243), (420, 124), (880, 71), (1080, -20 + 45), arrow=True))
        art.stroke(path, "#F34B7060", 162, preset="Newsprint Wash")
    st.save("sky-3")
    for i in range(17):
        x, y = rng.randrange(1220), rng.randrange(20, 275)
        art.stroke([(x - 190, y + 54, .1), (x, y, .8), (x + 150, y - 47, .2)], "#F2526860", rng.randrange(8, 36),
                   preset="Chalk")
    st.save("sky-4")
    st.check("Amber sky", before)


def towers(st):
    st.show("Sun and distant roofs")
    before = st.render()
    rng = Random(267)
    for i in range(17):
        rng.randrange(1220), rng.randrange(20, 275), rng.randrange(8, 36)
    made = []
    for i in range(38):
        x = 256 + i * 21
        y = rng.randrange(284, 397) + 35 * sin(i * .4)
        w = rng.randrange(18, 61)
        made.append((x, y, w, rng.choice(["#EA7770", "#F7A56A", "#DF6573"])))

    def disc(art):
        art.polygon([(694 + 152 * cos(i * pi / 50), 235 + 152 * sin(i * pi / 50)) for i in range(100)], "#FFF9C9")

    def body(art, i):
        x, y, w, color = made[i]
        art.polygon([(x, y), (x + w, y - 4), (x + w + 21, 490), (x + 11, 490)], color, "#84345C", 1)

    def light(art, i):
        x, y, w, color = made[i]
        art.polygon([(x, y), (x + 6, y - 1), (x + 16, 449), (x + 11, 450)], "#FFCF76")

    def antenna(art, i):
        x, y, w, color = made[i]
        art.cable((x + 9, y - 27), (x + 11, y), 0, color=PLUM, width=1.4)

    art = st.clear("Sun and distant roofs")
    disc(art)

    def size(n):
        n.line((542, 235), (846, 235))
        n.line((694, 83), (694, 387))
        n.dot((694, 235))
        n.label((770, 235), "304 px")
        n.label((694, 235), "694, 235", dy=44)
    st.save("sun", marks=size, width=1200)

    one, box = 23, (610, 252, 372, 248)
    x, y, w, color = made[one]

    def corners(n):
        for p, anchor, dx, dy in (((x, y), "rm", -20, 0), ((x + w, y - 4), "lm", 20, 0),
                                  ((x + w + 21, 490), "lm", 20, -14), ((x + 11, 490), "rm", -20, -14)):
            n.dot(p)
            n.label(p, f"{p[0]:.0f}, {p[1]:.0f}", anchor, dx, dy)
    body(art, one)
    st.save("tower-1", box, corners)
    light(art, one)
    st.save("tower-2", box)
    antenna(art, one)
    st.save("tower-3", box)

    art = st.clear("Sun and distant roofs")
    disc(art)
    for i in range(38):
        if i == 22:
            st.save("tower-4", (240, 230, 498, 280))
        body(art, i)
        light(art, i)
        if i % 3:
            antenna(art, i)
    st.save("tower-5", (480, 230, 498, 280))
    st.save("towers")
    st.check("Sun and distant roofs", before)
    st.show("Salt air")
    st.save("haze-2")
    st.layers["Salt air"].visible = False
    st.save("haze-1", marks=lambda n: n.line((310, 390), (440, 366), (600, 341), (760, 325), (900, 332), (1040, 351),
                                              arrow=True))


def viaduct(st):
    st.show("Elevated railway")
    before = st.render()
    art = st.clear("Elevated railway")

    def arch(i):
        x, y = 155 + i * 97, 345 + (155 + i * 97) * .07
        pts = [(x, y), (x + 98, y + 7), (x + 98, 591), (x + 87, 591)]
        pts += [(x + 49 + 38 * cos(j * pi / 18), y + 93 - 49 * sin(j * pi / 18)) for j in range(19)]
        art.polygon(pts + [(x + 11, 591), (x, 591)], "#C14B65", INK, 3)

    def band(i):
        x, y = 155 + i * 97, 345 + (155 + i * 97) * .07
        art.polygon([(x, y + 13), (x + 96, y + 20), (x + 96, y + 26), (x, y + 20)], PLUM)
    box = (90, 330, 345, 230)

    def corners(n):
        for p, anchor, dx, dy in (((155, 356), "rm", -20, 0), ((253, 363), "lm", 20, 0), ((204, 400), "mm", 0, 40)):
            n.dot(p)
            n.label(p, f"{p[0]}, {p[1]}", anchor, dx, dy)
    arch(0)
    st.save("viaduct-1", box, corners)
    band(0)
    st.save("viaduct-2", box)
    arch(1)
    band(1)
    st.save("viaduct-3", box)
    for i in range(2, 10):
        arch(i)
        band(i)
    st.save("viaduct-4")
    art.cable((110, 348), (1160, 422), 0, color=INK, width=8)
    st.save("viaduct-5", box)
    art.cable((110, 346), (1160, 420), 0, color=GOLD, width=2)
    st.save("viaduct-6", box)
    st.check("Elevated railway", before)

    st.show("Train Ink")
    before = st.render()
    paint, ink = st.clear("Train Ink Color"), st.clear("Train Ink")

    def car(i):
        x = 438 + i * 108
        y = 335 + x * .07
        return [(x, y - 29), (x + 102, y - 22), (x + 102, y + 14), (x, y + 7)]

    def panes(i):
        x = 438 + i * 108
        y = 335 + x * .07
        for j in range(6):
            left, top = x + 5 + 16 * j, y - 25 + 1.12 * j
            yield j, [(left, top), (left + 12, top + 1), (left + 12, top + 16), (left, top + 15)]
    near, wide = (418, 322, 150, 75), (418, 296, 360, 180)

    def ends(n):
        for p, anchor, dy in ((car(0)[0], "mb", -22), (car(0)[1], "mb", -22), (car(0)[2], "mt", 24)):
            n.dot(p)
            n.label(p, f"{p[0]:.0f}, {p[1]:.0f}", anchor, dy=dy)
    ink.polygon(car(0), "none", INK, 2)
    st.save("train-1", near, ends)
    for j, pane in panes(0):
        ink.polygon(pane, "none", INK, 2)
    st.save("train-2", near)
    for i in (1, 2):
        ink.polygon(car(i), "none", INK, 2)
        for j, pane in panes(i):
            ink.polygon(pane, "none", INK, 2)
    st.save("train-3", wide)
    for i in range(3):
        paint.polygon(car(i), ROSE)
    st.save("train-4", wide)
    for i in range(3):
        for j, pane in panes(i):
            paint.polygon(pane, GOLD if j % 3 else "#7EFFDC")
    st.save("train-5", wide)
    st.check("Train", before)


CORNERS = [(315, 124), (405, 181), (467, 580), (275, 594)]


def walls(st):
    art = st.clear("West balconies")
    st.show("West balconies")
    corners = CORNERS
    peach = building(corners, 6, 3, wall="#F37B58", shadow="#803B5B", seed=13)
    p = project(corners)
    tall = (150, 80, 480, 480)

    left = list(peach)

    def add(*parts, at=None):
        """Draw these parts of the peach building, for one floor and window or for all that are left."""
        for one in list(left):
            (part, j, i), shape = one
            if part in parts and at in (None, (j, i)):
                art.polygon(*shape)
                left.remove(one)

    def guide(n):
        for y in (-75, 0, 75, 150, 330):
            n.line((0, y), (640, 330), color="#007478", width=3)
        n.line((315, 124), (640, 330), color="#007478", width=5)
        n.dot((640, 330))
        n.label((640, 330), "640, 330", dy=-42)
    st.save("wall-1", (200, 60, 500, 500), guide)

    def points(n):
        for q, anchor, dx in zip(corners, ("rm", "lm", "lm", "rm"), (-20, 20, 20, -20)):
            q = (q[0], min(q[1], 556))
            n.dot(q)
        for q, anchor, dx in zip(corners, ("rm", "lm", "lm", "rm"), (-20, 20, 20, -20)):
            n.label((q[0], min(q[1], 540)), f"{q[0]}, {q[1]}", anchor, dx)
    add("wall")
    st.save("wall-2", tall, points)
    add("dark edge", "light edge")
    st.save("wall-3", tall)
    add("band")
    st.save("wall-4", tall)
    add("cornice")
    st.save("wall-5", tall)

    # The first lit window on the third floor down.
    floor = 2
    column = next(i for (part, j, i), s in peach if part == "pane" and j == floor and s[1] == "#FFDE76")
    cx, cy = p(.055 + (column + .47) * .89 / 3, (floor + .49) / 6)
    close = (cx - 60, cy - 40, 120, 80)
    for name, part in (("1", "shade"), ("2", "frame"), ("3", "pane"), ("4", "ledge")):
        add(part, at=(floor, column))
        st.save("window-" + name, close)
    add("shade", "frame", "pane", "ledge")
    st.save("window-5", tall)

    cx, cy = p(.5, 3.75 / 6)
    porch = (cx - 141, cy - 94, 282, 188)
    for name, part in (("1", "slab"), ("2", "rail"), ("3", "post")):
        add(part)
        st.save("balcony-" + name, porch)


def street(st):
    st.show("East balconies")
    before = st.render()

    def side(flip):
        face = lambda pts: [(1280 - x if flip else x, y) for x, y in pts]
        yield building(face(CORNERS), 6, 3, wall="#F37B58", shadow="#803B5B", seed=13 + flip)
        yield building(face([(73, -75), (312, 78), (342, 600), (-55, 588)]), 6, 4, wall="#46B3AE" if flip else ROSE,
                       shadow="#3F2956", seed=45 + flip)
        yield building(face([(-70, -97), (159, 26), (152, 610), (-90, 611)]), 4, 2, wall="#8C315B", shadow=PLUM,
                       light="#FC775A", seed=1)
    art = st.clear("West balconies")
    st.show("West balconies")
    for k, one in enumerate(side(False)):
        for tag, shape in one:
            art.polygon(*shape)
        if k:
            st.save(f"street-{k}", (0, 0, 640, 560), width=700)
    st.show("East balconies")
    art = st.clear("East balconies")
    for one in side(True):
        for tag, shape in one:
            art.polygon(*shape)
    st.save("street-3", (640, 0, 640, 560), width=700)
    st.save("street-4", width=1200)
    st.check("Buildings", before)
    st.show("Hatching")
    st.save("shade-1", (0, 90, 240, 160))
    st.show("Screen Tone")
    st.save("shade-2", (240, 150, 330, 220))


GROUPS = dict(sky=sky, towers=towers, viaduct=viaduct, walls=walls, street=street)
if __name__ == "__main__":
    for group in sys.argv[1:] or GROUPS:
        with phoenix.Session() as session:
            GROUPS[group](Studio(session))
