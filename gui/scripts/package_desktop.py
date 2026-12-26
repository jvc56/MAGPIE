#!/usr/bin/env python3
"""Assemble the desktop app's release packages (MAGPIE_GUI_PLAN.md Phase 5,
D31, D45, D46, D54, D56) from executables `dx build --release` made.

    package_desktop.py stage-data DIR
        The data the app ships with, read-only beside it: the board layout,
        the English letter distribution and win% table, and CSW24 and NWL23,
        so a fresh install plays offline, and the share links' frozen files
        (D21), all of the MAGPIE-DATA release data-release.txt names, whose
        manifest is built into the app (gui/data-manifest.json). Files come
        from data/ when they have the release's checksums and are downloaded
        otherwise; the share links' must be in data/xs.

    package_desktop.py deb --version V --arch x86_64|aarch64 --binary EXE
                           --data DIR --out DIR
        A .deb (on Ubuntu 22.04, glibc 2.35): the executable and its assets/
        (the CSS dx puts beside it) in /usr/lib/magpiedx, linked from
        /usr/bin/magpiedx, the data in /usr/share/magpiedx/data, a
        desktop entry and an icon.
        Depends: comes from dpkg-shlibdeps, with WebKitGTK 4.1 raised to 2.40
        or later.

    package_desktop.py macos --version V --x86_64 EXE --aarch64 EXE
                             --data DIR --out DIR
        MAGPIE.app, universal (lipo), ad-hoc signed (D31), in a .dmg.

Each package gets a .sha256 beside it, `<hash>  <name>`, as the CLI's do.
Windows is windows/magpiedx.iss, built with Inno Setup.
"""
import argparse
import hashlib
import os
import plistlib
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import package_web_data  # noqa: E402  (its manifest reading and file checks)

ROOT = Path(__file__).resolve().parents[2]
ICONS = ROOT / "gui" / "icons"
BUNDLED_LEXICA = ["CSW24", "NWL23"]
# The oldest WebKitGTK the app supports (Phase 5 minimum versions).
WEBKIT_MINIMUM = (2, 40)
DESCRIPTION = "Crossword game analysis: move generation, simulation, inference and endgames"


def write_checksum(package):
    digest = package_web_data.sha256_of(package)
    checksum = package.with_name(package.name + ".sha256")
    checksum.write_text(f"{digest}  {package.name}\n")
    print(f"{checksum.read_text().strip()}")


def stage_data(destination):
    import json
    manifest = json.loads(package_web_data.release_manifest_text("pinned"))
    built_in = json.loads(package_web_data.MANIFEST.read_text())
    if built_in["tag"] != manifest["tag"]:
        raise SystemExit(f"gui/data-manifest.json is {built_in['tag']}'s manifest, but "
                         f"data-release.txt names {manifest['tag']}: copy that release's "
                         "manifest.json to gui/data-manifest.json")
    entries = {entry["path"]: entry for entry in manifest["common"]}
    for name in BUNDLED_LEXICA:
        lexicon = next(entry for entry in manifest["lexica"] if entry["name"] == name)
        for entry in manifest["distributions"][lexicon["distribution"]] + lexicon["files"]:
            entries[entry["path"]] = entry
    for entry in sorted(entries.values(), key=lambda entry: entry["path"]):
        package_web_data.place(entry, ROOT / "data", destination, manifest["baseUrl"])
    for path in package_web_data.SHARE_LINK_FILES:
        source = ROOT / "data" / path
        if not source.is_file():
            raise SystemExit(f"Missing {source}: run ./download_data.sh")
        (destination / path).parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, destination / path)
    files = list(destination.rglob("*"))
    total = sum(path.stat().st_size for path in files if path.is_file())
    print(f"{sum(path.is_file() for path in files)} files, {total / 1048576:.1f} MiB, "
          f"in {destination}")


def shlib_depends(binary):
    """Depends: as dpkg-shlibdeps works it out for `binary`."""
    with tempfile.TemporaryDirectory() as work:
        (Path(work) / "debian").mkdir()
        (Path(work) / "debian" / "control").write_text(
            "Source: magpiedx\n\nPackage: magpiedx\nArchitecture: any\n")
        output = subprocess.run(
            ["dpkg-shlibdeps", "-O", f"-e{binary}"], cwd=work, check=True,
            capture_output=True, text=True).stdout
    match = re.search(r"^shlibs:Depends=(.*)$", output, re.MULTILINE)
    if not match:
        raise SystemExit(f"dpkg-shlibdeps gave no Depends: {output}")
    return match.group(1).strip()


