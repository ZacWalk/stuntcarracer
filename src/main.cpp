// main.cpp — runs the game in a libdesktop ui::shell: its window and menu bar, its fixed-step loop and the
// keys the steps read, and a canvas the scene is drawn on.

#include "game_view.h"

#include "libdesktop/ui/shell.h"

#include <cstdarg>
#include <cstdio>
#include <cwchar>
#include <memory>
#include <stdexcept>

std::wstring format(const std::wstring_view fmt, ...)
{
	wchar_t buf[512];
	const std::wstring terminated(fmt);
	va_list args;
	va_start(args, fmt);
	const int written = std::vswprintf(buf, std::size(buf), terminated.c_str(), args);
	va_end(args);
	if (written < 0 || static_cast<size_t>(written) >= std::size(buf))
		throw std::runtime_error("Game text exceeds its formatting buffer.");
	return buf;
}

namespace
{
	// The game's window, by its id: GameClose, which the game calls apart from the shell, finds it as it closes it.
	ui::frame_id g_window = 0;

	class game_app final : public ui::shell
	{
	public:
		game_app() : shell(make_options()) {}

		static ui::shell_options make_options()
		{
			ui::shell_options options;
			options.title = GameWindowTitle(true);
			options.client_size = {WINDOW_WIDTH, WINDOW_HEIGHT};
			options.minimum_client = {320, 240};
			options.gpu = true;
			options.steps_per_second = AppStepsPerSecond();
			return options;
		}

		bool parse_command_line(const std::string_view command_line) override
		{
			for (const auto part : core::split(command_line, true))
			{
				if (core::icmp(part, "-test") == 0 || core::icmp(part, "/test") == 0)
				{
					return true;
				}
			}
			// -mcp serves the window to an agent, out of sight unless -mcp-ui:visible asks for it, and -tool: calls
			// one of its tools.
			const bool console = serve_agent(command_line);
			if (agent()) add_agent_tools(*agent());
			return console;
		}

		core::mcp::server_info agent_info() override
		{
			return {.name = "Stunt Car Racer",
			        .version = "1.0.0",
			        .instructions =
			            "Stunt Car Racer is a 3D elevated-track racing game (25 simulation steps/second). Use "
			            "race_start to pick a track and drop straight onto the starting line, race_step to drive "
			            "deterministically for N physics frames (pausing cleanly between calls so the car never flies "
			            "off the track while thinking), race_state to read detailed road position and upcoming "
			            "corners, command_list/command_run for menus (tracks, camera, speed, pause, restart), and "
			            "screenshot (with -mcp-allow:capture) to see the 3D view."};
		}

		std::vector<std::pair<std::string, std::string>> agent_help() override
		{
			return {
				{"overview",
			     "Driving Stunt Car Racer over MCP:\n"
			     "- race_start selects one of the 8 tracks (0..7 or name: Little Ramp, Stepping Stones, Hump Back, "
			     "Big Ramp, Ski Jump, Draw Bridge, High Jump, Roller Coaster), starts the race, settles the crane "
			     "drop, and pauses ready to drive.\n"
			     "- race_step advances N physics frames (25 Hz) with left/right/accelerate/brake/boost inputs and "
			     "pauses afterward (pause_after=true by default), returning full driving telemetry.\n"
			     "- race_state reads piece/segment, road_x vs road_width, touching_road, off_left/off_right, "
			     "heading_deg, speed, boost, damage, opponent_distance and the next 3 upcoming_pieces.\n"
			     "- command_run toggles view_outside_camera, game_pause, game_resume, game_restart_race, etc."},
			};
		}

