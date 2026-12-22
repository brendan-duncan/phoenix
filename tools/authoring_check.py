"""Exercise the animation tools in an offscreen desktop build.

Run from the repository root. Requires Pillow for reading the pixel samples.
Generated input documents and screenshots stay under build/authoring-check.
"""

import argparse
import os
from pathlib import Path
import shutil
import subprocess
from urllib.parse import quote

from PIL import Image


OUT = Path('build/authoring-check')
LESSONS = Path('resources/tutorials')
STEPS = Path('tests/authoring')
STROKE = ('<strokes><StrokeStyle index="1"><SolidStroke weight="4" scaleMode="normal">'
          '<fill><SolidColor color="#142442"/></fill></SolidStroke></StrokeStyle></strokes>')


def scene(layers, media=''):
    return ('<DOMDocument xmlns="http://ns.adobe.com/xfl/2008/" width="112" height="72">'
            f'<media>{media}</media><timelines><DOMTimeline name="Scene 1"><layers>{layers}'
            '</layers></DOMTimeline></timelines></DOMDocument>')


def rectangle(x, y, w, h):
    left, top = x*20, y*20
    right, bottom = (x+w)*20, (y+h)*20
    return ('<DOMShape isDrawingObject="true"><fills><FillStyle index="1">'
            '<SolidColor color="#FFE342"/></FillStyle></fills>' + STROKE +
            f'<edges><Edge fillStyle1="1" strokeStyle="1" edges="!{left} {top}|{right} {top}'
            f'|{right} {bottom}|{left} {bottom}|{left} {top}"/></edges></DOMShape>')


