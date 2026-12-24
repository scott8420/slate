#!/usr/bin/env bash
# Slate install.
#
#   ./install.sh                 install to ~/.local (no sudo)
#   ./install.sh --release   optimised build in build-release/ (asserts kept), install that
#   ./install.sh --system        install to /usr/local (sudo)
#   ./install.sh --prefix DIR    install to DIR
#
# Builds ./build (Debug, the project default: the solver's asserts stay live)
# without running the selftest, then installs the binary, the .desktop file and
# the app icon, plus share/slate/install-manifest.txt listing every path
# written, which uninstall.sh removes exactly. sudo only if the prefix isn't
# writable. Undo with ./uninstall.sh (same flag).
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"

# --release (see above) may go anywhere on the line: note it, drop it from the
# options the rest of this script reads.
RELEASE=0
BUILD_TREE=build
rel_args=()
for a in "$@"; do
    if [ "$a" = --release ]; then RELEASE=1; BUILD_TREE=build-release; else rel_args+=("$a"); fi
done
set -- ${rel_args[@]+"${rel_args[@]}"}

# A build-release/ made in another folder (the project moved) makes CMake refuse.
# It is only a build folder: start it fresh.
if [ "$RELEASE" = 1 ] && [ -f build-release/CMakeCache.txt ]; then
    was="$(sed -n 's/^CMAKE_HOME_DIRECTORY:INTERNAL=//p' build-release/CMakeCache.txt)"
    if [ "$(realpath -m "$was")" != "$(realpath .)" ]; then
        echo "build-release/ was made for $was -- starting it fresh"
        rm -rf build-release
    fi
fi

APP=slate
APP_ID=io.github.scott8420.Slate
PREFIX="$HOME/.local"

while [[ $# -gt 0 ]]; do
    case "$1" in
        --system) PREFIX=/usr/local ;;
        --prefix) shift; PREFIX="${1:?--prefix needs a directory}" ;;
        -h|--help) sed -n '2,13p' "$0"; exit 0 ;;
        *) echo "install.sh: unknown option: $1" >&2; exit 2 ;;
    esac
    shift
done

# ── Build ─────────────────────────────────────────────────────────────────────
# The same configure as build.sh, minus the selftest: the suite is a developer
# channel and a red check is not a reason to refuse an install.
if [ "$RELEASE" = 1 ]; then
    [ "${SKIP_DEPS:-0}" = 1 ] || ./build.sh --deps
    # Optimised, but WITHOUT -DNDEBUG: the solver's asserts are load-bearing
    # (see CMakeLists.txt), so they stay live here too.
    cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_FLAGS_RELEASE=-O3
    cmake --build build-release --target slate -j"$(nproc)"
else
    cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
    cmake --build build -j"$(nproc)"
fi
if [[ ! -x $BUILD_TREE/$APP ]]; then
    echo "install.sh: $BUILD_TREE/$APP was not built -- install libgtkmm-4.0-dev and libspdlog-dev (see README)" >&2
    exit 1
fi

# ── Install ───────────────────────────────────────────────────────────────────
SUDO=()
probe="$PREFIX"
while [[ ! -e "$probe" ]]; do probe="$(dirname "$probe")"; done
[[ -w "$probe" ]] || SUDO=(sudo)

BINDIR="$PREFIX/bin"
APPDIR="$PREFIX/share/applications"
ICONDIR="$PREFIX/share/icons/hicolor"
SHAREDIR="$PREFIX/share/$APP"
MANIFEST="$SHAREDIR/install-manifest.txt"

written=()
put() {  # put SRC DEST MODE
    "${SUDO[@]}" install -D -m "$3" "$1" "$2"
    written+=("$2")
}

tmp_desktop="$(mktemp)"
trap 'rm -f "$tmp_desktop"' EXIT
sed "s|@BINDIR@|$BINDIR|g" "data/$APP_ID.desktop.in" > "$tmp_desktop"

put "$BUILD_TREE/$APP"          "$BINDIR/$APP"                       755
put "$tmp_desktop"        "$APPDIR/$APP_ID.desktop"            644
put "data/$APP_ID.svg"    "$ICONDIR/scalable/apps/$APP_ID.svg" 644

manifest_tmp="$(mktemp)"
printf '%s\n' "${written[@]}" "$MANIFEST" > "$manifest_tmp"
"${SUDO[@]}" install -D -m 644 "$manifest_tmp" "$MANIFEST"
rm -f "$manifest_tmp"

# ── Refresh caches ────────────────────────────────────────────────────────────
# A user hicolor dir usually has no index.theme, and the icon cache tools refuse
# to build without one. Borrow the system copy if it's missing.
if [[ ! -f "$ICONDIR/index.theme" && -f /usr/share/icons/hicolor/index.theme ]]; then
    "${SUDO[@]}" cp /usr/share/icons/hicolor/index.theme "$ICONDIR/"
fi
if command -v gtk4-update-icon-cache >/dev/null; then
    "${SUDO[@]}" gtk4-update-icon-cache -q -t -f "$ICONDIR" || true
elif command -v gtk-update-icon-cache >/dev/null; then
    "${SUDO[@]}" gtk-update-icon-cache -q -t -f "$ICONDIR" || true
fi
command -v update-desktop-database >/dev/null && "${SUDO[@]}" update-desktop-database -q "$APPDIR" || true

echo ""
echo "Installed Slate to $PREFIX"
echo "  manifest: $MANIFEST"
case ":$PATH:" in *":$BINDIR:"*) ;; *) echo "  note: $BINDIR is not on your PATH (the overview launcher still works)" ;; esac
