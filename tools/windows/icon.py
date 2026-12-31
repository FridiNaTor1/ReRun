#!/usr/bin/env python3
"""Regenerate the Windows resource from the shared icon using librsvg."""
from pathlib import Path
from struct import pack
from subprocess import check_output

platform = Path(__file__).resolve().parents[2] / "engine/platform"
sizes = (16, 24, 32, 48, 64, 128, 256)
directory = pack("<HHH", 0, 1, len(sizes))
images = bytearray()
for size in sizes:
    png = check_output(["rsvg-convert", "-w", str(size), platform / "rerun.svg"])
    offset = 6 + len(sizes) * 16 + len(images)
    directory += pack("<BBBBHHII", size % 256, size % 256, 0, 0, 1, 32, len(png), offset)
    images.extend(png)
(platform / "windows/rerun.ico").write_bytes(directory + images)
