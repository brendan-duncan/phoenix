"""Run the desktop editor QA pass, optionally including both local web editors.

Configure with -DPHOENIX_INTERACTION_TESTS=ON and build Phoenix and phoenix_tests
first. See tests/authoring/interaction/README.md for build commands and coverage.
"""
import argparse
import base64
from functools import partial
from http.server import ThreadingHTTPServer
from io import BytesIO
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
from threading import Thread
import time
import xml.etree.ElementTree as ET
from zipfile import ZipFile

ROOT = Path(__file__).resolve().parents[1]
FIXTURE = ROOT / "tests/authoring/interaction/DOMDocument.xml"


def run(*args, **kwargs):
    print("+", *args, flush=True)
    subprocess.run(args, cwd=ROOT, check=True, **kwargs)


def wait_for_squares(page, color):
    from PIL import Image

    deadline = time.monotonic() + 60
    while True:
        with Image.open(BytesIO(page.screenshot())) as shot:
            if all(shot.getpixel(p)[:3] == color for p in [(467, 278), (627, 278)]):
                return
        if time.monotonic() >= deadline:
            raise RuntimeError(f"{page.title()} did not display {color} at both square centers")
        page.wait_for_timeout(200)


def browser_check(exe, package, scratch, channel, immediate_save=False):
    """Open a real project in the local Cloud host interface. Never contact production."""
    from PIL import Image
    from playwright.sync_api import sync_playwright
    from web.serve import Handler

    project = scratch / "squares.phx"
    run(exe, "--convert", FIXTURE, project)
    encoded = base64.b64encode(project.read_bytes()).decode("ascii")
    # Use the same file handoff as the Cloud dashboard with a fresh browser
    # context and an in-memory save destination for each edition.
    host = """
    window.phoenixHost = {
      prepare(config) {
        const file = '/squares.phx';
        config.arguments = [file, '--hosted'];
        config.preRun = [...(config.preRun || []), instance => {
          instance.FS.writeFile(file, Uint8Array.from(atob(%s), c => c.charCodeAt(0)));
        }];
      },
      started(app) { this.app = app; },
      owns(name) { return name === '/squares.phx'; },
      save(name, bytes) { this.saved = Array.from(bytes); }
    };
    """ % json.dumps(encoded)
    server = ThreadingHTTPServer(("127.0.0.1", 0), partial(Handler, directory=str(package)))
    thread = Thread(target=server.serve_forever, daemon=True)
    thread.start()
    try:
        with sync_playwright() as playwright:
            browser = playwright.chromium.launch(channel=channel, headless=True)
            for path, title in [("", "Phoenix"), ("studio/", "Phoenix Studio")]:
                page = browser.new_page(viewport={"width": 1400, "height": 900})
                errors = []
                page.on("pageerror", lambda error: errors.append(str(error)))
                page.add_init_script(host)
                try:
                    page.goto(f"http://127.0.0.1:{server.server_port}/{path}?renderer=cpu",
                              wait_until="domcontentloaded")
                    page.wait_for_function("""() => window.phoenixHost.app ||
                        document.querySelector('#status.problem')""", timeout=120000)
                    if page.title() != title or not page.evaluate("crossOriginIsolated && !!phoenixHost.app"):
                        raise RuntimeError(page.locator("#status").inner_text())
                    # Qt creates its canvas before the queued document open.
                    # Wait for the two red squares to be painted, not a delay.
                    wait_for_squares(page, (235, 59, 84))
                    def rename():
                        page.mouse.dblclick(96, 594)
                        page.keyboard.press("Control+a")
                        page.keyboard.type("b.o")
                        page.keyboard.press("Enter")

                    def delete_art():
                        page.mouse.click(467, 278)
                        page.keyboard.press("Control+a")
                        page.keyboard.press("Delete")

                    # The first command must undo to a clean project. In the
                    # stress case rename last and call Save before Qt settles.
                    dirty = "Boolean(phoenixHost.app._phoenix_has_unsaved_work())"
                    if immediate_save:
                        delete_art()
                    else:
                        rename()
                    page.wait_for_function(dirty)
                    page.keyboard.press("Control+z")
                    page.wait_for_function("!" + dirty)
                    page.keyboard.press("Control+y")
                    page.wait_for_function(dirty)
                    if immediate_save:
                        rename()
                    else:
                        delete_art()
                        wait_for_squares(page, (255, 255, 255))
                    page.evaluate("phoenixHost.app._phoenix_save()")
                    page.wait_for_function("!!phoenixHost.saved")
                    saved = scratch / f"{title}.phx"
                    saved.write_bytes(bytes(page.evaluate("phoenixHost.saved")))
                    archive = saved.with_suffix(".fla")
                    run(exe, "--convert", saved, archive)
                    with ZipFile(archive) as fla:
                        doc = ET.fromstring(fla.read("DOMDocument.xml"))
                        names = [layer.get("name") for layer in doc.findall(".//{*}DOMLayer")]
                        if names != ["b.o", "Back", "Guide", "Bottom"]:
                            raise RuntimeError(f"{title} unexpected layers after rename: {names}")
                    # Check the result with a different process. Editing the first
                    # span must leave both drawings on the second key intact.
                    for frame, color in [(1, (255, 255, 255)), (9, (38, 102, 227))]:
                        png = scratch / f"{title}-{frame}.png"
                        run(exe, "--export-image", saved, png, "--frame", str(frame))
                        with Image.open(png) as image:
                            for point in [(80, 90), (240, 90)]:
                                if image.getpixel(point)[:3] != color:
                                    raise RuntimeError(f"{title} frame {frame}, unexpected pixel at {point}")
                    if errors:
                        raise RuntimeError(errors)
                    print(title, "browser edit, undo, redo, rename and desktop reopen passed")
                except Exception:
                    print(title, "browser errors", errors, file=sys.stderr)
                    page.screenshot(path=str(ROOT / "build" / f"qa-{title}.png"))
                    raise
                finally:
                    page.close()
            browser.close()
    finally:
        server.shutdown()
        thread.join()
        server.server_close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, default=ROOT / "build")
    parser.add_argument("--config", default="Release")
    parser.add_argument("--exe", type=Path, help="override the editor executable")
    parser.add_argument("--web", type=Path, help="also check a local webeditor package built with --with-studio")
    parser.add_argument("--channel", help="Playwright browser channel, e.g. chrome for installed Chrome")
    parser.add_argument("--immediate-save", action="store_true",
                        help="run only the browser stress case that calls host Save immediately after Enter")
    args = parser.parse_args()
    if args.immediate_save and not args.web:
        parser.error("--immediate-save requires --web")
    build = args.build.resolve()
    if args.exe:
        exe = args.exe.resolve()
    else:
        name = "Phoenix.exe" if os.name == "nt" else "Phoenix.app/Contents/MacOS/Phoenix" if sys.platform == "darwin" else "Phoenix"
        exe = build / args.config / name
        if not exe.is_file():
            exe = build / name
    if not exe.is_file():
        parser.error(f"Build Phoenix first or specify --exe. Could not find {exe}")
    if not __debug__:
        parser.error("The drawing checks need Python assertions. Disable Python optimization.")
    with tempfile.TemporaryDirectory(prefix="phoenix-qa-") as folder:
        scratch = Path(folder)
        # The round-trip tests use fixed filenames under the system temp folder.
        os.environ.update(TEMP=folder, TMP=folder, TMPDIR=folder,
                          QT_QPA_PLATFORM="offscreen", QT_SCALE_FACTOR="1",
                          PHOENIX_STAGE_RENDERER="cpu", PHOENIX_SETTINGS_DIR=str(scratch / "settings"))
        if args.immediate_save:
            browser_check(exe, args.web.resolve(), scratch, args.channel, immediate_save=True)
            return
        # Separate invocations so a disabled interaction suite cannot silently pass.
        for name in ["phoenix_interactions", "phoenix_tests"]:
            run("ctest", "--test-dir", build, "-C", args.config, "--no-tests=error",
                "--output-on-failure", "-R", f"^{name}$")
        run(sys.executable, "tools/drawing_check.py", "--exe", exe)
        run(sys.executable, "tools/authoring_check.py", "--phoenix", exe)
        if args.web:
            browser_check(exe, args.web.resolve(), scratch, args.channel)
            immediate = scratch / "immediate"
            immediate.mkdir()
            browser_check(exe, args.web.resolve(), immediate, args.channel, immediate_save=True)


if __name__ == "__main__":
    main()
