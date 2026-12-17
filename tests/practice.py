#!/usr/bin/env python3
"""Compare the eight fast Practice starts with a fully rendered Chapter 1 run."""
import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from routes import LESSONS, VICTORY, until


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("disc", type=Path)
    ap.add_argument("--reference", type=Path, help="folder from a previous full reference run")
    ap.add_argument("--lesson", type=int, choices=range(1, len(LESSONS)+1), action="append",
                    help="check one numbered lesson (repeat for several)")
    args = ap.parse_args()
    work = Path(os.environ.get("WORK", ROOT / "work"))
    work.mkdir(parents=True, exist_ok=True)
    root = Path(tempfile.mkdtemp(prefix="lessons-", dir=work)).absolute()
    print("Local checkpoints in", root, flush=True)
    frames = [pos for _, pos, _ in LESSONS]
    reference = (args.reference or root).resolve() / "0"
    if args.reference:
        check = (reference / "run.log").read_text(errors="replace")
        if f"exit code=0 fields={max(frames)+1} " not in check or "[practice]" in check:
            ap.error("Expected a completed, fully rendered reference run.")
    for step, (title, field, _) in enumerate([("Full reference", max(frames), ""), *LESSONS]):
        if (step == 0 and args.reference) or (step and args.lesson and step not in args.lesson):
            continue
        case = root / str(step)
        case.mkdir()
        shots = [field] if step else frames
        command = [ROOT / "scripts/run.sh", args.disc.resolve(), "--headless", "--no-audio",
                   "--log", case / "run.log", "--memstick", case / "test",
                   "--shots", ",".join(map(str, shots)), "--shot-dir", case / "frames",
                   "--frames", str(field+1)]
        if step:
            command.extend(["--route", until(VICTORY,field), "--practice-at", str(field)])
        else:
            command.extend(["--route", ";".join(VICTORY)])
        start = time.monotonic()
        with (case / "stderr.log").open("w") as err:
            subprocess.run(command, check=True, stderr=err)
        log = (case / "run.log").read_text(errors="replace")
        for mark in ("unsupported=0 mem_faults=0 list_errors=0", "refused=0 ==", "timeouts=0",
                     f"exit code=0 fields={field+1} "):
            if mark not in log:
                raise SystemExit(f"{title} failed. Inspect {case}")
        if step and f"live control at field {field}" not in log:
            raise SystemExit(f"{title} did not yield control on time")
        for pos in shots:
            path = Path("frames") / f"frame_{pos:06d}.png"
            if (case / path).read_bytes() != (reference / path).read_bytes():
                raise SystemExit(f"{title} image differs from full run at {pos}")
        print(f"{title}: field {field} in {time.monotonic()-start:.2f}s", flush=True)
    print("All selected Practice handoff images matched.")


if __name__ == "__main__":
    main()
