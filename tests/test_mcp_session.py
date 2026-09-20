#!/usr/bin/env python3
"""End-to-end headless MCP session test for Stunt Car Racer: exercises race_start, race_step deterministic driving,
and race_state telemetry."""

import sys

sys.dont_write_bytecode = True


def main():
    if len(sys.argv) < 3:
        print("usage: test_mcp_session.py <libdesktop_tools_dir> <stuntcarracer_exe>", file=sys.stderr)
        return 2

    tools_dir, exe = sys.argv[1], sys.argv[2]
    sys.path.insert(0, tools_dir)
    from mcp_client import McpError, Session, ToolError  # noqa: E402

    failures = []

    def check(ok, what):
        print(("PASS  " if ok else "FAIL  ") + what, flush=True)
        if not ok:
            failures.append(what)

    try:
        with Session(exe, allow="write,capture", timeout=60) as session:
            info = session.server.get("serverInfo", {})
            check(info.get("name") == "Stunt Car Racer", f"serverInfo names Stunt Car Racer ({info.get('name')})")
            check("race_step" in session.server.get("instructions", ""), "instructions describe Stunt Car Racer tools")

            tools = set(session.tools())
            expected = {"race_state", "race_start", "race_step"}
            check(expected.issubset(tools), f"Stunt Car Racer tools offered ({sorted(expected & tools)})")

            menu = session.call("race_state", check=True)["structuredContent"]
            refused_step = session.call("race_step", {"frames": 1})
            check(refused_step.get("isError") and session.call("race_state", check=True)["structuredContent"] == menu,
                  "race_step refuses the track menu without changing it")
            for name in ("", "Ramp"):
                check(session.call("race_start", {"track": name}).get("isError"),
                      f"race_start refuses incomplete track names ({name!r})")

            session.call("keys", {"keys": ["alt+t"]}, check=True)
            nodes = session.call("snapshot", check=True)["structuredContent"]["nodes"]
            check(any(node.get("name") == "Track" and node.get("state", 0) & 256 for node in nodes),
                  "Alt+T opens the Track menu with the game canvas focused")
            session.call("keys", {"keys": ["escape", "escape"]}, check=True)

            options = {"track": "little ramp", "wait_for_drop": True, "pause_after": True, "seed": 7}
            drive = {"accelerate": True, "boost": True, "frames": 25, "pause_after": True}
            started = session.call("race_start", options, check=True)["structuredContent"]
            check(started.get("screen") == "race" and started.get("paused") is True and
                  started.get("drop_start_done") is True,
                  f"race_start drops car on Little Ramp and pauses ({started.get('screen')}, speed={started.get('speed')})")
            check(len(started.get("upcoming_pieces", [])) == 3 and "road_x" in started,
                  "race_start returns road_x and 3 upcoming_pieces")

            before = session.call("race_state", check=True)["structuredContent"]
            refused_frames = [session.call("race_step", {"frames": n}) for n in (0, 251, 2.5, 1e300, -1e300)]
            check(all(r.get("isError") for r in refused_frames) and
                  session.call("race_state", check=True)["structuredContent"] == before,
                  "race_step refuses frames outside the whole numbers 1 to 250 without stepping")
            refused_seeds = [session.call("race_start", {"track": "little ramp", "seed": n})
                             for n in (-1, 4294967296, 1.5, 1e300)]
            check(all(r.get("isError") for r in refused_seeds) and
                  session.call("race_state", check=True)["structuredContent"] == before,
                  "race_start refuses seeds outside the whole numbers 0 to 4294967295 without restarting")

            stepped = session.call("race_step", drive, check=True)["structuredContent"]
            check(stepped.get("speed", 0) > started.get("speed", 0) and stepped.get("paused") is True,
                  f"race_step accelerates car deterministically (speed {started.get('speed')} -> {stepped.get('speed')})")

            st = session.call("race_state", {}, check=True)["structuredContent"]
            check(st.get("speed") == stepped.get("speed"), "race_state matches frozen stepped telemetry")
            nodes = session.call("snapshot", check=True)["structuredContent"]["nodes"]
            check(any(node.get("role") == "text" and node.get("name", "").startswith("race: Little Ramp")
                      for node in nodes), "the race summary is exposed as accessible text")

            replay_start = session.call("race_start", options, check=True)["structuredContent"]
            replay_step = session.call("race_step", drive, check=True)["structuredContent"]
            check(started == replay_start and stepped == replay_step, "the seed replays complete race telemetry")

            largest = session.call("race_start", {"track": "0", "seed": 4294967295}, check=True)["structuredContent"]
            check(largest.get("screen") == "race", "race_start takes the largest seed")
            crane = session.call("race_start", {"track": "little ramp", "wait_for_drop": False, "pause_after": True},
                                 check=True)["structuredContent"]
            check(crane.get("paused") is True and crane.get("on_chains") is True and
                  crane.get("drop_start_done") is False and crane.get("touching_road") is False,
                  "race_start without the drop leaves the car on its crane, paused")

            camera = session.call("run_command", {"command": "view_outside_camera"}, check=True)
            st = session.call("race_state", check=True)["structuredContent"]
            check(not camera.get("isError") and st.get("outside_camera") is True,
                  "the documented run_command tool toggles the camera")
            check(session.call("run_command", {"command": "game_exit"}).get("isError"),
                  "the agent cannot run Exit")

            st = session.call("race_start", {"track": "0", "seed": 7}, check=True)["structuredContent"]
            for _ in range(24):
                st = session.call("race_step", {"frames": 250}, check=True)["structuredContent"]
                if st.get("screen") == "game over":
                    break
            check(st.get("screen") == "game over" and st.get("result") == "lost" and st.get("paused") is False,
                  "the opponent completes a race and stepping stops at the results screen")
            nodes = session.call("snapshot", check=True)["structuredContent"]["nodes"]
            check(any(node.get("role") == "text" and "race lost" in node.get("name", "") for node in nodes),
                  "the result is included in the accessible race summary")
            check(session.call("race_step", {"frames": 1}).get("isError") and
                  session.call("race_state", check=True)["structuredContent"] == st,
                  "race_step leaves the results screen unchanged")
            session.call("run_command", {"command": "game_restart_race"}, check=True)
            restarted = session.call("race_state", check=True)["structuredContent"]
            check(restarted.get("screen") == "race" and restarted.get("track") == "Little Ramp" and
                  "result" not in restarted, "restart clears the result and keeps the track")

            code = session.close()
            check(code == 0, f"session closes cleanly (exit code {code})")
        with Session(exe, timeout=60) as read_only:
            check(read_only.call("run_command", {"command": "view_show_stats"}).get("isError"),
                  "run_command requires the write tier")
    except (McpError, ToolError, ValueError, OSError) as e:
        check(False, f"Stunt Car Racer MCP session ran: {e}")

    print(f"{len(failures)} failed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
