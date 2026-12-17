#!/usr/bin/env python3
"""Compare native PSP movie decoding against FFmpeg on the local disc."""
import argparse
import mmap
import os
from pathlib import Path
import struct
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
from check_disc import prepare


def reference(path, offset, length):
    command = ["ffmpeg", "-v", "error", "-threads", "2", "-i", "pipe:0",
               "-an", "-fps_mode", "passthrough", "-pix_fmt", "rgba",
               "-f", "hash", "-hash", "sha256", "-"]
    with path.open("rb") as disc, subprocess.Popen(
            command, stdin=subprocess.PIPE, stdout=subprocess.PIPE) as proc:
        disc.seek(offset)
        while length:
            block = disc.read(min(length, 1024*1024))
            if not block:
                raise SystemExit("Movie extent exceeds disc length.")
            proc.stdin.write(block)
            length -= len(block)
        proc.stdin.close()
        text = proc.stdout.read().decode().strip()
        if proc.wait() or not text.startswith("SHA256="):
            raise SystemExit("FFmpeg reference failed.")
    return text


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("disc", type=Path)
    args = ap.parse_args()
    iso = prepare(args.disc, Path(os.environ.get("WORK", ROOT / "work")))
    with iso.open("rb") as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as data:
        base = data.find(b"PSMF0015")
        if base < 0 or base % 2048:
            raise SystemExit("PSMF0015 not found at a sector boundary.")
        offset, length = struct.unpack_from(">II", data, base+8)
        if offset != 2048 or length % 2048 or base+offset+length > len(data):
            raise SystemExit("Unexpected PSMF extent.")
    digest = reference(iso, base+offset, length)
    print("FFmpeg", digest, flush=True)
    for test in (["movie", base+offset, length//2048], ["movie_hle", base]):
        text = subprocess.check_output(
            [ROOT / "build" / test[0], iso, *map(str, test[1:])], text=True)
        print(text, end="")
        if "RGBA " + digest not in text.splitlines():
            raise SystemExit("Pixel mismatch in " + test[0])
    print("Both native paths matched the RGBA reference.")


if __name__ == "__main__":
    main()