		void add_agent_tools(ui::agent_host& host)
		{
			const auto telemetry_result = []
			{
				core::json::writer json;
				json.object();
				auto text = AppDescribeTelemetry(json);
				json.end_object();
				return core::mcp::structured_result(std::move(text), json.str());
			};

			{
				core::mcp::tool t;
				t.name = "race_state";
				t.title = "Read detailed car and track telemetry";
				t.description =
					"Returns the current screen, track, lap, speed, boost, damage, opponent distance, track piece/"
					"segment, lateral road_x vs road_width, touching_road/on_chains/off_left/off_right flags, "
					"heading_deg, and the next 3 upcoming track pieces.";
				t.input_schema = R"json({"type":"object","additionalProperties":false})json";
				t.annotations.read_only = true;
				t.handler = [telemetry_result](const core::mcp::call_ptr& call)
				{
					call->finish(telemetry_result());
				};
				host.add(std::move(t), ui::agent_tier::read, true);
			}

			{
				core::mcp::tool t;
				t.name = "race_start";
				t.title = "Start a race on a chosen track";
				t.description =
					"Selects one of the 8 tracks by index (0..7) or name (e.g. 'Little Ramp', 'Ski Jump', "
					"'Roller Coaster'), starts the race, optionally runs past the crane drop (wait_for_drop=true "
					"by default) and pauses ready for deterministic race_step driving (pause_after=true by default).";
				t.input_schema =
					R"json({"type":"object","properties":{"track":{"type":"string","description":"Track name (e.g. 'Little Ramp') or index '0'..'7' (default '0')"},"wait_for_drop":{"type":"boolean","description":"Advance past the crane drop so wheels touch the road (default true)"},"pause_after":{"type":"boolean","description":"Leave paused on the grid for race_step control (default true)"}},"additionalProperties":false})json";
				t.handler = [this, telemetry_result](const core::mcp::call_ptr& call)
				{
					const auto given = call->text("track", "0");
					int32_t track_id = -1;
					if (given.size() == 1 && given[0] >= '0' && given[0] <= '7')
					{
						track_id = given[0] - '0';
					}
					else
					{
						for (int32_t i = 0; i < NUM_TRACKS; ++i)
						{
							const auto name = core::utf16_to_utf8(std::wstring_view(GetTrackName(i)));
							if (core::icmp(name, given) == 0 || core::ifind(name, given) != std::string_view::npos)
							{
								track_id = i;
								break;
							}
						}
					}
					if (track_id < 0)
					{
						return call->finish(core::mcp::tool_result::error(
							std::format("Unknown track '{}': use 0..7 or a track name like Little Ramp.", given)));
					}
					if (!AppStartRace(track_id, call->flag("wait_for_drop", true), call->flag("pause_after", true)))
						return call->finish(core::mcp::tool_result::error("Could not start the race."));
					frame().invalidate();
					call->finish(telemetry_result());
				};
				host.add(std::move(t), ui::agent_tier::write, true);
			}

			{
				core::mcp::tool t;
				t.name = "race_step";
				t.title = "Step race physics deterministically";
				t.description =
					"Advances the race simulation by an exact number of fixed physics frames (25 Hz, 1..250, default 5) "
					"with the requested driving inputs held, then pauses (pause_after=true by default) and returns "
					"updated car/track telemetry.";
				t.input_schema =
					R"json({"type":"object","properties":{"frames":{"type":"integer","minimum":1,"maximum":250,"description":"Number of 25 Hz physics steps to run (default 5)"},"left":{"type":"boolean","description":"Steer left"},"right":{"type":"boolean","description":"Steer right"},"accelerate":{"type":"boolean","description":"Hold accelerator"},"brake":{"type":"boolean","description":"Hold brake"},"boost":{"type":"boolean","description":"Hold turbo boost (with accelerate)"},"pause_after":{"type":"boolean","description":"Pause after stepping so the car waits for the next call (default true)"}},"additionalProperties":false})json";
				t.handler = [this, telemetry_result](const core::mcp::call_ptr& call)
				{
					const int frames = static_cast<int>(call->number("frames").value_or(5));
					DrivingKeys input;
					input.left = call->flag("left", false);
					input.right = call->flag("right", false);
					input.up = call->flag("accelerate", false);
					input.down = call->flag("brake", false);
					input.ctrl = call->flag("boost", false);
					if (input.ctrl) input.up = true;

					GameSetPaused(false);
					for (int i = 0; i < frames; ++i) AppStep(input);
					GameSetPaused(call->flag("pause_after", true));
					frame().invalidate();
					call->finish(telemetry_result());
				};
				host.add(std::move(t), ui::agent_tier::write, true);
			}
		}

