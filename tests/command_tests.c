/* The application's tables and the game's screens, with no window: every key the menus show reaches the game, a
   restart is a new race, a pause belongs to the race it was taken in, the title says when there is no sound, a
   minimised race stops its engine, and the agent's view names the race. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "dd_test.h"
#include "libdesktop/text/json_write.h"
#include "libdesktop/ui/command.h"
#include "libdesktop/ui/types.h"
#include "scr_game.h"
#include "scr_view.h"
#include "stuntcarracer_tests.h"

static const ui_command* find_command(const uint32_t id)
{
	const ui_app_def* tables = scr_view_tables();
	for (uint32_t i = 0; i < tables->command_count; ++i)
	{
		if (tables->commands[i].id == id)
		{
			return &tables->commands[i];
		}
	}
	return NULL;
}

static const ui_menu* find_menu(const uint32_t id)
{
	const ui_app_def* tables = scr_view_tables();
	for (uint32_t i = 0; i < tables->menu_count; ++i)
	{
		if (tables->menus[i].id == id)
		{
			return &tables->menus[i];
		}
	}
	return NULL;
}

static bool has_one_key(const ui_command* command, const uint16_t key)
{
	return command != NULL && command->keys[0] == key && command->keys[1] == 0;
}

static bool contains(const dd_string s, const char* part)
{
	const size_t n = strlen(part);
	for (size_t i = 0; n <= s.len && i <= s.len - n; ++i)
	{
		if (memcmp(s.p + i, part, n) == 0)
		{
			return true;
		}
	}
	return false;
}

/* A command run as the platform runs one: only while its state says it is enabled. */
static bool run_enabled(const uint32_t id)
{
	(void)scr_view_refresh_commands();
	const ui_app_def* tables = scr_view_tables();
	if ((tables->command_states[id - 1] & UI_COMMAND_DISABLED) != 0)
	{
		return false;
	}
	return scr_view_run_command(id);
}

static scr_mode mode(void)
{
	return scr_view_state().mode;
}

/* Every shortcut the menus show reaches the game: the move onto the shared platform once dropped the accelerators
   while the labels kept promising them. */
static void menu_shortcuts(dd_test* t)
{
	if (!scr_test_begin(t, 1))
	{
		return;
	}
	DD_EXPECT(t, has_one_key(find_command(SCR_CMD_BACK_TO_MENU), UI_KEY_ESCAPE));
	DD_EXPECT(t, has_one_key(find_command(SCR_CMD_PAUSE), 'P'));
	DD_EXPECT(t, has_one_key(find_command(SCR_CMD_RESUME), 'O'));
	DD_EXPECT(t, has_one_key(find_command(SCR_CMD_REVERSE_CAR), 'R'));
	DD_EXPECT(t, has_one_key(find_command(SCR_CMD_SHOW_STATS), UI_KEY_F1 + 4));
	DD_EXPECT(t, has_one_key(find_command(SCR_CMD_PAUSE_PLAYER), UI_KEY_F1 + 5));
	DD_EXPECT(t, has_one_key(find_command(SCR_CMD_PAUSE_OPPONENT), UI_KEY_F1 + 6));
	DD_EXPECT(t, has_one_key(find_command(SCR_CMD_SPEED_INCREASE), UI_KEY_F1 + 8));
	DD_EXPECT(t, has_one_key(find_command(SCR_CMD_SPEED_DECREASE), UI_KEY_F1 + 9));
	DD_EXPECT(t, has_one_key(find_command(SCR_CMD_RESTART_RACE), 'Z'));

	/* A row with no text shows as a gap, and a key belongs in the command, not after a tab in its text. */
	const ui_app_def* tables = scr_view_tables();
	bool labels_ok = true;
	for (uint32_t i = 0; i < tables->command_count; ++i)
	{
		const dd_string text = tables->commands[i].text;
		labels_ok = labels_ok && text.len != 0 && !contains(text, "\t");
	}
	DD_EXPECT(t, labels_ok);

	const ui_menu* game_menu = find_menu(SCR_MENU_GAME);
	bool restart_in_game = false;
	for (uint32_t i = 0; game_menu != NULL && i < game_menu->entry_count; ++i)
	{
		restart_in_game = restart_in_game || (game_menu->entries[i].kind == UI_MENU_COMMAND &&
		                                      game_menu->entries[i].command == SCR_CMD_RESTART_RACE);
	}
	DD_EXPECT(t, restart_in_game);

	DD_EXPECT_EQ_U64(t, SCR_CMD_SPEED_DECREASE, scr_view_command_for_key(UI_KEY_F1 + 9));

	/* Start Race shows S, which the game reads itself: from the track menu it opens the preview. */
	DD_EXPECT(t, has_one_key(find_command(SCR_CMD_START_RACE), 'S'));
	DD_EXPECT(t, mode() == TRACK_MENU && scr_key_down('S') && mode() == TRACK_PREVIEW);

	/* A restart once re-dropped the cars and nothing else, so a finished race came back with its RACE LOST banner and
	   its lap count. */
	if (!DD_EXPECT(t, scr_start_race(LITTLE_RAMP, false, false)))
	{
		scr_test_end();
		return;
	}
	scr_game* game = scr_game_state_mut();
	game->race_finished = true;
	game->race_won = false;
	game->lap_number[PLAYER] = 2;
	game->lap_number[OPPONENT] = 4;
	game->boost_reserve = 0;
	game->new_game = false;
	DD_EXPECT(t, run_enabled(SCR_CMD_RESTART_RACE));
	DD_EXPECT(t, mode() == GAME_IN_PROGRESS && game->new_game);
	DD_EXPECT(t, !game->race_finished && game->lap_number[PLAYER] == 0 && game->lap_number[OPPONENT] == 0);
	DD_EXPECT_EQ_I64(t, scr_track_state()->standard_boost, game->boost_reserve);
	scr_game_back_to_menu();
	scr_test_end();
}

