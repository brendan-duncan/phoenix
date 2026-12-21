"""Makes the start screen's starter templates: ready-made documents with art
in them, written as XFL folders under resources/templates/<id>/, each with
template.json (title, summary, order), thumbnail.png and preview.gif.
Run learning_gallery.py afterwards to refresh the user guide.

    python tools/build_templates.py [path/to/Phoenix.exe] [template-id ...]

All ten films use editable vector shapes, symbols and text. Without Phoenix (or
Pillow) the documents are written and the thumbnails left as they are.
"""

import json
import math
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TEMPLATES = os.path.join(ROOT, 'resources', 'templates')

XMLNS = 'xmlns="http://ns.adobe.com/xfl/2008/" xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance"'


# --- Paths -----------------------------------------------------------------

def tw(value):
    """Pixels as twips, the unit edges are written in."""
    return str(int(round(value * 20)))


class Path:
    """A closed outline of lines and quadratic curves, in pixels."""

    def __init__(self, x, y):
        self.start = (x, y)
        self.parts = []  # ('L', x, y) or ('Q', cx, cy, x, y)

    def line(self, x, y):
        self.parts.append(('L', x, y))
        return self

    def curve(self, cx, cy, x, y):
        self.parts.append(('Q', cx, cy, x, y))
        return self

    def points(self):
        out = [self.start]
        for part in self.parts:
            out.append(part[-2:])
        return out

    def reversed(self):
        pts = self.points()
        path = Path(*pts[-1])
        for i in range(len(self.parts) - 1, -1, -1):
            part = self.parts[i]
            to = pts[i]
            if part[0] == 'L':
                path.line(*to)
            else:
                path.curve(part[1], part[2], *to)
        return path

    def clockwise(self):
        """The same outline run clockwise on the screen (y down), as a fill
        on its right side wants."""
        pts = self.points()
        area = sum(pts[i][0] * pts[i + 1][1] - pts[i + 1][0] * pts[i][1] for i in range(len(pts) - 1))
        return self if area >= 0 else self.reversed()

    def edges(self):
        text = '!%s %s' % (tw(self.start[0]), tw(self.start[1]))
        for part in self.parts:
            if part[0] == 'L':
                text += '|%s %s' % (tw(part[1]), tw(part[2]))
            else:
                text += '[%s %s %s %s' % tuple(tw(v) for v in part[1:])
        return text


def ellipse(cx, cy, rx, ry):
    """Eight quadratic curves around an ellipse."""
    k = 1.0 / math.cos(math.pi / 8)
    path = Path(cx + rx, cy)
    for i in range(1, 9):
        a = math.pi / 4 * i
        m = a - math.pi / 8
        path.curve(cx + rx * k * math.cos(m), cy + ry * k * math.sin(m), cx + rx * math.cos(a), cy + ry * math.sin(a))
    return path


def circle(cx, cy, r):
    return ellipse(cx, cy, r, r)


def polygon(points):
    path = Path(*points[0])
    for p in points[1:]:
        path.line(*p)
    path.line(*points[0])
    return path


def rect(x0, y0, x1, y1):
    return polygon([(x0, y0), (x1, y0), (x1, y1), (x0, y1)])


def rounded(x0, y0, x1, y1, r):
    path = Path(x0 + r, y0)
    path.line(x1 - r, y0).curve(x1, y0, x1, y0 + r)
    path.line(x1, y1 - r).curve(x1, y1, x1 - r, y1)
    path.line(x0 + r, y1).curve(x0, y1, x0, y1 - r)
    path.line(x0, y0 + r).curve(x0, y0, x0 + r, y0)
    return path


def capsule(length, r):
    """A limb from a joint at (0, 0) straight down to (0, length), round at
    both ends."""
    path = Path(-r, 0)
    path.line(-r, length)
    path.curve(-r, length + r, 0, length + r).curve(r, length + r, r, length)
    path.line(r, 0)
    path.curve(r, -r, 0, -r).curve(-r, -r, -r, 0)
    return path


def lens(x0, x1, cy, top, bottom):
    """A mouth opening: two curves between the corners, bowed up by top
    and down by bottom."""
    path = Path(x0, cy)
    path.curve((x0 + x1) / 2, cy - top * 2, x1, cy)
    path.curve((x0 + x1) / 2, cy + bottom * 2, x0, cy)
    return path


# --- Elements --------------------------------------------------------------

def color_xml(color):
    if isinstance(color, tuple):
        return '<SolidColor color="%s" alpha="%s"/>' % color
    return '<SolidColor color="%s"/>' % color


def shape(path, fill=None, stroke=None, weight=3):
    """A drawing object: path filled and outlined."""
    fills = '<fills><FillStyle index="1">%s</FillStyle></fills>' % color_xml(fill) if fill else ''
    strokes = ''
    if stroke:
        strokes = ('<strokes><StrokeStyle index="1"><SolidStroke weight="%s" scaleMode="normal" caps="round" '
                   'joints="round"><fill>%s</fill></SolidStroke></StrokeStyle></strokes>') % (weight, color_xml(stroke))
    edge = '<Edge%s%s edges="%s"/>' % (' fillStyle1="1"' if fill else '', ' strokeStyle="1"' if stroke else '',
                                      path.clockwise().edges())
    return '<DOMShape isDrawingObject="true">%s%s<edges>%s</edges></DOMShape>' % (fills, strokes, edge)


