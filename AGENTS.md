# Stunt Car Racer

A C17 port of Geoff Crammond's racing game for Windows, Linux and macOS, prefix `scr_`. The game's renderer paints
one libdesktop canvas. Follow the workspace's shared [dd rules](../dd/README.md).

## Commands

Run from the repository root: `.\dd.ps1 <command>` in PowerShell on Windows, `./dd <command>` on Linux and macOS.

| Task | Command |
| --- | --- |
| Build Debug and Release | `.\dd.ps1 build` |
| Test, headless | `.\dd.ps1 test-debug` (`test-release`, `test` for both) |
| One test | `.\dd.ps1 test-debug -R stuntcarracer-race`; [Layout](#layout) names the tests |
| One case | `build\debug\stuntcarracer_tests.exe --data . race.golden_races`; `--list` names the cases |
| Sanitizers | `.\dd.ps1 asan` |
| Format | `.\dd.ps1 fmt` (`src` and `tests`) |
| Build Release and play | `.\dd.ps1 run`; `-gpu` or `-cpu` passes through to the game |
| One agent call | `.\dd.ps1 run '-tool:race_state'`, quoted so that PowerShell keeps it one argument |
| Remove the build folders | `.\dd.ps1 clean` |

Linux's and macOS's presets and folders carry the system's name: `build/linux-debug/stuntcarracer_tests`. `--data`
names the repository, which holds the fixtures.

## Layout

- `src/scr_main.c` owns stepping, keyboard and tools; `src/scr_game.h` exposes simulation actions and read-only state.
- `src/scr_view.c` owns commands, menus and HUD; `src/scr_scene.c` owns polygon order ([design.md](docs/design.md)).
- `SCR_GAME_SOURCES` builds both the game and its tests; only the game builds `scr_main.c`.
- `Tracks/`, `Sounds/` and `Bitmap/` are embedded via `EMBED`, read by name; reconfigure after adding a resource.
- `stuntcarracer_tests` supplies `stuntcarracer-{physics,commands,scene,race}`; digests are in `tests/data/golden/`.

## Rules

- **Keep the simulation's bits.** A seeded race replays to the digests in `tests/data/golden/`: keep the order and
  types of the arithmetic in `scr_game.c`, `scr_drive.c`, `scr_opponent.c` and `scr_track.c` (no reassociating, no
  `float` for a `double`), and `SCR_FP_OPTIONS` and MSVC's `/fp:precise` in `CMakeLists.txt`.
- **Replay digests exclude the finish coast** and are C-library-specific
  ([design.md](docs/design.md#simulation-and-input)).
- **Draw randomness from `scr_rand`** (seeded by `scr_srand`; MSVC's generator, in `scr_game.c`), never C's `rand`.
- **Reset every static** through its module's reset in `scr_game_reset_all(seed)`, and every race start through
  `StartGame`'s `ResetRaceStatics` (`race.replay_is_repeatable`, `race.restart_replays_fresh_race`).
- **Keep integer arithmetic integer:** its divisions truncate on purpose (`VCAR_WIDTH / 4` in `scr_view.c`). Use
  `fabs` on a double, never `abs`.
- **The view reads state and acts through `scr_game.h`;** simulation files depend on neither scene nor view headers.
- **Bump `g_trackRevision`** (`scr_game.c`) when the track changes, so that `OnFrameRender` rebuilds its vertices.
- **Call `state_changed()`** (`scr_main.c`) after changing the game: it refreshes the commands and draws again.
- **Keys:** `key_down` leaves Alt's chords to the window and offers a key to `scr_key_down` (1-8, S, Space, the
  arrows, Ctrl); a key it does not take runs its menu command (`scr_view_command_for_key`). S and Space in
  `kCommands` only label menu rows. A key pressed and released between two steps drives one step (`app.tapped`).
- **Keep `kCommands` in `SCR_CMD_*` order from 1:** `SetState` writes `states[id - 1]`. A command's `name` is what
  `run_command` takes, so renaming one breaks an agent's calls.
- **Painter's order lives in `scr_scene`**: keep the road uncullable and car shadows grouped with their cars
  ([design.md](docs/design.md#rendering)).
- **The projection is reversed-Z:** `scr_m4_perspective` maps the near plane to 1 and the far plane to 0.
- **Draw HUD text** through `scr_view.c`'s helpers, formatting into `HUD_LINE_CAP` buffers.
- **One thread runs everything:** no pool or locks, and tools never block.
- **Agent mode:** the tools are `kTools`, the commands' tiers are in `kCommands` (`game_exit` refused), and the race's
  description is `scr_describe`. Keep [docs/mcp.md](docs/mcp.md) in step ([apps](../dd/docs/apps.md#agent-mode)).
- **A window out of sight is silent** (`scr_app_init(!offscreen)`); without sound the title ends "(no sound)".
- **Render on the CPU by default** (`PF_RENDER_SOFTWARE_DEFAULT` in `main`; [apps](../dd/docs/apps.md#rendering)).
- **The sibling `../libdesktop` is built where there is one**; CI and a clone alone build the pin in
  `cmake/dd-dependencies.json`. Configure stops when either has no `libdesktop::draw`.
- Follow dd's shared [C, memory and test rules](../dd/README.md#the-documents).

## Boundaries

- **Always:** run `stuntcarracer-race` and `stuntcarracer-physics` after touching the simulation, and
  `stuntcarracer-agent` and `stuntcarracer-mcp` after touching a tool, a command or `scr_describe`.
- **Ask first:** changing a digest, the pin, `Tracks/`, `Sounds/` or `Bitmap/`, a command's `name`, or dd.h.
- **Never:** regenerate a digest to pass `race.golden_races`; find the arithmetic that moved it and restore it.
- **Never:** edit `include/dd.h` or `tests/dd_test.h` here; change dd's master and copy it out
  ([dd.h](../dd/docs/dd-h.md#changing-it)).
- **Never:** call C's `rand` or `malloc`; use `scr_rand` and the allocator the application provides.

## Before finishing

1. Build: `.\dd.ps1 build`. Warnings are errors (`dd_c_target`).
2. Test what the change touches: `.\dd.ps1 test-debug -R stuntcarracer-<suite>`; then `.\dd.ps1 test`.
3. Sanitizers, which CI does not run: `.\dd.ps1 asan`, and `./dd asan` on Linux or in WSL. Then `.\dd.ps1 fmt`.
4. Check that agent mode ran: CTest adds `stuntcarracer-agent` and `stuntcarracer-mcp` only where configure finds
   Python 3.9 or later. A change to the simulation passes `race.golden_races` with the digests as they are.
5. Report the commands you ran, what failed, and the platforms you did not check; macOS checks no digest.

## Documents

| Read | When |
| --- | --- |
| [docs/design.md](docs/design.md) | before changing stepping, replay, input or rendering |
| [docs/mcp.md](docs/mcp.md) | before changing a tool, a command's name or tier, or `scr_describe` |
| [README.md](README.md) | before changing the keys, the prerequisites or the licence |
| [../libdesktop/docs/mcp.md](../libdesktop/docs/mcp.md) | for the session's switches, tiers and generic tools |
| [../libdesktop/docs/ui.md](../libdesktop/docs/ui.md) | before changing the view, the canvas or the menus |
| [../dd/docs/apps.md](../dd/docs/apps.md) | before changing the view, the commands, agent mode or rendering |
| [../dd/docs/c.md](../dd/docs/c.md) | before writing C: the language, names, errors and warnings |
| [../dd/docs/memory.md](../dd/docs/memory.md) | before allocating |
| [../dd/docs/threads.md](../dd/docs/threads.md) | before moving work off the loop's thread |
| [../dd/docs/testing.md](../dd/docs/testing.md) | before adding a test |
| [../dd/docs/build.md](../dd/docs/build.md) | before changing CMake, the pin, the wrappers or the formatting |
| [../dd/docs/dd-h.md](../dd/docs/dd-h.md) | before touching `include/dd.h` |
