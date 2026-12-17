#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
scripts/check_disc.py "${1:?usage: scripts/build_all.sh /path/to/game.iso [--force]}"
scripts/setup.sh "${2:-}"
scripts/make_core.sh "$@"
scripts/build_host.sh
echo 'Build complete. Use scripts/run.sh /path/to/game.iso'