def line_shape(points, stroke, weight=3, curve=None):
    """An open line through points (a curve through curve's control
    point when given)."""
    text = '!%s %s' % (tw(points[0][0]), tw(points[0][1]))
    if curve:
        text += '[%s %s %s %s' % (tw(curve[0]), tw(curve[1]), tw(points[1][0]), tw(points[1][1]))
    else:
        for p in points[1:]:
            text += '|%s %s' % (tw(p[0]), tw(p[1]))
    return ('<DOMShape isDrawingObject="true"><strokes><StrokeStyle index="1"><SolidStroke weight="%s" '
            'scaleMode="normal" caps="round" joints="round"><fill>%s</fill></SolidStroke></StrokeStyle></strokes>'
            '<edges><Edge strokeStyle="1" edges="%s"/></edges></DOMShape>') % (weight, color_xml(stroke), text)


def matrix(tx=0.0, ty=0.0, rotate=0.0, sx=1.0, sy=1.0):
    r = math.radians(rotate)
    a, b = sx * math.cos(r), sx * math.sin(r)
    c, d = -sy * math.sin(r), sy * math.cos(r)
    attrs = ''
    for name, value, default in (('a', a, 1), ('b', b, 0), ('c', c, 0), ('d', d, 1), ('tx', tx, 0), ('ty', ty, 0)):
        if abs(value - default) > 1e-6:
            attrs += ' %s="%s"' % (name, ('%.6f' % value).rstrip('0').rstrip('.'))
    return '<matrix><Matrix%s/></matrix>' % attrs


def instance(name, tx=0.0, ty=0.0, rotate=0.0, sx=1.0, sy=1.0, alpha=None, *, first_frame=None, loop='loop'):
    # Carry a nested animation forward across its parent's transform keys.
    extra = '' if first_frame is None else f' firstFrame="{first_frame}"'
    color = '<color><Color alphaMultiplier="%s"/></color>' % alpha if alpha is not None else ''
    return ('<DOMSymbolInstance libraryItemName="%s" symbolType="graphic" loop="%s"%s>%s'
            '<transformationPoint><Point/></transformationPoint>%s</DOMSymbolInstance>') % (
        name, loop, extra, matrix(tx, ty, rotate, sx, sy), color)


def text(words, x, y, width, size, color, face='ArialMT', bold=False, animators=None):
    height = size * 1.3
    attrs = ' phoenixTextAnimators="%s"' % animators.replace('&', '&amp;') if animators else ''
    return ('<DOMStaticText%s left="0" top="0" width="%s" height="%s">%s<textRuns><DOMTextRun><characters>%s'
            '</characters><textAttrs><DOMTextAttrs face="%s" size="%s" fillColor="%s" alignment="center"%s/>'
            '</textAttrs></DOMTextRun></textRuns></DOMStaticText>') % (
        attrs, width, height, matrix(x, y), words, face, size, color, ' bold="true"' if bold else '')


def frame(index, duration, elements, tween=False, ease=None, label=None, extra=''):
    attrs = ' index="%d"' % index
    if duration > 1:
        attrs += ' duration="%d"' % duration
    attrs += ' keyMode="%d"' % (22017 if tween else 9728)
    if tween:
        attrs += ' tweenType="motion" motionTweenSnap="true"'
    if label:
        attrs += ' name="%s" labelType="name"' % label
    attrs += extra
    tweens = '<tweens><Ease target="all" method="%s"/></tweens>' % ease if tween and ease else ''
    return '<DOMFrame%s>%s<elements>%s</elements></DOMFrame>' % (attrs, tweens, ''.join(elements))


def layer(name, frames, color='#4F80FF', extra=''):
    return '<DOMLayer name="%s" color="%s"%s><frames>%s</frames></DOMLayer>' % (name, color, extra, ''.join(frames))


def keyed(keys, length, make, ease=None, extra=''):
    """Frames from keys, (frame, args) pairs in order: a classic tween
    from each key to the next, the last held to length; each key's
    elements made by make(at, args). ease is a method, or a function of
    the key's index giving one."""
    frames = []
    for i, (at, args) in enumerate(keys):
        last = i + 1 == len(keys)
        end = length if last else keys[i + 1][0]
        method = ease(i) if callable(ease) else ease
        drawing = make(at, args)
        frames.append(frame(at, end - at, [drawing], tween=not last, ease=method, extra=extra))
    return frames


def write_symbol(folder, name, layers, attributes=''):
    os.makedirs(os.path.join(folder, 'LIBRARY'), exist_ok=True)
    xml = ('<?xml version="1.0" encoding="UTF-8"?>\n<DOMSymbolItem %s name="%s" symbolType="graphic"%s>'
           '<timeline><DOMTimeline name="%s"><layers>%s</layers></DOMTimeline></timeline></DOMSymbolItem>\n') % (
        XMLNS, name, attributes, name, ''.join(layers))
    with open(os.path.join(folder, 'LIBRARY', name + '.xml'), 'w', encoding='utf-8', newline='\n') as out:
        out.write(xml)


def write_document(folder, symbols, layers, background='#FFFFFF', width=1280, height=720, fps=24):
    includes = ''.join('<Include href="%s.xml"/>' % name for name in symbols)
    xml = ('<?xml version="1.0" encoding="UTF-8"?>\n<DOMDocument %s width="%d" height="%d" frameRate="%d" '
           'backgroundColor="%s" creatorInfo="Phoenix"><symbols>%s</symbols><timelines><DOMTimeline name="Scene 1">'
           '<layers>%s</layers></DOMTimeline></timelines></DOMDocument>\n') % (
        XMLNS, width, height, fps, background, includes, ''.join(layers))
    with open(os.path.join(folder, 'DOMDocument.xml'), 'w', encoding='utf-8', newline='\n') as out:
        out.write(xml)


def art(name, elements):
    """A one-frame symbol of drawings."""
    return name, [layer('Art', [frame(0, 1, elements)])]


def fresh(template_id, title, summary, order, thumbnail_frame):
    folder = os.path.join(TEMPLATES, template_id)
    os.makedirs(folder, exist_ok=True)
    with open(os.path.join(folder, 'template.json'), 'w', encoding='utf-8', newline='\n') as out:
        json.dump({'title': title, 'summary': summary, 'order': order, 'thumbnailFrame': thumbnail_frame},
                  out, indent=2)
        out.write('\n')
    return folder


