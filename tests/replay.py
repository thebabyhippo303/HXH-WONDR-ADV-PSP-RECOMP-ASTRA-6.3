#!/usr/bin/env python3
"""Replay Chapter 1 from a blank, isolated memory stick. Requires a local build."""
import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
TITLE = ["150-160:CIRCLE", "1450-1460:START"]
NEW = TITLE + ["1600-1610:UP", "1730-1740:CIRCLE", "1930-1940:CIRCLE",
               "2190-2200:LEFT", "2300-2315:CIRCLE"]
CONTINUE = TITLE + ["1700-1710:CIRCLE", "2050-2060:CIRCLE", "2300-2310:CIRCLE"]


def advance(start, end, step):
    return [f"{i}-{i+9}:CIRCLE" for i in range(start, end + 1, step)]


FOREST = NEW + advance(2510, 3440, 155) + [
    "3525-3540:LEFT", "3640-3655:CIRCLE"
] + advance(3890, 6930, 150) + [
    # Approach the low ledge, then jump up both steps.
    "7070-7075:NORTH+WEST", "7076-7368:NORTH", "7126-7137:CROSS",
    "7208-7220:CROSS", "7298-7310:CROSS", "7378-7390:CIRCLE",
    "7500-7511:CIRCLE", "7590-7745:NORTH", "7820-7832:CIRCLE",
    "7970-7982:CIRCLE", "8120-8130:CIRCLE",
    # Align the camera with the ravine, dash, jump and reach the rod tutorial.
    "8180-8204:EAST", "8205-8230:NORTH", "8231-8330:NORTH+R",
    "8251-8262:CROSS", "8360-8370:CIRCLE", "8480-8490:CIRCLE",
    "8580-8590:CIRCLE", "8650-8850:NORTH", "8855-8865:CIRCLE", "8980-8990:CIRCLE",
]


ROPE = FOREST + [
    "9110-9119:CIRCLE", "9220-9229:CIRCLE", "9320-9438:NORTH",
    "9439-9465:NORTH+WEST", "9466-9490:NORTH", "9504-9528:WEST",
    # Equip, enter aim, sweep right and up, then cast when the ring turns pink.
    "9575-9585:DOWN", "9655-9668:TRIANGLE", "9710-9767:EAST",
    "9768-9797:NORTH", "9840-9854:TRIANGLE", "9990-10005:CIRCLE",
    "10120-10135:CIRCLE", "10230-10245:CIRCLE",
] + advance(10400, 10950, 108) + [
    # Jump from the rope with forward momentum to land on the far ledge.
    "10980-11172:NORTH", "11040-11053:CROSS", "11195-11210:CIRCLE",
]


SWITCH = ROPE + [
    "11290-11335:WEST", "11340-11530:NORTH", "11430-11441:CIRCLE",
    "11570-11579:CIRCLE", "11680-11694:CIRCLE", "11800-11812:CIRCLE",
    "11925-11936:CIRCLE", "12040-12054:CIRCLE", "12120-12137:WEST",
    "12138-12159:NORTH+WEST", "12210-12230:NORTH+EAST",
    "12320-12330:CIRCLE", "12430-12442:CIRCLE", "12560-12572:CIRCLE",
    "12670-12684:CIRCLE", "12800-12815:CIRCLE", "12910-12921:CIRCLE",
    "13040-13054:CIRCLE", "13160-13174:CIRCLE",
]


def run(iso, out, name, route, frames, shots, *args):
    log = out / f"{name}.log"
    directory = out / name
    env = dict(os.environ, HXH_AUDIO_DEVICE="null")
    cmd = [ROOT / "scripts/run.sh", iso, "--headless", "--no-hud",
           "--memstick", out / "test", "--log", log, "--frames", str(frames),
           "--route", ";".join(route), "--shots", ",".join(map(str, shots)),
           "--shot-dir", directory, *args]
    print(f"Running {name} ({frames} display fields)", flush=True)
    subprocess.run(cmd, check=True, env=env)
    data = log.read_text(errors="replace")
    required = [f"exit code=0 fields={frames} ", "refused=0 ==",
                "unsupported=0 mem_faults=0 list_errors=0"]
    for part in required:
        if part not in data:
            raise SystemExit(f"Missing {part!r} in {log}")
    for key in shots:
        if not (directory / f"frame_{key:06d}.png").is_file():
            raise SystemExit(f"Missing capture at field {key}. See {log}")
    print("\n".join(data.splitlines()[-2:]))
    return data


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("iso", type=Path)
    parser.add_argument("--saves-only", action="store_true")
    args = parser.parse_args()
    iso = args.iso.resolve()
    base = ROOT / "work"
    base.mkdir(exist_ok=True)
    out = Path(tempfile.mkdtemp(dir=base, prefix="replay-"))
    print("Local captures and logs in", out, flush=True)
    if args.saves_only:
        route, fields, shots = NEW, 2720, [1650, 2260, 2530]
    else:
        route, fields = SWITCH, 12800
        shots = [1650, 2260, 2530, 6980, 7230, 7770, 8290, 8500, 9020,
                 9820, 9970, 10040, 11080, 11150, 11220, 12270, 12430, 12570]
    run(iso, out, "story", route, fields, shots, "--nickname", "アストラ")
    slot = out / "test/memstick/SAVEDATA/NPJH50624DAT0/DATA.BIN"
    initial = slot.read_bytes()
    if len(initial) != 17408 or "アストラ".encode("utf-16le") not in initial:
        raise SystemExit("Unexpected save size or missing nickname")
    run(iso, out, "overwrite", NEW, 2720, [2530], "--nickname", "Astra")
    if slot.with_suffix(".BIN.bak").read_bytes() != initial:
        raise SystemExit("Previous slot did not survive the overwrite")
    before = slot.read_bytes()
    if len(before) != 17408 or "Astra".encode("utf-16le") not in before:
        raise SystemExit("Nickname missing after overwrite")
    data = run(iso, out, "continue", CONTINUE, 2780, [1900, 2700])
    if not re.search(r"op mode=4 .*result=00000000 size=17408", data) or slot.read_bytes() != before:
        raise SystemExit("Continue failed to load an intact slot")
    print("Save, overwrite, backup, reload and renderer counters passed.")
    print("Check the local images for gameplay and visual correctness.")


if __name__ == "__main__":
    main()
