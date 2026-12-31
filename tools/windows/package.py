#!/usr/bin/env python3
"""Package the portable x64 build with its runtime libraries and licences."""
import os
from pathlib import Path
import subprocess
import tempfile
from zipfile import ZIP_DEFLATED, ZipFile

root = Path(__file__).resolve().parents[2]
build = root / "build/windows-cross"
sources = root / "build/windows-src"
toolchain = Path(os.environ["RERUN_MINGW_ROOT"])
output = build / "ReRun-Windows-x64-Portable.zip"
temporary = output.with_suffix(".building")
top = "ReRun/"
with ZipFile(temporary, "w", ZIP_DEFLATED) as package, tempfile.TemporaryDirectory(dir=build) as tmp:
    for name in ("start/ReRun.exe", "rerun-launcher.exe", "rerun.exe", "rerun_install.exe",
                 "SDL2.dll", "libc++.dll", "libunwind.dll"):
        stripped = Path(tmp) / Path(name).name
        subprocess.run([toolchain / "bin/llvm-strip", "--strip-unneeded", "-o", stripped,
                        build / "bin" / name], check=True)
        package.write(stripped, top + ("ReRun.exe" if name == "start/ReRun.exe" else "bin/" + name))
    for name in ("README.md", "CHANGELOG.md", "LICENSE", "THIRD_PARTY_NOTICES.md"):
        package.write(root / name, top + name)
    for file in sorted((root / "licenses").rglob("*")):
        if file.is_file():
            package.write(file, top + file.relative_to(root).as_posix())
    package.writestr(top + "bin/rerun-package.txt", "kind windows-portable\r\n")
    package.write(sources / "SDL-release-2.32.10/LICENSE.txt", top + "licenses/SDL2.txt")
    package.write(sources / "zlib-1.3.1/LICENSE", top + "licenses/zlib.txt")
    package.write(toolchain / "LICENSE.TXT", top + "licenses/LLVM-MinGW.txt")
    package.writestr(top + "bin/rerun-portable.txt",
                     "Unpack the whole ReRun folder somewhere you can write.\r\n"
                     "Start ReRun.exe, above this folder, to install and play.\r\n"
                     "While this file is here, the game and your saved games stay in the ReRun folder.\r\n")
temporary.replace(output)
print(output)
