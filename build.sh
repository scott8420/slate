#!/usr/bin/env bash
set -euo pipefail

# ANCHORED TO THIS FILE, NOT TO CWD.
#
# This script used to say `cmake -S . -B build`: two cwd-relative paths. Run it
# from anywhere other than the project root and cmake happily configures a
# WHOLE SECOND PROJECT beside itself, silently. That is exactly what produced
# the orphan build tree at scripts/build/ -- a complete, linked s1 build that
# nobody looked in, and which let the claim "the GTK half has never been
# compiled" survive two handoffs unchallenged (CANON: concatenated paths are a
# silent-failure surface).
#
# tools/smoke.sh has always anchored itself this way. build.sh never did.
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

cmake -S "$ROOT" -B "$ROOT/build" -DCMAKE_BUILD_TYPE=Debug
cmake --build "$ROOT/build" -j"$(nproc)"
echo
# echo "--- selftest ---"
# "$ROOT/build/slate_selftest"
