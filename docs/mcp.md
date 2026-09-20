# Stunt Car Racer MCP server

`stunt-car-racer-64 -mcp` serves Stunt Car Racer over the Model Context Protocol (MCP) on standard input and output,
so an agent can pick any of the eight tracks, drive deterministically a batch of steps at a time, paused between
calls, read the car's telemetry against the road and the corners ahead, and take screenshots. The protocol, the
switches, the generic tools, `-tool:` calls and the Python client are libdesktop's, in
[its docs/mcp.md](../../libdesktop/docs/mcp.md).

## Configuration

Register the Release build's executable as a stdio MCP server, by its absolute path: `exe\stunt-car-racer-64.exe` on
Windows, `exe/stunt-car-racer-64` on Linux and `exe/stunt-car-racer-64.app/Contents/MacOS/stunt-car-racer-64` on
macOS. Add `write` to drive the game and `capture` for screenshots.

**VS Code (`.vscode/mcp.json`):**

```json
{
  "servers": {
    "stuntcarracer": {
      "type": "stdio",
      "command": "C:\\path\\to\\stunt-car-racer-64.exe",
      "args": ["-mcp", "-mcp-allow:write,capture"]
    }
  }
}
```

**GitHub Copilot CLI (`%USERPROFILE%\.copilot\mcp-config.json`), Claude Desktop or Cursor:**

```json
{
  "mcpServers": {
    "stuntcarracer": {
      "type": "stdio",
      "command": "C:\\path\\to\\stunt-car-racer-64.exe",
      "args": ["-mcp", "-mcp-allow:write,capture"]
    }
  }
}
```

The window opens out of sight, where the game is silent. Pass `-mcp-ui:visible` to watch and hear the agent drive on
the desktop.

## Permission tiers

What each tier allows in Stunt Car Racer; libdesktop's generic tools keep
[their tiers](../../libdesktop/docs/mcp.md#what-a-session-may-do).

| Tier | Allows |
| --- | --- |
| (none) | `race_state` |
| `write` | `race_start`, `race_step`, and every [command](#commands) but `game_exit` |
| `capture` | `screenshot` |
| Refused | `game_exit`, which would end the session; the end of standard input ends it |

## The game's tools

Each tool's input schema, from `tools/list`, is its reference. Each answers with the telemetry `race_state` reads, as
JSON with a line of text that sums it up; until the game has started, each answers "The game is not ready."

**`race_state`** reads the telemetry:

- Always: `screen` (`track menu`, `preview`, `race` or `game over`), `track` once one is chosen, `track_id` and
  `paused`.
- In a race and at game over: `opponent`, `lap`, `speed`, `boost`, `damage`, `opponent_distance` and
  `outside_camera`, and `result`, `won` or `lost`, once the race is finished.
- The car against the road, in a race and at game over: `piece` of `piece_count`, `segment`, `road_x` across
  `road_width`, `touching_road`, `on_chains`, `drop_start_done`, `off_left`, `off_right`, `wheel_off_road` and
  `heading_deg`.
- `upcoming_pieces`, in a race and at game over: the piece the car is on and the next two, each with its `index`,
  `type` (`straight`, `diagonal`, `curve_right`, `curve_left` or `other`), `steering_amount` and `segments`.

**`race_start`** starts a race:

- `track`: `"0"` to `"7"`, or a track's full name in any case: Little Ramp, Stepping Stones, Hump Back, Big Ramp,
  Ski Jump, Draw Bridge, High Jump or Roller Coaster. `"0"` where it is not given.
- `seed`: from 0 to 4294967295. Given, it resets the whole game and seeds its random numbers, which choose the
  opponent, so the same seed and the same steps replay the same race.
- `wait_for_drop` (true): steps past the crane's drop, so the race starts with the car on the road. Without it the car
  waits on the crane until the race runs, or, paused, until `race_step` drops it.
- `pause_after` (true): leaves the race paused, ready for `race_step`.

**`race_step`** drives the race on:

- `frames` (5; the whole numbers from 1 to 250; anything else is refused): the simulation's steps to run, each 1/25 s
  of the race. It stops early at game over.
- `left`, `right`, `accelerate`, `brake` and `boost`: the controls held through the steps; `boost` accelerates too.
- `pause_after` (true): pauses a race in progress after the steps, to wait for the next call.

Without a race running, `race_step` answers "No race in progress. Use race_start first." Once the race is finished
the telemetry holds `result`, and 150 steps later, six seconds of the race, `screen` is `game over`. From there
`race_start`, or `game_restart_race` by `run_command`, races again.

`help` gives the game's own overview of driving it, and a `snapshot` holds the race's description as a line of text.

## Commands

`run_command` takes a command by its name. Each is at `write` but `game_exit`, which is refused. By menu:

- Game: `game_start_race`, `game_restart_race`, `game_back_to_menu`, `game_pause`, `game_resume`, `game_reverse_car`
  and `game_exit`.
- Track: `track_little_ramp`, `track_stepping_stones`, `track_hump_back`, `track_big_ramp`, `track_ski_jump`,
  `track_draw_bridge`, `track_high_jump` and `track_roller_coaster`.
- View: `view_outside_camera`, `view_show_stats` and `view_scenery_1` to `view_scenery_5`.
- Speed: `speed_increase_speed` and `speed_decrease_speed`, the steps run a second.
- Debug: `debug_pause_player` and `debug_pause_opponent`.

## Example: drive a track a few steps at a time

1. Call `race_start` with `track` `"Little Ramp"` and `seed` 7. The same seed and the same steps replay the race.
2. Call `race_step` with `accelerate` and `frames` 5 again and again, reading `road_x`, `upcoming_pieces` and `speed`:
   steer `left` or `right` as `road_x` drifts or a curve comes, and hold `boost` on a straight.
3. Call `run_command` with `{"command": "view_outside_camera"}`, then `screenshot`, to see the car on the track.

## Testing

```powershell
.\dd.ps1 test-debug -R "stuntcarracer-(agent|mcp)"
```

CTest adds both tests only where configure finds Python 3.9 or later. `stuntcarracer-agent` is libdesktop's smoke
test of any application's session. `stuntcarracer-mcp` ([tests/test_mcp_session.py](../tests/test_mcp_session.py))
runs a session out of sight and checks:

- the server's name and instructions, and the game's three tools;
- `race_step` refused on the track menu, and `race_start` refusing a track name that is not whole;
- Alt+T opening the Track menu;
- a seeded race on Little Ramp started, stepped, read and replayed to the same telemetry;
- `race_step` and `race_start` refusing a frame count or seed that is not a whole number in range, the race unchanged;
- a race started without its drop, paused, with its car on the crane;
- the race's description in a `snapshot`, `view_outside_camera` run and `game_exit` refused;
- a whole race to game over, `race_step` refused there, and `game_restart_race` racing again;
- the session ending with exit code 0, and a session without `write` refused `run_command`.
