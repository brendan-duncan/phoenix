"""Time edits to the brush samples and a series of native bitmap strokes.

    python tools/brush_benchmark.py --exe build/Release/Phoenix.exe [--baseline OLD_EXE]

Use Phoenix's built-in benchmark command for cold drawing and FLA/XFL saves.
The optional baseline compares every exported frame on the same machine.
"""
import argparse
from math import sin
from pathlib import Path
from statistics import median
import sys
from tempfile import TemporaryDirectory
from time import perf_counter

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "python"))
import phoenix
from phoenix.illustration import PaintLayer


def measure(exe, folder):
    print(phoenix.find_phoenix(exe), flush=True)
    folder.mkdir()
    env = dict(QT_QPA_PLATFORM="offscreen", QT_SCALE_FACTOR="1", PHOENIX_STAGE_RENDERER="cpu")
    with phoenix.Session(exe=exe, env=env) as api:
        for name in ("kingfisher", "brush-studies"):
            document = api.open(ROOT / "samples" / "brushes" / (name + ".phx"))
            api.export_png(document, folder / (name + ".png"), 0)
            layer = PaintLayer(api, "Edits", "vector")
            times = []
            for i in range(5):
                y = 20 + 18 * i
                start = perf_counter()
                layer.stroke([(20, y, .15), (100, y + 3, .6), (155, y, .94)],
                             "#C7514B", 10, preset="6B Pencil")
                # PNG export invalidates the view's geometry cache each time.
                api.export_png(document, folder / f"{name}-{i}.png", 0)
                times.append(1000 * (perf_counter() - start))
            print(f"  {name} edit and PNG export, median of five  {median(times):.1f} ms")
            api.close(document)

        document = api.new(width=1280, height=960)
        layer = PaintLayer(api, "Paint", "bitmap")
        times = []
        for i in range(18):
            preset = ("HB Pencil", "6B Pencil", "Dry Bristle")[i % 3]
            points = [(x, 32 + i * 52 + 18 * sin(x * .017), .51 + .45 * sin(x * .013), 20, 25)
                      for x in range(48, 1232, 12)]
            start = perf_counter()
            layer.stroke(points, "#213C67", 24, preset=preset, flow=100)
            times.append(1000 * (perf_counter() - start))
        print(f"  18 bitmap strokes, total  {sum(times):.1f} ms")
        api.export_png(document, folder / "bitmap.png", 0)
        api.close(document)
    if len(list(folder.glob("*.png"))) != 13:
        raise SystemExit("One or more benchmark images were not exported.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", help="Phoenix executable, defaults to PHOENIX_EXE or auto-discovery")
    parser.add_argument("--baseline", help="compare pixels with a second executable (requires Pillow)")
    args = parser.parse_args()
    with TemporaryDirectory() as tmp:
        before, after = Path(tmp) / "before", Path(tmp) / "after"
        if args.baseline:
            from PIL import Image
            measure(args.baseline, before)
        measure(args.exe, after)
        if args.baseline:
            for path in sorted(before.glob("*.png")):
                with Image.open(path) as old, Image.open(after / path.name) as new:
                    if old.size != new.size or old.convert("RGBA").tobytes() != new.convert("RGBA").tobytes():
                        raise SystemExit(f"Pixels changed in {path.name}")
            print("All exported images matched pixel for pixel.")


if __name__ == "__main__":
    main()
