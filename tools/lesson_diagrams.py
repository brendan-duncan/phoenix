"""Render the built-in step diagrams with Phoenix's own text and shape renderer.

    python tools/lesson_diagrams.py [path/to/Phoenix.exe]
"""

import os
from pathlib import Path
import subprocess
import sys
import tempfile

from PIL import Image

from build_templates import (
    CORAL, DEEP, GOLD, INK, MILK, MINT, SKY, TEAL, box, disk, ellipse, frame,
    layer, line_shape, polygon, shape, spark, text, write_document,
)
from lesson_thumbnails import LESSONS, ROOT, phoenix_exe


def label(words, x, y, width, color=MILK):
    return text(words, x, y, width, 29, color, bold=True)


def main():
    exe = phoenix_exe(sys.argv[1:])
    env = dict(os.environ, QT_QPA_PLATFORM='offscreen', PHOENIX_STAGE_RENDERER='cpu')

    def diagram(number, elements):
        lesson = next(Path(LESSONS).glob(f'{number:02d}-*'))
        output = lesson / 'checkpoint.png'
        with tempfile.TemporaryDirectory(prefix='phoenix-diagram-') as folder:
            layers = [layer('Diagram', [frame(0, 1, elements)])]
            write_document(folder, [], layers, INK, 680, 248)
            subprocess.run([exe, '--export-image', str(Path(folder) / 'DOMDocument.xml'),
                            str(output), '--frame', '1'], check=True, env=env, timeout=120)
        web = Path(ROOT) / 'website' / 'assets' / 'tutorials'
        if web.is_dir():
            with Image.open(output) as picture:
                picture.convert('RGB').save(web / (lesson.name[3:] + '-step.webp'), lossless=True)

    diagram(8, [box(26, 28, 396, 86, DEEP, 14), disk(74, 71, 23, GOLD), label('Spotlight', 106, 50, 175),
               label('MASK', 281, 50, 132, MINT), box(69, 130, 353, 86, DEEP, 14), label('Picture', 94, 150, 161),
               label('MASKED', 260, 150, 155, MINT), line_shape([(39, 133), (39, 173), (66, 173)], MINT, 6),
               disk(552, 125, 97, GOLD), disk(552, 125, 88, SKY), disk(582, 104, 26, GOLD),
               shape(polygon([(483, 152), (537, 85), (621, 152)]), TEAL), box(498, 148, 110, 20, TEAL, 8)])
    diagram(30, [line_shape([(157, 50), (278, 190)], CORAL, 63), line_shape([(278, 190), (428, 190)], GOLD, 63),
                line_shape([(157, 50), (278, 190)], MILK, 8), disk(157, 50, 22, DEEP), disk(157, 50, 11, MINT),
                disk(278, 190, 22, DEEP), disk(278, 190, 11, MINT), disk(425, 190, 18, INK),
                label('1   Shoulder', 244, 31, 228), label('2   Elbow', 275, 104, 164),
                line_shape([(347, 138), (295, 166)], MINT, 4), label('Wrist', 465, 170, 115)])
    diagram(4, [box(0, 216, 680, 32, MINT), *[shape(ellipse(x, y, w, h), CORAL) for x, y, w, h in
               [(82, 56, 35, 35), (204, 127, 30, 42), (340, 193, 51, 23), (479, 127, 30, 42), (595, 56, 35, 35)]],
               *[disk(x, 46, 5, MILK) for x in (71, 584)], spark(271, 185, 16), spark(405, 185, 16)])
    diagram(41, [label('Row', 4, 22, 104), label('Pip', 4, 100, 104, MINT),
                *[box(115+i*90, 14, 82, 145, DEEP, 10) for i in range(6)],
                *[label(str(20+i), 115+i*90, 22, 82) for i in range(6)],
                *[label(s, 115+i*90, 100, 82, MINT) for i, s in enumerate(['|', '3', '|', '2', '|', '1'])],
                label('A vertical line holds the drawing.', 0, 183, 680)])
    diagram(36, [*[disk(x, 110, 82, CORAL) for x in [126, 340, 554]],
                *[disk(x+d+eye, 103, 10, INK) for x, d in [(126, -28), (340, 0), (554, 28)] for eye in (-25, 25)],
                *[disk(x+d, 127, 6, MILK) for x, d in [(126, -28), (340, 0), (554, 28)]],
                *[label(str(v), x-58, 198, 116, MINT) for x, v in [(126, 0), (340, .5), (554, 1)]]])
    diagram(29, [*[disk(x, 103, 75, '#FFCB72') for x in (90, 256, 422, 588)],
                *[disk(x+e, 81, 10, INK) for x in (90, 256, 422, 588) for e in (-22, 22)],
                *[shape(ellipse(x, 129, w, h), INK) for x, w, h in [(90, 24, 4), (256, 23, 20), (422, 12, 12), (588, 21, 2)]],
                *[label(s, x-43, 190, 86, MILK) for x, s in [(90, 'A'), (256, 'D'), (422, 'F'), (588, 'X')]]])


if __name__ == '__main__':
    main()
