/* Stunt Car Racer - the application: its window, the one view in it - the menu bar over the canvas the game paints -
   the fixed step that runs the game and the keys it reads, and the agent's tools over the race. */
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "libdesktop/base.h"
#include "libdesktop/platform/app.h"
#include "libdesktop/platform/input.h"
#include "libdesktop/platform/window.h"
#include "libdesktop/sys/heap.h"
#include "libdesktop/sys/resources.h"
#include "libdesktop/text/json_write.h"
#include "libdesktop/ui/agent.h"
#include "libdesktop/ui/command.h"
#include "libdesktop/ui/controls.h"
#include "libdesktop/ui/def.h"
#include "libdesktop/ui/event.h"
#include "libdesktop/ui/types.h"
#include "libdesktop/ui/window.h"

#include "scr_game.h"
#include "scr_view.h"

enum
{
	SCR_WINDOW_KEY = 1, /* the window's key: the number the platform's calls name it by */
	SCR_SLOT_FIELD = 1, /* the window's one slot, which the field's view fills */
	SCR_FIELD_MENU_BAR = 1,
	SCR_FIELD_CANVAS = 2, /* the canvas the game paints, in the field's view */
	SCR_TEXT_CAP = 8192,  /* the text of a reply: the race, its telemetry */
	SCR_MIN_W = 320,
	SCR_MIN_H = 240,
	SCR_TRACK_NAME_CAP = 64,
	SCR_MAX_FRAMES = 250, /* the most steps one race_step runs */
};

/* The window's one view: a column holding the menu bar and the canvas the game paints under it. */
typedef struct scr_field_view
{
	ui_view view;
	ui_box_state root;
	ui_menu_bar_state bar;
	ui_canvas_state canvas;
} scr_field_view;

typedef struct scr_app
{
	scr_field_view field;
	bool ready; /* the game and its view are made, so the window and the agent may read them */
	/* The driving keys pressed since the last step: a tap between two steps still drives for one. */
	scr_keys tapped;
	double step_rate;
	char text[SCR_TEXT_CAP];
} scr_app;

static scr_app app;

static dd_string text_of(const size_t length)
{
	const size_t n = length < sizeof app.text ? length : sizeof app.text - 1;
	return dd_string_make((const uint8_t*)app.text, n);
}

/* After whatever may have changed the game - a step, a key, a command, a tool - the commands' states follow it and the
   canvas is drawn again. */
static void state_changed(void)
{
	ui_window* w = pf_window_ui(SCR_WINDOW_KEY);
	if (w != NULL && scr_view_refresh_commands())
	{
		ui_commands_changed(w);
	}
	if (ui_view_shown(&app.field.view))
	{
		ui_update(&app.field.view, SCR_FIELD_CANVAS);
	}
}

/* ---- The field: the menu bar and the canvas --------------------------------------------------------------------- */

static void note_tap(const uint16_t key)
{
	switch (key)
	{
	case UI_KEY_LEFT: app.tapped.left = true; break;
	case UI_KEY_RIGHT: app.tapped.right = true; break;
	case UI_KEY_UP: app.tapped.up = true; break;
	case UI_KEY_DOWN: app.tapped.down = true; break;
	case UI_KEY_CONTROL: app.tapped.ctrl = true; break;
	default: break;
	}
}

/* A key the canvas has, before the commands see it: the game's own first, then the menus' keys, which run their
   commands where they are enabled and are still the game's where they are not. */
static uint32_t key_down(const ui_view* view, const uint16_t key, const uint16_t mods, const uint16_t via)
{
	/* Alt+F4, Alt+Space and the other system chords belong to the window. */
	if ((mods & UI_MOD_ALT) != 0)
	{
		return UI_DEFAULT;
	}
	const bool repeat = (mods & UI_MOD_REPEAT) != 0;
	if (!repeat)
	{
		note_tap(key);
	}
	if (scr_key_down((uint32_t)key | ((uint32_t)mods & (uint32_t)UI_MOD_REPEAT)))
	{
		state_changed();
		return UI_DONE;
	}
	const uint32_t command = scr_view_command_for_key(key);
	if (command == 0)
	{
		return UI_DEFAULT;
	}
	if (!repeat && view->window != NULL)
	{
		(void)ui_command_run(view->window, command, 0, via);
	}
	return UI_DONE;
}