def tracking_fixture(name, offsets):
    # Lossless grayscale test signal, translated without interpolation.
    folder = OUT / name
    (folder / 'LIBRARY').mkdir(parents=True, exist_ok=True)
    media = frames = ''
    for i, offset in enumerate(offsets):
        pixels = bytes((x*177 + y*193 + x*y*29 + (x ^ y)*35) % 256
                       for y in range(72) for x in range(-offset, 112-offset))
        (folder / 'LIBRARY' / f'{i}.pgm').write_bytes(b'P5\n112 72\n255\n' + pixels)
        media += f'<DOMBitmapItem name="{i}.pgm" href="{i}.pgm" frameRight="2240" frameBottom="1440"/>'
        frames += (f'<DOMFrame index="{i}" keyMode="9728"><elements><DOMBitmapInstance '
                   f'libraryItemName="{i}.pgm"/></elements></DOMFrame>')
    layers = f'<DOMLayer name="Video" layerType="guide"><frames>{frames}</frames></DOMLayer>'
    doc = folder / 'DOMDocument.xml'
    doc.write_text(scene(layers, media), encoding='utf-8')
    return doc


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--phoenix', type=Path, default=Path('build/Release/Phoenix.exe'))
    args = parser.parse_args()
    OUT.mkdir(parents=True, exist_ok=True)

    def run(*command):
        subprocess.run([args.phoenix.resolve(), *command], check=True, timeout=120,
                       env=dict(os.environ, QT_QPA_PLATFORM='offscreen'))

    def capture(name, source):
        run('capture-window', source, '--out', OUT / f'{name}.png', '--steps', STEPS / f'{name}.steps')

    # A raw fill lifted away from its stroke, and a saved shape with a disabled operator.
    folder = OUT / 'shape-operators'
    folder.mkdir(exist_ok=True)
    doc = folder / 'DOMDocument.xml'
    raw = rectangle(10, 10, 38, 39).replace(' isDrawingObject="true"', '')
    saved = rectangle(62, 10, 38, 39).replace('isDrawingObject="true"', 'phoenixShapeOperators="trim!?end=75"')
    doc.write_text(scene('<DOMLayer name="Shapes"><frames><DOMFrame index="0"><elements>' +
                         raw + saved + '</elements></DOMFrame></frames></DOMLayer>'), encoding='utf-8')
    capture('shape-operators', doc)

    # Identical topology on the next key, then a deliberately incompatible drawing.
    folder = OUT / 'point-edit'
    folder.mkdir(exist_ok=True)
    doc = folder / 'DOMDocument.xml'
    frames = ''
    for idx, y in enumerate([30, 40, 50]):
        edges = f'!200 {y*20}|600 {y*20}|1000 {y*20}|1400 {y*20}|1800 {y*20}'
        if idx == 2:
            edges += '|2000 1000'
        frames += (f'<DOMFrame index="{idx}"><elements><DOMShape isDrawingObject="true">' + STROKE +
                   f'<edges><Edge strokeStyle="1" edges="{edges}"/></edges></DOMShape></elements></DOMFrame>')
    doc.write_text(scene('<DOMLayer name="Line"><frames>' + frames + '</frames></DOMLayer>'), encoding='utf-8')
    capture('point-edit', doc)

    # Exercise direct radius grips, brush modes and overlays on a shape tween.
    tween = OUT / 'point-tween' / 'DOMDocument.xml'
    tween.parent.mkdir(exist_ok=True)
    tween.write_text(doc.read_text(encoding='utf-8').replace(
        '<DOMFrame index="0">', '<DOMFrame index="0" tweenType="shape" duration="1">'), encoding='utf-8')
    capture('point-tween', tween)

    # A quadratic from (40, 200) to (400, 200) with its control at (220, 20).
    # Splitting halfway puts the new cubic handles at (160, 110) and (280, 110).
    folder = OUT / 'tangents'
    folder.mkdir(exist_ok=True)
    doc = folder / 'DOMDocument.xml'
    # The two straight edges both start at (220, 230), so their path directions oppose.
    curve = ('<DOMLayer name="Curve"><frames><DOMFrame index="0"><elements>'
             '<DOMShape isDrawingObject="true">' + STROKE +
             '<edges><Edge strokeStyle="1" edges="!800 4000[4400 400 8000 4000"/>'
             '<Edge strokeStyle="1" edges="!4400 4600|800 4600"/>'
             '<Edge strokeStyle="1" edges="!4400 4600|8000 4600"/></edges></DOMShape>'
             '</elements></DOMFrame></frames></DOMLayer>')
    doc.write_text(scene(curve).replace('width="112" height="72"', 'width="440" height="260"'), encoding='utf-8')
    capture('tangents', doc)

    for name in ['rig', 'chain']:
        capture(name, LESSONS / '09-layer-parenting/start/DOMDocument.xml')
    for name, offsets in [('track', [0, 3, 6, 9]), ('correct', [0, 3, 32, 35])]:
        capture(name, tracking_fixture(name, offsets))

    # Exercise a populated mixer with an existing named source.
    source = LESSONS / '09-layer-parenting/start'
    folder = OUT / 'mixer'
    shutil.copytree(source, folder, dirs_exist_ok=True)
    doc = folder / 'DOMDocument.xml'
    xml = doc.read_text(encoding='utf-8').replace('index="0" keyMode=', 'index="0" duration="24" keyMode=')
    xml = xml.replace('libraryItemName="Arm"', 'libraryItemName="Arm" name="armSource"')
    xml = xml.replace('libraryItemName="Body"', 'libraryItemName="Body" '
                      'phoenixBehaviors="animationlayer?target=armSource&amp;clipStart=3&amp;clipLength=16"')
    doc.write_text(xml, encoding='utf-8')
    capture('layers', doc)

    # Inspect a two-channel stack, ease a channel and exercise mixer and link undo.
    xml = xml.replace('animationlayer?target=armSource&amp;clipStart=3&amp;clipLength=16',
                      'phyllotaxis?count=8|spatialfield?lift=@0=0;20=80&amp;size=@0=50;20=0')
    source_link = 'link?layer=Arm&stack=&type=&property=x&index=0&factor=0.1&bias=0&delay=0'
    xml = xml.replace('spatialfield?lift=', 'spatialfield?@link.x=' + quote(source_link, safe='') +
                      '&amp;@weight=75&amp;lift=')
    doc.write_text(xml, encoding='utf-8')
    capture('motion', doc)
    run('--roundtrip', doc, OUT / 'motion-roundtrip', '4')

    # A new property key must be visible to the very next hit test.
    capture('motion-drag', LESSONS / '07-motion-tween/start/DOMDocument.xml')

    # Copy a curved stroke and convert it to position keys on an existing tween.
    folder = OUT / 'stroke'
    shutil.copytree(LESSONS / '07-motion-tween/final', folder, dirs_exist_ok=True)
    doc = folder / 'DOMDocument.xml'
    guide = ('<DOMLayer name="Stroke"><frames><DOMFrame index="0"><elements>'
             '<DOMShape isDrawingObject="true">' + STROKE +
             '<edges><Edge strokeStyle="1" edges="!6000 4000|10000 4000[12000 8000 16000 4000"/>'
             '</edges></DOMShape></elements></DOMFrame></frames></DOMLayer>')
    xml = doc.read_text(encoding='utf-8').replace('<layers>', '<layers>' + guide, 1)
    doc.write_text(xml, encoding='utf-8')
    capture('stroke', doc)

    # At x=60 the front outline crosses the rear fill. Above the overlap
    # the same line must remain ink. Sample the independent outer edge too.
    folder = OUT / 'joint'
    folder.mkdir(exist_ok=True)
    doc = folder / 'DOMDocument.xml'
    results = []
    for name, flag in [('original', ''), ('patched', 'phoenixJointPatch="Front"')]:
        layers = ('<DOMLayer name="Front"><frames><DOMFrame index="0"><elements>' + rectangle(10, 10, 50, 40) +
                  '</elements></DOMFrame></frames></DOMLayer>'
                  f'<DOMLayer name="Rear" {flag}><frames><DOMFrame index="0"><elements>' + rectangle(40, 24, 55, 40) +
                  '</elements></DOMFrame></frames></DOMLayer>')
        doc.write_text(scene(layers), encoding='utf-8')
        path = folder / f'{name}.png'
        run('--export-image', doc, path)
        with Image.open(path) as image:
            results.append([image.getpixel(p)[:3] for p in ((60, 35), (60, 16), (95, 35), (74, 35))])
    before, after = results
    if before[0] == after[0] or before[1:] != after[1:] or after[0] != before[-1]:
        raise RuntimeError(f'Unexpected joint colors {before} -> {after}')
    print('Animation authoring checks passed.')


if __name__ == '__main__':
    main()
