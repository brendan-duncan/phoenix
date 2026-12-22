#!/usr/bin/env python3
"""Packs a built Phoenix into a Velopack release: the installer, the full
and delta update packages and the feed the app's updater reads.

  python tools/release/pack.py --version 0.2.0 [--build-dir build]
                               [--out releases] [--target windows-x64]

A build configured with PHOENIX_BUNDLE_STARTERS=OFF is packed as Phoenix
Studio, with an independent installer id, channel and default output folder.

It installs the Release build's Phoenix component (Phoenix and the Qt it
needs, see CMakeLists.txt) into <out>/stage-<target> and runs vpk pack
over it. vpk must be installed, at the Velopack version the build pins
(cmake/PhoenixVelopack.cmake):

  dotnet tool install -g vpk --version <version>

For delta packages, <out> should first hold the previous release, which
`vpk download github` fetches; the release workflow does that, then uploads
the standard release using Velopack and Studio's downloads and update
feed using the GitHub CLI.

On macOS the app is signed with --sign-app-identity and the .pkg installer
with --sign-install-identity ("Developer ID Application: ..." and
"Developer ID Installer: ..."), and both are notarized when
--notary-profile names credentials stored with `xcrun notarytool
store-credentials`. Without them the release is unsigned, which macOS
refuses to open from a download.

On Linux the release is an AppImage, which runs on its own wherever it is
saved. Both editions update through their own Velopack channels.

Windows, macOS (Apple silicon) and Linux (x64) are packed so far.
"""

import argparse
import json
import platform
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]

# Never change: the installed app is found by its id, and an app installed
# under one id is not updated by releases made under another.
PACK_ID = "Phoenix"
PACK_TITLE = "Phoenix"
PACK_AUTHORS = "Brendan Duncan"

# Per target: the Velopack channel (each has its own feed), the runtime it
# is built for, what in the staged install is packed, the program in it,
# its icon, and on Windows the Visual C++ runtime that Setup installs when
# it is missing.
TARGETS = {
    "windows-x64": {
        "channel": "win-x64", "runtime": "win-x64", "pack_dir": ".", "main_exe": "Phoenix.exe",
        "icon": "src/phoenix.ico", "framework": "vcredist143-x64",
    },
    "windows-arm64": {
        "channel": "win-arm64", "runtime": "win-arm64", "pack_dir": ".", "main_exe": "Phoenix.exe",
        "icon": "src/phoenix.ico", "framework": "vcredist143-arm64",
    },
    "macos-arm64": {
        "channel": "osx-arm64", "runtime": "osx-arm64", "pack_dir": "Phoenix.app", "main_exe": "Phoenix",
        "icon": "src/phoenix.icns",
    },
    "linux-x64": {
        "channel": "linux-x64", "runtime": "linux-x64", "pack_dir": ".", "main_exe": "Phoenix",
        "icon": "src/phoenix.png",
    },
    "linux-arm64": {
        "channel": "linux-arm64", "runtime": "linux-arm64", "pack_dir": ".", "main_exe": "Phoenix",
        "icon": "src/phoenix.png",
    },
}


def host_target():
    machine = platform.machine().lower()
    if sys.platform == "win32":
        return "windows-arm64" if machine in ("arm64", "aarch64") else "windows-x64"
    if sys.platform == "darwin" and machine == "arm64":
        return "macos-arm64"
    if sys.platform.startswith("linux"):
        return "linux-arm64" if machine in ("arm64", "aarch64") else "linux-x64"
    sys.exit(f"Packing is not done for {sys.platform} {machine} yet")


def run(cmd):
    print("+ " + " ".join(str(c) for c in cmd), flush=True)
    subprocess.run([str(c) for c in cmd], check=True)


