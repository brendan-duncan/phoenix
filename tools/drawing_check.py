#!/usr/bin/env python3
"""Run Phoenix drawing regressions with Qt offscreen and Pillow.

    python tools/drawing_check.py --exe build/Release/Phoenix.exe
    python tools/drawing_check.py --gpu  # also require the GPU stage
"""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile
from xml.etree import ElementTree
from zipfile import ZipFile

from PIL import Image, ImageChops, ImageStat


RECTANGLE = """<DOMShape isDrawingObject="true">
<matrix><Matrix tx="300" ty="100"/></matrix>
<fills><FillStyle index="1"><SolidColor color="#BB2299"/></FillStyle></fills>
<edges><Edge fillStyle1="1" edges="!0 0|4000 0|4000 2400|0 2400|0 0"/></edges></DOMShape>"""

FEATHERED_STROKE = """<DOMShape isDrawingObject="true">
<matrix><Matrix tx="120" ty="110"/></matrix>
<strokes><StrokeStyle index="1"><SolidStroke weight="18" phoenixFeather="12">
<fill><SolidColor color="#FF00FF"/></fill></SolidStroke></StrokeStyle></strokes>
<edges><Edge strokeStyle="1" edges="!0 0|6800 0"/></edges></DOMShape>"""

GRADIENT = """<DOMShape isDrawingObject="true"><fills><FillStyle index="1">
<RadialGradient focalPointRatio="0.75" spreadMethod="reflect">
<matrix><Matrix a="0.12" d="0.12" tx="300" ty="125"/></matrix>
<GradientEntry color="#FFDD22" ratio="0"/><GradientEntry color="#221166" ratio="1"/>
</RadialGradient></FillStyle></fills>
<edges><Edge fillStyle1="1" edges="!400 400|11600 400|11600 4600|400 4600|400 400"/></edges></DOMShape>"""


