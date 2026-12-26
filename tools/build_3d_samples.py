"""Builds the 3D samples on the website: a painted village with people and
drawn fire, smoke and gulls in it, a small lighthouse to paint, and a forest
of one tree and its copies.

    cmake --build build --config Release --target Phoenix painted3d_samples
    python tools/build_3d_samples.py [village] [lighthouse] [lighthouse-start] [forest] [film]

What is painted on models and filmed is made by painted3d_samples
(prototypes/painted3d/samples.cpp). The 2D art is drawn here, as an XFL
folder that Phoenix turns into a .phx for the scene to be put in. Drawings
that belong to a place in the 3D scene are on layers painted3d_samples pins
there; the gulls, whose places move, are keyed to where those are on the stage. The documents go to website/assets/samples/3d,
and with "film", or nothing named, movies and pictures of those named, or
of all, do too. "film" alone only films. The
forest was made by hand in the Paint window: prototypes/painted3d/models/forest.phx
is as it was left there, and only gets a camera that goes round it.
"""

import json
import math
import random
import re
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path as File

sys.path.insert(0, str(File(__file__).resolve().parent))
from build_templates import Path, circle, ellipse, frame, instance, keyed, layer, line_shape, shape, text, write_document, write_symbol  # noqa: E402

ROOT = File(__file__).resolve().parents[1]
EXE = ROOT / "build" / "Release"
OUT = ROOT / "website" / "assets" / "samples" / "3d"
WORK = ROOT / "build" / "3d-samples"
MODELS = ROOT / "prototypes" / "painted3d" / "models"
VILLAGE = ROOT / "tests" / "data" / "painted3d" / "village.glb"

METER = 100  # how many pixels of a pinned symbol are a meter in the scene


def loop_through(points):
    """A smooth closed outline through points."""
    count = len(points)
    middle = [((a[0] + b[0]) / 2, (a[1] + b[1]) / 2) for a, b in zip(points, points[1:] + points[:1])]
    path = Path(*middle[-1])
    for i in range(count):
        path.curve(*points[i], *middle[i])
    return path


def blob(cx, cy, rx, ry, rough, rng, count=10):
    out = []
    for i in range(count):
        a = 2 * math.pi * i / count
        k = 1 + rough * (rng.random() - 0.5)
        out.append((cx + rx * k * math.cos(a), cy + ry * k * math.sin(a)))
    return loop_through(out)


def fading(drawn, color, alpha, reach):
    """A shape filled with a color that thins out to nothing from 0 to reach."""
    fill = ('<LinearGradient><matrix><Matrix a="%.6f" d="1" tx="%.2f"/></matrix>'
            '<GradientEntry color="%s" alpha="%.3f" ratio="0"/><GradientEntry color="%s" alpha="0" ratio="1"/></LinearGradient>'
            % (reach / 1638.4, reach / 2, color, alpha, color))
    return re.sub(r"<SolidColor[^>]*/>", fill, drawn)


def pose(x, y, size=1.0, alpha=1.0, turn=0.0, sx=None):
    return dict(tx=x, ty=y, sx=size if sx is None else sx, sy=size, rotate=turn, alpha=None if alpha >= 1 else round(max(alpha, 0), 3))


def moving(name, symbol, keys, length, loop="loop", start=0, ease=None):
    """A layer whose symbol goes through poses, its own frames running on."""
    return layer(name, keyed(keys, length, lambda at, p: instance(symbol, **p, first_frame=at - start, loop=loop), ease=ease))


# --- Pinned to the scene -------------------------------------------------------

def standing(name, symbol, length, color="#4F80FF", reach=None):
    """A layer to be pinned to a place in the 3D scene: its symbol in the
    middle of the stage, on some of the frames or all."""
    first, last = reach or (0, length)
    spans = [(0, first, False), (first, last, True), (last, length, False)]
    return layer(name, [frame(at, end - at, [instance(symbol, 640, 360, first_frame=0)] if shows else [])
                        for at, end, shows in spans if end > at], color)