static uint32_t run_command(const uint32_t id)
{
	if (scr_view_run_command(id))
	{
		state_changed();
		return UI_DONE;
	}
	if (id == SCR_CMD_EXIT)
	{
		(void)pf_window_close(SCR_WINDOW_KEY);
		return UI_DONE;
	}
	return UI_DEFAULT;
}

/* What the canvas shows, for the agent and a screen reader: the race, in words. */
static uint32_t answer_snapshot(ui_reply* reply)
{
	static uint8_t json_storage[SCR_TEXT_CAP];
	size_t length = 0;
	if (app.ready)
	{
		txt_json_writer json;
		txt_json_writer_init(&json, dd_slice_u8_make(json_storage, sizeof json_storage));
		txt_json_writer_object(&json);
		length = scr_describe(&json, false, app.text, sizeof app.text);
		txt_json_writer_end_object(&json);
	}
	ui_access_node node;
	memset(&node, 0, sizeof node);
	node.key = 1;
	node.name = length != 0 ? text_of(length) : dd_string_cstr("Stunt Car Racer");
	node.bounds.width = app.field.canvas.control.bounds.width;
	node.bounds.height = app.field.canvas.control.bounds.height;
	node.role = UI_ROLE_TEXT;
	node.parent = UINT32_MAX;
	(void)ui_reply_node(reply, &node);
	return UI_ANSWERED;
}

static uint32_t field_heard(void* ctx, ui_view* view, const ui_event* e, ui_reply* reply)
{
	(void)ctx;
	switch (e->type)
	{
	case UI_EV_OPENED: (void)ui_focus(view, SCR_FIELD_CANVAS); return UI_DONE;
	case UI_EV_PAINT:
		if (app.ready)
		{
			scr_view_paint(e->in.paint.rec, e->in.paint.pixels);
		}
		else
		{
			draw_list_fill_rect(e->in.paint.rec, e->in.paint.pixels, draw_color_rgba8(0, 0, 0, 255));
		}
		return UI_DONE;
	case UI_EV_KEY:
		if (e->in.input.kind == (uint16_t)UI_IN_KEY_DOWN)
		{
			return key_down(view, e->in.input.key, e->in.input.mods, e->via);
		}
		return UI_DEFAULT;
	case UI_EV_COMMAND: return run_command(e->id);
	case UI_Q_SNAPSHOT: return answer_snapshot(reply);
	default: return UI_DEFAULT;
	}
}

static const ui_def kFieldDef[] = {
	{.kind = UI_COLUMN, .children = 2, .state = offsetof(scr_field_view, root)},
	{.kind = UI_MENU_BAR, .id = SCR_FIELD_MENU_BAR, .state = offsetof(scr_field_view, bar), .group = SCR_MENU_BAR},
	{.kind = UI_CANVAS,
     .id = SCR_FIELD_CANVAS,
     .grow = 1,
     .state = offsetof(scr_field_view, canvas),
     .text = DD_STR("Stunt Car Racer"),
     .flags = UI_FOCUSABLE},
};

static const ui_slot kSlots[] = {
	{.slot = SCR_SLOT_FIELD, .dock = UI_FILL},
};