/* A pause belongs to the race it was taken in: P then Esc leaves the track menu running, and a preview or a restart
   does not inherit it. */
static void pause_ends_with_race(dd_test* t)
{
	if (!scr_test_begin(t, 1))
	{
		return;
	}
	if (!DD_EXPECT(t, scr_start_race(LITTLE_RAMP, false, false)))
	{
		scr_test_end();
		return;
	}
	DD_EXPECT(t, run_enabled(SCR_CMD_PAUSE) && scr_game_is_paused());
	DD_EXPECT(t, run_enabled(SCR_CMD_BACK_TO_MENU) && mode() == TRACK_MENU && !scr_game_is_paused());
	DD_EXPECT(t, run_enabled(SCR_CMD_START_RACE) && mode() == TRACK_PREVIEW);
	DD_EXPECT(t, run_enabled(SCR_CMD_PAUSE) && scr_game_is_paused() && run_enabled(SCR_CMD_START_RACE) &&
	                 mode() == GAME_IN_PROGRESS && !scr_game_is_paused());
	DD_EXPECT(t, run_enabled(SCR_CMD_PAUSE) && scr_game_is_paused() && run_enabled(SCR_CMD_RESTART_RACE) &&
	                 mode() == GAME_IN_PROGRESS && !scr_game_is_paused());
	(void)run_enabled(SCR_CMD_BACK_TO_MENU);
	scr_test_end();
}

static void finish_stops_race_and_keeps_result(dd_test* t)
{
	if (!scr_test_begin(t, 1))
	{
		return;
	}
	const scr_keys none = {0};
	for (int32_t winner = OPPONENT; winner < NUM_CARS; ++winner)
	{
		if (!DD_EXPECT(t, scr_start_race(LITTLE_RAMP, true, false)))
		{
			break;
		}
		scr_game* game = scr_game_state_mut();
		const scr_track* track = scr_track_state();
		const int32_t line = (track->start_line_piece + 1) % track->num_pieces;
		int32_t* const winning_piece = winner == PLAYER ? &game->player_current_piece : &game->opponents_current_piece;
		int32_t* const losing_piece = winner == PLAYER ? &game->opponents_current_piece : &game->player_current_piece;
		scr_reset_lap_data(game, PLAYER);
		scr_reset_lap_data(game, OPPONENT);
		*losing_piece = track->half_a_lap_piece;
		*winning_piece = line;
		scr_update_lap_data(game, track);
		scr_update_lap_data(game, track);
		DD_EXPECT(t, game->lap_number[winner] == 1 && !game->race_finished);
		for (int lap = 0; lap < 3; ++lap)
		{
			*winning_piece = track->half_a_lap_piece;
			scr_update_lap_data(game, track);
			*winning_piece = line;
			scr_update_lap_data(game, track);
		}
		DD_EXPECT(t, game->lap_number[winner] == 4 && game->race_finished && game->race_won == (winner == PLAYER));

		scr_app_step(&none);
		scr_game_set_paused(true);
		for (int step = 0; step < 150; ++step)
		{
			scr_app_step(&none);
		}
		DD_EXPECT(t, mode() == GAME_IN_PROGRESS);
		scr_game_set_paused(false);
		for (int step = 0; step < 149; ++step)
		{
			scr_app_step(&none);
		}
		DD_EXPECT(t, mode() == GAME_IN_PROGRESS);
		scr_app_step(&none);
		DD_EXPECT(t, mode() == GAME_OVER && game->race_won == (winner == PLAYER));
		const scr_pose player = scr_player_pose();
		scr_app_step(&(scr_keys){.up = true});
		const scr_pose stopped = scr_player_pose();
		DD_EXPECT(t, stopped.x == player.x && stopped.y == player.y && stopped.z == player.z);
		DD_EXPECT(t, !run_enabled(SCR_CMD_PAUSE) && run_enabled(SCR_CMD_RESTART_RACE) && mode() == GAME_IN_PROGRESS &&
		                 !game->race_finished);
	}
	scr_test_end();
}