def keyed_to(name, symbol, places, color="#4F80FF", every=4, most=400, margin=250, reach=None):
    """A layer that keeps a symbol on a place that moves in the 3D scene, at
    the size a thing there has, and shows it only while that is in sight."""
    length = len(places)
    first, last = reach or (0, length)

    def shows(at):
        x, y, scale, seen = places[at]
        return first <= at < last and seen and 0 < scale < most and -margin < x < 1280 + margin and -margin < y < 720 + margin
    runs, at = [], 0
    while at < length:
        end = at
        while end < length and shows(end) == shows(at):
            end += 1
        runs.append([at, end, shows(at)])
        at = end
    # A blink is neither seen nor missed.
    tidy = []
    for run in runs:
        if tidy and (run[1] - run[0] < 9 or tidy[-1][2] == run[2]):
            tidy[-1][1] = run[1]
        else:
            tidy.append(run)
    frames = []
    for begin, end, seen in tidy:
        if not seen:
            frames.append(frame(begin, end - begin, []))
            continue
        keys = list(range(begin, end - 1, every))
        if keys[-1] != end - 1:
            keys.append(end - 1)
        for i, key in enumerate(keys):
            x, y, scale, _ = places[key]
            faded = (i == 0 and begin > first) or (i + 1 == len(keys) and end < last)
            until = keys[i + 1] if i + 1 < len(keys) else end
            frames.append(frame(key, until - key, [instance(symbol, **pose(x, y, scale / METER, 0 if faded else 1), first_frame=key - begin)],
                                tween=i + 1 < len(keys)))
    return layer(name, frames, color)


# --- Drawings ------------------------------------------------------------------

def flames(folder):
    """A fire a person high, six drawings, two frames each."""
    rng = random.Random(4)
    drawings = []
    for k in range(6):
        elements = []
        for color, wide, tall, tongues in (("#E8501A", 62, 150, 4), ("#F98A1E", 46, 112, 3), ("#FFC846", 30, 74, 3), ("#FFF0A8", 15, 38, 1)):
            points = [(-wide * 0.7, 4), (-wide, -tall * 0.16)]
            for t in range(tongues):
                x = -wide * 0.72 + 1.44 * wide * (t + 0.5) / tongues
                high = tall * (1 - 0.55 * abs(x / wide) ** 1.3) * rng.uniform(0.78, 1.12)
                lean = rng.uniform(-12, 12)
                points += [(x - wide * 0.2, -high * 0.55), (x + lean, -high * 1.12), (x + lean * 0.6 + 1, -high * 1.1), (x + wide * 0.22, -high * 0.5)]
            points += [(wide, -tall * 0.16), (wide * 0.7, 4)]
            elements.append(shape(loop_through(points), color))
        for _ in range(4):
            x, y = rng.uniform(-50, 50), rng.uniform(-240, -140)
            elements.append(shape(circle(x, y, rng.uniform(2.5, 5)), "#FFB43C"))
        drawings.append(frame(k * 2, 2, elements))
    glow = [shape(ellipse(0, -30, r, r * 0.72), ("#FFA63C", 0.10)) for r in (95, 150, 210)]
    write_symbol(folder, "Fire", [layer("Flames", drawings), layer("Glow", [frame(0, 12, glow)])])


def smoke(folder):
    """Puffs that rise, spread and thin out, round and round."""
    rng = random.Random(9)
    for k in range(3):
        write_symbol(folder, "Puff %d" % (k + 1), [layer("Puff", [frame(0, 1, [
            shape(blob(0, 0, 100, 82, 0.35, rng), "#C9C6CF"),
            shape(blob(-14, -16, 72, 54, 0.4, rng), "#E3DFE2"),
        ])])])
    length, count = 120, 8
    layers = []
    for k in range(count):
        def at(life, k=k):
            sway = 26 * math.sin(life * 5 + k)
            alpha = 0.62 * min(1, life * 7) * (1 - life) ** 1.1
            return pose(250 * life ** 1.4 + sway * life, -620 * life ** 0.85, 0.20 + 1.05 * life, alpha, 70 * life + 40 * k)
        shift = length * k // count
        step = 15
        keys = []
        for f in range(0, length, step):
            keys.append((f, at(((f + length - shift) % length) / length)))
        # Its end and its beginning meet between two frames.
        born = shift % length
        keys = [key for key in keys if not born - step < key[0] < born] if born else keys
        if born:
            keys.append((born - 1, at((length - 1) / length)))
        keys.append((length - 1, at(((length - 1 + length - shift) % length) / length)))
        keys = sorted(dict(keys).items())
        layers.append(layer("Puff %d" % (k + 1), keyed(keys, length, lambda _, p, k=k: instance("Puff %d" % (k % 3 + 1), **p))))
    write_symbol(folder, "Smoke", layers)