static dd_status show_field(void)
{
	ui_window* w = pf_window_ui(SCR_WINDOW_KEY);
	if (w == NULL)
	{
		return DD_NOT_FOUND;
	}
	ui_window_set_slots(w, (ui_slot_list){kSlots, sizeof kSlots / sizeof kSlots[0]});
	scr_field_view* v = &app.field;
	memset(v, 0, sizeof *v);
	v->view.def = kFieldDef;
	v->view.count = (uint32_t)(sizeof kFieldDef / sizeof kFieldDef[0]);
	v->view.size = (uint32_t)sizeof *v;
	v->view.name = dd_string_cstr("field");
	/* Every key while the canvas has the keyboard: F10 is the game's, not the menu bar's. */
	v->canvas.wants = (uint32_t)(UI_CANVAS_KEYS | UI_CANVAS_POINTER | UI_CANVAS_SNAPSHOT);
	const dd_status status = ui_window_set_view(w, SCR_SLOT_FIELD, &v->view, field_heard, &app);
	if (status == DD_OK)
	{
		ui_window_set_focus(w, &v->view);
	}
	return status;
}

/* ---- The step ---------------------------------------------------------------------------------------------------- */

static bool held(const uint16_t key, const bool tapped)
{
	return pf_key_down(key) || tapped;
}

static void app_step(void* context)
{
	(void)context;
	if (!app.ready)
	{
		return;
	}
	pf_window_info info;
	if (pf_window_get(SCR_WINDOW_KEY, &info) == DD_OK && info.minimised)
	{
		/* The race stands still while minimised, and its engine must not go on droning. */
		scr_idle_minimized();
		memset(&app.tapped, 0, sizeof app.tapped);
		return;
	}
	scr_keys keys;
	keys.left = held(PF_KEY_LEFT, app.tapped.left);
	keys.right = held(PF_KEY_RIGHT, app.tapped.right);
	keys.up = held(PF_KEY_UP, app.tapped.up);
	keys.down = held(PF_KEY_DOWN, app.tapped.down);
	keys.ctrl = held(PF_KEY_CONTROL, app.tapped.ctrl);
	memset(&app.tapped, 0, sizeof app.tapped);
	(void)scr_advance_frames(1, &keys);

	/* The Speed menu changes the rate between steps. */
	const double rate = scr_steps_per_second();
	if (rate != app.step_rate)
	{
		app.step_rate = rate;
		(void)pf_step_rate(rate);
	}
	state_changed();
}

/* ---- The agent's tools ------------------------------------------------------------------------------------------- */

static void reply_telemetry(ui_agent_result* result)
{
	txt_json_writer* json = ui_agent_result_json(result);
	txt_json_writer_object(json);
	const size_t length = scr_describe(json, true, app.text, sizeof app.text);
	txt_json_writer_end_object(json);
	ui_agent_result_say(result, text_of(length));
}

static bool game_ready(ui_agent_result* result)
{
	if (!app.ready)
	{
		ui_agent_result_fail(result, dd_string_cstr("The game is not ready."));
	}
	return app.ready;
}

