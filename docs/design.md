# Stunt Car Racer design

Libdesktop runs the window, menu and input loop. The game is a fixed-step simulation; its single canvas reads the
current state and projects a 3D scene into libdesktop's 2D draw list. Stepping, drawing and agent commands run on the
loop thread.

## Simulation and input

The window gathers held controls plus presses that occurred between steps, so a short tap still reaches the next
step. The game steps at 25 Hz at normal speed; the player and opponent update against the same track geometry. The
application step adds a 150-step coast after the finish, then leaves the result on screen. The underlying simulation
step has no coast logic, so golden replays do not depend on this presentation state.

A paused race holds everything a step moves: the car, the opponent, the render state and the camera. A race starts from
the state a fresh process has, whatever the race before left: every race's statics are reset (`ResetRaceStatics`), and
the car is placed on the crane (`scr_place_on_chains`), so a race started paused shows it there and its first step
drops it. The opponent's speed tables are set when the application starts and at each race start. The car-to-car bounce
is an intentional omission: nothing arms `collision_bounce_count`, in the C++ game the golden digests came from as in the
port, so its Y impulse stays zero.

The game's own seeded random generator and each module's reset let replays start from the same state in one process.
Preserve floating-point precision and evaluation order: Windows and glibc have separate golden digests, and other
C libraries skip the golden comparison rather than use another library's results. The repeatability test still
checks resets within a process, and `race.restart_replays_fresh_race` checks that a race started or restarted after
another replays as a fresh one.

## Rendering

Painting is read-only with respect to the simulation. A track revision causes the view to rebuild its cached
vertices; the rest of the frame uses the current camera, car and opponent state. The scene uses a reversed-Z
projection and orders its projected faces for drawing. A length of track is one solid group. A car and its shadow
share a nearest group. Keep the single-sided road uncullable; only convex car parts discard back faces.

The view submits the scene and HUD to the canvas recorder. Window paints use libdesktop's software renderer by
default, independently of the simulation.

## Where this lives

- `src/scr_main.c`: `app_step`, `key_down`, `field_heard` and the render configuration in `main`.
- `src/scr_game.c`: `scr_game_step`, `scr_app_step`, `scr_advance_frames` (the app's and the agent's stepping),
  `scr_game_reset_all`, `StartGame` and the track revision; `src/scr_drive.c`, `src/scr_opponent.c` and `src/scr_track.c`
  implement driving, opponent and track state.
- `src/scr_view.c`: `scr_view_paint` and `OnFrameRender`; `src/scr_scene.c`: projection, grouping and drawing.
- `tests/race_tests.c`: `golden_fixture_path` and `replay_is_repeatable`.