# A small shared palette and editable drawing primitives for the starter films.
INK, DEEP, TEAL, MINT = '#142442', '#223C60', '#127D80', '#6ED7BC'
GOLD, CORAL, MILK, SKY = '#FFBE49', '#F55446', '#FFF6DE', '#AEE7EF'


def disk(x, y, r, fill):
    return shape(circle(x, y, r), fill)


def box(x, y, w, h, fill, r=0):
    return shape(rounded(x, y, x + w, y + h, r) if r else rect(x, y, x + w, y + h), fill)


def spark(x, y, r, fill=GOLD):
    return shape(polygon([(x, y-r), (x+r*.24, y-r*.23), (x+r*.8, y),
                          (x+r*.24, y+r*.23), (x, y+r), (x-r*.24, y+r*.23),
                          (x-r*.8, y), (x-r*.24, y-r*.23)]), fill)


def cloud(x, y, s):
    return [box(x-88*s, y, 176*s, 26*s, MILK, 13*s), disk(x-34*s, y, 26*s, MILK),
            disk(x+9*s, y-7*s, 43*s, MILK), disk(x+49*s, y, 24*s, MILK)]


def mountain(x, y, w, base, fill):
    return [shape(polygon([(x-w, base), (x, y), (x+w, base)]), fill),
            shape(polygon([(x, y), (x+w, base), (x-w*.16, base), (x+w*.08, y+(base-y)*.4)]),
                  (INK, '.12')),
            shape(polygon([(x-w*.24, y+(base-y)*.24), (x, y), (x+w*.25, y+(base-y)*.25),
                           (x+w*.08, y+(base-y)*.2), (x, y+(base-y)*.27),
                           (x-w*.1, y+(base-y)*.18)]), MILK)]


