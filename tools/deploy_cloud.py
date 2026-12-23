#!/usr/bin/env python3
"""Sets up Phoenix Cloud on its server and deploys updates to it.

  python tools/deploy_cloud.py setup                 once: Node, the service, the site, HTTPS
  python tools/deploy_cloud.py deploy                the cloud's code (tested first)
  python tools/deploy_cloud.py deploy --editor       ...and the web editor (build-wasm32/webeditor)
  python tools/deploy_cloud.py deploy --phoenix release|FILE.AppImage
                                                     ...and Phoenix for Linux, for conversions
  python tools/deploy_cloud.py status | logs [-n N] [-f] | restart | rollback
  python tools/deploy_cloud.py backup [--out DIR]    download a copy of the database
  python tools/deploy_cloud.py cli COMMAND ...       node server.mjs COMMAND on the server
                                                     (fonts, check, status, invite, set-password, ...)

The server, its SSH user and key, and the cloud's names come from
tools/deploy_cloud.ini (kept out of the repository; the first run writes one
to fill in). Each deploy goes up as one archive over scp and is put in place
by phoenix-cloud-admin on the server (tools/cloud/), which keeps the release
before and goes back to it if the new one does not start.
"""

import argparse
import configparser
import getpass
import io
import re
import shlex
import subprocess
import sys
import tarfile
import tempfile
import time
from pathlib import Path

import deploy_files

ROOT = Path(__file__).resolve().parents[1]
CLOUD = ROOT / "cloud"
SERVER_FILES = ROOT / "tools" / "cloud"
EDITOR = ROOT / "build-wasm32" / "webeditor"
CONFIG = Path(__file__).resolve().with_name("deploy_cloud.ini")

# What goes up of the repository: the service, and Phoenix's starter
# templates and tutorials, which New document makes documents from.
APP = [("cloud/server.mjs", CLOUD / "server.mjs"), ("cloud/README.md", CLOUD / "README.md"),
       ("cloud/lib", CLOUD / "lib"), ("cloud/dashboard", CLOUD / "dashboard"),
       ("resources/templates", ROOT / "resources" / "templates"),
       ("resources/tutorials", ROOT / "resources" / "tutorials")]


def load_config():
    if not CONFIG.exists():
        CONFIG.write_bytes(CONFIG.with_suffix(".ini.example").read_bytes())
        sys.exit(f"Wrote {CONFIG}: fill in the server's host and key, the names and an email, then run this again.")
    parser = configparser.ConfigParser(interpolation=None)
    parser.read(CONFIG, encoding="utf-8")
    get = lambda section, name: parser.get(section, name, fallback="").strip()
    config = {
        "host": get("server", "host"), "user": get("server", "user"), "key": get("server", "key"),
        "cloud_host": get("cloud", "host"), "play_host": get("cloud", "play_host"), "email": get("cloud", "email"),
    }
    missing = [name for name in ("host", "user", "key", "cloud_host", "play_host") if not config[name]]
    if missing:
        sys.exit(f"{CONFIG} is missing: {', '.join(missing)}")
    hosts = [config["cloud_host"].lower(), config["play_host"].lower()]
    if hosts[0] == hosts[1] or any(not re.fullmatch(r"[a-z0-9][a-z0-9.-]*", h) for h in hosts):
        sys.exit("Set two distinct DNS names for the dashboard and play service.")
    if not Path(config["key"]).expanduser().is_file():
        sys.exit(f"No key file at {config['key']}")
    config["key"] = str(Path(config["key"]).expanduser())
    return config


def ssh_options(config):
    return ["-i", config["key"], "-o", "IdentitiesOnly=yes", "-o", "ConnectTimeout=20", "-o", "ServerAliveInterval=30"]


def target(config):
    return f"{config['user']}@{config['host']}"


def ssh(config, command, check=True, tty=False, stdin=None):
    cmd = ["ssh", *ssh_options(config), *(["-t"] if tty else []), target(config), command]
    result = subprocess.run(cmd, input=stdin)
    if check and result.returncode != 0:
        sys.exit(f"Remote command failed ({result.returncode}).")
    return result.returncode


