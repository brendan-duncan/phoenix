#!/usr/bin/env python3
"""Check the starter preference or a Phoenix Studio build with Qt offscreen.

    python tools/starters_check.py build/Release/Phoenix.exe
    python tools/starters_check.py --studio path/to/Phoenix.exe
"""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

from PIL import Image


def check(exe, folder, studio):
    profile = folder / 'Phoenix' / ('Phoenix Studio.ini' if studio else 'Phoenix.ini')
    profile.parent.mkdir()
    lessons = folder / 'lessons'
    own = lessons / 'my-lesson'
    own.mkdir(parents=True)
    (own / 'lesson.json').write_text('{"title":"My lesson","steps":[{"text":"Draw a line."}]}', encoding='utf-8')
    resources = Path(__file__).resolve().parents[1] / 'resources'
    bundled = {p.parent.name for p in (resources / 'tutorials').glob('*/lesson.json')}
    templates = {p.parent.name for p in (resources / 'templates').glob('*/template.json')}
    assert bundled and templates
    # A hidden gallery alone would also pass the UI checks. Qt's compiled
    # resource tree stores each folder name as big-endian UTF-16.
    binary = exe.read_bytes()
    names = bundled | templates
    embedded = {name for name in names if name.encode('utf-16-be') in binary}
    assert embedded == (set() if studio else names), embedded if studio else names - embedded

    def run(*args):
        env = dict(os.environ, QT_QPA_PLATFORM='offscreen', QT_SCALE_FACTOR='1',
                   PHOENIX_SETTINGS_DIR=str(folder), PHOENIX_TUTORIALS_DIR=str(lessons))
        result = subprocess.run([exe, *args], env=env, cwd=folder, capture_output=True, timeout=60)
        assert result.returncode == 0, result.stderr
        return result.stdout.decode('utf-8')

    heights = []
    for enabled in (None, False, True):
        if enabled is not None:
            profile.write_text(f'[preferences]\nshowStarters={str(enabled).lower()}\n', encoding='utf-8')
        ids = {line.split('\t')[0] for line in run('lessons').splitlines()}
        assert own.name in ids, ids
        expected = bundled if enabled is not False and not studio else set()
        assert ids & bundled == expected, ids ^ expected
        run('capture-window', '-', '--action', 'Help>Start Screen', '--out', 'start.png')
        assert profile.exists(), profile
        with Image.open(folder / 'start.png') as image:
            heights.append(image.height)

    # Without the template gallery, the start dialog collapses to the presets.
    default, hidden, shown = heights
    assert default == shown and (shown == hidden if studio else shown > hidden), heights
    print(f'{profile.stem} passed with a custom lesson and start screen heights {heights}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('exe', type=Path)
    parser.add_argument('--studio', action='store_true')
    options = parser.parse_args()
    with tempfile.TemporaryDirectory() as scratch:
        check(options.exe.resolve(), Path(scratch), options.studio)