static void window_presentation(dd_test* t)
{
	DD_EXPECT_STR(t, "Stunt Car Racer", scr_window_title(true));
	DD_EXPECT_STR(t, "Stunt Car Racer (no sound)", scr_window_title(false));
}

/* Minimising stands the race still, but once left its engine droning: the engine is a looping sound, and only the
   frame's step, which a minimised window skips, stopped it. */
static void minimize_silences_engine(dd_test* t)
{
	scr_sound_state()->engine_playing = true;
	scr_idle_minimized();
	DD_EXPECT(t, !scr_sound_state()->engine_playing);
}

/* The agent's ui_state reads the race from scr_describe: the screen, the track and the HUD's numbers. */
static void agent_view(dd_test* t)
{
	static uint8_t json_storage[16384];
	static char text[8192];
	if (!scr_test_begin(t, 1))
	{
		return;
	}
	if (!DD_EXPECT(t, scr_start_race(LITTLE_RAMP, false, false)))
	{
		scr_test_end();
		return;
	}
	txt_json_writer json;
	txt_json_writer_init(&json, dd_slice_u8_make(json_storage, sizeof json_storage));
	txt_json_writer_object(&json);
	const size_t length = scr_describe(&json, false, text, sizeof text);
	txt_json_writer_end_object(&json);
	dd_string written = {0};
	DD_EXPECT_OK(t, txt_json_writer_finish(&json, &written));
	scr_game_back_to_menu();

	char prefix[64];
	(void)snprintf(prefix, sizeof prefix, "race: %s", scr_track_name(LITTLE_RAMP));
	const dd_string described = {(const uint8_t*)text, length};
	DD_EXPECT(t, length >= strlen(prefix) && memcmp(text, prefix, strlen(prefix)) == 0);
	DD_EXPECT(t, contains(described, "speed"));
	DD_EXPECT(t, contains(written, "\"lap\":"));
	scr_test_end();
}

/* A paused race draws nothing: its sparks and dust draw random numbers and play sounds each step, so a pause that
   still ran them would make a resumed race differ from one that never paused. The opponent's name counts race steps,
   not seconds, so a pause holds it. */
static void pause_freezes_race_effects(dd_test* t)
{
	if (!scr_test_begin(t, 1))
	{
		return;
	}
	if (!DD_EXPECT(t, scr_start_race(LITTLE_RAMP, true, false)))
	{
		scr_test_end();
		return;
	}
	scr_game* game = scr_game_state_mut();
	const scr_keys none = {0};
	const int32_t steps_before = scr_view_state().race_steps;
	scr_game_set_paused(true);
	game->on_chains = false;
	game->touching_road = true;
	game->off_map_status = 0x80;

	scr_srand(42);
	const int32_t untouched = scr_rand();
	scr_srand(42);
	for (int step = 0; step < 10; ++step)
	{
		scr_app_step(&none);
	}
	DD_EXPECT_EQ_I64(t, untouched, scr_rand());
	DD_EXPECT_EQ_I64(t, steps_before, scr_view_state().race_steps);

	scr_game_set_paused(false);
	for (int step = 0; step < 3; ++step)
	{
		scr_app_step(&none);
	}
	DD_EXPECT_EQ_I64(t, steps_before + 3, scr_view_state().race_steps);
	scr_test_end();
}

