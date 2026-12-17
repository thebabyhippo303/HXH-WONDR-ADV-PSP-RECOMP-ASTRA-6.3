#!/usr/bin/env python3
"""Create a local Linux desktop entry pointing at this checkout."""
import argparse
import json
import os
from pathlib import Path
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
from check_disc import ERRORS, check


def quote_exec(path):
    # Escape both the desktop-entry value and the Exec argument quoting.
    text = str(path).replace("%", "%%")
    if "\n" in text or "\r" in text:
        raise ValueError("Newlines in paths are unsupported.")
    for char in ("\\", '"', "$", chr(96)):
        text = text.replace(char, "\\" + char)
    return '"' + text.replace("\\", "\\\\") + '"'


def icon():
    folder = ROOT / "work"
    folder.mkdir(exist_ok=True)
    try:
        choice = json.loads((folder / "launcher-settings.json").read_text()).get("iso")
    except (OSError, ValueError, AttributeError):
        choice = None
    for disc in (choice, folder / "disc.iso"):
        if not disc:
            continue
        try:
            image = check(Path(disc), icon=True)
        except ERRORS:
            continue
        if not image.startswith(b"\x89PNG\r\n\x1a\n"):
            continue
        path = folder / "launcher-icon.png"
        with tempfile.NamedTemporaryFile(dir=folder, delete=False) as f:
            f.write(image)
        os.replace(f.name, path)
        return str(path).replace("\\", "\\\\")
    return "applications-games"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path, nargs="?", default=ROOT)
    args = parser.parse_args()
    os.umask(0o077)
    target = args.directory.expanduser().resolve() / "Play Wonder Adventure.desktop"
    if not target.parent.is_dir():
        parser.error("Choose an existing directory.")
    launch = quote_exec(ROOT / "scripts/launcher.sh")
    data = f"""[Desktop Entry]
Type=Application
Name=Play Wonder Adventure
Comment=Open the Hunter × Hunter native Linux launcher
Exec={launch}
Icon={icon()}
Terminal=false
Categories=Game;ActionGame;
StartupNotify=false
"""
    if target.is_symlink() or (target.exists() and f"Exec={launch}\n" not in target.read_text()):
        parser.error("A different shortcut already uses this name.")
    with tempfile.NamedTemporaryFile(mode="w", dir=target.parent, delete=False) as out:
        out.write(data)
    os.chmod(out.name, 0o755)
    os.replace(out.name, target)
    print(target)


if __name__ == "__main__":
    main()