		// The self-tests, or a -tool: call.
		int run_console_mode() override { return agent() ? shell::run_console_mode() : AppRunTests(); }

		std::vector<ui::command_ptr> make_menus() override { return BuildGameMenu(); }

		// The session runs what the menus run, but Exit would end it: that is left to whoever watches a visible one.
		std::vector<ui::agent_command> agent_commands() override
		{
			auto commands = shell::agent_commands();
			for (auto& c : commands)
			{
				if (!c.command || c.command->id != IDM_EXIT) continue;
				c.need = ui::agent_tier::refused;
				c.why = "ends the session: close the session's input instead";
				c.user_may_run = true;
			}
			return commands;
		}

		std::string agent_view(core::json::writer& json, size_t) override { return AppDescribe(json); }

		ui::element_ptr make_content() override
		{
			return std::make_unique<ui::canvas_element>([](render::draw_context& dc, const core::recti bounds)
			{ AppDraw(dc, bounds); });
		}

		bool start(std::string_view) override
		{
			// A window nobody sees - an agent's session out of sight - is not heard either.
			if (!AppInit(!options().offscreen)) return false;
			AppViewInit();
			g_window = window().id();
			window().title(GameWindowTitle(g_soundAvailable));
			return true;
		}

		void step(double) override
		{
			// A tap between two steps still drives for one.
			const auto held = [this](const platform::key key)
			{
				return keys().held(key) || keys().pressed(key);
			};
			AppStep({held(platform::key::left), held(platform::key::right), held(platform::key::up),
			         held(platform::key::down), held(platform::key::control)});

			// The Speed menu changes the rate between steps.
			step_rate(AppStepsPerSecond());
		}

		bool key(const platform::key key, const platform::key_state keys) override
		{
			const auto is_driving_key = key == platform::key::left || key == platform::key::right ||
			                            key == platform::key::up || key == platform::key::down ||
			                            key == platform::key::control;
			const auto is_direct_game_key = (key >= platform::key::d1 && key <= platform::key::d8) ||
			                                key == platform::key::space || key == platform::key::s || is_driving_key;
			// The menus' keys reach here while their commands are disabled, and are still the game's.
			const auto is_menu_game_key = key == platform::key::escape || key == platform::key::f5 ||
			                              key == platform::key::f6 || key == platform::key::f7 ||
			                              key == platform::key::f9 || key == platform::key::f10 ||
			                              key == platform::key::p || key == platform::key::o ||
			                              key == platform::key::r || key == platform::key::z;

			// Alt+F4, Alt+Space and other system combinations belong to the native window.
			if (keys.alt) return false;

			// A held arrow keeps cycling tracks or scenery in the track menu, but a repeat must not toggle screens.
			if (keys.repeat)
			{
				if (is_driving_key) AppHandleKeyDown(key);
				return is_direct_game_key || is_menu_game_key;
			}

			if (is_direct_game_key)
			{
				AppHandleKeyDown(key);
				return true;
			}
			return is_menu_game_key;
		}

		void minimized() override { AppIdleMinimized(); }

		void stop() override
		{
			g_window = 0;
			AppViewShutdown();
			AppShutdown();
		}
	};
}

void GameClose()
{
	if (auto* const window = static_cast<ui::window_frame*>(ui::find_frame(g_window))) window->close();
}

int main(int argc, char** argv)
{
	return ui::run<game_app>("stuntcarracer", argc, argv);
}