def check(exe, folder, gpu):
    def run(*args, renderer='cpu'):
        env = dict(os.environ, QT_QPA_PLATFORM='offscreen', QT_SCALE_FACTOR='1',
                   PHOENIX_STAGE_RENDERER=renderer)
        result = subprocess.run([exe, *args], cwd=folder, env=env,
                                capture_output=True, timeout=90, text=True)
        if result.returncode:
            raise RuntimeError(result.stdout + result.stderr)
        return result.stdout

    def document(*drawings):
        frames = ''.join(f'<DOMFrame index="{i * 5}" duration="5"><elements>{shape}</elements></DOMFrame>'
                         for i, shape in enumerate(drawings))
        (folder / 'DOMDocument.xml').write_text(f"""<DOMDocument xmlns="http://ns.adobe.com/xfl/2008/"
width="600" height="360" frameRate="24" backgroundColor="#FFFFFF"><timelines>
<DOMTimeline name="Scene 1"><layers><DOMLayer name="Test"><frames>{frames}</frames>
</DOMLayer></layers></DOMTimeline></timelines></DOMDocument>""", encoding='utf-8')

    def capture(steps='', renderer='cpu'):
        (folder / 'draw.steps').write_text(steps, encoding='utf-8')
        run('capture-window', 'DOMDocument.xml', '--size', '1600x1000', '--steps', 'draw.steps',
            '--out', 'window.png', renderer=renderer)
        return rgb('window.png')

    def rgb(name):
        with Image.open(folder / name) as image:
            return image.convert('RGB')

    def matching_pixels(name, color):
        image = rgb(name)
        diff = ImageChops.difference(image, Image.new('RGB', image.size, color))
        red, green, blue = diff.split()
        return ImageChops.lighter(ImageChops.lighter(red, green), blue).point(lambda v: 255 if v == 0 else 0)

    def exported(frame):
        run('--export-image', 'paint.fla', 'frame.png', '--frame', str(frame))
        return rgb('frame.png')

    (folder / 'save.jsfl').write_text(
        f'fl.saveDocument(fl.getDocumentDOM(), "{(folder / "paint.fla").as_uri()}");', encoding='utf-8')
    (folder / 'key.jsfl').write_text('fl.getDocumentDOM().getTimeline().insertKeyframe(5);', encoding='utf-8')

    # Verify the actual stamp compositing and the native profile after an
    # FLA round trip, including two different deposits in the same color.
    document('')
    (folder / 'graphite.jsfl').write_text("""
for (const [i, mode] of ["vector", "bitmap"].entries()) {
    for (const [j, preset] of ["2H Pencil", "6B Pencil", "Dry Bristle"].entries()) {
        const y = i*150 + 32 + 48*j;
        fl.phoenixCall("paint_stroke", JSON.stringify({layer:"Test", frame:1, mode, preset, size:12,
            points:j === 2 ? [[60,y,.9],[560,y,.9]] : [[60,y,.08,0,0],[560,y,.97,0,48]]}));
    }
}
fl.phoenixCall("paint_stroke", JSON.stringify({layer:"Test", frame:1, mode:"bitmap",
    size:20, color:"#00000080", softness:0, points:[[60,320],[560,320]]}));
""", encoding='utf-8')
    capture("script graphite.jsfl\nscript save.jsfl")
    painted = exported(1)
    assert abs(painted.getpixel((200, 320))[0] - 127) <= 1
    with ZipFile(folder / 'paint.fla') as archive:
        root = ElementTree.fromstring(archive.read('DOMDocument.xml'))
        assert len(root.findall('.//{*}DOMShape[@phoenixBrushPath]')) == 3
        assert len(root.findall('.//{*}DOMBitmapItem[@phoenixTextureBake]')) == 3

    def density(x, y):
        return 255 - ImageStat.Stat(painted.crop((x, y-16, x+70, y+16))).mean[0]

    for offset in (0, 150):
        assert density(460, offset+80) > 2 * density(460, offset+32)
        assert density(460, offset+80) > 3 * density(80, offset+80) > 0
        assert density(80, offset+128) > density(460, offset+128)
    print('Vector and bitmap graphite, bristles, full-flow alpha and FLA reload passed')

    # A press on the empty stage switches from supersampling to direct widget painting.
    # Allow small differences in the blur kernel, but the stroke must stay put.
    document(FEATHERED_STROKE)
    capture("""tool Selection
capture idle.png
stroke 60,280 60,280 hold
capture held.png
release
capture released.png""")

    def stroke_bounds(name):
        red, green, blue = rgb(name).split()
        magenta = ImageChops.subtract(ImageChops.darker(red, blue), green)
        # Include the feather beyond the 18-pixel stroke.
        bounds = magenta.point(lambda v: 255 if v > 80 else 0).getbbox()
        assert bounds and bounds[2] - bounds[0] > 300 and bounds[3] - bounds[1] > 20, (name, bounds)
        return bounds

    idle = stroke_bounds('idle.png')
    for state in ('held.png', 'released.png'):
        bounds = stroke_bounds(state)
        assert max(abs(a - b) for a, b in zip(idle, bounds)) <= 1, (state, idle, bounds)
    print('Feathered stroke stayed in place during a mouse press')

    document('')
    capture("""tool Brush
check "Bitmap brush" on
drag 100,80 500,80
drag 110,94 480,94
script key.jsfl
goto 6
drag 100,180 500,180
expect Bitmap Brush
menu Edit>Undo Bitmap Brush
capture undo.png
menu Edit>Redo Bitmap Brush
capture redo.png
drag 100,145 500,145
drag 10,15 200,15
tool Selection
tool Brush
check "Erase pixels" on
drag 300,125 300,160
check "Erase pixels" off
dialog press=OK
drag -4010,110 -4000,110
tool Selection
tool Brush
check "Bitmap brush" off
script save.jsfl""")
    first, second = exported(1), exported(6)
    white = (255, 255, 255)
    ink = first.getpixel((240, 80))
    assert ink != white and first.getpixel((240, 94)) == ink
    assert all(first.getpixel((240, y)) == white for y in (145, 180))
    assert all(second.getpixel((240, y)) == ink for y in (80, 94, 145, 180))
    assert first.getpixel((80, 15)) == white and second.getpixel((80, 15)) == ink
    assert second.getpixel((300, 145)) == white
    with ZipFile(folder / 'paint.fla') as archive:
        root = ElementTree.fromstring(archive.read('DOMDocument.xml'))
        items = root.findall('.//{*}DOMBitmapItem')
        assert len(items) == 2 and items[0].get('name') != items[1].get('name')
        assert int(items[0].get('frameRight')) < 600 * 2 * 20
    assert matching_pixels('redo.png', ink).histogram()[255] > matching_pixels('undo.png', ink).histogram()[255]
    print('Bitmap stroke, keyframe isolation, undo, redo, overflow and FLA reload passed')

    # A held stroke uses the same soft brush tip as the committed pixels.
    document('')
    capture("""tool Brush
check "Bitmap brush" on
stroke 100,100 500,100 hold
capture preview.png
release
capture finished.png
expect Bitmap Brush
dialog "Taper start=50" "Taper end=50" Smoothing=85 press=OK
menu Modify>Shape>Refine Last Brush Stroke...
expect Refine Brush Stroke
menu Edit>Undo Refine Brush Stroke
expect Bitmap Brush
menu Edit>Redo Refine Brush Stroke
expect Refine Brush Stroke
script save.jsfl""")
    region = (505, 245, 730, 265)
    preview = rgb('preview.png').crop(region)
    finished = rgb('finished.png').crop(region)
    assert max(ImageStat.Stat(finished).stddev) > 30
    assert max(ImageStat.Stat(ImageChops.difference(preview, finished)).mean) < 3
    tapered = exported(1)
    assert tapered.getpixel((105, 97)) == white and tapered.getpixel((300, 100)) == ink
    print('Bitmap preview, stroke refinement and undo/redo passed')

    capture("""tool Brush
drag 100,100 500,100
expect Brush
dialog "Taper start=50" "Taper end=50" Smoothing=85 press=OK
menu Modify>Shape>Refine Last Brush Stroke...
expect Refine Brush Stroke
menu Edit>Undo Refine Brush Stroke
expect Brush
menu Edit>Redo Refine Brush Stroke
expect Refine Brush Stroke
script save.jsfl""")
    tapered = exported(1)
    assert tapered.getpixel((105, 97)) == white and tapered.getpixel((300, 100)) == ink
    print('Vector stroke refinement and undo/redo passed')

    capture("""tool Brush
check "Bitmap brush" on
check "Auto fill" on
menu View>Symmetry>Mirror Left and Right
menu View>Symmetry>Center Axis on Stage
stroke 60,60 180,60 180,160 60,160 60,60
expect Bitmap Brush
script save.jsfl""")
    mirrored = exported(1)
    assert mirrored.getpixel((120, 110)) == mirrored.getpixel((480, 110)) == ink
    assert mirrored.getpixel((300, 110)) == white
    print('Independent mirrored auto fills passed')

    # A narrower eraser pass must restore the old paint from the undo tiles.
    capture("""tool Brush
check "Bitmap brush" on
drag 100,180 500,180
check "Erase pixels" on
drag 100,180 500,180
expect Bitmap Erase
dialog "Taper start=50" "Taper end=50" press=OK
menu Modify>Shape>Refine Last Brush Stroke...
expect Refine Brush Stroke
dialog "Taper start=45" "Taper end=45" press=OK
menu Modify>Shape>Refine Last Brush Stroke...
expect Refine Brush Stroke
script save.jsfl""")
    erased = exported(1)
    assert erased.getpixel((300, 180)) == white
    assert max(abs(a - b) for a, b in zip(erased.getpixel((105, 177)), ink)) <= 2
    print('Repeated bitmap erase refinement restored the covered pixels')

    document(RECTANGLE.replace('isDrawingObject="true"', ''))
    capture("""tool Brush
drag 305,160 495,160
expect Brush
dialog "Taper start=50" "Taper end=50" press=OK
menu Modify>Shape>Refine Last Brush Stroke...
expect Refine Brush Stroke
dialog "Taper start=45" "Taper end=45" press=OK
menu Modify>Shape>Refine Last Brush Stroke...
expect Refine Brush Stroke
script save.jsfl""")
    recut = exported(1)
    assert recut.getpixel((310, 157)) == (187, 34, 153) and recut.getpixel((400, 160)) == ink
    print('Repeated vector refinement restored the underlying fill')

    document(RECTANGLE, RECTANGLE)
    capture("""tool Eraser
combo Properties "Erase Inside"
capture before.png
stroke 380,160 420,160 hold
key Escape
release
tool Selection
capture canceled.png
tool Eraser
drag 380,160 420,160
expect Eraser
script save.jsfl""")
    before = matching_pixels('before.png', (187, 34, 153)).getbbox()
    assert before and before == matching_pixels('canceled.png', (187, 34, 153)).getbbox()
    cut = exported(1)
    assert cut.getpixel((400, 160)) == white and cut.getpixel((340, 160)) == (187, 34, 153)
    print('Cancel and commit on a translated drawing object passed')

    # The brush paints over drawing objects, so its Inside mode needs merge art.
    document(RECTANGLE.replace('isDrawingObject="true"', ''))
    capture("""tool Brush
combo Properties "Paint Inside"
drag 400,160 540,160
expect Brush
script save.jsfl""")
    inside = exported(1)
    assert inside.getpixel((450, 160)) == ink and inside.getpixel((520, 160)) == white
    print('Paint Inside on a translated shape passed')
    document(RECTANGLE, RECTANGLE)

    for mode in ('Scribble', 'Lasso'):
        capture(f"""tool "Paint Bucket"
combo Properties "From here to the end"
combo Properties {mode}
click 390,155
expect Fill Across Frames
script save.jsfl""")
        assert exported(1).getpixel((390, 155)) == exported(6).getpixel((390, 155)) == ink
        print(f'{mode} click across keyframes passed')

    # The top of this translated shape is a quadratic with its apex at (400, 50).
    document(RECTANGLE.replace('|4000 0', '[2000 -2000 4000 0'))
    capture("""tool "Insert Point"
click 400,50
expect Insert Point
click 400,50
menu Edit>Undo Insert Point
menu Edit>Redo Insert Point
script save.jsfl""")

    def saved_edges():
        with ZipFile(folder / 'paint.fla') as archive:
            root = ElementTree.fromstring(archive.read('DOMDocument.xml'))
            return root.find('.//{*}Edge').get('edges')

    # The two halves describe the exact same curve, with one new anchor.
    assert saved_edges() == '!0 0[1000 -1000 2000 -1000[3000 -1000 4000 0|4000 2400|0 2400|0 0'
    capture("""tool "Insert Point"
click 400,50
drag 400,50 400,20
expect Move Corner
drag 400,220 400,280
expect Insert Point
menu Edit>Undo Insert Point
expect Move Corner
menu Edit>Redo Insert Point
stroke 300,160 250,160 hold
key Escape
release
expect Insert Point
script save.jsfl""")
    edges = saved_edges()
    assert ' 2000 -1600[' in edges and edges.endswith('|4000 2400|2000 3600|0 2400|0 0')
    reshaped = exported(1)
    assert all(reshaped.getpixel(pt) == (187, 34, 153) for pt in ((400, 30), (400, 260)))
    assert reshaped.getpixel((280, 160)) == white
    print('Insert Point on a curve, moving points, cancel, undo, redo and FLA reload passed')

    if gpu:
        document(GRADIENT)
        result = run('benchmark-stage', folder / 'DOMDocument.xml', '--frames', '2', renderer='gpu')
        if 'GPU on' not in result:
            raise RuntimeError('GPU stage unavailable')
        # Exclude docks and timeline. Both renderers use the same window geometry.
        region = (350, 180, 890, 380)
        cpu = capture().crop(region)
        accelerated = capture(renderer='gpu').crop(region)
        assert max(ImageStat.Stat(cpu).stddev) > 30
        delta = ImageStat.Stat(ImageChops.difference(cpu, accelerated)).mean
        assert max(delta) < 3, delta
        print('Reflected focal gradient passed, mean channel differences', delta)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--exe', default='build/Release/Phoenix.exe', type=Path)
    parser.add_argument('--gpu', action='store_true')
    options = parser.parse_args()
    with tempfile.TemporaryDirectory() as scratch:
        check(Path(options.exe).resolve(), Path(scratch), options.gpu)
