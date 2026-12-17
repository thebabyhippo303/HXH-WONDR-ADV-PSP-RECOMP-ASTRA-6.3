#!/usr/bin/env python3
"""Materialize a local Kit 07 install without changing the upstream checkout."""
import argparse
import hashlib
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

REV = "adb48c039193a2c6a28f7df4abcf53e9278c8f44"
SUMS = "b2c40739d94f62ee324f0e431da42d2bf8dc50cd8d7c4a3820357ef173e05563"
PUBLIC = "d07a285038bfe8e7b288c1ae0334d40a07cb69a04aab3ba9fc90586eb3534745"
ORIGINAL = "1552af456c6e54fd40e40a97897fd80e47bc34e687ea83bba648b5d53c8bce82"


def digest(data):
    return hashlib.sha256(data).hexdigest()


def verify(root):
    if digest((root / "SHA256SUMS").read_bytes()) != SUMS:
        raise ValueError("Unexpected Kit 07 checksum manifest.")
    subprocess.run(["sha256sum", "--check", "--quiet", "--strict", "SHA256SUMS"],
                   cwd=root, check=True, stdout=sys.stderr)


def prepare(tools, source):
    tools = tools.resolve()
    target = tools / "nimbus-lifter-07-verified"
    if source:
        source = source.resolve()
        # Explicit installations with their own manifests use the kit's own
        # verifier. Only the pinned public packaging mismatch needs staging.
        if digest((source / "README.md").read_bytes()) != PUBLIC:
            if not (source / "nimbus-lift").is_file():
                raise ValueError("Missing nimbus-lift in NIMBUS_LIFTER.")
            return source
    if target.exists():
        verify(target)
        return target
    with tempfile.TemporaryDirectory(prefix=".kit-", dir=tools) as tmp:
        if source is None:
            source = Path(tmp) / "public"
            subprocess.run(["git", "clone", "--quiet", "--no-checkout",
                            "https://github.com/thebabyhippo303/Nimbus-Lifter.git", source], check=True)
            subprocess.run(["git", "-C", source, "checkout", "-q", "--detach", REV], check=True)
        manifest = (source / "SHA256SUMS").read_bytes()
        if digest(manifest) != SUMS:
            raise ValueError("Unexpected manifest for the public Kit 07 archive.")
        public = (source / "README.md").read_bytes()
        if digest(public) != PUBLIC:
            raise ValueError("Unexpected public Kit 07 documentation.")
        # The published revision added a UNI link after sealing the kit.
        # Keep the complete page next to the byte-identical original.
        original = public.partition(b"\n## First use\n")[0]
        if digest(original) != ORIGINAL:
            raise ValueError("Cannot recover the documented Kit 07 README.")
        staged = Path(tmp) / "kit"
        staged.mkdir()
        for line in manifest.decode().splitlines():
            checksum, name = line.split("  ", 1)
            dest = staged / name
            dest.parent.mkdir(exist_ok=True, parents=True)
            if name == "README.md":
                dest.write_bytes(original)
            else:
                shutil.copyfile(source / name, dest)
            if digest(dest.read_bytes()) != checksum:
                raise ValueError(f"Kit verification failed for {name}")
        shutil.copyfile(source / "LICENSE", staged / "LICENSE")
        (staged / "README.github.md").write_bytes(public)
        (staged / "SHA256SUMS").write_bytes(manifest)
        for cmd in ("nimbus-lift", "nimbus-probe"):
            (staged / cmd).chmod(0o755)
        verify(staged)
        staged.rename(target)
    return target


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("tools", type=Path)
    ap.add_argument("source", type=Path, nargs="?")
    args = ap.parse_args()
    try:
        print(prepare(args.tools, args.source))
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(f"Lifter setup failed: {error}")
