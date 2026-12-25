#!/usr/bin/env python3
"""Copies the website/ site to your configured web server.

  python tools/deploy_site.py [--mirror] [--dry-run]

The server, its user, the SSH key and the web root come from
tools/deploy_site.ini, which is kept out of the repository. A first run
copies tools/deploy_site.ini.example there to fill in. In a Git checkout,
add new pages and assets to the index before deploying.

The site goes up as one archive over scp and is unpacked over ssh, using the
OpenSSH programs Windows, macOS and Linux all ship. Files on the server are
added and overwritten; --mirror also removes those no longer in website/. Either
way the folders the server keeps for itself (updates/, download/) and the
web editor (webeditor/, from tools/web/deploy_web.py) are left alone.

First the guide is brought up to date: the version CMakeLists.txt sets goes
wherever the pages show it (tools/sync_docs_version.py), and the What's New
page, website/changelog.html, is made again from CHANGELOG.md
(tools/build_changelog.py), so the site has every release.

The schema of the .phx format, docs/phoenix_format.proto, goes up with it,
for website/phx-format.html to link to. So does the site analytics client,
analytics/phoenix_analytics.js, as assets/analytics.js, stamped with the commit it was deployed from. The
collector it reports to is deployed separately by tools/deploy_analytics.py.

Search engines get sitemap.xml and robots.txt, made here from the pages going
up: each page is listed under the address its rel="canonical" link gives, with
the date of its last commit.
"""

import argparse
import configparser
import io
import re
import shlex
import subprocess
import sys
import tarfile
import time
from pathlib import Path
from xml.sax.saxutils import escape

import deploy_files

ROOT = Path(__file__).resolve().parents[1]
SITE = ROOT / "website"
CONFIG = Path(__file__).resolve().with_name("deploy_site.ini")

# On the server but not from website/: the updater's feed and packages, the
# installers the download links point at, and the web editor
# (tools/web/deploy_web.py).
KEEP = ("updates", "download", "webeditor")

# Published next to the docs: the analytics client, which website/assets/site.js
# loads on phoenixanimate.com only (see analytics/README.md).
ANALYTICS_CLIENT = ROOT / "analytics" / "phoenix_analytics.js"
ANALYTICS_PATH = "assets/analytics.js"

# The .phx schema, which website/phx-format.html links to.
PROTO = ROOT / "docs" / "phoenix_format.proto"
PROTO_PATH = "phoenix_format.proto"


def load_config():
    if not CONFIG.exists():
        CONFIG.write_bytes(CONFIG.with_suffix(".ini.example").read_bytes())
        sys.exit(f"Wrote {CONFIG}; fill in host and key, then run again.")
    parser = configparser.ConfigParser(interpolation=None)
    parser.read(CONFIG, encoding="utf-8")
    server = parser["server"] if parser.has_section("server") else {}
    config = {name: server.get(name, "").strip() for name in ("host", "user", "key", "dir")}
    missing = [name for name, value in config.items() if not value]
    if missing:
        sys.exit(f"{CONFIG} is missing: {', '.join(missing)}")
    if not Path(config["key"]).is_file():
        sys.exit(f"No key file at {config['key']}")
    # Never anywhere a mistake in it could empty more than the site.
    if not config["dir"].startswith("/var/www/") or any(p in ("", ".", "..") for p in config["dir"].rstrip("/").split("/")[3:]) or config["dir"].rstrip("/") == "/var/www":
        sys.exit(f"dir should be a site's folder under /var/www, not {config['dir']}")
    config["dir"] = config["dir"].rstrip("/")
    return config


def site_files():
    yield from deploy_files.source_files(SITE, deploy_files.SITE, {".nojekyll"})


def build_id():
    """Short commit hash, with "+" when the working tree has changes."""
    try:
        commit = subprocess.run(["git", "rev-parse", "--short", "HEAD"], cwd=ROOT,
                                capture_output=True, text=True, check=True).stdout.strip()
        dirty = subprocess.run(["git", "status", "--porcelain"], cwd=ROOT,
                               capture_output=True, text=True, check=True).stdout.strip()
    except (OSError, subprocess.CalledProcessError):
        return ""
    return commit + ("+" if dirty else "") if commit.isalnum() else ""


def analytics_client():
    """The analytics client with this deploy's build id in its CONFIG, so
    error reports name the build they came from."""
    js = ANALYTICS_CLIENT.read_text(encoding="utf-8")
    stamped = js.replace("build: '',", f"build: '{build_id()}',", 1)
    if stamped == js:
        sys.exit(f"No build field to stamp in {ANALYTICS_CLIENT}")
    return stamped.encode("utf-8")


def last_changes():
    """Each tracked page's last commit date, by path under website/."""
    try:
        log = subprocess.run(["git", "log", "--format=#%cs", "--name-only", "--", "website/*.html"], cwd=ROOT,
                             capture_output=True, text=True, check=True).stdout
    except (OSError, subprocess.CalledProcessError):
        return {}
    dates, day = {}, ""
    for line in log.splitlines():
        if line.startswith("#"):
            day = line[1:]
        elif line.startswith("website/"):
            dates.setdefault(line[len("website/"):], day)
    return dates