/* Space and S start a preview only where there is a track to preview: with none, the menu stays, as Start Race is
   disabled there. */
static void keys_need_a_track_to_preview(dd_test* t)
{
	if (!scr_test_begin(t, 1))
	{
		return;
	}
	scr_free_track(scr_track_state_mut());
	DD_EXPECT(t, mode() == TRACK_MENU);
	DD_EXPECT(t, scr_key_down(UI_KEY_SPACE) && mode() == TRACK_MENU);
	DD_EXPECT(t, scr_key_down('S') && mode() == TRACK_MENU);
	scr_test_end();
}

/* A paused race holds its car, its render state and its camera: steps taken while it is paused move none of them. */
typedef struct race_view
{
	scr_view view;
	scr_pose car;
	double road_heights[3];
	double actual_heights[3];
	int32_t piece;
} race_view;

static race_view snapshot_race(void)
{
	const scr_game* game = scr_game_state();
	race_view snap;
	memset(&snap, 0, sizeof snap);
	snap.view = scr_view_state();
	snap.car = scr_player_pose();
	snap.road_heights[0] = game->front_left_road_height;
	snap.road_heights[1] = game->front_right_road_height;
	snap.road_heights[2] = game->rear_road_height;
	snap.actual_heights[0] = game->front_left_actual_height;
	snap.actual_heights[1] = game->front_right_actual_height;
	snap.actual_heights[2] = game->rear_actual_height;
	snap.piece = game->player_current_piece;
	return snap;
}

static bool race_view_equal(const race_view* a, const race_view* b)
{
	if (a->view.mode != b->view.mode || a->view.paused != b->view.paused ||
	    a->view.player_paused != b->view.player_paused || a->view.opponent_paused != b->view.opponent_paused ||
	    a->view.outside_view != b->view.outside_view || a->view.frame_gap != b->view.frame_gap ||
	    a->view.race_steps != b->view.race_steps || a->view.game_end_time != b->view.game_end_time ||
	    a->view.track_revision != b->view.track_revision || a->view.viewpoint_x != b->view.viewpoint_x ||
	    a->view.viewpoint_y != b->view.viewpoint_y || a->view.viewpoint_z != b->view.viewpoint_z ||
	    a->view.viewpoint_x_angle != b->view.viewpoint_x_angle ||
	    a->view.viewpoint_y_angle != b->view.viewpoint_y_angle ||
	    a->view.viewpoint_z_angle != b->view.viewpoint_z_angle || a->view.target_x != b->view.target_x ||
	    a->view.target_y != b->view.target_y || a->view.target_z != b->view.target_z ||
	    a->view.player_x != b->view.player_x || a->view.player_y != b->view.player_y ||
	    a->view.player_z != b->view.player_z || a->view.player_yaw_angle != b->view.player_yaw_angle ||
	    a->view.render_car_y != b->view.render_car_y || a->view.render_x_angle != b->view.render_x_angle ||
	    a->view.render_z_angle != b->view.render_z_angle || a->view.opponent_x != b->view.opponent_x ||
	    a->view.opponent_y != b->view.opponent_y || a->view.opponent_z != b->view.opponent_z ||
	    a->view.opponent_x_angle != b->view.opponent_x_angle || a->view.opponent_y_angle != b->view.opponent_y_angle ||
	    a->view.opponent_z_angle != b->view.opponent_z_angle || a->car.x != b->car.x || a->car.y != b->car.y ||
	    a->car.z != b->car.z || a->car.x_angle != b->car.x_angle || a->car.y_angle != b->car.y_angle ||
	    a->car.z_angle != b->car.z_angle || a->piece != b->piece)
	{
		return false;
	}
	for (size_t i = 0; i < 3; ++i)
	{
		if (a->road_heights[i] != b->road_heights[i] || a->actual_heights[i] != b->actual_heights[i])
		{
			return false;
		}
	}
	for (size_t i = 0; i < 4; ++i)
	{
		if (a->view.render_wheel_y[i] != b->view.render_wheel_y[i])
		{
			return false;
		}
	}
	return true;
}

