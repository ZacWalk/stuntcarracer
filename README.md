# Stunt Car Racer

[![Build](https://github.com/ZacWalk/stuntcarracer/actions/workflows/build.yml/badge.svg)](https://github.com/ZacWalk/stuntcarracer/actions/workflows/build.yml)

A C++23 port, for Windows, Linux and macOS, of Geoff Crammond's 1989
elevated-track racing game, based on
[stuntcarremake](http://sourceforge.net/projects/stuntcarremake/). Two cars race
head-to-head over ramps and broken bridges; the track is the obstacle.

![Stunt Car Racer from the outside camera: the opponent pulls alongside the player's car as a race starts](stuntcarracer.png)

## How it works

The game keeps its own 3D pipeline but draws with
[libdesktop](https://github.com/ZacWalk/libdesktop)'s 2D polygons:
[src/render.scene.cpp](src/render.scene.cpp) lights, clips and projects each
face and paints the faces far to near - the painter's algorithm - between the
backdrop and the HUD. A libdesktop `ui::shell` runs it at the Amiga's 25 steps a
second, on Direct3D where it works on Windows and the software renderer on
Linux. Without an audio device, or in an agent's session, it runs silent and its
title says "(no sound)". Tracks, sounds and textures are compiled in.

## Playing

The arrow keys drive, <kbd>Ctrl</kbd>+<kbd>Up</kbd> boosts and <kbd>Space</kbd>
switches the camera. In the track menu <kbd>1</kbd>–<kbd>8</kbd> or
<kbd>Left</kbd>/<kbd>Right</kbd> pick a track and <kbd>Up</kbd>/<kbd>Down</kbd>
the scenery; <kbd>S</kbd> previews the track and starts the race on a second
press, as the screen's bottom line says. <kbd>Esc</kbd> returns to the track
menu, <kbd>P</kbd> pauses and <kbd>O</kbd> resumes, <kbd>R</kbd> turns the car
round and <kbd>Z</kbd> restarts the race. <kbd>F5</kbd> shows the version and
frame rate, and <kbd>F9</kbd>/<kbd>F10</kbd> change the game's speed. The menus
hold all of these.

There is **no game-over state**. The original stopped the cars six seconds after
the finish and showed *GAME OVER*; this port never enters that state, so the
*RACE WON* or *RACE LOST* banner flashes while the race carries on until
<kbd>Esc</kbd> or <kbd>Z</kbd>. `GAME_OVER` is declared and handled in
`src/game.cpp`, but nothing sets it.

## Building

Windows x64 needs Visual Studio with the Desktop C++ workload, which
`dd.ps1` finds, with its CMake and Ninja.
libdesktop is built from a sibling `../libdesktop` checkout where there is one,
otherwise fetched at the revision pinned in `cmake/dd-dependencies.json`.

```powershell
.\dd.ps1 build             # both configurations
.\dd.ps1 test -L headless  # the gate, in both; -L stuntcarracer runs the same tests
```

The game is `exe\stunt-car-racer-64.exe` (`stunt-car-racer-64d.exe` for Debug).
Linux (GCC 13,
CMake, Ninja and libdesktop's Linux dependencies —
[.github/workflows/build.yml](.github/workflows/build.yml) installs them) and
macOS (Xcode Command Line Tools, CMake and Ninja) build with `./dd` or the
CMake presets:

```bash
cmake --preset linux-release && cmake --build --preset linux-release   # or macos-release
ctest --preset linux-release     # the gate; linux-debug / macos-debug for Debug
./exe/stunt-car-racer-64         # play; stunt-car-racer-64d is the Debug build
```

The gate is the game's own `-test` mode - physics on every track, the menus,
pausing, window presentation and the scene's drawing order, with no window -
`stuntcarracer-agent`, libdesktop's smoke test of the game's agent session, and
`stuntcarracer-mcp`, which drives a race through the game's own tools (both
Python 3.9+). `ctest --preset debug -L headless -V --no-tests=error` reruns it
without building (`release`, `linux-debug`, `linux-release`); run directly, pipe
both streams so that PowerShell waits:
`& .\exe\stunt-car-racer-64.exe -test 2>&1 | Out-Host; $LASTEXITCODE`.

`stunt-car-racer-64 -mcp` serves the game over MCP ([docs/mcp.md](docs/mcp.md)
and [libdesktop's docs/mcp.md](https://github.com/ZacWalk/libdesktop/blob/main/docs/mcp.md)):
out of sight and silent unless `-mcp-ui:visible` asks for the window, with
`race_start`, `race_step` and `race_state` for deterministic driving and
telemetry alongside the menus' commands.

`python tools\generate_icon.py` regenerates the icon from the car and
elevated-track vectors - `src\res\stuntcarracer.ico` in nine sizes,
`src\res\app-icon.icns` (macOS), and `src\res\app-icon.bmp`, the window's icon
under X11 (Wayland takes one from a desktop launcher, which the game does not
install) - with Python 3.9+ and the vendored `tools\iconlib.py`. `--check`
verifies them, and `--output tmp\icon-128.png --size 128` writes another size.

[AGENTS.md](AGENTS.md) has the conventions for contributors and coding agents.

## Licence

No licence is granted for this repository; see [NOTICE](NOTICE). The
executable includes [libdesktop](https://github.com/ZacWalk/libdesktop), which
is licensed under the Mozilla Public License 2.0, and `tools/iconlib.py` is
vendored from libdesktop under the same licence.

Before any binary distribution, first obtain the rights needed to distribute
the game: libdesktop's licence grants no rights to the game's code or assets.
A binary distribution must also tell its recipients where to get libdesktop's
source code, including any changes made to it.