def scp_up(config, local, remote):
    result = subprocess.run(["scp", *ssh_options(config), "-q", str(local), f"{target(config)}:{remote}"])
    if result.returncode != 0:
        sys.exit(f"Could not copy {local} to the server")


def scp_down(config, remote, local):
    result = subprocess.run(["scp", *ssh_options(config), "-q", f"{target(config)}:{remote}", str(local)])
    if result.returncode != 0:
        sys.exit(f"Could not copy {remote} from the server")


def git(*args):
    result = subprocess.run(["git", "-C", str(ROOT), *args], capture_output=True, text=True, encoding="utf-8", errors="replace")
    return result.stdout.strip() if result.returncode == 0 else ""


def version():
    """What is being deployed: the commit, marked when cloud/ has changes not committed."""
    commit = git("describe", "--always", "--dirty=-modified", "--exclude", "*") or "unknown"
    return f"{time.strftime('%Y-%m-%d %H:%M', time.gmtime())} UTC {commit}"


def archive(entries, extra):
    """`entries` (archive path, local file or folder) and `extra` (name -> bytes) as a .tgz."""
    def normalize(info):
        info.uid = info.gid = 0
        info.uname = info.gname = ""
        info.mode = 0o755 if info.isdir() else 0o644
        return info

    data = io.BytesIO()
    with tarfile.open(fileobj=data, mode="w:gz") as tar:
        for name, path in entries:
            if not path.exists():
                sys.exit(f"Missing {path}")
            deploy_files.check_path(path)
            if name == ".":
                files = deploy_files.editor_files(path)
            elif name.startswith("resources/"):
                files = deploy_files.source_files(path, deploy_files.STARTERS, {"lesson.json", "template.json"})
            elif name in ("cloud/README.md", "cloud/server.mjs"):
                files = [path]
            else:
                files = deploy_files.source_files(path, deploy_files.APPLICATION)
            for f in files:
                relative = f.relative_to(path).as_posix()
                arcname = name if f == path else (relative if name == "." else f"{name}/{relative}")
                tar.add(f, arcname=arcname, filter=normalize, recursive=False)
        for name, content in extra.items():
            info = normalize(tarfile.TarInfo(name))
            info.size = len(content)
            info.mtime = int(time.time())
            tar.addfile(info, io.BytesIO(content))
    return data.getvalue()


def unix_text(path):
    """A script or config for the Linux server, with Unix line endings whatever git checked out."""
    return path.read_bytes().replace(b"\r\n", b"\n")


def upload_bytes(config, content, remote_name):
    with tempfile.TemporaryDirectory() as tmp:
        local = Path(tmp) / remote_name
        local.write_bytes(content)
        scp_up(config, local, f"/tmp/{remote_name}")
    return f"/tmp/{remote_name}"


def admin(config, *args, check=True):
    return ssh(config, "sudo phoenix-cloud-admin " + " ".join(args), check=check)


def server_scripts(config):
    """tools/cloud/ to /tmp/phoenix-cloud-setup on the server; that folder."""
    files = {}
    for name in deploy_files.SETUP:
        path = SERVER_FILES / name
        deploy_files.check_path(path)
        files[name] = unix_text(path)
    remote = upload_bytes(config, archive([], files), "phoenix-cloud-setup.tgz")
    folder = "/tmp/phoenix-cloud-setup"
    ssh(config, f"rm -rf {folder} && mkdir -p {folder} && tar -xzf {remote} -C {folder} && rm -f {remote} && chmod +x {folder}/*.sh {folder}/phoenix-cloud-admin")
    return folder


# ── Commands ──────────────────────────────────────────────────────────────