static void paused_view_is_frozen(dd_test* t)
{
	if (!scr_test_begin(t, 1))
	{
		return;
	}
	if (!DD_EXPECT(t, scr_start_race(LITTLE_RAMP, true, false)))
	{
		scr_test_end();
		return;
	}
	/* Driving through a curve leaves the render angles still settling toward the car's. */
	const scr_keys drive = {.up = true, .left = true};
	for (int step = 0; step < 60; ++step)
	{
		scr_app_step(&drive);
	}
	scr_game_set_paused(true);
	const race_view before = snapshot_race();
	const scr_keys input = {.up = true, .right = true, .ctrl = true};
	for (int step = 0; step < 40; ++step)
	{
		scr_app_step(&input);
	}
	const race_view after = snapshot_race();
	DD_EXPECT(t, race_view_equal(&before, &after));
	scr_game_back_to_menu();
	scr_test_end();
}

/* A race started paused before its drop has its car on the crane, as its first step would place it: it rests on its
   chains, not the road, and the drop follows once the race resumes. */
static void paused_start_places_car(dd_test* t)
{
	if (!scr_test_begin(t, 1))
	{
		return;
	}
	if (!DD_EXPECT(t, scr_start_race(LITTLE_RAMP, false, true)))
	{
		scr_test_end();
		return;
	}
	const scr_game* game = scr_game_state();
	const scr_track* track = scr_track_state();
	const scr_piece* start = &track->pieces[track->players_start_piece];
	const scr_pose car = scr_player_pose();
	DD_EXPECT(t, scr_view_state().paused && game->on_chains && !game->drop_start_done && !game->touching_road);
	DD_EXPECT_EQ_I64(t, track->players_start_piece, game->player_current_piece);
	DD_EXPECT(t, car.x >= start->x * WORLD_CUBE_SIZE && car.x < (start->x + 1) * WORLD_CUBE_SIZE);
	DD_EXPECT(t, car.z >= start->z * WORLD_CUBE_SIZE && car.z < (start->z + 1) * WORLD_CUBE_SIZE);

	scr_game_set_paused(false);
	const scr_keys none = {0};
	for (int step = 0; step < 200 && (game->on_chains || !game->drop_start_done); ++step)
	{
		scr_app_step(&none);
	}
	DD_EXPECT(t, !game->on_chains && game->drop_start_done);
	scr_game_back_to_menu();
	scr_test_end();
}

/* A race started paused shows none of the last race's opponent, which has no pose until the first step. */
static void paused_start_forgets_last_opponent(dd_test* t)
{
	if (!scr_test_begin(t, 1))
	{
		return;
	}
	if (DD_EXPECT(t, scr_start_race(LITTLE_RAMP, true, false)))
	{
		const scr_keys none = {0};
		scr_app_step(&none);
		const scr_pose raced = scr_opponent_pose();
		DD_EXPECT(t, raced.x != 0.0 || raced.z != 0.0);
		scr_game_back_to_menu();
		DD_EXPECT(t, scr_start_race(LITTLE_RAMP, false, true));
		const scr_pose fresh = scr_opponent_pose();
		DD_EXPECT(t, fresh.x == 0.0 && fresh.y == 0.0 && fresh.z == 0.0);
		DD_EXPECT(t, fresh.x_angle == 0.0 && fresh.y_angle == 0.0 && fresh.z_angle == 0.0);
		scr_game_back_to_menu();
	}
	scr_test_end();
}

static const dd_test_case kCommandCases[] = {
	{"menu_shortcuts", menu_shortcuts},
	{"pause_ends_with_race", pause_ends_with_race},
	{"pause_freezes_race_effects", pause_freezes_race_effects},
	{"paused_view_is_frozen", paused_view_is_frozen},
	{"paused_start_places_car", paused_start_places_car},
	{"paused_start_forgets_last_opponent", paused_start_forgets_last_opponent},
	{"keys_need_a_track_to_preview", keys_need_a_track_to_preview},
	{"finish_stops_race_and_keeps_result", finish_stops_race_and_keeps_result},
	{"window_presentation", window_presentation},
	{"minimize_silences_engine", minimize_silences_engine},
	{"agent_view", agent_view},
};

const dd_test_suite scr_commands_suite = {"commands", kCommandCases, sizeof kCommandCases / sizeof kCommandCases[0]};