def gull(folder):
    """A flap in eight drawings, two frames each, and then a glide."""
    drawings = []
    for k in range(9):
        a = math.sin(2 * math.pi * k / 8) if k < 8 else 0.25
        elements = []
        for side in (-1, 1):
            tip = (side * (118 - 22 * abs(a)), -62 * a - 8)
            bend = (side * 52, -46 * a - 26)
            elements.append(shape(Path(side * 4, -7).curve(bend[0], bend[1] - 6, *tip).curve(bend[0] + side * 6, bend[1] + 20, side * 3, 9).line(side * 4, -7), "#F4F1EA"))
            near = (tip[0] * 0.80, tip[1] * 0.80 - 12 * (1 - abs(a)) * 0.6)
            elements.append(shape(Path(*near).line(*tip).line(near[0], near[1] + 9).line(*near), "#3E4252"))
        elements.append(shape(ellipse(0, 2, 11, 17), "#FFFDF6"))
        elements.append(shape(circle(0, -13, 8), "#FFFDF6"))
        elements.append(shape(Path(-3, -19).line(0, -28).line(3, -19).line(-3, -19), "#F2A024"))
        drawings.append(frame(k * 2, 2 if k < 8 else 14, elements))
    write_symbol(folder, "Gull", [layer("Gull", drawings)])


def fish(folder):
    """Up out of the water, over, and in again with a splash."""
    write_symbol(folder, "Fish", [layer("Fish", [frame(0, 1, [
        shape(Path(-52, 0).curve(-10, -30, 40, 0).curve(-10, 26, -52, 0), "#7FA3B8"),
        shape(Path(-46, 2).curve(-10, 24, 34, 3).curve(-8, 10, -46, 2), "#E6E3D6"),
        shape(Path(-44, 0).line(-76, -20).line(-66, 0).line(-76, 20).line(-44, 0), "#5B7F98"),
        shape(Path(-12, -14).line(-20, -30).line(6, -13).line(-12, -14), "#5B7F98"),
        shape(circle(26, -4, 3.2), "#22303C"),
    ])])])
    rng = random.Random(3)
    drawings = []
    for k in range(7):
        t = (k + 1) / 7
        drops = []
        for i in range(9):
            a = math.pi * (0.12 + 0.76 * i / 8)
            far = (60 + 70 * rng.random()) * t
            y = -far * math.sin(a) * 1.5 + 130 * t * t
            if y < 6:
                drops.append(shape(circle(far * math.cos(a), y, 7 * (1.15 - t)), "#EAF6FA"))
        ring = line_shape([(-70 * t, 3), (70 * t, 3)], "#EAF6FA", 4, (0, 3 + 34 * t))
        drawings.append(frame(k * 2, 2, [ring, *drops]))
    write_symbol(folder, "Splash", [layer("Splash", drawings + [frame(14, 40, [])])])
    out = [(0, pose(-150, 60, turn=-62)), (6, pose(-105, -90, turn=-46)), (13, pose(0, -165, turn=4)), (20, pose(105, -80, turn=48)), (26, pose(150, 70, turn=66))]
    swims = [frame(at, (out[i + 1][0] if i + 1 < len(out) else 27) - at, [instance("Fish", **p)], tween=i + 1 < len(out)) for i, (at, p) in enumerate(out)]
    write_symbol(folder, "Leap", [
        layer("Splash in", [frame(0, 22, []), frame(22, 32, [instance("Splash", 142, 0, first_frame=0)])]),
        layer("Splash out", [frame(0, 2, []), frame(2, 52, [instance("Splash", -142, 0, first_frame=0)])]),
        layer("Fish", swims + [frame(27, 27, [])]),
    ])