def cmd_setup(config, args):
    if not config["email"] and not args.no_tls:
        sys.exit(f"{CONFIG} needs an email under [cloud] for Let's Encrypt (or run setup --no-tls).")
    folder = server_scripts(config)
    options = " ".join(o for o, on in (("--no-tls", args.no_tls), ("--swap", args.swap)) if on)
    print(f"Setting up {config['cloud_host']} and {config['play_host']} on {config['host']}...")
    params = shlex.join([config["cloud_host"], config["play_host"], config["email"]])
    ssh(config, f"sudo bash {folder}/setup_server.sh {params} {options}", tty=True)
    ssh(config, f"rm -rf {folder}")


def run_tests():
    print("Testing the cloud...")
    result = subprocess.run(["node", "--disable-warning=ExperimentalWarning", "--test", "tests/*.test.mjs"],
                            cwd=CLOUD, capture_output=True, text=True, encoding="utf-8", errors="replace")
    summary = [line for line in result.stdout.splitlines() if line.startswith(("# pass", "# fail"))]
    print("  " + ", ".join(s[2:] for s in summary))
    if result.returncode != 0:
        failures = [line for line in result.stdout.splitlines() if line.lstrip().startswith("not ok")]
        sys.exit("Tests failed; nothing was deployed:\n" + "\n".join(failures[:20]))


def latest_appimage(folder):
    """The latest release's Linux AppImage, downloaded with the GitHub CLI."""
    print("Downloading the latest release's AppImage...")
    result = subprocess.run(["gh", "release", "download", "--repo", "brendan-duncan/phoenix_release", "--pattern", "Phoenix-linux-x64.AppImage",
                             "--dir", str(folder), "--clobber"], cwd=ROOT)
    path = Path(folder) / "Phoenix-linux-x64.AppImage"
    if result.returncode != 0 or not path.exists():
        sys.exit("Could not download it; download Phoenix-linux-x64.AppImage yourself and pass its path to --phoenix.")
    return path


def cmd_deploy(config, args):
    if not args.skip_tests:
        run_tests()
    stamp = version()
    if "-modified" in stamp and git("status", "--porcelain", "--", "cloud", "resources/templates", "resources/tutorials"):
        print("Note: tracked files include local edits. Add new files to Git before deploying.")
    # The scripts on the server first, so the rest is installed by this version of them.
    folder = server_scripts(config)
    ssh(config, f"sudo install -m 755 {folder}/phoenix-cloud-admin /opt/phoenix-cloud/bin/phoenix-cloud-admin && "
                f"sudo install -m 644 {folder}/phoenix-cloud.service /etc/systemd/system/phoenix-cloud.service && "
                f"sudo systemctl daemon-reload && rm -rf {folder}")

    # The service first: the editor and Phoenix go in beside a running one.
    content = archive(APP, {"VERSION": stamp.encode()})
    print(f"Uploading the cloud ({len(content) / 1024:.0f} KB, {stamp})...")
    remote = upload_bytes(config, content, "phoenix-cloud-app.tgz")
    admin(config, "install-app", remote)

    if args.editor:
        if not (EDITOR / "index.html").exists():
            sys.exit(f"No web editor build in {EDITOR}; build it with python tools/web/build_web.py")
        content = archive([(".", EDITOR)], {"VERSION": stamp.encode()})
        print(f"Uploading the web editor ({len(content) / 1048576:.0f} MB)...")
        remote = upload_bytes(config, content, "phoenix-cloud-editor.tgz")
        admin(config, "install-editor", remote)

    if args.phoenix:
        with tempfile.TemporaryDirectory() as tmp:
            image = latest_appimage(tmp) if args.phoenix == "release" else Path(args.phoenix)
            if not image.is_file():
                sys.exit(f"No file {image}")
            print(f"Uploading Phoenix ({image.stat().st_size / 1048576:.0f} MB)...")
            scp_up(config, image, "/tmp/Phoenix.AppImage")
        admin(config, "install-phoenix", "/tmp/Phoenix.AppImage")
    print(f"Deployed: https://{config['cloud_host']}/")