def hills(y, fill, offset=0):
    p = Path(-20, 730).line(-20, y)
    for x in range(0, 1400, 350):
        dy = 1 if (x//350 + offset) % 2 else -1
        p.curve(x+175, y+dy*92, x+350, y)
    return shape(p.line(1400, 730).line(-20, 730), fill)


def pine(x, y, s, color):
    return [box(x-5*s, y-72*s, 10*s, 76*s, color),
            shape(polygon([(x, y-155*s), (x+33*s, y-82*s), (x+19*s, y-82*s),
                           (x+49*s, y-24*s), (x-49*s, y-24*s), (x-19*s, y-82*s),
                           (x-33*s, y-82*s)]), color)]


def valley(horizon=565):
    return [disk(1005, 151, 92, '#FFE599'), disk(1005, 151, 73, GOLD),
            *cloud(157, 142, .98), *cloud(850, 195, .56), *cloud(1166, 93, .48),
            *mountain(218, 278, 338, 597, '#7FC7CA'),
            *mountain(1060, 225, 391, 617, '#64B6C4'),
            hills(horizon-70, '#4DACA2'), hills(horizon-15, '#2B8C88', 1),
            *pine(108, horizon, .87, TEAL), *pine(186, horizon, .51, TEAL),
            *pine(1180, horizon, 1.12, TEAL), *pine(1090, horizon, .68, TEAL),
            box(0, horizon, 1280, 720-horizon, '#A5D886'),
            box(0, horizon, 1280, 13, '#D6EE92'),
            *[box(x, y, w, 7, '#7EC480', 3) for x,y,w in
              [(144, 623, 127), (231, 643, 51), (955, 597, 94), (876, 676, 138), (534, 661, 71)]],
            *[disk(x, y, 7, MILK) for x,y in [(81, 673), (112, 662), (1199, 627), (1148, 642)]]]


def orb(x, y, r, eyes=True):
    art = [disk(x, y, r, '#C53747'), disk(x-r*.03, y-r*.09, r*.9, CORAL),
           shape(ellipse(x-r*.33, y-r*.55, r*.23, r*.105), '#FFAE81'),
           disk(x-r*.59, y-r*.31, r*.057, MILK)]
    if eyes:
        for side in [-1, 1]:
            art += [shape(ellipse(x+side*r*.32, y-r*.06, .072*r, .127*r), INK),
                    shape(ellipse(x+side*r*.57, y+r*.13, .14*r, .069*r), '#FF977D')]
        art += [line_shape([(x-r*.15, y+r*.14),(x+r*.15,y+r*.14)], INK, max(2,r*.052),
                           curve=(x, y+r*.38))]
    return art


def night():
    return [box(0, 0, 1280, 720, INK), disk(640, 360, 309, '#192F52'),
            disk(640, 360, 253, '#1C3459'),
            *[spark(x, y, r, MILK if i%2 else GOLD) for i,(x,y,r) in enumerate([
                (135, 155, 18), (190, 481, 10), (348, 594, 22), (978, 114, 18),
                (1072, 509, 19), (1164, 272, 11), (276, 223, 10), (764, 640, 13)])],
            *[disk((n*257+42)%1240, (n*83+51)%694, 2+n%3, '#5787A8') for n in range(23)]]


# --- Bouncing ball -----------------------------------------------------------

def bouncing_ball():
    folder = fresh('bouncing-ball', 'Bouncing Ball',
                   'Retiming a bounce starts with the landing. Scrub through the squash, stretch and shadow on this one-second loop.', 1, 11)
    # A bottom pivot keeps the contact patch on the ground through squash.
    write_symbol(folder, 'Ball', [layer('Art', [frame(0, 1, orb(0, -91, 91))])])
    write_symbol(folder, 'Shadow', [layer('Art', [frame(0, 1, [
        shape(ellipse(0, 0, 101, 13), (TEAL, '0.42')),
        shape(ellipse(0, 0, 76, 7), (TEAL, '0.45'))])])])
    # (frame, height of the ball's bottom, width, height scale)
    keys = [(0, 225, 1.0, 1.0), (10, 556, 0.88, 1.16), (12, 562, 1.32, 0.72), (14, 545, 0.9, 1.12), (24, 225, 1.0, 1.0)]
    eases = {0: 'quadIn', 3: 'quadOut'}
    ball = keyed([(k[0], k) for k in keys], 25, lambda _, k: instance('Ball', 640, k[1], 0, k[2], k[3]),
                 ease=lambda i: eases.get(i))
    shadow_scale = {0: 0.45, 10: 0.95, 12: 1.15, 14: 0.95, 24: 0.45}
    shadow = keyed([(k[0], k) for k in keys], 25,
                   lambda _, k: instance('Shadow', 640, 566, 0, shadow_scale[k[0]], shadow_scale[k[0]]),
                   ease=lambda i: eases.get(i))
    impact = [frame(0, 11, [])]
    for i in range(4):
        puffs = []
        for side in (-1, 1):
            x = 640 + side * (119+i*18)
            puffs.extend([disk(x, 554-i*8, 13-i*3, MILK), disk(x+side*31, 560-i*3, 7-i*1.8, MILK),
                          spark(x+side*9, 510-i*10, 23-i*5, MILK)])
        impact.append(frame(11+i, 1, puffs))
    impact.append(frame(15, 10, []))
    write_document(folder, ['Ball', 'Shadow'], [
        layer('Ball', ball, '#FF4F4F', ' current="true" isSelected="true"'),
        layer('Impact', impact), layer('Shadow', shadow, TEAL),
        layer('Floor', [frame(0, 25, valley(562))]),
    ], background=SKY)


# --- Walk cycle -------------------------------------------------------------

def walk_cycle():
    folder = fresh('walk-cycle', 'Walk Cycle',
                   'Follow a one-second stride in six-frame steps. Rotate a thigh to move the shin and shoe with it.', 2, 0)
    skin, shirt, shirt_back = '#C97845', CORAL, '#AE4343'
    pants, pants_back, shoe, line = '#314D71', INK, INK, '#222C46'
    hair = '#3A2540'

    hair_cap = Path(-34, -146).curve(-38, -190, 4, -188).curve(44, -186, 40, -150).curve(22, -170, -2, -166)
    hair_cap.curve(-22, -164, -34, -146)
    body = [
        shape(rect(-7, -118, 7, -98), skin),
        shape(rounded(-21, -106, 21, -2, 10), shirt, line, 2),
        shape(ellipse(0, -4, 22, 12), pants, line, 2),
        shape(circle(4, -148, 36), skin, line, 2),
        shape(hair_cap, hair),
        shape(ellipse(-34, -170, 16, 18), hair),
        shape(ellipse(-4, -183, 41, 23), TEAL),
        box(-42, -181, 87, 15, MINT, 6), disk(-5, -206, 9, GOLD),
        box(-22, -48, 44, 9, GOLD), box(-22, -34, 44, 4, MILK),
        box(-42, -100, 25, 74, TEAL, 10), box(-40, -72, 18, 26, MINT, 6),
        box(-23, -117, 42, 16, GOLD, 7),
        shape(ellipse(20, -139, 7, 4), '#EA8158'),
        shape(circle(-28, -146, 8), skin, line, 2),
        shape(circle(22, -152, 4.5), '#1E1E1E'),
        shape(circle(41, -140, 6), '#E8B088'),
        line_shape([(22, -128), (34, -130)], line, 2, curve=(28, -125)),
    ]
    scarf = [frame(i*3, 3, [shape(Path(-18, -114).curve(-55, -105+lift, -93, -126+lift)
              .line(-87, -116+lift).line(-96, -111+lift).curve(-56, -92+lift, -18, -102)
              .line(-18, -114), GOLD)]) for i, lift in enumerate((0, -7, -1, 9, 1, -6, 0, 8))]
    symbols = [('Body', [layer('Jacket', [frame(0, 24, body)]), layer('Scarf', scarf)])]
    for suffix, cloth, cloth_dark, trouser in (('Front', shirt, shirt_back, pants), ('Back', shirt_back, shirt_back, pants_back)):
        symbols.append(art(suffix + ' Thigh', [shape(capsule(72, 13), trouser, line, 2)]))
        symbols.append(art(suffix + ' Shin', [shape(capsule(68, 11), trouser, line, 2),
                                              box(-12, 55, 24, 15, MILK, 3),
                                              box(-14, 65, 51, 19, GOLD if suffix == 'Front' else '#D77349', 9),
                                              box(-14, 78, 52, 6, shoe, 3), box(8, 67, 9, 6, MILK, 2)]))
        symbols.append(art(suffix + ' Upper Arm', [shape(capsule(50, 10), cloth, line, 2)]))
        symbols.append(art(suffix + ' Forearm', [shape(capsule(42, 8), skin if suffix == 'Front' else '#DDB28A', line, 2),
                                                 shape(circle(0, 48, 9), skin if suffix == 'Front' else '#DDB28A', line, 2)]))
    for name, layers in symbols:
        write_symbol(folder, name, layers)

    frames_at = [0, 6, 12, 18, 24]
    poses = {
        'Body': [404, 385, 404, 385, 404],
        'Front Thigh': [-24, 2, 22, -14, -24],
        'Front Shin': [4, 2, 6, 50, 4],
        'Back Thigh': [22, -14, -24, 2, 22],
        'Back Shin': [6, 50, 4, 2, 6],
        'Front Upper Arm': [18, 0, -20, 0, 18],
        'Front Forearm': [-10, -15, -30, -15, -10],
        'Back Upper Arm': [-20, 0, 18, 0, -20],
        'Back Forearm': [-30, -15, -10, -15, -30],
    }
    # Where each part hangs in its parent, and the parent's rigging number.
    joints = {
        'Front Thigh': (4, -2, 0), 'Back Thigh': (-4, -2, 0),
        'Front Shin': (0, 72, 1), 'Back Shin': (0, 72, 2),
        'Front Upper Arm': (2, -98, 0), 'Back Upper Arm': (-2, -98, 0),
        'Front Forearm': (0, 50, 3), 'Back Forearm': (0, 50, 4),
    }
    rigging = {'Body': 0, 'Front Thigh': 1, 'Back Thigh': 2, 'Front Upper Arm': 3, 'Back Upper Arm': 4}
    order = ['Front Forearm', 'Front Upper Arm', 'Front Shin', 'Front Thigh', 'Body', 'Back Thigh', 'Back Shin',
             'Back Upper Arm', 'Back Forearm']
    layers = []
    for name in order:
        values = poses[name]
        if name == 'Body':
            make = lambda at, v: instance(name, 640, v, 3, 1.4, 1.4, first_frame=at)
            extra = ''
        else:
            x, y, parent = joints[name]
            make = lambda _, v: instance(name, x, y, v)
            extra = ' parentLayerIndex="%d"' % parent
        frames = keyed(list(zip(frames_at, values)), 25, make, ease='sineInOut', extra=extra)
        attrs = ' layerRiggingIndex="%d"' % rigging[name] if name in rigging else ''
        if name == 'Body':
            attrs += ' current="true" isSelected="true"'
        layers.append(layer(name, frames, '#FF8000' if name == 'Body' else '#4FFFFF', attrs))
    ground = [frame(0, 25, [*valley(600), shape(ellipse(655, 609, 134, 12), (TEAL, '0.32'))])]
    layers.append(layer('Ground', ground, '#9933CC'))
    write_document(folder, [name for name, _ in symbols], layers, background=SKY)


# --- Lip-sync head ----------------------------------------------------------

def lip_sync_head():
    folder = fresh('lip-sync-head', 'Lip-Sync Head',
                   'The mouth holds nine labeled drawings. Import a voice recording, select the mouth and choose Modify > Lip Sync.', 3, 10)
    lip, inside, teeth, tongue = '#8E3B46', '#4A1622', '#FFFFFF', '#E07A86'

    def opening(top, bottom, width=48, teeth_top=True, tongue_low=True, tongue_up=False):
        parts = [shape(lens(-width, width, 0, top, bottom), inside, lip, 4)]
        if teeth_top:
            parts.append(shape(lens(-width * 0.7, width * 0.7, -top * 0.55, top * 0.45, -top * 0.15), teeth))
        if tongue_low and bottom > 10:
            parts.append(shape(ellipse(0, bottom * 0.6, width * 0.45, bottom * 0.3), tongue))
        if tongue_up:
            parts.append(shape(ellipse(0, -top * 0.15, width * 0.35, top * 0.3), tongue))
        return parts

    shapes = [
        ('A', [shape(lens(-46, 46, 0, 3, 4), lip)]),
        ('B', [shape(lens(-48, 48, 0, 9, 9), inside, lip, 4),
               shape(rect(-34, -6, 34, 6), teeth)]),
        ('C', opening(16, 20)),
        ('D', opening(24, 34, 52)),
        ('E', [shape(ellipse(0, 4, 30, 22), inside, lip, 5), shape(ellipse(0, 16, 16, 7), tongue)]),
        ('F', [shape(ellipse(0, 2, 15, 15), inside, lip, 7)]),
        ('G', [shape(lens(-44, 44, 0, 10, 8), inside, lip, 4),
               shape(lens(-30, 30, -2, 8, 3), teeth),
               line_shape([(-30, 6), (30, 6)], lip, 5, curve=(0, 2))]),
        ('H', opening(18, 24, 48, True, False, True)),
        ('X', [line_shape([(-40, -2), (40, -2)], lip, 5, curve=(0, 10))]),
    ]
    frames = [frame(i, 1, parts, label=name) for i, (name, parts) in enumerate(shapes)]
    write_symbol(folder, 'Mouth', [layer('Shapes', frames, '#000000')],
                 ' phoenixMouthChart="A=1;B=2;C=3;D=4;E=5;F=6;G=7;H=8;X=9"')

    skin, shadow, hair = '#E79664', '#BD5A44', '#34233C'
    face = [disk(0, -46, 223, hair), disk(-100, -201, 109, hair), disk(80, -183, 94, hair),
            disk(-190, 5, 40, skin), disk(190, 5, 40, skin), disk(-196, 9, 22, shadow), disk(196, 9, 22, shadow),
            shape(ellipse(0, 0, 193, 213), skin), disk(-206, 40, 13, GOLD), disk(206, 40, 13, GOLD),
            shape(Path(-194, -19).curve(-230, -213, -71, -226).curve(172, -288, 198, -9)
                  .curve(149, -43, 120, -146).curve(68, -75, -46, -85).line(-21, -120)
                  .curve(-91, -50, -194, -19), hair),
            line_shape([(-11, 9), (12, 49)], shadow, 8, curve=(-50, 66)),
            shape(ellipse(-125, 60, 39, 19), '#E77557'), shape(ellipse(125, 60, 39, 19), '#E77557')]
    eyes = []
    for t, hold, height, lift in [(0, 14, 1, 0), (14, 2, .35, 3), (16, 2, 0, 6),
                                  (18, 2, .5, 0), (20, 12, 1, -12), (32, 16, 1, 0)]:
        parts = []
        for x in (-79, 79):
            parts.append(line_shape([(x-33, -46+lift), (x+33, -46+lift)], hair, 10, curve=(x, -70+lift)))
            if height:
                parts += [shape(ellipse(x, 3, 32, 40*height), MILK),
                          shape(ellipse(x+6, 5, 17, 26*height), hair), disk(x+10, 5-9*height, 5*height, '#FFFFFF')]
            else:
                parts += [line_shape([(x-27, 6), (x+27, 6)], hair, 8, curve=(x, 22))]
        eyes.append(frame(t, hold, parts))
    write_symbol(folder, 'Face', [layer('Blink', eyes), layer('Head', [frame(0, 48, face)])])
    nod = keyed([(0, (0, 0)), (10, (2, 6)), (25, (-3, -7)), (40, (0, 0))], 48,
                lambda at, v: instance('Face', 640, 342+v[1], v[0], first_frame=at), ease='sineInOut')
    mouth = []
    poses = [(0, 8), (5, 1), (9, 3), (14, 0), (18, 4), (24, 5), (27, 2), (31, 7), (35, 8)]
    for i, (at, pose) in enumerate(poses):
        end = poses[i+1][0] if i+1 < len(poses) else 48
        lips = instance('Mouth', 0, 117, 0, 1.35, 1.35, first_frame=pose, loop='single frame')
        mouth.append(frame(at, end-at, [lips], extra=' parentLayerIndex="0"'))
    shoulders = [box(348, 580, 584, 384, TEAL, 180), box(580, 510, 120, 112, shadow, 42),
                 shape(ellipse(640, 609, 110, 45), MINT), shape(ellipse(640, 592, 76, 32), skin),
                 box(488, 677, 304, 14, GOLD, 6)]
    write_document(folder, ['Mouth','Face'], [
        layer('Mouth', mouth, CORAL, ' current="true" isSelected="true"'),
        layer('Face', nod, MINT, ' layerRiggingIndex="0"'),
        layer('Shoulders', [frame(0, 48, shoulders)]),
        layer('Backdrop', [frame(0, 48, [disk(640, 398, 370, '#FFD793'), spark(260, 162, 41, MILK),
                                       spark(1040, 435, 54, MILK), spark(1110, 344, 17, MILK)])]),
    ], background='#FFB66E')


# --- Title card --------------------------------------------------------------

def title_card():
    folder = fresh('title-card', 'Title Card',
                   'Letters drop in, an underline sweeps across and the subtitle fades up. Double-click the title to change it.', 4, 60)
    write_symbol(folder, *art('Bar', [box(-268, -4, 536, 8, GOLD, 4)]))
    write_symbol(folder, *art('Subtitle', [text('A festival of short films', -400, 0, 800, 44, MILK, 'Georgia')]))
    write_symbol(folder, *art('Flare', [spark(0, 0, 45, CORAL), spark(0, 0, 21, MILK)]))
    title = text('NIGHT FLIGHT', 70, 248, 1140, 121, MILK, bold=True,
                 animators='cascade?delay=0&distance=40&duration=0.4&fade=true&from=Above&stagger=0.05')
    write_document(folder, ['Bar', 'Subtitle', 'Flare'], [
        layer('Title', [frame(0, 72, [title])], CORAL, ' current="true" isSelected="true"'),
        layer('Subtitle', keyed([(0, 0), (24, 0), (40, 1)], 72,
                                lambda _, a: instance('Subtitle', 640, 455-20*a, alpha=a), ease='sineOut')),
        layer('Bar', keyed([(0, .001), (8, .001), (28, 1)], 72,
                           lambda _, s: instance('Bar', 640, 411, 0, s, 1), ease='quadOut')),
        layer('Flare', keyed([(0, .02), (14, .02), (30, 1.2), (40, 1)], 72,
                             lambda _, s: instance('Flare', 640, 173, 90*s, s, s), ease='sineOut')),
        layer('Backdrop', [frame(0, 72, [*night(), hills(655, DEEP), hills(702, '#0D1F37', 1),
            *pine(95, 714, 1.5, '#0D1F37'), *pine(1180, 725, 1.9, '#0D1F37')])]),
    ], background=INK)


def motion(name, length, keys, ease='sineInOut', symbol=None, sync=False):
    def make(at, pose):
        return instance(symbol or name, *pose, first_frame=at if sync else None)

    return layer(name, keyed(keys, length, make, ease=ease))


def film(folder, drawings, layers, color, size=(1280, 720)):
    for name, objects in drawings.items():
        write_symbol(folder, *art(name, objects))
    write_document(folder, list(drawings), layers, color, *size)


def reaction():
    folder = fresh('character-reaction', 'Double Take',
                   'Animate a surprised kitten. Change the eye, ear and whisker poses or retime the anticipation and recovery.', 5, 22)
    # Features are separate drawings inside a moving head.
    layers = []
    ear = shape(polygon([(-72, 65), (-60, -130), (74, -17)]), '#DB653A')
    inner = shape(polygon([(-45, 16), (-43, -83), (21, -20)]), '#FFAC80')
    write_symbol(folder, *art('Ear', [ear, inner]))
    for d, side in [(-1, 'Left'), (1, 'Right')]:
        layers.append(motion(side+' ear', 48, [(t, (d*134, -94, d*angle, -d, 1))
                      for t,angle in [(0,0),(9,25),(15,-10),(22,1),(35,0)]], symbol='Ear'))
    face = [shape(ellipse(0, 0, 221, 185), '#FE8842'), shape(ellipse(0, 66, 174, 112), '#FFCA79'),
            *[shape(ellipse(x, -139, 14, 33 if x else 43), '#DF6431') for x in (-44,0,44)],
            *[shape(ellipse(x, 61, 36, 17), '#FD7958') for x in (-141,141)],
            shape(polygon([(-19, 27), (19, 27), (0, 45)]), '#64304A')]
    for side in (-1,1):
        face += [line_shape([(side*161,y),(side*251,y+i*22)], INK, 6) for i,y in [(-1,27),(0,53),(1,79)]]
    expression = []
    for t, duration, r in [(0, 9, 28),(9, 4, 0),(13, 2, 38),(15, 14, 54),(29, 4, 36),(33, 3, 0),(36, 12, 28)]:
        eyes = []
        for x in (-91,91):
            if r:
                eyes += [disk(x, -22, r, MILK), disk(x+4, -20, r*.69, INK), disk(x+11, -28, r*.18, '#FFFFFF')]
            else:
                eyes.append(line_shape([(x-30,-10),(x+30,-10)], INK, 10, curve=(x,-40)))
        eyes.append(shape(ellipse(0,89,22,30), INK) if r>32 else
                    line_shape([(-32,75),(32,75)], INK, 8, curve=(0,108)))
        expression.append(frame(t,duration,eyes))
    write_symbol(folder,'Kitten',[layer('Expression',expression),layer('Cheeks',[frame(0,48,face)]),*layers])
    write_symbol(folder,*art('Surprise',[box(-12,-54,24,75,GOLD,12),disk(0,46,13,GOLD)]))
    write_document(folder,['Kitten','Ear','Surprise'],[
        motion('Kitten',48,[(0,(640,406)),(10,(640,461,-3,1.06,.86)),(16,(640,304,-7,.94,1.08)),
                            (21,(640,341,4)),(28,(640,333,2)),(39,(640,406)),(47,(640,406))], sync=True),
        motion('Surprise',48,[(0,(954,240,22,.01,.01,0)),(12,(954,240,22,.01,.01,0)),
                              (17,(990,190,22,1.32,1.32,1)),(23,(985,197,22,1,1,1)),(34,(995,170,26,.65,.65,0))]),
        layer('Sweater',[frame(0,48,[box(430,460,420,465,TEAL,170),box(466,612,348,28,MINT,12),
                                     box(479,658,322,12,MINT,5)])]),
        layer('Dusk',[frame(0,48,night())])],INK)


def logo():
    folder = fresh('animated-logo', 'Orbit Logo',
                   'Build a logo reveal with rotation, scale and easing. Replace the emblem or edit the wordmark.', 6, 43)
    drawings = {
        'Orbit':[shape(ellipse(0,0,236,58), None, MINT,10), disk(236,0,23,GOLD)],
        'Planet':[disk(0,0,136,'#DA454A'),disk(-8,-11,126,CORAL),disk(-47,-55,45,'#FF895E'),
                  disk(37,57,22,'#ED5943'),spark(88,-105,42,MILK)],
        'Name':[text('O R B I T',-360,0,720,74, MILK, bold=True)]}
    film(folder,drawings,[
        motion('Orbit',60,[(0,(640,264,-110,.01,.01,0)), (9,(640,264,-100,.1,.1,0)),
                           (26,(640,264,-9,1.14,1.14,1)),(38,(640,264,-22))]),
        motion('Planet',60,[(0,(640,264,0,.05,.05,0)),(14,(640,264,12,1.12,1.12)),(23,(640,264))]),
        motion('Name',60,[(0,(640,580,0,1,1,0)),(18,(640,580,0,1,1,0)),(32,(640,481))]),
        layer('Space',[frame(0,60,night())])],INK)


def social():
    folder=fresh('social-opener','Vertical Opener',
                 'A portrait story at 720 by 1280. Edit the event name and date, then retime the poster panels.',7,45)
    drawings={'Sun':[disk(0,0,196,GOLD),disk(0,0,156,'#FFDB83')],
              'Summit':[*mountain(205,0,436,381,TEAL),*mountain(572,88,353,392,'#35A196'),
                        box(-20,359,760,630,INK), *[p for x in range(0,761,80) for p in pine(x,360,.6+x%3*.3,INK)]],
              'Headline':[text('TRAIL',-345,0,690,146,MILK,bold=True),
                          text('DAYS',-345,134,690,146,GOLD,bold=True)],
              'Date':[box(-210,0,420,82,CORAL,41),text('21 - 23 JUNE',-210,16,420,39,MILK,bold=True)]}
    film(folder,drawings,[
        motion('Date',72,[(0,(360,1320)),(24,(360,1320)),(44,(360,1080))],'quadOut'),
        motion('Headline',72,[(0,(-400,688)),(13,(-400,688)),(30,(383,688)),(36,(360,688))]),
        motion('Summit',72,[(0,(0,760)),(26,(0,334))],'quadOut'),
        motion('Sun',72,[(0,(427,811)),(32,(427,318)),(71,(427,272))],'quadOut'),
        layer('Sky',[frame(0,72,[*cloud(114,233,1.1),*cloud(662,133,.6),*cloud(375,479,.65)])])],
        SKY,(720,1280))


def lower_third():
    folder=fresh('lower-third','Speaker Lower Third',
                 'A speaker ID with a staggered entrance, hold and exit. Edit the name, role and accent color on their own layers.',8,40)
    drawings={'Plate':[box(0,0,640,151,INK,24), box(0,0,16,151,CORAL,8)],
              'Name':[text('Mina Reyes',0,0,480,54,MILK,bold=True)],
              'Role':[text('Field illustrator',0,0,480,32,MINT,'Georgia')],
              'Badge':[disk(0,0,44,TEAL),spark(0,0,34,GOLD)]}
    def slide(name,x,y,delay):
        return motion(name,96,[(0,(-740,y)),(delay,(-740,y)),(delay+15,(x,y)),(72-delay,(x,y)),
                               (89-delay,(-740,y))])
    film(folder,drawings,[
        slide('Badge',182,549,5),slide('Role',211,557,12),slide('Name',211,488,8),slide('Plate',87,474,1),
        layer('Scenery',[frame(0,96,valley())])],SKY)


def parallax():
    folder=fresh('parallax-landscape','Mountain Journey',
                 'Pan three depth planes at different speeds. Edit each strip of hills, peaks or foreground pines independently.',9,71)
    peaks = [p for x,y in [(112,190),(445,258),(822,144),(1230,260),(1550,148)] for p in mountain(x,y,351,622,'#67B6C7')]
    middle = [shape(Path(0,752).line(0,509).curve(220,321,640,492).curve(960,603,1280,440)
                    .curve(1730,250,2100,446).line(2100,752).line(0,752),'#369995')]
    pines = [box(0,649,2500,84,INK)]
    for i,x in enumerate(range(10,2500,82)):
        pines.extend(pine(x,663, .76+(i*7%13)*.083, INK))
    film(folder,{'Peaks':peaks,'Foothills':middle,'Pines':pines},[
        motion(name,96,[(0,(0,0)),(95,(-distance,0))],None)
        for name,distance in [('Pines',1060),('Foothills',542),('Peaks',169)]
    ]+[layer('Sky',[frame(0,96,[disk(962,148,89,'#FFE09D'),*cloud(420,126,1),*cloud(1087,195,.7)])])],SKY)


def coast():
    folder=fresh('coastal-loop','Lighthouse Loop',
                 'A seamless dusk loop. Offset the boat, waves and lantern to make the harbor feel alive.',10,30)
    tower=[shape(polygon([(804,492),(850,239),(934,239),(978,492)]),MILK),
           shape(polygon([(822,394),(840,305),(945,305),(959,394)]),CORAL),
           box(831,218,122,25,INK,9),box(853,156,78,65,GOLD),box(843,159,10,62,INK),box(930,159,10,62,INK),
           shape(polygon([(817,160),(892,102),(966,160)]),INK),box(876,277,28,44,INK,13),
           shape(ellipse(945,515,269,79),DEEP)]
    ocean=[box(-20,0,1320,280,'#176482')]
    for i in range(30):
        ocean.append(box((i*193)%1220,14+(i*53)%209,27+(i*13)%73,7,'#40979F' if i%3 else MINT,3))
    boat=[shape(polygon([(-110,0),(105,0),(65,45),(-69,45)]),INK),
          shape(polygon([(-83,-13),(9,-178),(9,-13)]),MILK),
          shape(polygon([(23,-136),(23,-13),(88,-13)]),CORAL)]
    film(folder,{'Water':ocean, 'Skiff':boat,'Light':[disk(0,0,99,(GOLD,'.22')),disk(0,0,58,(GOLD,'.42')),spark(0,0,45,MILK)]},[
        motion('Skiff',72,[(min(i*9,71),(344,486+v,tilt)) for i,(v,tilt) in enumerate([(0,0),(-17,4),(0,0),(17,-4)]*2+[(0,0)])]),
        motion('Water',72,[(min(i*18,71),(v,478+v*.24)) for i,v in enumerate([0,17,0,-17,0])]),
        motion('Light',72,[(min(i*18,71),(892,190,0,s,s)) for i,s in enumerate([.38,1.3,.38,1.3,.38])]),
        layer('Beacon',[frame(0,72,tower)]),
        layer('Twilight',[frame(0,72,[*night(),disk(323,167,82,GOLD),disk(347,143,79,INK),
                                      hills(439,'#375F82')])])],INK)


# --- Thumbnails -------------------------------------------------------------

def phoenix_exe(argv):
    for arg in argv:
        if arg.lower().endswith('.exe') or os.path.basename(arg) == 'Phoenix':
            return os.path.abspath(arg)
    for guess in ('build/RelWithDebInfo/Phoenix.exe', 'build/Release/Phoenix.exe', 'build/Phoenix'):
        path = os.path.join(ROOT, guess)
        if os.path.exists(path):
            return path
    return None


def thumbnail(exe, folder, at):
    try:
        from PIL import Image
    except ImportError:
        print('  no Pillow: thumbnail left as it is')
        return
    work = tempfile.mkdtemp(prefix='phoenix-template-')
    env = dict(os.environ, QT_QPA_PLATFORM='offscreen', PHOENIX_STAGE_RENDERER='cpu')
    try:
        subprocess.run([exe, '--export-movie', os.path.join(folder, 'DOMDocument.xml'), os.path.join(work, 'f.png')],
                       env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=600, check=True)
        names = sorted(n for n in os.listdir(work) if n.endswith('.png'))
        if not names:
            print('  nothing rendered')
            return
        image = Image.open(os.path.join(work, names[min(at, len(names) - 1)])).convert('RGB')
        # Preserve portrait compositions for the landscape list.
        from lesson_thumbnails import fitted, save_gif
        image = fitted(image)
        samples = [fitted(Image.open(os.path.join(work, n))) for n in names[::2]]
        save_gif(samples, 2.0 / 24, os.path.join(folder, 'preview.gif'))
        image.save(os.path.join(folder, 'thumbnail.png'), optimize=True)
    finally:
        shutil.rmtree(work, ignore_errors=True)


def main():
    exe = phoenix_exe(sys.argv[1:])
    for build in (bouncing_ball, walk_cycle, lip_sync_head, title_card, reaction, logo, social,
                  lower_third, parallax, coast):
        build()
    wanted = [arg for arg in sys.argv[1:] if os.path.abspath(arg) != exe and not arg.lower().endswith('.exe')]
    for name in sorted(os.listdir(TEMPLATES)):
        if wanted and name not in wanted:
            continue
        folder = os.path.join(TEMPLATES, name)
        info = json.load(open(os.path.join(folder, 'template.json'), encoding='utf-8'))
        print(name)
        if exe:
            thumbnail(exe, folder, info.get('thumbnailFrame', 0))


if __name__ == '__main__':
    main()