def village(folder, where):
    flames(folder)
    smoke(folder)
    gull(folder)
    fish(folder)
    length = where["frames"]
    title = text("FJORD MORNING", 60, 520, 1180, 92, "#FFF6E2", "Georgia", bold=True,
                 animators="cascade?delay=0.4&distance=34&duration=0.5&fade=true&from=Below&stagger=0.05")
    write_symbol(folder, "Subtitle", [layer("Words", [frame(0, 1, [text("painted on 3D models, with 2D drawn over it", 0, 0, 860, 30, "#FFF6E2", "Georgia")])])])
    write_symbol(folder, "Title", [layer("Words", [frame(0, 100, [title])])])
    fade = lambda x, y: [(0, pose(x, y)), (70, pose(x, y)), (90, pose(x, y, alpha=0))]
    late = [(0, pose(74, 640, alpha=0)), (30, pose(74, 640, alpha=0)), (46, pose(74, 632)), (70, pose(74, 632)), (90, pose(74, 632, alpha=0))]
    layers = [
        layer("Title", keyed(fade(0, 0), 91, lambda at, p: instance("Title", **p, first_frame=at)) + [frame(91, length - 91, [])], "#F0A030"),
        layer("Subtitle", keyed(late, 91, lambda at, p: instance("Subtitle", **p)) + [frame(91, length - 91, [])], "#F0A030"),
    ]
    layers += [keyed_to("Gull %d" % k, "Gull", where["gull_%d" % k], "#FFFFFF", every=3, most=160) for k in range(1, 6)]
    layers += [
        standing("Fish", "Leap", length, "#66CCFF", (74, 128)),
        standing("Fire", "Fire", length, "#FF6A00"),
        standing("Smoke, hall", "Smoke", length, "#AAAAAA"),
        standing("Smoke, left house", "Smoke", length, "#AAAAAA"),
        standing("Smoke, right house", "Smoke", length, "#AAAAAA"),
        layer("3D", [frame(0, length, [])], "#30C060"),
    ]
    symbols = sorted(p.stem for p in (File(folder) / "LIBRARY").glob("*.xml"))
    write_document(folder, symbols, layers, background="#6B6058")


# --- The lighthouse ------------------------------------------------------------

SKY = ["#2C2E5E", "#3C3A70", "#54467F", "#75538A", "#9B618C", "#C27488", "#E28E80", "#F5AE7A", "#FBCB86"]
SEA = ["#C98F8B", "#8D7A92", "#5F6B91", "#46608A", "#38557F", "#2E4A73"]
HORIZON = 242


def strip(top, bottom, color, rng, rough=9, bumps=9, wide=1400, left=-60):
    """A broad stroke across, with an uneven upper edge."""
    path = Path(left, top + rng.uniform(-rough, rough))
    y = top
    step = wide / bumps
    for i in range(bumps):
        to = top + rng.uniform(-rough, rough)
        path.curve(left + step * (i + 0.5), (y + to) / 2 + rng.uniform(-rough, rough) * 1.6, left + step * (i + 1), to)
        y = to
    path.line(left + wide, bottom).line(left, bottom).line(*path.start)
    return shape(path, color)


def sway(x, y, dx, dy, length, turns=1, shift=0.0, every=10):
    keys = []
    for f in list(range(0, length, every)) + [length - 1]:
        a = 2 * math.pi * (turns * f / length + shift)
        keys.append((f, pose(x + dx * math.sin(a), y + dy * math.cos(a))))
    return keys


