"""Files eligible for an upload. Git ignores alone don't constrain tar archives."""

import os
import re
import subprocess
from functools import lru_cache
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SITE = {".html", ".css", ".js", ".jsfl", ".jpg", ".png", ".webp", ".gif", ".mp4", ".fla", ".phx", ".svg", ".ico", ".woff2"}
APPLICATION = {".js", ".mjs", ".html", ".css", ".png", ".svg"}
STARTERS = {".xml", ".dat", ".js", ".png", ".gif"}
SETUP = ("apache-vhost.conf", "nginx-vhost.conf", "phoenix-cloud-admin", "phoenix-cloud.service", "setup_server.sh")
EDITOR = {"index.html", "phoenix.png", ".htaccess"} | {
    name + suffix for name in ("Phoenix.js", "Phoenix.wasm", "qtloader.js") for suffix in ("", ".br", ".gz")
}
PRIVATE = re.compile(
    r"(?:^|[._-])(?:env|credentials?|secrets?|backups?|bak|private|db|sqlite3?|pem|key|pfx|p12|ini|log|dump|dev-data)(?:$|[._-])",
    re.I,
)


@lru_cache(maxsize=1)
def tracked_files():
    # Source tarballs have no index. The same type and path restrictions apply.
    if not (ROOT / ".git").exists():
        return None
    result = subprocess.check_output(["git", "ls-files", "-z", "--cached"], cwd=ROOT)
    return set(result.decode("utf-8").split("\0"))


def web_root(value):
    """Keep mirror and editor operations within one site under /var/www."""
    folder = value.rstrip("/")
    parts = folder.split("/")
    if parts[:3] != ["", "var", "www"] or len(parts) < 4 or any(p in ("", ".", "..") for p in parts[3:]):
        raise SystemExit("Choose a site directory under /var/www.")
    return folder


def check_path(path):
    for part in (path, *path.parents):
        if part.is_symlink() or (hasattr(part, "is_junction") and part.is_junction()):
            raise SystemExit(f"Refusing to package a link: {part.name}")
        if part == ROOT:
            break


def source_files(folder, extensions, names=()):
    check_path(folder)
    if not folder.is_dir():
        raise SystemExit(f"Missing deployment folder: {folder}")
    tracked = tracked_files()
    for current, dirs, files in os.walk(folder, onerror=raise_walk_error):
        base = Path(current)
        dirs[:] = sorted(d for d in dirs if not d.startswith(".") and not PRIVATE.search(d))
        for d in dirs:
            check_path(base / d)
        for name in sorted(files):
            path = base / name
            if PRIVATE.search(name) or (name not in names and (name.startswith(".") or path.suffix.lower() not in extensions)):
                continue
            check_path(path)
            if tracked is not None and path.relative_to(ROOT).as_posix() not in tracked:
                continue
            if path.is_file():
                yield path


def raise_walk_error(error):
    raise error


def editor_files(folder):
    for base in (folder, folder / "studio"):
        if base != folder and not base.exists():
            continue
        for name in sorted(EDITOR):
            path = base / name
            check_path(path)
            if path.is_file():
                yield path
            elif name in ("index.html", "Phoenix.wasm", "Phoenix.js", "qtloader.js"):
                raise SystemExit(f"Missing editor file: {path}")
