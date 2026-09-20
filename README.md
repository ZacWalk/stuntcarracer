# Stunt Car Racer

A C17 port of Geoff Crammond's 1989 racing game, based on
[stuntcarremake](https://sourceforge.net/projects/stuntcarremake/). Race
head-to-head on eight elevated tracks with jumps and broken bridges.

![Outside camera view of two cars starting a race on Roller Coaster, with a steep climb ahead](stuntcarracer.png)

The game runs in a single [libdesktop](../libdesktop/README.md)
canvas beneath the menu bar. Its own 3D renderer projects flat-shaded polygons
into libdesktop's 2D draw list. At normal speed, the original physics run at
25 steps per second.

## Playing

The arrow keys drive, <kbd>Ctrl</kbd>+<kbd>Up</kbd> boosts and <kbd>Space</kbd>
switches the camera. In the track menu <kbd>1</kbd>–<kbd>8</kbd> or
<kbd>Left</kbd>/<kbd>Right</kbd> pick a track and <kbd>Up</kbd>/<kbd>Down</kbd>
the scenery; <kbd>S</kbd> previews the track and starts the race on a second
press, as the screen's bottom line says. <kbd>Esc</kbd> returns to the track
menu, <kbd>P</kbd> pauses and <kbd>O</kbd> resumes, <kbd>R</kbd> turns the car
round and <kbd>Z</kbd> restarts the race. <kbd>F5</kbd> shows the version and
frame rate, and <kbd>F9</kbd>/<kbd>F10</kbd> change the game's speed. The menus
hold all but the driving keys.

At the finish, *RACE WON* or *RACE LOST* flashes while the cars carry on for
six seconds at normal game speed. The cars then stop and the result stays on
screen. Press <kbd>Z</kbd> for another race or <kbd>Esc</kbd> for the track menu.

## Build and run

**A sibling C17 `libdesktop` checkout is required.** The
[pinned revision](cmake/dd-dependencies.json) is libdesktop's C++ API, so a
standalone checkout stops at configure.

| Platform | Prerequisites | Build and launch |
| --- | --- | --- |
| Windows x64 | Visual Studio with Desktop development with C++ | `.\dd.ps1 run` |
| Linux | GCC, CMake, Ninja and the [Linux development packages](.github/workflows/build.yml) | `./dd run` |
| macOS | Xcode Command Line Tools, CMake and Ninja | `./dd run` |

Builds go in `exe/`; macOS builds an app bundle. Rendering defaults to CPU;
append `-gpu` to let libdesktop select a GPU backend. Without an audio device
the game runs silent, with “(no sound)” in the title.

Run `.\dd.ps1 test -L headless` on Windows or `./dd test -L headless` on
Linux and macOS to build and test Debug and Release. Add Python 3.9+ for the
MCP tests. Use `asan -L headless` in place of `test -L headless` for a sanitizer
build. See [AGENTS.md](AGENTS.md) for test commands and the
[design](docs/design.md) for simulation, replay and rendering.

## Agent mode

Pass `-mcp` to play over MCP, out of sight and silent: choose a track and seed,
advance the race one batch of frames at a time, or inspect telemetry and
capture the window. See [MCP setup and tools](docs/mcp.md).

## Licence

No licence is granted for the game; see [NOTICE](NOTICE). Distribution
requires rights to the game's code and assets. libdesktop and the vendored
`tools/iconlib.py` are under the Mozilla Public License 2.0; a binary
distribution must tell recipients where to get libdesktop's source,
including any changes.
