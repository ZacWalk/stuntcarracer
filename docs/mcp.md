# Stunt Car Racer MCP server

`stunt-car-racer-64 -mcp` serves Stunt Car Racer over the Model Context Protocol
(MCP) on stdin and stdout so an agent can pick any of the eight elevated tracks,
drive deterministically frame-by-frame without flying off the track between
turns, read live car/road/corner telemetry and take 3D screenshots. The shared
protocol, switches, generic window tools, `-tool:` mode and Python client belong
to [libdesktop's docs/mcp.md](https://github.com/ZacWalk/libdesktop/blob/main/docs/mcp.md).

## Configuration

Register `stunt-car-racer-64.exe` (or `./exe/stunt-car-racer-64` on Linux/macOS)
as a stdio MCP server. Add `write` for `race_start`, `race_step` and `ui_input`,
and `capture` for screenshots.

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

By default the window runs out of sight and muted. Pass `-mcp-ui:visible` to
watch the agent drive live on the desktop.

## Permission tiers

| Tier | Allows in Stunt Car Racer |
|------|---------------------------|
| (none) | `status`, `help`, `ui_state`, `ui_controls`, `command_list`, `command_run` (Track/Scenery/Camera/Speed/Pause/Restart), `race_state`, `diagnostics`, `log_read` |
| `write` | `race_start`, `race_step`, `ui_act`, `ui_input` |
| `capture` | `screenshot` |
| Refused | `game_exit` (left to a user watching `-mcp-ui:visible`; close stdin to end the session) |

## Application tools

| Tool | Tier | Purpose |
|------|------|---------|
| `race_state` | `read` | Detailed driving telemetry: `screen`, `track`, `track_id`, `paused`, `lap`, `speed`, `boost`, `damage`, `opponent`, `opponent_distance`, `piece`/`piece_count`/`segment`, lateral `road_x`/`road_width`, `touching_road`, `on_chains`, `off_left`/`off_right`, `heading_deg` and `upcoming_pieces` |
| `race_start` | `write` | Selects a track (`0`–`7` or name: Little Ramp, Stepping Stones, Hump Back, Big Ramp, Ski Jump, Draw Bridge, High Jump, Roller Coaster), starts the race, settles the crane drop (`wait_for_drop=true`) and pauses ready to drive (`pause_after=true`) |
| `race_step` | `write` | Advances `frames` (1–250, default 5) fixed 25 Hz physics steps with `{left, right, accelerate, brake, boost}`, pauses cleanly afterward (`pause_after=true`), and returns updated telemetry |

## Example workflows

**Drive a track turn-by-turn with deterministic physics:**

1. Call `race_start` (`track="Little Ramp"`).
2. Loop calling `race_step` (`accelerate=true, frames=5`) while reading `road_x`, `upcoming_pieces` and `speed` (steer `left`/`right` when `road_x` drifts or curves approach, and `boost=true` on straight ramps).
3. Call `command_run view_outside_camera` and `screenshot` to inspect the car on the track.

## Testing

```powershell
.\dd.ps1 test -L headless               # runs stuntcarracer_unit, stuntcarracer_selftest, stuntcarracer-agent and stuntcarracer-mcp
```

`stuntcarracer-agent` runs libdesktop's smoke test and `stuntcarracer-mcp`
([tests/test_mcp_session.py](../tests/test_mcp_session.py)) exercises
`race_start`, `race_step` and `race_state` headlessly.