def require_webkit(depends):
    """`depends` with libwebkit2gtk-4.1-0 asked for at WEBKIT_MINIMUM or
    later: dpkg-shlibdeps gives only what the symbols the app links need."""
    pattern = r"libwebkit2gtk-4\.1-0 \(>= ([0-9]+)\.([0-9]+)[^)]*\)"
    match = re.search(pattern, depends)
    if not match:
        raise SystemExit(f"Depends: has no versioned libwebkit2gtk-4.1-0: {depends}")
    if (int(match.group(1)), int(match.group(2))) >= WEBKIT_MINIMUM:
        return depends
    minimum = f"libwebkit2gtk-4.1-0 (>= {WEBKIT_MINIMUM[0]}.{WEBKIT_MINIMUM[1]}.0)"
    return depends[:match.start()] + minimum + depends[match.end():]


def assets_of(binary):
    """The assets/ folder `dx build` put beside `binary`."""
    assets = binary.parent / "assets"
    if not assets.is_dir():
        raise SystemExit(f"No assets/ beside {binary}: package what dx build made")
    return assets


def build_deb(version, arch, binary, data, out):
    deb_arch = {"x86_64": "amd64", "aarch64": "arm64"}[arch]
    depends = require_webkit(shlib_depends(binary))
    with tempfile.TemporaryDirectory() as work:
        root = Path(work) / "root"
        (root / "DEBIAN").mkdir(parents=True)
        # Dioxus serves assets/ from beside the resolved executable, so both
        # live in one folder and /usr/bin holds only a link to it.
        program = root / "usr/lib/magpiedx"
        program.mkdir(parents=True)
        shutil.copy2(binary, program / "magpiedx")
        shutil.copytree(assets_of(binary), program / "assets")
        (root / "usr/bin").mkdir(parents=True)
        os.symlink("../lib/magpiedx/magpiedx", root / "usr/bin/magpiedx")
        shutil.copytree(data, root / "usr/share/magpiedx/data")
        applications = root / "usr/share/applications"
        applications.mkdir(parents=True)
        (applications / "magpiedx.desktop").write_text(
            "[Desktop Entry]\n"
            "Type=Application\n"
            "Name=MAGPIE\n"
            f"Comment={DESCRIPTION}\n"
            "Exec=magpiedx\n"
            "Icon=magpiedx\n"
            "Terminal=false\n"
            "Categories=Game;BoardGame;\n"
            "StartupWMClass=magpiedx\n")
        for size in (16, 24, 32, 512):
            icons = root / f"usr/share/icons/hicolor/{size}x{size}/apps"
            icons.mkdir(parents=True)
            source = ROOT / "gui/assets/icon.png" if size == 512 else ICONS / f"linux-{size}.png"
            shutil.copy2(source, icons / "magpiedx.png")
        scalable = root / "usr/share/icons/hicolor/scalable/apps"
        scalable.mkdir(parents=True)
        shutil.copy2(ICONS / "magpiedx.svg", scalable / "magpiedx.svg")
        doc = root / "usr/share/doc/magpiedx"
        doc.mkdir(parents=True)
        shutil.copy2(ROOT / "LICENSE.md", doc / "copyright")
        for path in root.rglob("*"):
            if not path.is_symlink():
                os.chmod(path, 0o755 if path.is_dir() else 0o644)
        os.chmod(program / "magpiedx", 0o755)
        installed_kb = sum(path.stat().st_size for path in root.rglob("*")
                           if path.is_file() and not path.is_symlink()) // 1024
        (root / "DEBIAN/control").write_text(
            "Package: magpiedx\n"
            f"Version: {version}\n"
            f"Architecture: {deb_arch}\n"
            "Maintainer: MAGPIE <https://github.com/jvc56/MAGPIE/issues>\n"
            f"Installed-Size: {installed_kb}\n"
            f"Depends: {depends}\n"
            "Section: games\n"
            "Priority: optional\n"
            "Homepage: https://github.com/jvc56/MAGPIE\n"
            f"Description: {DESCRIPTION}\n"
            " MAGPIE's desktop app, apart from the magpie command line.\n")
        out.mkdir(parents=True, exist_ok=True)
        package = out / f"magpiedx-{version}-linux-{arch}.deb"
        subprocess.run(["dpkg-deb", "--root-owner-group", "-Zxz", "--build", str(root), str(package)],
                       check=True)
    print(f"Depends: {depends}")
    write_checksum(package)