def cmd_backup(config, args):
    out = Path(args.out or ROOT / "cloud-backups")
    out.mkdir(parents=True, exist_ok=True)
    result = subprocess.run(["ssh", *ssh_options(config), target(config), "sudo phoenix-cloud-admin backup"], capture_output=True, text=True, encoding="utf-8", errors="replace")
    remote = result.stdout.strip().splitlines()[-1] if result.stdout.strip() else ""
    if result.returncode != 0 or not re.fullmatch(r"/tmp/cloud-[A-Za-z0-9-]+\.db\.gz", remote):
        sys.exit(f"The backup failed: {result.stderr.strip() or result.stdout.strip()}")
    local = out / f"cloud-{time.strftime('%Y%m%d-%H%M%S')}-{Path(remote).name[6:]}"
    try:
        with tempfile.TemporaryDirectory(dir=out) as tmp:
            pending = Path(tmp) / "backup.gz"
            scp_down(config, remote, pending)
            pending.chmod(0o600)
            pending.replace(local)
    finally:
        ssh(config, f"rm -f {remote}")
    print(f"{local} ({local.stat().st_size / 1024:.0f} KB). Back up document storage separately.")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0], formatter_class=argparse.RawDescriptionHelpFormatter, epilog=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    setup = commands.add_parser("setup", help="first-time setup of the server")
    setup.add_argument("--no-tls", action="store_true", help="no Let's Encrypt certificate (names not pointing here yet)")
    setup.add_argument("--swap", action="store_true", help="add 2 GB of swap when the server has none")
    deploy = commands.add_parser("deploy", help="send the cloud (and optionally the editor and Phoenix) up")
    deploy.add_argument("--editor", action="store_true", help="also the web editor from build-wasm32/webeditor")
    deploy.add_argument("--phoenix", metavar="release|FILE", help="also Phoenix for Linux: the latest release's AppImage, or one you have")
    deploy.add_argument("--skip-tests", action="store_true", help="deploy without running the cloud's tests first")
    commands.add_parser("status", help="what runs, and the totals")
    logs = commands.add_parser("logs", help="the service's log")
    logs.add_argument("-n", type=int, default=100, help="how many lines (default 100)")
    logs.add_argument("-f", "--follow", action="store_true", help="keep showing new lines")
    commands.add_parser("restart", help="restart the service (after changing /etc/phoenix-cloud.env)")
    commands.add_parser("rollback", help="go back to the release before")
    backup = commands.add_parser("backup", help="download a copy of the database")
    backup.add_argument("--out", help="folder to put it in (default: cloud-backups/ here, which git ignores)")
    cli = commands.add_parser("cli", help="run node server.mjs COMMAND on the server")
    cli.add_argument("args", nargs=argparse.REMAINDER)
    args = parser.parse_args()

    config = load_config()
    if args.command == "setup":
        cmd_setup(config, args)
    elif args.command == "deploy":
        cmd_deploy(config, args)
    elif args.command == "status":
        admin(config, "status")
    elif args.command == "logs":
        ssh(config, "sudo phoenix-cloud-admin follow" if args.follow else f"sudo phoenix-cloud-admin logs {args.n}", tty=args.follow)
    elif args.command in ("restart", "rollback"):
        admin(config, args.command)
    elif args.command == "backup":
        cmd_backup(config, args)
    elif args.command == "cli":
        if not args.args:
            sys.exit("Which command? For example: cli fonts, cli check, cli invite --email someone@example.com")
        stdin = None
        if args.args[0] == "set-password":
            if "--password" in args.args:
                sys.exit("Omit --password. The tool prompts privately for the new password.")
            if "--password-stdin" not in args.args:
                if not sys.stdin.isatty():
                    sys.exit("Use --password-stdin when piping a password from a private source.")
                password = getpass.getpass("New password: ")
                if password != getpass.getpass("Confirm new password: "):
                    sys.exit("Passwords did not match.")
                stdin = password.encode("utf-8")
                args.args.append("--password-stdin")
        quoted = shlex.join(args.args)
        sys.exit(ssh(config, f"sudo phoenix-cloud-admin cli {quoted}", check=False, stdin=stdin))


if __name__ == "__main__":
    main()
