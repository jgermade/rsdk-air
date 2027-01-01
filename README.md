# rsdk-air

One native app (C++20, SDL2) that bundles the RSDKv3, RSDKv4 and RSDKv5U engines,
Sonic 3 A.I.R. and the Mega Drive versions of Sonic 1 and 2 (as C, on
[nativemd](https://github.com/jgermade/nativemd)), and asks at startup which game to play. Targets Windows, Linux, macOS
and Android. No game data is included: you provide your own files.

Our own code is under the [MIT License](LICENSE). The bundled engines keep their own
licenses (non-commercial RSDK decompilation licenses, GPL-3.0 for Sonic 3 A.I.R.); see
[`ROADMAP/2026-11-20/upstreams-and-licensing.md`](ROADMAP/2026-11-20/upstreams-and-licensing.md).

Current plan: [`ROADMAP/2026-12-24/`](ROADMAP/2026-12-24/overview.md).

## Build

Needs CMake 3.22+, a C++20 compiler and, on Linux, the SDL2 build dependencies
(X11/Wayland, ALSA/PulseAudio dev packages; see `.github/workflows/build.yml`).

```bash
git clone --recursive <this repository>
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build
./build/bin/rsdk-air --list
./build/bin/rsdk-air --game sonic2                         # the game's own menus
./build/bin/rsdk-air --game sonic2 -- --slot 0 --player 1  # straight into save slot 0 as Tails
```

Sonic 1 and Sonic 2 come in two versions, chosen above Play on their covers (Tab, or Y on a
pad; the last one played is remembered): **RSDK** (the 2013 remakes, `Data.rsdk`) and **nativeMD** (the Mega Drive originals).
The nativeMD ones take options besides those in the menu:
`--game sonic1md -- --region eu --mod fixbugs=off` (see `engines/nativemd/nativemd_module.cpp`).

### Your game files

On desktop, put them all in one folder, `roms/` inside the data folder (on Linux
`~/.local/share/rsdk-air/roms/`; the launcher creates it, `--list` shows it):

| File | What it is |
| --- | --- |
| `Sonic1.rsdk`, `Sonic2.rsdk`, `SonicCD.rsdk`, `SonicMania.rsdk` | Each game's `Data.rsdk` |
| `Sonic1.md`, `Sonic2.md` | The Mega Drive ROMs, revision 01, for the nativeMD versions |
| `Sonic3K.md` | Sonic 3 & Knuckles (4 MB), for Sonic 3 A.I.R. |
| `SonicDefinitive.md` | Optional: Sonic 1 Definitive (SHC 2021), whose Sonic the nativeMD versions can use |

The names have no spaces; upper or lower case does not matter, and a ROM may also be `.bin` or `.gen`. A file that is
not there (or not valid) is looked for in its own folder, `games/<id>/`, under its original
name (`games/sonic1/Data.rsdk`, `games/sonic1md/sonic1.bin`...).

Sonic 3 A.I.R. is played with its official build, which is not in rsdk-air: the picker
downloads it the first time. Without the picker, `--install s3air` does the same and prints
its progress (`downloading <bytes> <total>`, `verifying`, `unpacking`, `done`), and
`--package s3air` prints its version, size and folders.

Android (JDK 17, Android SDK with NDK 27.2.12479018 and CMake 3.22.1):

```bash
cd android && ./gradlew assembleRelease
```

`-DRSDKAIR_ENABLE_PLUS=ON` (CMake) / `-PrsdkairEnablePlus=true` (Gradle) turns on Plus DLC
content. Only for builds you keep for yourself: never distribute them.

## Layout

| Path | What |
| --- | --- |
| `include/rsdkair/engine.h` | The C ABI every engine module exports |
| `src/core/` | Launcher logic without SDL: game catalog, data detection, ROM checks, module loading, child processes, Sonic 3 A.I.R. installer (`s3air.cpp`) |
| `src/launcher/` | The `rsdk-air` executable (`libmain.so` on Android), with the cover-mosaic picker (Dear ImGui) |
| `art/` | Picker covers, with their provenance in `art/README.md`; removable, the picker falls back to neutral art |
| `assets/fonts/` | Inter (SIL OFL 1.1), the picker's font |
| `engines/` | Engine modules: `rsdkv3/` (Sonic CD), `rsdkv4/` (Sonic 1, Sonic 2), `rsdkv5/` (Sonic Mania), `nativemd/` (Sonic 1 and 2 for the Mega Drive, one module each); `deps/` (ogg, vorbis, theora, GLEW); `dummy/` is test-only |
| `android/` | Gradle project: `LauncherActivity` + `GameActivity` in a `:game` process |
| `third_party/` | SDL2, Dear ImGui, stb and the engines, as pinned git submodules |
| `site/` | Landing page, deployed by `release.yml` |
| `.github/workflows/` | `build.yml` (push to main, or manual), `android.yml` (called by `build.yml`, or a push with `[android]` in the commit message) and `release.yml` (manual) |

## Project conventions

- [`AGENTS.md`](AGENTS.md) — rules for agents (`CLAUDE.md` symlinks to it).
- [`ROADMAP/`](ROADMAP/) — project plan by date, with Mermaid Gantt diagrams.
- [`RECORD/`](RECORD/) — project memory (`.WIP` append-only, `.completed` read-only).

All code and documentation in this repository are written in English.
