# Box Ranger — native port

A static recompilation of **Box Ranger** ("Fox Ranger: The Other Story", Soft Action, 1992),
the Korean MS-DOS horizontal shooter, into native C with an English translation. The original program
chain (`BOX.EXE` → intro, menu, five stages, ending) runs as recompiled code on an SDL2 runtime, with
Nuked-OPL3 FM music and Roland MT-32 / Sound Canvas music through FluidSynth.

<p align="center"><img src="docs/screenshots/gameplay.gif" width="640" alt="Stage 1 gameplay"></p>

| | |
|:---:|:---:|
| ![Title screen](docs/screenshots/title.png) | ![Stage 1](docs/screenshots/stage1.png) |
| ![Stage name in English](docs/screenshots/stage-name.png) | ![Stage 4](docs/screenshots/stage4.png) |

No game files are included in this repository or its releases: no executables, graphics, sound,
music or Korean script. It contains the recompiled code (`gen/`), the runtime and tools, and the
English translation; the game data comes from your own copy. Screenshots are for illustration.

## Playing

You need an installed copy of the original DOS game (the folder with `BOX.EXE`, `BOX1.SPR` …
`BOX5.SPR`, `PROLOG.P1`, `SEL.P2`, `EPILOG.P3`). No game data ships with this project.

1. Start the game: **BoxRanger.app** (macOS 11+, universal), **BoxRanger.exe** (Windows 10+, keep
   `SDL2.dll` and the `soundfonts` folder next to it) or `./boxranger` (Linux x86-64, needs SDL2:
   `sudo apt install libsdl2-2.0-0`). The macOS app isn't notarized: the first time, right-click it and
   choose Open.
2. In the launcher, click **SELECT GAME FOLDER...** and pick the DOS folder, or drop the folder on the
   launcher window. It is copied and unpacked once into your user folder, and your folder is never changed:
   `~/Library/Application Support/BoxRanger/game` (macOS), `%APPDATA%\BoxRanger\game` (Windows),
   `~/.local/share/boxranger/game` (Linux).
3. Choose your options and press **LAUNCH MISSION**.

<p align="center"><img src="docs/screenshots/launcher.png" width="640" alt="The launcher, game files imported"></p>

| Key | Action |
|---|---|
| Arrows | move |
| Ctrl / D | fire |
| P | pause (in a stage) |
| Esc / Space | skip the intro |
| ↑↑↓↓←→←→ B A | infinite shield (any screen) |

Launcher options: music on AdLib FM, PC speaker, Roland MT-32 or Sound Canvas (SC-55), volumes,
window scale / fullscreen / 4:3, rapid autofire, infinite shield, skip intro, and a fade-out when a
stage ends (the original cuts straight to the next part).

The MT-32 and Sound Canvas modes play the game's MIDI through FluidSynth with the GeneralUser GS
SoundFont, which ships with every release. They are also the only modes with in-game sound effects:
the original plays them on a MIDI drum channel. MT-32 instruments are mapped to their closest General
MIDI equivalents.

## Building

Requires CMake ≥ 3.16, a C11 compiler and SDL2. For MIDI music, FluidSynth (`brew install fluid-synth`)
or `-DFOX_FLUIDSYNTH_STATIC=ON`, which builds it from source and links it in.

```sh
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build          # build/boxrt, and build/BoxRanger.app on macOS
```

Release packages for all three systems (Windows and Linux are cross-compiled with
[Zig](https://ziglang.org), `brew install zig`):

```sh
SDL2_MINGW=<SDL2-devel-2.x-mingw>/x86_64-w64-mingw32 \
SDL2_LINUX_CMAKE=<dir with an sdl2-config.cmake for x86_64 Linux> \
tools/package_release.sh            # -> dist/BoxRanger-<ver>-{macOS,windows-x64,linux-x64}
```

`build/boxrt --help` lists the developer options (`--run stg1 k` to start a stage, `--headless --keys
... --shots ... --wav ...` for scripted runs, `--no-launcher --game DIR --sound S`). Options after
`--run PROG` are passed to the program, so put the others first.

Test that needs the original game files:

```sh
HOME=/tmp/scratch build/test_box_import /path/to/BoxRanger-DOS-folder   # launcher import + unpacker
```

## Credits and licenses

- Recompilation, runtime and translation: Second Save, MIT (`LICENSE`).
- [Nuked-OPL3](https://github.com/nukeykt/Nuked-OPL3) by Nuke.YKT: LGPL-2.1.
- [FluidSynth](https://www.fluidsynth.org): LGPL-2.1. Release builds link it statically; this
  repository is the complete source to rebuild them with another FluidSynth.
- [GeneralUser GS](https://www.schristiancollins.com/generaluser.php) SoundFont by S. Christian Collins
  (`soundfonts/GeneralUser-GS-LICENSE.txt`).
- [SDL2](https://www.libsdl.org): zlib license.
- Box Ranger © 1992 Soft Action. This project is not affiliated with the original authors.