def sitemap(files):
    """sitemap.xml and robots.txt for the pages in `files`, as archive
    entries. A page is listed under its canonical address; one without a
    canonical link, or marked noindex, is left out."""
    dates = last_changes()
    entries, home = [], ""
    for path in files:
        if path.suffix != ".html" or path.parent != SITE:
            continue
        text = path.read_text(encoding="utf-8")
        found = re.search(r'<link rel="canonical" href="([^"]+)">', text)
        if not found or re.search(r'<meta name="robots" content="[^"]*noindex', text):
            continue
        if path.name == "index.html":
            home = found.group(1)
        day = dates.get(path.name)
        lastmod = f"<lastmod>{day}</lastmod>" if day else ""
        entries.append(f"  <url><loc>{escape(found.group(1))}</loc>{lastmod}</url>\n")
    if not home:
        sys.exit("website/index.html has no canonical link to build the sitemap from.")
    xml = ('<?xml version="1.0" encoding="UTF-8"?>\n'
           '<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9">\n'
           + "".join(sorted(entries)) + "</urlset>\n")
    robots = f"User-agent: *\nAllow: /\n\nSitemap: {home.rstrip('/')}/sitemap.xml\n"
    return {"sitemap.xml": xml.encode("utf-8"), "robots.txt": robots.encode("utf-8")}


def make_archive(files, extra):
    """The site as a .tgz in memory, readable by the web server whoever
    unpacks it. `extra` maps more archive paths to their contents."""
    def normalize(info):
        info.uid = info.gid = 0
        info.uname = info.gname = ""
        info.mode = 0o755 if info.isdir() else 0o644
        return info

    data = io.BytesIO()
    with tarfile.open(fileobj=data, mode="w:gz") as archive:
        for path in files:
            deploy_files.check_path(path)
            archive.add(path, arcname=path.relative_to(SITE).as_posix(), filter=normalize, recursive=False)
        for name, content in extra.items():
            info = normalize(tarfile.TarInfo(name))
            info.size = len(content)
            info.mtime = int(time.time())
            archive.addfile(info, io.BytesIO(content))
    return data.getvalue()


def ssh_options(config):
    return ["-i", config["key"], "-o", "IdentitiesOnly=yes", "-o", "ConnectTimeout=20"]


def run(cmd):
    result = subprocess.run(cmd)
    if result.returncode != 0:
        sys.exit(f"Failed ({result.returncode}): {' '.join(cmd[:1])} ...")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--mirror", action="store_true",
                        help="also remove files on the server that are no longer in website/")
    parser.add_argument("--dry-run", action="store_true",
                        help="list what would go up and stop")
    args = parser.parse_args()

    config = load_config()
    # The version and What's New, from CMakeLists.txt and CHANGELOG.md, so
    # neither is ever behind.
    subprocess.run([sys.executable, str(ROOT / "tools" / "sync_docs_version.py")], check=True)
    subprocess.run([sys.executable, str(ROOT / "tools" / "build_changelog.py")], check=True)
    files = list(site_files())
    if SITE / "index.html" not in files:
        sys.exit("Refusing to deploy without a website index.")
    for path in (ANALYTICS_CLIENT, PROTO):
        deploy_files.check_path(path)
    extra = {ANALYTICS_PATH: analytics_client(), PROTO_PATH: PROTO.read_bytes(), **sitemap(files)}
    print(f"{len(files)} files from {SITE}, {ANALYTICS_PATH}, {PROTO_PATH}, sitemap.xml and robots.txt -> "
          f"{config['user']}@{config['host']}:{config['dir']}")
    if args.dry_run:
        for path in files:
            print("  " + path.relative_to(SITE).as_posix())
        print(f"  {ANALYTICS_PATH} (from {ANALYTICS_CLIENT.relative_to(ROOT).as_posix()})")
        print(f"  {PROTO_PATH} (from {PROTO.relative_to(ROOT).as_posix()})")
        print("  sitemap.xml and robots.txt (made from the pages)")
        return

    archive = make_archive(files, extra)
    stamp = time.strftime("%Y%m%d-%H%M%S")
    local = ROOT / "build" / "site.tgz"
    local.parent.mkdir(exist_ok=True)
    local.write_bytes(archive)
    remote_archive = f"/tmp/phoenix-site-{stamp}.tgz"
    remote_stage = f"/tmp/phoenix-site-{stamp}"
    target = f"{config['user']}@{config['host']}"

    print(f"Uploading {len(archive) / 1e6:.1f} MB...")
    run(["scp", *ssh_options(config), str(local), f"{target}:{remote_archive}"])

    # Unpacked to one side first, so a bad archive never touches the site;
    # then cleared (with --mirror) and copied over.
    q = shlex.quote
    site = q(config["dir"])
    steps = [
        "set -e",
        f"mkdir -p {q(remote_stage)} {site}",
        f"tar -xzf {q(remote_archive)} -C {q(remote_stage)}",
    ]
    if args.mirror:
        keep = " ".join(f"! -name {q(name)}" for name in KEEP)
        steps.append(f"find {site} -mindepth 1 -maxdepth 1 {keep} -exec rm -rf {{}} +")
    steps += [
        f"cp -R {q(remote_stage)}/. {site}/",
        f"rm -rf {q(remote_stage)} {q(remote_archive)}",
        f'echo "$(find {site} -type f | wc -l) site files"',
    ]
    print("Unpacking on the server...")
    run(["ssh", *ssh_options(config), target, "; ".join(steps)])
    local.unlink()
    print("Done.")


if __name__ == "__main__":
    main()
