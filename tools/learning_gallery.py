"""Refresh the two guide galleries after build_templates.py and lesson_thumbnails.py.

Uses the rendered previews in resources and the same editable XFL documents as
the desktop app. The generated HTML works without JavaScript. Requires Pillow.
"""

from html import escape
import json
from pathlib import Path
import shutil
import zipfile

from PIL import Image


ROOT = Path(__file__).resolve().parents[1]
SITE = ROOT / 'website'
ASSETS = SITE / 'assets' / 'templates'


def template_assets(folder):
    name = folder.name
    with Image.open(folder / 'thumbnail.png') as image:
        image.save(ASSETS / (name + '.webp'), quality=92)
    shutil.copyfile(folder / 'preview.gif', ASSETS / (name + '.gif'))
    with zipfile.ZipFile(ASSETS / (name + '.fla'), 'w') as archive:
        # Stable timestamps keep unchanged downloads byte-identical.
        archive.writestr(zipfile.ZipInfo(name + '.xfl'), 'PROXY-CS5')
        for file in sorted(folder.rglob('*.xml')):
            entry = zipfile.ZipInfo(file.relative_to(folder).as_posix())
            archive.writestr(entry, file.read_bytes(), compress_type=zipfile.ZIP_DEFLATED)


def card(folder, info, lesson):
    name = folder.name
    title = escape(info['title'])
    summary = escape(info['summary'], quote=False)
    topics = download = meta = ''
    if lesson:
        slug = name.split('-', 1)[1]
        page = {'first-animation': 'first-animation', 'workspace-tour': 'workspace'}.get(slug, 'tutorial-' + slug)
        assert (SITE / (page + '.html')).is_file(), page
        title = f'<a href="{page}.html">{title}</a>'
        topics = ' data-topics="' + escape('|'.join(info['tags'])) + '"'
        meta = f'<small>{info["minutes"]} min &middot; {len(info["steps"])} steps &middot; {escape(info["tags"][0])}</small>'
        base = 'assets/tutorials/thumbs/' + name
    else:
        template_assets(folder)
        base = 'assets/templates/' + name
        download = f'<a class="download" href="{base}.fla" download>Download {title} (.fla)</a>'

    still = base + ('.webp' if (SITE / (base + '.webp')).exists() else '.png')
    assert (SITE / still).is_file(), still
    movie = ''
    if (SITE / (base + '.gif')).exists():
        with Image.open(SITE / (base + '.gif')) as image:
            if image.is_animated:
                movie = f' data-movie="{base}.gif"'
    return f'''  <div class="learning-card"{topics}>
    <div class="learning-art"><img src="{still}"{movie} alt="" width="640" height="360" loading="lazy"></div>
    <div class="learning-copy">{meta}<strong>{title}</strong><p>{summary}</p>{download}</div>
  </div>'''


def gallery(page, source, manifest):
    items = [(file.parent, json.loads(file.read_text(encoding='utf-8')))
             for file in (ROOT / 'resources' / source).glob('*/' + manifest)]
    cards = [card(folder, info, source == 'tutorials')
             for folder, info in sorted(items, key=lambda pair: pair[1]['order'])]
    target = SITE / page
    raw = target.read_bytes()
    html = raw.decode('utf-8').replace('\r\n', '\n')
    begin = html.index('<!-- learning_gallery.py -->') + len('<!-- learning_gallery.py -->')
    end = html.index('<!-- end gallery -->', begin)
    html = html[:begin] + '\n<div class="learning-grid">\n' + '\n'.join(cards) + '\n</div>\n' + html[end:]
    target.write_bytes(html.replace('\n', '\r\n' if b'\r\n' in raw else '\n').encode('utf-8'))


if __name__ == '__main__':
    ASSETS.mkdir(exist_ok=True)
    gallery('tutorials.html', 'tutorials', 'lesson.json')
    gallery('get-started.html', 'templates', 'template.json')