def lighthouse(folder, where):
    rng = random.Random(12)
    length = where["frames"]
    lamp_x, lamp_y = where["lamp"][0][:2]
    gull(folder)
    sky = []
    for i, color in enumerate(SKY):
        top = -40 + (HORIZON + 40) * i / len(SKY)
        sky.append(strip(top, HORIZON + 30, color, rng, 5 if i else 0))
    sun = [shape(circle(1010, HORIZON - 14, r), c) for r, c in ((92, ("#FFE2A0", 0.22)), (66, ("#FFE2A0", 0.35)), (46, "#FFF0C0"))]
    write_symbol(folder, "Sky", [layer("Sun", [frame(0, 1, sun)]), layer("Sky", [frame(0, 1, sky)])])
    stars = [shape(circle(rng.uniform(0, 1280), rng.uniform(4, 90), rng.uniform(1, 2.2)), "#FFF3D6") for _ in range(26)]
    write_symbol(folder, "Stars", [layer("Stars", [frame(0, 1, stars)])])
    for k, (light, dark) in enumerate((("#F7B79A", "#B7738F"), ("#EFA08F", "#94648F"))):
        cloud = [shape(blob(dx, dy, rx, ry, 0.22, rng, 12), c) for c, items in (
            (dark, ((0, 8, 150, 20), (-60, -4, 70, 22), (56, -8, 86, 26))), (light, ((8, 14, 120, 9), (-52, 4, 50, 10), (62, 2, 62, 11)))) for dx, dy, rx, ry in items]
        write_symbol(folder, "Cloud %d" % (k + 1), [layer("Cloud", [frame(0, 1, cloud)])])
    sea = []
    for i, color in enumerate(SEA):
        t = i / len(SEA)
        sea.append(strip(HORIZON + (720 - HORIZON) * t ** 1.5, 760, color, rng, 3 + 7 * t, 11))
    write_symbol(folder, "Sea", [layer("Sea", [frame(0, 1, sea)])])

    def dash(x, y, w, h, color):
        return shape(Path(x - w, y).curve(x, y - h, x + w, y).curve(x, y + h * 0.4, x - w, y), color)
    glints = []
    for _ in range(46):
        t = rng.random()
        y = HORIZON + 5 + 330 * t ** 1.4
        near = 1 if rng.random() < 0.55 else 0
        x = 1010 + rng.uniform(-1, 1) * (40 + 90 * t) if near else rng.uniform(0, 1280)
        glints.append(dash(x, y, 10 + 34 * t, 2 + 4 * t, "#FFE0A8" if near else ("#E9A79A" if t < 0.4 else "#7E8FB4")))
    write_symbol(folder, "Glints", [layer("Glints", [frame(0, 1, glints)])])
    # The water in front, that the rock stands in.
    base = where["shore"][0][1]
    for k, (color, crest) in enumerate((("#3D5C88", "#A9B8D0"), ("#2F4C78", "#8FA5C6"), ("#243D66", "#6F8AB3"))):
        top = 26
        path = Path(-120, top)
        foam = []
        bumps = 12
        for i in range(bumps):
            x0, x1 = -120 + 1520 * i / bumps, -120 + 1520 * (i + 1) / bumps
            high = rng.uniform(10, 20)
            path.curve((x0 + x1) / 2, top - high, x1, top)
            foam.append(line_shape([(x0 + 20, top - high * 0.28), (x1 - 34, top - high * 0.42)], crest, 3.2, ((x0 + x1) / 2 - 8, top - high * 0.95)))
        path.line(1400, 300).line(-120, 300).line(-120, top)
        write_symbol(folder, "Wave %d" % (k + 1), [layer("Wave", [frame(0, 1, [shape(path, color), *foam])])])
    beam = [fading(shape(Path(0, -10).line(780, -132 * s).line(780, 132 * s).line(0, 10).line(0, -10), "#FFF1B8"), "#FFF1B8", 0.28, 780) for s in (1.0, 0.66, 0.36)]
    write_symbol(folder, "Beam", [layer("Light", [frame(0, 1, beam)])])
    write_symbol(folder, "Glow", [layer("Glow", [frame(0, 1, [shape(circle(0, 0, r), ("#FFE9A0", 0.17)) for r in (34, 58, 92)])])])

    # The light goes round twice: across and back is a beam that narrows to
    # nothing, before the tower for half of a turn and behind it for the other.
    def beams(front):
        frames = []
        half = length // 4
        for h in range(4):
            shows = (h % 2 == 0) == front
            begin = h * half
            if not shows:
                frames.append(frame(begin, half, []))
                continue
            keys = [(begin + half * i // 8, math.cos(math.pi * i / 8) * (1 if h % 2 == 0 else -1)) for i in range(9)]
            for i in range(8):
                at, wide = keys[i]
                until = keys[i + 1][0]
                size = 1 + 0.35 * (1 - abs(wide)) * (1 if front else -0.6)
                frames.append(frame(at, until - at, [instance("Beam", lamp_x, lamp_y, 0, wide if abs(wide) > 0.02 else 0.02, size,
                                                              round(0.55 + 0.45 * abs(wide), 3))], tween=i < 7))
        return frames
    circling = []
    for k, (cx, cy, rx, ry, size, shift, way) in enumerate(((640, 150, 330, 44, 0.42, 0.1, 1), (700, 205, 430, 38, 0.30, 0.55, -1), (560, 96, 240, 26, 0.24, 0.8, 1))):
        keys = []
        for f in list(range(0, length, 8)) + [length - 1]:
            a = 2 * math.pi * (way * f / length + shift)
            keys.append((f, pose(cx + rx * math.cos(a), cy + ry * math.sin(a), size * (1 + 0.25 * math.sin(a)), turn=12 * math.cos(a) * -way)))
        circling.append((k + 1, keys))

    def loop(name, symbol, keys):
        return moving(name, symbol, keys, length)
    layers = [
        loop("Gull 1", "Gull", circling[0][1]),
        loop("Wave, near", "Wave 3", sway(0, base + 62, 26, 5, length, 3, 0.6)),
        loop("Wave, middle", "Wave 2", sway(-30, base + 22, -22, 4, length, 2, 0.2)),
        loop("Wave at the rock", "Wave 1", sway(10, base - 16, 16, 3, length, 2, 0.0)),
        layer("Light, in front", beams(True), "#FFE066"),
        layer("Glow", [frame(0, length, [instance("Glow", lamp_x, lamp_y)])], "#FFE066"),
        layer("3D", [frame(0, length, [])], "#30C060"),
        layer("Light, behind", beams(False), "#FFE066"),
        loop("Gull 2", "Gull", circling[1][1]),
        loop("Gull 3", "Gull", circling[2][1]),
        loop("Glints", "Glints", sway(0, 0, 9, 1.5, length, 4)),
        layer("Sea", [frame(0, length, [instance("Sea")])]),
        loop("Cloud 1", "Cloud 1", sway(270, 150, 26, 0, length)),
        loop("Cloud 2", "Cloud 2", sway(960, 104, -20, 0, length, 1, 0.3)),
        layer("Stars", [frame(0, length, [instance("Stars")])]),
        layer("Sky", [frame(0, length, [instance("Sky")])]),
    ]
    symbols = sorted(p.stem for p in (File(folder) / "LIBRARY").glob("*.xml"))
    write_document(folder, symbols, layers, background="#2E4A73")


# -----------------------------------------------------------------------------

def run(*command):
    done = subprocess.run([str(c) for c in command], capture_output=True, text=True)
    if done.returncode:
        sys.exit("%s\n%s%s" % (" ".join(map(str, command)), done.stdout, done.stderr))
    return done.stdout.strip()


def build(name):
    if name == "forest":
        file = OUT / "forest.phx"
        run(EXE / "painted3d_samples", name, VILLAGE, MODELS, "--art", MODELS / "forest.phx", "--out", file)
        print("%s: %d KB" % (file.relative_to(ROOT), file.stat().st_size / 1000))
        return
    folder = WORK / name
    shutil.rmtree(folder, ignore_errors=True)
    folder.mkdir(parents=True)
    OUT.mkdir(parents=True, exist_ok=True)
    tool = (EXE / "painted3d_samples", name, VILLAGE, MODELS)
    run(*tool, "--where", folder / "where.json")
    where = json.loads((folder / "where.json").read_text())
    art = folder / "art"
    art.mkdir()
    (village if name == "village" else lighthouse)(str(art), where)
    run(EXE / "Phoenix.exe", "--convert", art, folder / "art.phx")
    file = OUT / {"village": "fjord-morning.phx", "lighthouse": "lighthouse.phx", "lighthouse-start": "lighthouse-start.phx"}[name]
    said = run(*tool, "--art", folder / "art.phx", "--out", file)
    print("%s: %.1f MB. %s" % (file.relative_to(ROOT), file.stat().st_size / 1e6, said.replace("\n", ", ")))


def film(name, width, quality, still):
    """The movie and the picture of a sample on the website."""
    frames = WORK / name / "frames"
    shutil.rmtree(frames, ignore_errors=True)
    frames.mkdir(parents=True)
    run(EXE / "Phoenix.exe", "--export-movie", OUT / (name + ".phx"), frames / "f.png")
    ffmpeg = (EXE / "ffmpeg.exe", "-y", "-hide_banner", "-loglevel", "error")
    size = "scale=%d:-2:flags=lanczos" % width
    run(*ffmpeg, "-framerate", "24", "-i", frames / "f%04d.png", "-vf", size, "-c:v", "libx264", "-crf", quality, "-preset", "slow",
        "-pix_fmt", "yuv420p", "-movflags", "+faststart", "-an", OUT / (name + ".mp4"))
    run(*ffmpeg, "-i", frames / ("f%04d.png" % still), "-vf", size, "-frames:v", "1", "-quality", "82", OUT / (name + ".webp"))
    print("%s: a movie of %.1f MB" % (name, (OUT / (name + ".mp4")).stat().st_size / 1e6))


if __name__ == "__main__":
    asked = [name for name in sys.argv[1:] if name != "film"]
    for which in asked or ([] if sys.argv[1:] else ("village", "lighthouse", "lighthouse-start", "forest")):
        build(which)
    if "film" in sys.argv or not asked:
        films = {"village": ("fjord-morning", 960, 27, 60), "lighthouse": ("lighthouse", 960, 23, 30), "forest": ("forest", 960, 25, 1)}
        with ThreadPoolExecutor() as pool:
            for job in [pool.submit(film, *films[which]) for which in asked or films if which in films]:
                job.result()