# GCG files open with the app (Open With, a double-click, a file dropped on
# the Dock icon): the type, which macOS doesn't know otherwise, declared as
# one the app edits. gui/Dioxus.toml's [macos.plist] has the same for the
# app dx bundles.
GCG_TYPE = "io.github.jvc56.magpie.gcg"
GCG_DOCUMENT_TYPE = {
    "CFBundleDocumentTypes": [{
        "CFBundleTypeName": "GCG game",
        "CFBundleTypeRole": "Editor",
        "LSHandlerRank": "Default",
        "LSItemContentTypes": [GCG_TYPE],
        "CFBundleTypeExtensions": ["gcg", "GCG"],
    }],
    "UTImportedTypeDeclarations": [{
        "UTTypeIdentifier": GCG_TYPE,
        "UTTypeDescription": "GCG game",
        "UTTypeConformsTo": ["public.plain-text"],
        "UTTypeTagSpecification": {"public.filename-extension": ["gcg"]},
    }],
}


def build_macos(version, x86_64, aarch64, data, out):
    with tempfile.TemporaryDirectory() as work:
        app = Path(work) / "MAGPIE.app"
        macos = app / "Contents/MacOS"
        resources = app / "Contents/Resources"
        macos.mkdir(parents=True)
        resources.mkdir(parents=True)
        subprocess.run(["lipo", "-create", "-output", str(macos / "magpiedx"),
                        str(x86_64), str(aarch64)], check=True)
        shutil.copytree(data, resources / "data")
        # Dioxus serves a macOS bundle's assets from Contents/Resources.
        for binary in (x86_64, aarch64):
            shutil.copytree(assets_of(binary), resources / "assets", dirs_exist_ok=True)
        # Icon Composer supplies both the layered asset catalog and an
        # .icns for older systems. Compile before signing the bundle.
        icon_info = Path(work) / "icon.plist"
        subprocess.run([
            "xcrun", "actool", "--compile", str(resources), "--platform", "macosx",
            "--target-device", "mac", "--minimum-deployment-target", "11.0",
            "--app-icon", "MAGPIE", "--output-partial-info-plist", str(icon_info),
            str(ICONS / "MAGPIE.icon"),
        ], check=True)
        with open(app / "Contents/Info.plist", "wb") as plist:
            plistlib.dump({
                "CFBundleName": "MAGPIE",
                "CFBundleDisplayName": "MAGPIE",
                "CFBundleIdentifier": "io.github.jvc56.magpie",
                "CFBundleExecutable": "magpiedx",
                **plistlib.loads(icon_info.read_bytes()),
                "CFBundlePackageType": "APPL",
                "CFBundleShortVersionString": version,
                "CFBundleVersion": version,
                "LSMinimumSystemVersion": "11.0",
                "NSHighResolutionCapable": True,
                "LSApplicationCategoryType": "public.app-category.board-games",
                # The languages the app speaks (src/i18n.rs), as
                # gui/Dioxus.toml's [macos.plist] says.
                "CFBundleDevelopmentRegion": "en",
                "CFBundleLocalizations": ["en", "fr", "de", "nl", "ca", "pl"],
                **GCG_DOCUMENT_TYPE,
            }, plist)
        # Ad-hoc: Apple Silicon runs no unsigned arm64 code, and an invalid
        # signature reads as "damaged" with no Open Anyway (D31).
        subprocess.run(["codesign", "--force", "--deep", "-s", "-", str(app)], check=True)
        subprocess.run(["codesign", "--verify", "--deep", "--strict", str(app)], check=True)
        out.mkdir(parents=True, exist_ok=True)
        package = out / f"magpiedx-{version}-macos-universal.dmg"
        if package.exists():
            package.unlink()
        staging = Path(work) / "dmg"
        staging.mkdir()
        shutil.move(str(app), staging / "MAGPIE.app")
        os.symlink("/Applications", staging / "Applications")
        subprocess.run(["hdiutil", "create", "-volname", "MAGPIE", "-srcfolder", str(staging),
                        "-ov", "-format", "UDZO", str(package)], check=True)
    write_checksum(package)


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest="command", required=True)
    stage = commands.add_parser("stage-data")
    stage.add_argument("destination", type=Path)
    deb = commands.add_parser("deb")
    deb.add_argument("--version", required=True)
    deb.add_argument("--arch", choices=["x86_64", "aarch64"], required=True)
    deb.add_argument("--binary", type=Path, required=True)
    deb.add_argument("--data", type=Path, required=True)
    deb.add_argument("--out", type=Path, required=True)
    macos = commands.add_parser("macos")
    macos.add_argument("--version", required=True)
    macos.add_argument("--x86_64", type=Path, required=True)
    macos.add_argument("--aarch64", type=Path, required=True)
    macos.add_argument("--data", type=Path, required=True)
    macos.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    if args.command == "stage-data":
        stage_data(args.destination.resolve())
    elif args.command == "deb":
        build_deb(args.version, args.arch, args.binary.resolve(), args.data.resolve(),
                  args.out.resolve())
    else:
        build_macos(args.version, args.x86_64.resolve(), args.aarch64.resolve(),
                    args.data.resolve(), args.out.resolve())


if __name__ == "__main__":
    main()
