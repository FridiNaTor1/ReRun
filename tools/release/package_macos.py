#!/usr/bin/env python3
"""Bundle the arm64 launcher, game, the command-line installer and their shared libraries on macOS."""
import json
from pathlib import Path
import plistlib
import re
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
BUILD = ROOT / "build/macos-release"
PROGRAMS = ("rerun-launcher", "rerun", "rerun_install")


def run(*args):
    subprocess.run(args, check=True)


def output(*args):
    return subprocess.check_output(args, text=True).strip()


def dependencies(file):
    names = output("otool", "-arch", "arm64", "-L", file).splitlines()[1:]
    return [line.strip().split(" (compatibility version", 1)[0] for line in names]


def bundle(contents, molten, loader):
    frameworks = contents / "Frameworks"
    binaries = contents / "MacOS"
    frameworks.mkdir()
    binaries.mkdir()
    search = [ROOT / "build/macos-deps/lib", loader / "lib", molten / "lib"]
    pending = [(BUILD / "bin" / name, binaries / name) for name in PROGRAMS]
    pending.append((molten / "lib/libMoltenVK.dylib", frameworks / "libMoltenVK.dylib"))
    while pending:
        src, dest = pending.pop()
        if dest.exists():
            continue
        shutil.copyfile(src, dest)
        dest.chmod(0o755)
        run("lipo", dest, "-verify_arch", "arm64")
        run("strip", "-S", dest)
        edits = []
        dylib = dest.parent == frameworks
        names = dependencies(dest)
        if dylib:
            names.pop(0)  # LC_ID_DYLIB
            edits += ["-id", "@rpath/" + dest.name]
        for name in names:
            if name.startswith(("/System/Library/", "/usr/lib/")):
                continue
            leaf = Path(name).name
            source = next((lib / leaf for lib in search if (lib / leaf).is_file()), None)
            if not source:
                raise SystemExit(f"Unknown dependency {name} in {dest}")
            pending.append((source, frameworks / leaf))
            new = ("@loader_path/" if dylib else "@executable_path/../Frameworks/") + leaf
            if new != name:
                edits += ["-change", name, new]
        lines = output("otool", "-l", dest).splitlines()
        for i, line in enumerate(lines):
            if line.strip() == "cmd LC_RPATH":
                edits += ["-delete_rpath", lines[i + 2].strip().removeprefix("path ").split(" (offset ")[0]]
        if edits:
            run("install_name_tool", *edits, dest)
        for name in dependencies(dest)[int(dylib):]:
            if not name.startswith(("/System/Library/", "/usr/lib/", "@loader_path/", "@executable_path/../Frameworks/")):
                raise SystemExit(f"Non-relocatable dependency {name} in {dest}")
    for library in ("libSDL2", "libvulkan", "libMoltenVK"):
        if not any(frameworks.glob(library + "*.dylib")):
            raise SystemExit(f"Missing {library}")
    for file in [*frameworks.iterdir(), *[binaries / name for name in PROGRAMS[1:]]]:
        run("codesign", "--force", "--sign", "-", file)


def resources(contents, molten, loader, temporary):
    folder = contents / "Resources"
    drivers = folder / "vulkan/icd.d"
    drivers.mkdir(parents=True)
    config = Path("etc/vulkan/icd.d/MoltenVK_icd.json")
    manifest = molten / config
    if not manifest.is_file():
        manifest = Path(output("brew", "--prefix")) / config
    icd = json.loads(manifest.read_text())
    icd["ICD"]["library_path"] = "../../../Frameworks/libMoltenVK.dylib"
    (drivers / config.name).write_text(json.dumps(icd, indent=2) + "\n")
    for name in ("README.md", "CHANGELOG.md", "LICENSE", "THIRD_PARTY_NOTICES.md"):
        shutil.copyfile(ROOT / name, folder / Path(name).name)
    licenses = folder / "licenses"
    shutil.copytree(ROOT / "licenses", licenses)
    (folder / "rerun-package.txt").write_text("kind macos-arm64\n")
    shutil.copyfile(ROOT / "build/macos-src/SDL-release-2.32.10/LICENSE.txt", licenses / "SDL2.txt")
    for prefix in (molten, loader):
        for file in prefix.iterdir():
            if file.is_file() and file.name.upper().startswith(("LICENSE", "NOTICE", "COPYING")):
                shutil.copyfile(file, licenses / (prefix.name + "-" + file.name))
    icons = temporary / "rerun.iconset"
    icons.mkdir()
    for size in (16, 32, 128, 256, 512):
        for scale, suffix in ((1, ""), (2, "@2x")):
            name = icons / f"icon_{size}x{size}{suffix}.png"
            run("rsvg-convert", "-w", str(size * scale), "-o", name, ROOT / "engine/platform/rerun.svg")
    run("iconutil", "-c", "icns", icons, "-o", folder / "rerun.icns")
    version = re.search(r"project\(ReRun VERSION (\d+\.\d+\.\d+)", (ROOT / "CMakeLists.txt").read_text())[1]
    info = dict(CFBundleExecutable=PROGRAMS[0], CFBundleName="ReRun", CFBundleDisplayName="ReRun",
                CFBundleIdentifier="org.rerun.game", CFBundlePackageType="APPL", CFBundleIconFile="rerun.icns",
                CFBundleVersion=version, CFBundleShortVersionString=version, LSMinimumSystemVersion="15.0",
                NSHighResolutionCapable=True, LSApplicationCategoryType="public.app-category.games")
    (contents / "Info.plist").write_bytes(plistlib.dumps(info))


def main():
    molten, loader = (Path(output("brew", "--prefix", formula)) for formula in ("molten-vk", "vulkan-loader"))
    with tempfile.TemporaryDirectory(dir=BUILD) as tmp:
        app = Path(tmp) / "ReRun.app"
        contents = app / "Contents"
        contents.mkdir(parents=True)
        bundle(contents, molten, loader)
        resources(contents, molten, loader, Path(tmp))
        run("codesign", "--force", "--sign", "-", app)
        run("codesign", "--verify", "--deep", "--strict", app)
        archive = Path(tmp) / "ReRun-macOS-arm64.zip"
        run("ditto", "-c", "-k", "--norsrc", "--keepParent", app, archive)
        archive.replace(BUILD / archive.name)


if __name__ == "__main__":
    main()
