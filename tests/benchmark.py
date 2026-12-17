#!/usr/bin/env python3
"""Measure a paced, windowed Chapter 1 run on the local native build."""
import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile

from replay import ROOT
from routes import FOREST, VICTORY


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("iso", type=Path)
    ap.add_argument("--scale", type=int, choices=(1, 2, 3, 4, 6, 8), default=2)
    ap.add_argument("--combat", action="store_true", help="measure both Chapter 1 encounters")
    ap.add_argument("--sync-video", action="store_true", help="run rendering on the game thread")
    ap.add_argument("--force-refresh", action="store_true")
    ap.add_argument("--headless", action="store_true", help="omit X11 output but keep 60 Hz pacing")
    ap.add_argument("--uncapped", action="store_true", help="measure offscreen throughput without pacing")
    args = ap.parse_args()
    base = ROOT / "work"
    base.mkdir(exist_ok=True)
    run = Path(tempfile.mkdtemp(dir=base, prefix="bench-"))
    log = run / "run.log"
    if args.combat:
        route, switch, pace, first, last = VICTORY, 14700, 14900, 15120, 19020
    else:
        route, switch, pace, first, last = FOREST, 6400, 6600, 7000, 9100
    cmd = [ROOT / "scripts/run.sh", args.iso.resolve(), "--window", "1280x720",
           "--frames", str(last), "--route", ";".join(route), "--memstick", run / "test",
           "--scale-at", f"{switch}:{args.scale}", "--fast-until", str(pace),
           "--stats-from", str(first), "--log", log]
    if args.sync_video:
        cmd.append("--sync-video")
    if args.force_refresh:
        cmd.append("--force-refresh")
    if args.uncapped:
        cmd.append("--headless")
        mode = "offscreen throughput"
    elif args.headless:
        cmd.extend(["--headless", "--pace"])
        mode = "paced offscreen"
    else:
        mode = "paced X11"
    print(f"{mode}, {args.scale}x, log in {log}", flush=True)
    subprocess.run(cmd, cwd=ROOT, env=dict(os.environ, HXH_AUDIO_DEVICE="null"), check=True)
    data = log.read_text(errors="replace")
    seconds = 0
    draws = 0
    start = first
    for line in data.splitlines():
        if "[perf]" not in line:
            continue
        print(line)
        values = dict(re.findall(r"(\w+)=(\S+)", line))
        a, b = map(int, values["fields"].split("-"))
        if a != start+1 or b != start+300 or values["scale"] != f"{args.scale}x":
            raise SystemExit("Non-contiguous or wrong-resolution benchmark.")
        start = b
        seconds += float(values["elapsed"])
        draws += int(values["draws"])
    for item in (f"fields={last} ", "refused=0 ==", "timeouts=0",
                 "unsupported=0 mem_faults=0 list_errors=0",
                 f"actual readback {480*args.scale}x{272*args.scale} "):
        if item not in data:
            raise SystemExit(f"Missing {item!r}. Inspect {log}")
    if start != last or draws != (last-first)//2:
        raise SystemExit("Benchmark window did not complete.")
    print(f"{mode}: {draws} fields with draws in {seconds:.3f}s, "
          f"{draws/seconds:.2f} draw FPS, {(last-first)/seconds:.2f} fields/s")


if __name__ == "__main__":
    main()
