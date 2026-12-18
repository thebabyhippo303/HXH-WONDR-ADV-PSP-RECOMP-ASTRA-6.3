#!/usr/bin/env python3
"""Materialize a local Kit 07 install without changing the upstream checkout.

The pinned Nimbus Lifter commit verifies itself (nimbus-lift --verify checks
every file against its SHA256SUMS), so a clone at that commit is used as is.
An explicit installation (NIMBUS_LIFTER) is used when it passes its own
verifier. A copy staged by an earlier version of this script (from adb48c0,
whose README line in SHA256SUMS was stale) is replaced."""
import argparse
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

REV = "709d190520b044e1b854244da6dfda9199e1de8b"
URL = "https://github.com/thebabyhippo303/Nimbus-Lifter.git"


def verify(root):
    if not (root / "nimbus-lift").is_file():
        raise ValueError(f"Missing nimbus-lift in {root}.")
    subprocess.run([str(root / "nimbus-lift"), "--verify"], check=True, stdout=sys.stderr)


def prepare(tools, source):
    tools = tools.resolve()
    target = tools / "nimbus-lifter-07-verified"
    if source and source.resolve() != target:   # the staged copy itself is handled below
        source = source.resolve()
        verify(source)
        return source
    marker = target / ".nimbus-lifter-rev"
    if target.exists():
        if marker.is_file() and marker.read_text().strip() == REV:
            verify(target)
            return target
        shutil.rmtree(target)  # an older staged kit: replaced by the pinned commit
    tools.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".kit-", dir=tools) as tmp:
        staged = Path(tmp) / "kit"
        subprocess.run(["git", "clone", "--quiet", "--no-checkout", URL, staged], check=True)
        subprocess.run(["git", "-C", staged, "checkout", "-q", "--detach", REV], check=True)
        shutil.rmtree(staged / ".git")
        verify(staged)
        (staged / ".nimbus-lifter-rev").write_text(REV + "\n")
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
