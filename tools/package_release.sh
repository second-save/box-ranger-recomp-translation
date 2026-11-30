#!/usr/bin/env bash
# package_release.sh - build Box Ranger for macOS, Windows and Linux into dist/.
#
# FluidSynth is built from source and linked in (FOX_FLUIDSYNTH_STATIC), so
# nothing has to be installed besides SDL2 on Linux.  macOS builds natively
# (universal, macOS 11+); Windows and Linux are cross-compiled with Zig
# (brew install zig) against SDL2 development files you point to:
#   SDL2_MINGW=<SDL2-devel-2.x-mingw>/x86_64-w64-mingw32      (libsdl-org GitHub release)
#   SDL2_LINUX_CMAKE=<dir with an sdl2-config.cmake defining SDL2::SDL2 for x86_64 Linux>
# A platform is skipped when its variable is unset.  No game data is packaged.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"
DIST="$ROOT/dist"
VER=1.0.0
NAME=BoxRanger
rm -rf "$DIST"; mkdir -p "$DIST"

docs() {   # $1 = destination folder, $2 = build folder (for FluidSynth's license)
    cp README.md "$1/README.md"
    mkdir -p "$1/licenses" "$1/soundfonts"
    cp LICENSE "$1/licenses/BoxRanger-MIT.txt"
    cp third_party/nuked-opl3/LICENSE "$1/licenses/Nuked-OPL3-LGPL-2.1.txt"
    cp "$2/_deps/fluidsynth-src/LICENSE" "$1/licenses/FluidSynth-LGPL-2.1.txt"
    cp soundfonts/GeneralUser-GS-LICENSE.txt "$1/licenses/GeneralUser-GS.txt"
}

if [ "$(uname)" = "Darwin" ]; then
    echo "== macOS"
    cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release -DFOX_FLUIDSYNTH_STATIC=ON \
          -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0 "-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64" >/dev/null
    cmake --build build-release --target boxranger -j8
    d="$DIST/$NAME-$VER-macOS"; mkdir -p "$d"
    ditto build-release/$NAME.app "$d/$NAME.app"
    codesign --force --deep --sign - "$d/$NAME.app"          # ad-hoc: resources were added after linking
    docs "$d" build-release
    rmdir "$d/soundfonts"                                     # the app carries its own
    cp /Library/Frameworks/SDL2.framework/Resources/License.txt "$d/licenses/SDL2-zlib.txt"
    (cd "$DIST" && ditto -c -k --norsrc --noextattr --noqtn --keepParent "$NAME-$VER-macOS" "$NAME-$VER-macOS.zip")
fi

if [ -n "${SDL2_MINGW:-}" ]; then
    echo "== Windows x64"
    cmake -S . -B build-win -DCMAKE_TOOLCHAIN_FILE=cmake/zig-windows.cmake -DCMAKE_BUILD_TYPE=Release \
          -DFOX_FLUIDSYNTH_STATIC=ON -DSDL2_DIR="$SDL2_MINGW/lib/cmake/SDL2" >/dev/null
    cmake --build build-win --target boxrt -j8
    d="$DIST/$NAME-$VER-windows-x64"; mkdir -p "$d"
    cp build-win/boxrt.exe "$d/$NAME.exe"
    cp "$SDL2_MINGW/bin/SDL2.dll" "$d/"
    docs "$d" build-win
    cp soundfonts/GeneralUser-GS.sf2 "$d/soundfonts/"
    cp "$SDL2_MINGW/../LICENSE.txt" "$d/licenses/SDL2-zlib.txt"
    (cd "$DIST" && zip -qr "$NAME-$VER-windows-x64.zip" "$NAME-$VER-windows-x64")
fi

if [ -n "${SDL2_LINUX_CMAKE:-}" ]; then
    echo "== Linux x64"
    cmake -S . -B build-linux -DCMAKE_TOOLCHAIN_FILE=cmake/zig-linux.cmake -DCMAKE_BUILD_TYPE=Release \
          -DFOX_FLUIDSYNTH_STATIC=ON -DSDL2_DIR="$SDL2_LINUX_CMAKE" >/dev/null
    cmake --build build-linux --target boxrt -j8
    d="$DIST/$NAME-$VER-linux-x64"; mkdir -p "$d"
    cp build-linux/boxrt "$d/boxranger"                      # stripped at link (cmake/zig-linux.cmake)
    chmod +x "$d/boxranger"
    cp packaging/BoxRanger.png "$d/"
    docs "$d" build-linux
    cp soundfonts/GeneralUser-GS.sf2 "$d/soundfonts/"
    printf 'Needs SDL2: sudo apt install libsdl2-2.0-0  (Fedora: sudo dnf install SDL2)\nRun: ./boxranger\nFolder dialog uses zenity if installed; otherwise drop the game folder on the launcher window.\n' > "$d/LINUX.txt"
    (cd "$DIST" && COPYFILE_DISABLE=1 tar czf "$NAME-$VER-linux-x64.tar.gz" "$NAME-$VER-linux-x64")
fi

(cd "$DIST" && shasum -a 256 *.zip *.tar.gz 2>/dev/null > "$NAME-$VER-checksums-sha256.txt" || true)
ls -la "$DIST"