static char lower_ascii(const char c)
{
	return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

/* Whether v is a whole number from min to max: NaN, an infinity and a fraction are refused, so converting v to an integer
   of that range cannot overflow. */
static bool whole_in_range(const double v, const double min, const double max)
{
	return v >= min && v <= max && floor(v) == v;
}

/* Track names match in full, without regard to ASCII case. */
static bool name_matches(const char* name, const dd_string given)
{
	const size_t n = strlen(name);
	if (given.len != n)
	{
		return false;
	}
	for (size_t i = 0; i < n; ++i)
	{
		if (lower_ascii(name[i]) != lower_ascii((char)given.p[i]))
		{
			return false;
		}
	}
	return true;
}

static void tool_race_state(void* context, ui_agent_call* call)
{
	(void)context;
	ui_agent_result* result = ui_agent_call_result(call);
	if (!game_ready(result))
	{
		return;
	}
	reply_telemetry(result);
}

static void tool_race_start(void* context, ui_agent_call* call)
{
	(void)context;
	ui_agent_result* result = ui_agent_call_result(call);
	if (!game_ready(result))
	{
		return;
	}
	const dd_string given = ui_agent_arg_text(call, dd_string_cstr("track"), dd_string_cstr("0"));
	int32_t track_id = -1;
	if (given.len == 1 && given.p[0] >= '0' && given.p[0] <= '7')
	{
		track_id = given.p[0] - '0';
	}
	else
	{
		for (int32_t i = 0; i < NUM_TRACKS; ++i)
		{
			if (name_matches(scr_track_name(i), given))
			{
				track_id = i;
				break;
			}
		}
	}
	if (track_id < 0)
	{
		char message[SCR_TRACK_NAME_CAP + 96];
		const int shown = given.len < SCR_TRACK_NAME_CAP ? (int)given.len : SCR_TRACK_NAME_CAP;
		(void)snprintf(message, sizeof message, "Unknown track '%.*s': use 0..7 or a track name like Little Ramp.",
		               shown, given.len != 0 ? (const char*)given.p : "");
		ui_agent_result_fail(result, dd_string_cstr(message));
		return;
	}
	double seed = 0.0;
	const bool seeded = ui_agent_arg_number(call, dd_string_cstr("seed"), &seed);
	if (seeded && !whole_in_range(seed, 0.0, (double)UINT32_MAX))
	{
		ui_agent_result_fail(result, dd_string_cstr("seed must be a whole number from 0 to 4294967295."));
		return;
	}
	if (seeded)
	{
		scr_game_reset_all((uint32_t)seed);
	}
	memset(&app.tapped, 0, sizeof app.tapped);
	if (!scr_start_race(track_id, ui_agent_arg_flag(call, dd_string_cstr("wait_for_drop"), true),
	                    ui_agent_arg_flag(call, dd_string_cstr("pause_after"), true)))
	{
		ui_agent_result_fail(result, dd_string_cstr("Could not start the race."));
		return;
	}
	state_changed();
	reply_telemetry(result);
}

static void tool_race_step(void* context, ui_agent_call* call)
{
	(void)context;
	ui_agent_result* result = ui_agent_call_result(call);
	if (!game_ready(result))
	{
		return;
	}
	if (scr_view_state().mode != GAME_IN_PROGRESS)
	{
		ui_agent_result_fail(result, dd_string_cstr("No race in progress. Use race_start first."));
		return;
	}
	double frames = 5.0;
	if (ui_agent_arg_number(call, dd_string_cstr("frames"), &frames) && !whole_in_range(frames, 1.0, SCR_MAX_FRAMES))
	{
		ui_agent_result_fail(result, dd_string_cstr("frames must be a whole number from 1 to 250."));
		return;
	}
	scr_keys input;
	input.left = ui_agent_arg_flag(call, dd_string_cstr("left"), false);
	input.right = ui_agent_arg_flag(call, dd_string_cstr("right"), false);
	input.up = ui_agent_arg_flag(call, dd_string_cstr("accelerate"), false);
	input.down = ui_agent_arg_flag(call, dd_string_cstr("brake"), false);
	input.ctrl = ui_agent_arg_flag(call, dd_string_cstr("boost"), false);
	if (input.ctrl)
	{
		input.up = true;
	}

	scr_game_set_paused(false);
	(void)scr_advance_frames((int32_t)frames, &input);
	if (scr_view_state().mode == GAME_IN_PROGRESS)
	{
		scr_game_set_paused(ui_agent_arg_flag(call, dd_string_cstr("pause_after"), true));
	}
	state_changed();
	reply_telemetry(result);
}

static void agent_update(void* context)
{
	(void)context;
	if (app.ready)
	{
		state_changed();
	}
}

static void agent_view(void* context, ui_agent_out* out, size_t listed)
{
	(void)context;
	(void)listed;
	if (!app.ready)
	{
		return;
	}
	const size_t length = scr_describe(out->json, false, app.text, sizeof app.text);
	ld_string_buf_add(out->text, text_of(length));
}

static const ui_agent_topic kTopics[] = {
	{DD_STR("overview"),
     DD_STR("Driving Stunt Car Racer over MCP:\n"
            "- race_start selects one of the 8 tracks (0..7 or name: Little Ramp, Stepping Stones, Hump Back, "
            "Big Ramp, Ski Jump, Draw Bridge, High Jump, Roller Coaster), starts the race, settles the crane drop, "
            "and pauses ready to drive.\n"
            "- race_step advances N physics frames (25 Hz) with left/right/accelerate/brake/boost inputs and "
            "pauses afterward (pause_after=true by default), returning full driving telemetry.\n"
            "- race_state reads piece/segment, road_x vs road_width, touching_road, off_left/off_right, "
            "heading_deg, speed, boost, damage, opponent_distance and the next 3 upcoming_pieces.\n"
            "- Supply a seed to race_start to replay the same race. Use run_command for menus, e.g. "
            "view_outside_camera, game_pause, game_resume and game_restart_race.")},
};

static const ui_agent_tool kTools[] = {
	{DD_STR("race_state"), DD_STR("Read detailed car and track telemetry"),
     DD_STR("Returns the current screen, track, lap, speed, boost, damage, opponent distance, track piece/segment, "
            "lateral road_x vs road_width, touching_road/on_chains/off_left/off_right flags, heading_deg, and the "
            "next 3 upcoming track pieces."),
     DD_STR("{\"type\":\"object\",\"additionalProperties\":false}"), DD_STR(""), UI_AGENT_TIER_READ,
     UI_AGENT_TOOL_READ_ONLY | UI_AGENT_TOOL_NEEDS_WINDOW, tool_race_state, NULL},
	{DD_STR("race_start"), DD_STR("Start a race on a chosen track"),
     DD_STR("Selects one of the 8 tracks by index (0..7) or name (e.g. 'Little Ramp', 'Ski Jump', 'Roller Coaster'), "
            "starts the race, optionally runs past the crane drop (wait_for_drop=true by default) and pauses ready "
            "for deterministic race_step driving (pause_after=true by default)."),
     DD_STR("{\"type\":\"object\",\"properties\":{\"track\":{\"type\":\"string\",\"description\":\"Track name (e.g. "
            "'Little Ramp') or index '0'..'7' (default '0')\"},\"wait_for_drop\":{\"type\":\"boolean\","
            "\"description\":\"Advance past the crane drop so wheels touch the road (default true)\"},"
            "\"seed\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":4294967295,"
            "\"description\":\"Reset the simulation to this seed for repeatable races (optional)\"},"
            "\"pause_after\":{\"type\":\"boolean\",\"description\":\"Leave paused on the grid for race_step control "
            "(default true)\"}},\"additionalProperties\":false}"),
     DD_STR(""), UI_AGENT_TIER_WRITE, UI_AGENT_TOOL_NEEDS_WINDOW, tool_race_start, NULL},
	{DD_STR("race_step"), DD_STR("Step race physics deterministically"),
     DD_STR("Advances an active race by the requested number of fixed physics frames (25 Hz, 1..250, default 5), "
            "or stops at game over. Otherwise pauses (pause_after=true by default) and returns updated "
            "car/track telemetry."),
     DD_STR("{\"type\":\"object\",\"properties\":{\"frames\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":250,"
            "\"description\":\"Number of 25 Hz physics steps to run (default 5)\"},\"left\":{\"type\":\"boolean\","
            "\"description\":\"Steer left\"},\"right\":{\"type\":\"boolean\",\"description\":\"Steer right\"},"
            "\"accelerate\":{\"type\":\"boolean\",\"description\":\"Hold accelerator\"},\"brake\":{\"type\":"
            "\"boolean\",\"description\":\"Hold brake\"},\"boost\":{\"type\":\"boolean\",\"description\":\"Hold "
            "turbo boost (with accelerate)\"},\"pause_after\":{\"type\":\"boolean\",\"description\":\"Pause after "
            "stepping so the car waits for the next call (default true)\"}},\"additionalProperties\":false}"),
     DD_STR(""), UI_AGENT_TIER_WRITE, UI_AGENT_TOOL_NEEDS_WINDOW, tool_race_step, NULL},
};

static const ui_agent_app kAgent = {
	.ctx = NULL,
	.name = DD_STR("Stunt Car Racer"),
	.version = DD_STR("1.1.0"),
	.instructions = DD_STR(
		"Stunt Car Racer is a 3D elevated-track racing game (25 simulation steps/second). Use race_start to pick a "
		"track and drop straight onto the starting line, race_step to drive deterministically for N physics frames "
		"(pausing cleanly between calls so the car never flies off the track while thinking), race_state to read "
		"detailed road position and upcoming corners, and run_command for menus (tracks, camera, speed, "
		"pause, restart), and screenshot (with -mcp-allow:capture) to see the 3D view."),
	.topics = kTopics,
	.topic_count = sizeof kTopics / sizeof kTopics[0],
	.tools = kTools,
	.tool_count = sizeof kTools / sizeof kTools[0],
	.update = agent_update,
	.view = agent_view,
};

/* ---- The application --------------------------------------------------------------------------------------------- */

/* The tracks' Amiga data, embedded by the build under their file names, in the game's track order. */
static void register_tracks(void)
{
	static const char* const kTrackFiles[NUM_TRACKS] = {
		"LittleRamp.bin", "SteppingStones.bin", "HumpBack.bin", "BigRamp.bin",
		"SkiJump.bin",    "DrawBridge.bin",     "HighJump.bin", "RollerCoaster.bin",
	};
	dd_view_u8 files[NUM_TRACKS];
	for (int32_t i = 0; i < NUM_TRACKS; ++i)
	{
		files[i] = sys_resource_bytes(dd_string_cstr(kTrackFiles[i]));
	}
	scr_set_track_files(files);
}

static dd_status app_start(void* context, const pf_start* start)
{
	(void)context;
	(void)start;
	register_tracks();

	pf_window_desc desc;
	memset(&desc, 0, sizeof desc);
	desc.title = scr_window_title(true);
	desc.size.width = WINDOW_WIDTH;
	desc.size.height = WINDOW_HEIGHT;
	desc.min_size.width = SCR_MIN_W;
	desc.min_size.height = SCR_MIN_H;
	desc.kind = PF_WINDOW_APP;
	dd_status status = pf_window_open(SCR_WINDOW_KEY, &desc);
	if (status != DD_OK)
	{
		return status;
	}

	/* A window nobody sees - an agent's session out of sight - is not heard either. */
	pf_window_info info;
	const bool offscreen = pf_window_get(SCR_WINDOW_KEY, &info) == DD_OK && (info.flags & PF_WINDOW_OFFSCREEN) != 0;
	if (!scr_app_init(!offscreen))
	{
		return DD_INVALID_ARGUMENT;
	}
	if (!scr_view_init(sys_heap_allocator()))
	{
		scr_app_shutdown();
		return DD_NO_MEMORY;
	}
	(void)pf_window_set_title(SCR_WINDOW_KEY, scr_window_title(scr_sound_available()));
	app.step_rate = scr_steps_per_second();
	app.ready = true;
	(void)scr_view_refresh_commands();
	status = show_field();
	return status;
}

static void app_stop(void* context)
{
	(void)context;
	if (!app.ready)
	{
		return;
	}
	app.ready = false;
	scr_view_shutdown();
	scr_app_shutdown();
}

int main(int argc, char** argv)
{
	(void)argc;
	(void)argv;
	pf_config config;
	memset(&config, 0, sizeof config);
	config.name = dd_string_cstr("stuntcarracer");
	config.alloc = sys_heap_allocator();
	config.render = PF_RENDER_SOFTWARE_DEFAULT;
	config.ui = scr_view_tables();
	config.agent = &kAgent;
	config.steps_per_second = (uint32_t)(scr_steps_per_second() + 0.5);
	pf_app callbacks;
	memset(&callbacks, 0, sizeof callbacks);
	callbacks.start = app_start;
	callbacks.step = app_step;
	callbacks.stop = app_stop;
	return pf_run(&config, &callbacks);
}