def stage_studio_updates(out, channel, version):
    """Stage the current release only. A previous package may be present for deltas."""
    name = f"releases.{channel}.json"
    feed = json.loads((out / name).read_text(encoding="utf-8"))
    assets = [asset for asset in feed["Assets"] if asset["Version"] == version]
    if not any(asset["Type"] == "Full" for asset in assets):
        sys.exit(f"No full Phoenix Studio update for {version} in {name}")
    updates = out / "updates"
    updates.mkdir(exist_ok=True)
    for asset in assets:
        filename = asset["FileName"]
        expected = f"PhoenixStudio-{version}-{channel}-{asset['Type'].lower()}.nupkg"
        if asset["PackageId"] != "PhoenixStudio" or filename != expected:
            sys.exit(f"Unexpected package in {name}: {filename}")
        shutil.copy2(out / filename, updates / filename)
    feed["Assets"] = assets
    (updates / name).write_text(json.dumps(feed), encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--version", required=True, help="the release's version, e.g. 0.2.0")
    parser.add_argument("--build-dir", default="build", help="the configured and built build folder")
    parser.add_argument("--config", default="Release")
    parser.add_argument("--out", help="output folder (default: releases or releases/studio)")
    parser.add_argument("--target", choices=sorted(TARGETS), default=None)
    parser.add_argument("--sign-app-identity", help="macOS: the certificate that signs the app")
    parser.add_argument("--sign-install-identity", help="macOS: the certificate that signs the .pkg")
    parser.add_argument("--notary-profile", help="macOS: the notarytool credentials to notarize with")
    parser.add_argument("--keychain", help="macOS: the keychain holding the certificates and credentials")
    args = parser.parse_args()

    if not re.match(r"^\d+\.\d+\.\d+(-[0-9A-Za-z.-]+)?$", args.version):
        sys.exit(f"{args.version} is not a version such as 1.2.3 or 1.2.3-beta.1")

    target = args.target or host_target()
    settings = TARGETS[target]
    build_dir = Path(args.build_dir).resolve()

    # The build must be the version being released, since the updater
    # compares the version it was built as against the feed.
    version_file = build_dir / "phoenix_version.txt"
    built = version_file.read_text(encoding="utf-8").strip() if version_file.exists() else "no version"
    if built != args.version:
        sys.exit(f"{build_dir} is configured as {built}, not {args.version}; "
                 f"configure it with -DPHOENIX_VERSION={args.version}")

    # Take the installer identity from the build, so the two editions never
    # replace one another, even when packed on the same machine.
    cache = (build_dir / "CMakeCache.txt").read_text(encoding="utf-8")
    option = re.search(r"^PHOENIX_BUNDLE_STARTERS:BOOL=(.*)$", cache, re.MULTILINE)
    if not option or option[1].upper() not in ("ON", "OFF", "TRUE", "FALSE", "1", "0", "YES", "NO"):
        sys.exit("Configure the build with PHOENIX_BUNDLE_STARTERS=ON or OFF before packing.")
    studio = option[1].upper() in ("OFF", "FALSE", "0", "NO")
    pack_id = "PhoenixStudio" if studio else PACK_ID
    title = "Phoenix Studio" if studio else PACK_TITLE
    channel = settings["channel"] + ("-studio" if studio else "")
    out = Path(args.out or ("releases/studio" if studio else "releases")).resolve()
    stage = out / f"stage-{target}"

    if stage.exists():
        shutil.rmtree(stage)
    run(["cmake", "--install", build_dir, "--config", args.config,
         "--component", "Phoenix", "--prefix", stage])

    pack_dir = stage / settings["pack_dir"]
    if studio and target.startswith("macos-"):
        # Keep the executable name inside the bundle so the Python module
        # finds it, but install alongside Phoenix.app in Applications.
        pack_dir = pack_dir.rename(stage / "Phoenix Studio.app")

    cmd = ["vpk", "pack",
           "--packId", pack_id,
           "--packVersion", args.version,
           "--packDir", pack_dir,
           "--packTitle", title,
           "--packAuthors", PACK_AUTHORS,
           "--mainExe", settings["main_exe"],
           "--icon", ROOT / settings["icon"],
           "--channel", channel,
           "--runtime", settings["runtime"],
           "--outputDir", out]
    if "framework" in settings:
        cmd += ["--framework", settings["framework"]]
    if args.sign_app_identity:
        cmd += ["--signAppIdentity", args.sign_app_identity]
    if args.sign_install_identity:
        cmd += ["--signInstallIdentity", args.sign_install_identity]
    if args.notary_profile:
        cmd += ["--notaryProfile", args.notary_profile]
    if args.keychain:
        cmd += ["--keychain", args.keychain]
    run(cmd)

    shutil.rmtree(stage)
    if studio:
        stage_studio_updates(out, channel, args.version)
        # The public installer filenames already name the edition, so omit
        # the channel suffix. Update packages keep their original names.
        downloads = out / "downloads"
        downloads.mkdir(exist_ok=True)
        if target.startswith("linux-"):
            endings = [".AppImage"]
        else:
            endings = ["-Setup.pkg" if target.startswith("macos-") else "-Setup.exe", "-Portable.zip"]
        for ending in endings:
            source = out / f"{pack_id}-{channel}{ending}"
            public = downloads / f"{pack_id}-{settings['channel']}{ending}"
            shutil.copy2(source, public)
    print(f"Packed {title} {args.version} for {target} into {out}")


if __name__ == "__main__":
    main()
