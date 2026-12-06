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

            started = session.call("race_start", {"track": "Little Ramp", "wait_for_drop": True, "pause_after": True},
                                   check=True)["structuredContent"]
            check(started.get("screen") == "race" and started.get("paused") is True and
                  started.get("drop_start_done") is True,
                  f"race_start drops car on Little Ramp and pauses ({started.get('screen')}, speed={started.get('speed')})")
            check(len(started.get("upcoming_pieces", [])) == 3 and "road_x" in started,
                  "race_start returns road_x and 3 upcoming_pieces")

            stepped = session.call("race_step", {"accelerate": True, "boost": True, "frames": 25, "pause_after": True},
                                   check=True)["structuredContent"]
            check(stepped.get("speed", 0) > started.get("speed", 0) and stepped.get("paused") is True,
                  f"race_step accelerates car deterministically (speed {started.get('speed')} -> {stepped.get('speed')})")

            st = session.call("race_state", {}, check=True)["structuredContent"]
            check(st.get("speed") == stepped.get("speed"), "race_state matches frozen stepped telemetry")

            code = session.close()
            check(code == 0, f"session closes cleanly (exit code {code})")
    except (McpError, ToolError, ValueError, OSError) as e:
        check(False, f"Stunt Car Racer MCP session ran: {e}")

    print(f"{len(failures)} failed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
