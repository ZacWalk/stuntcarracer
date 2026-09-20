/* The car's physics, driven directly with no window and no sound: on every track the crane lowers the car onto the
   road and it rests there; a point on a straight segment is found on that segment; driving flat out never sinks the
   car into the road or lands it inside a ramp; and a track whose data cannot be read is refused. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "dd_test.h"
#include "scr_game.h"
#include "stuntcarracer_tests.h"

/* The player's place, which the game keeps apart from its scr_game: the tests carry it through scr_car_behaviour. */
typedef struct car_vars
{
	double x, y, z;
	double x_angle, y_angle, z_angle;
} car_vars;

static void apply_pose(car_vars* car, const scr_pose pose)
{
	car->x = pose.x;
	car->y = pose.y;
	car->z = pose.z;
	car->x_angle = pose.x_angle;
	car->y_angle = pose.y_angle;
	car->z_angle = pose.z_angle;
}

/* One physics frame as FrameMove runs it: the car, then the opponent - which clears new_game, without which the
   new-game branch fires every frame and the drop never progresses - then the viewpoint's limit. */
static void step_frame(car_vars* car, const uint32_t input)
{
	scr_track* track = scr_track_state_mut();
	scr_game* game = scr_game_state_mut();
	apply_pose(car, scr_car_behaviour(track, game, scr_sound_state(), input, car->x, car->y, car->z, car->x_angle,
	                                  car->y_angle, car->z_angle));
	(void)scr_opponent_behaviour(track, game, true);
	car->y = scr_limit_viewpoint_y(track, game, car->y);
}

static void reset_for_new_test(scr_game* game)
{
	scr_reset_player(game);
	scr_reset_lap_data(game, PLAYER);
	scr_reset_lap_data(game, OPPONENT);
	game->opponents_id = 0;
	game->new_game = true;
	game->initialise_player = true;
}

/* Starting a race lowers the car onto the track, and it rests there. */
static void chain_drop_onto_track(dd_test* t)
{
	if (!scr_test_begin(t, 1))
	{
		return;
	}
	for (int32_t id = 0; id < NUM_TRACKS; ++id)
	{
		scr_track* track = scr_track_state_mut();
		scr_game* game = scr_game_state_mut();
		if (!scr_test_expect_track(t, scr_convert_track(track, id), id, "the track converts", __FILE__, __LINE__))
		{
			continue;
		}
		game->opponents_id = 0;
		game->new_game = true;
		game->initialise_player = true;

		car_vars car = {0};
		car.x_angle = 0x1800;
		car.z_angle = 0x1000;

		/* The first frame takes the new-game branch, which puts the car above its piece and sets up the drop. */
		step_frame(&car, 0);
		const double chain_x = car.x;
		const double chain_z = car.z;
		const int32_t start_chain = (int32_t)game->chain_height_remaining;
		const bool start_on_chains = game->on_chains != 0;
		bool position_stable = true;
		bool angles_level = game->player_x_angle == 0 && game->player_z_angle == 0;

		scr_test_expect_track(t, start_on_chains, id, "the car is on the chains after the new-game frame", __FILE__,
		                      __LINE__);
		scr_test_expect_track(t, start_chain > 0, id, "the chain's height starts positive", __FILE__, __LINE__);

		enum
		{
			kMaxFrames = 400
		};
		int chains_done = -1;
		int resting = -1;
		for (int i = 2; i <= kMaxFrames; ++i)
		{
			step_frame(&car, 0);
			if (game->on_chains)
			{
				position_stable = position_stable && car.x == chain_x && car.z == chain_z;
				angles_level = angles_level && game->player_x_angle == 0 && game->player_z_angle == 0;
			}
			if (chains_done < 0 && !game->on_chains)
			{
				chains_done = i;
			}
			if (chains_done > 0 && game->touching_road && resting < 0)
			{
				resting = i;
			}
		}

		scr_test_expect_track(t, chains_done > 0, id, "the chains finish before the timeout", __FILE__, __LINE__);
		scr_test_expect_track(t, position_stable, id, "the car does not drift in XZ on the chains", __FILE__, __LINE__);
		scr_test_expect_track(t, angles_level, id, "the chains clear a crash's stale pitch and roll", __FILE__,
		                      __LINE__);
		scr_test_expect_track(t, game->touching_road, id, "the car is touching the road at the end", __FILE__,
		                      __LINE__);
		scr_test_expect_track(t, resting > 0, id, "the car came onto the road during the drop", __FILE__, __LINE__);
		const double below = game->front_left_road_height - game->front_left_actual_height;
		scr_test_expect_track(t, below < 0x400, id, "the car is not deep below the road (front left < 0x400)", __FILE__,
		                      __LINE__);
	}
	scr_test_end();
}

/* A point at the middle of a straight segment is placed on that segment of that piece. */
static void straight_segment_selection(dd_test* t)
{
	if (!scr_test_begin(t, 1))
	{
		return;
	}
	for (int32_t id = 0; id < NUM_TRACKS; ++id)
	{
		scr_track* track = scr_track_state_mut();
		scr_game* game = scr_game_state_mut();
		if (!scr_test_expect_track(t, scr_convert_track(track, id), id, "the track converts", __FILE__, __LINE__))
		{
			continue;
		}
		bool all_selected = true;
		for (int32_t p = 0; p < track->num_pieces; ++p)
		{
			const scr_piece* piece = &track->pieces[p];
			if (piece->type & 0x80)
			{
				continue;
			}
			const double piece_x = piece->x * WORLD_CUBE_SIZE;
			const double piece_z = piece->z * WORLD_CUBE_SIZE;
			for (int32_t segment = 0; segment < piece->num_segments; ++segment)
			{
				const int32_t o = segment * 4;
				const double x = piece_x + (piece->coords[o].x + piece->coords[o + 1].x + piece->coords[o + 4].x +
				                            piece->coords[o + 5].x) /
				                               4.0;
				const double z = piece_z + (piece->coords[o].z + piece->coords[o + 1].z + piece->coords[o + 4].z +
				                            piece->coords[o + 5].z) /
				                               4.0;
				game->player_x = x;
				game->player_z = z;
				game->player_current_piece = p;
				scr_players_road_position(track, game);
				all_selected = all_selected && game->player_current_piece == p &&
				               game->player_current_segment == segment;
			}
		}
		scr_test_expect_track(t, all_selected, id, "a straight road's samples take the segment they are in", __FILE__,
		                      __LINE__);
	}
	scr_test_end();
}

/* Flat out with the boost on: without an autopilot the car leaves a curving track at last, which is not a failure.
   What must hold is that it moves, never sinks deep into the road it is on, and lands a jump near the springs'
   balance. */
static void drive_and_land_on_each_track(dd_test* t)
{
	if (!scr_test_begin(t, 1))
	{
		return;
	}
	for (int32_t id = 0; id < NUM_TRACKS; ++id)
	{
		scr_track* track = scr_track_state_mut();
		scr_game* game = scr_game_state_mut();
		if (!scr_test_expect_track(t, scr_convert_track(track, id), id, "the track converts", __FILE__, __LINE__))
		{
			continue;
		}
		reset_for_new_test(game);

		car_vars car = {0};
		int settle = -1;
		for (int i = 1; i <= 300 && settle < 0; ++i)
		{
			step_frame(&car, 0);
			if (!game->on_chains && game->touching_road)
			{
				settle = i;
			}
		}
		scr_test_expect_track(t, settle > 0, id, "the car settles on the track before driving", __FILE__, __LINE__);

		int32_t max_below = 0;
		int pieces_advanced = 0;
		int32_t prev_piece = game->player_current_piece;
		bool was_grounded = game->touching_road;
		int takeoff = -1;
		int jumps = 0;
		int32_t worst_landing = 0;
		int landing_samples_left = 0;
		for (int i = 1; i <= 4000; ++i)
		{
			step_frame(&car, KEY_P1_ACCEL | KEY_P1_BOOST);
			scr_update_lap_data(game, track);

			if (game->touching_road && game->off_map_status == 0)
			{
				const int32_t below = (int32_t)(game->front_left_road_height - game->front_left_actual_height);
				if (below > max_below)
				{
					max_below = below;
				}
			}
			const bool grounded = game->touching_road;
			if (game->player_current_piece != prev_piece)
			{
				++pieces_advanced;
				prev_piece = game->player_current_piece;
			}
			if (was_grounded && !grounded)
			{
				takeoff = i;
			}
			else if (!was_grounded && grounded && takeoff > 0)
			{
				/* A flight of a frame or two is a spring's bounce lifting a wheel, not a jump. */
				if (i - takeoff >= 3)
				{
					++jumps;
					landing_samples_left = 4;
				}
				takeoff = -1;
			}
			was_grounded = grounded;
			if (landing_samples_left > 0 && grounded && game->off_map_status == 0)
			{
				const int32_t below = (int32_t)(game->front_left_road_height - game->front_left_actual_height);
				if (below > worst_landing)
				{
					worst_landing = below;
				}
				--landing_samples_left;
			}
			if (game->off_track_count > OFF_TRACK_LIMIT)
			{
				break;
			}
		}

		char note[160];
		(void)snprintf(note, sizeof note, "%s: %d pieces, deepest 0x%x, %d jumps, worst landing 0x%x",
		               scr_track_name(id), pieces_advanced, (unsigned)max_below, jumps, (unsigned)worst_landing);
		dd_test_note(t, note);
		scr_test_expect_track(t, pieces_advanced > 0, id, "the car moves forward through the pieces", __FILE__,
		                      __LINE__);
		scr_test_expect_track(t, max_below < 0x800, id, "the car never sinks deep into the road it is on", __FILE__,
		                      __LINE__);
		if (jumps > 0)
		{
			scr_test_expect_track(t, worst_landing <= 0x400, id, "a jump lands near the springs' balance (<= 0x400)",
			                      __FILE__, __LINE__);
		}
	}
	scr_test_end();
}

/* A track file whose counts or templates would index past the track's pieces or the templates is refused, and the
   track converted before it stays as it was. */
static void malformed_track_refused(dd_test* t)
{
	if (!scr_test_begin(t, 1))
	{
		return;
	}
	scr_track* track = scr_track_state_mut();
	if (!scr_test_expect_track(t, scr_convert_track(track, BIG_RAMP), BIG_RAMP, "the track converts", __FILE__,
	                           __LINE__))
	{
		scr_test_end();
		return;
	}
	const int32_t pieces = track->num_pieces;

	dd_view_u8 files[NUM_TRACKS];
	for (int32_t i = 0; i < NUM_TRACKS; ++i)
	{
		files[i] = dd_test_fixture(t, scr_test_track_files[i]);
	}
	/* A track file: the piece count and the start piece; a byte for each piece of its place, then of its angle and
	   template, then of its left and of its right height; two bytes for each piece of its left and of its right shift;
	   and the two boosts. */
	const size_t templates = 2 + MAX_PIECES_PER_TRACK;
	uint8_t bad[2 + 8 * MAX_PIECES_PER_TRACK + 2];
	const dd_view_u8 good = files[LITTLE_RAMP];
	if (!dd_test_expect(t, good.len == sizeof bad, "Little Ramp's file is a track file's size", __FILE__, __LINE__))
	{
		scr_test_end();
		return;
	}

	static const char* const kWhat[] = {
		"a track of no pieces is refused",
		"a track of more pieces than a track has room for is refused",
		"a track that starts past its last piece is refused",
		"a piece whose template is past the last is refused",
		"a piece whose template has no shape is refused",
		"a track with no piece the car can be put on is refused",
		"a track file cut short is refused",
	};
	for (size_t c = 0; c < sizeof kWhat / sizeof kWhat[0]; ++c)
	{
		memcpy(bad, good.p, sizeof bad);
		size_t len = sizeof bad;
		switch (c)
		{
		case 0: bad[0] = 0; break;
		case 1: bad[0] = (uint8_t)(MAX_PIECES_PER_TRACK + 1); break;
		case 2: bad[1] = bad[0]; break;
		case 3: bad[templates] = (uint8_t)(bad[templates] | 0x0f); break;
		case 4: bad[templates] = (uint8_t)((bad[templates] & 0xf0) | 0x02); break;
		case 5:
			for (int32_t p = 0; p < good.p[0]; ++p)
			{
				const size_t at = templates + (size_t)p;
				bad[at] = (uint8_t)((bad[at] & 0xf0) | 0x01);
			}
			break;
		default: len = sizeof bad - 1; break;
		}
		files[LITTLE_RAMP] = dd_view_u8_make(bad, len);
		scr_set_track_files(files);
		const bool refused = !scr_convert_track(track, LITTLE_RAMP);
		scr_test_expect_track(t, refused && track->track_id == BIG_RAMP && track->num_pieces == pieces, LITTLE_RAMP,
		                      kWhat[c], __FILE__, __LINE__);
	}

	files[LITTLE_RAMP] = good;
	scr_set_track_files(files);
	scr_test_expect_track(t, scr_convert_track(track, LITTLE_RAMP), LITTLE_RAMP, "the track converts", __FILE__,
	                      __LINE__);
	scr_test_end();
}

/* Steering off the side of Little Ramp's road: the telemetry's wheel_off_road, which reads any_wheel_off_road after the
   step, sees a wheel leave the road before the car falls from the track. */
static void wheel_off_road_is_observed(dd_test* t)
{
	if (!scr_test_begin(t, 1))
	{
		return;
	}
	scr_track* track = scr_track_state_mut();
	scr_game* game = scr_game_state_mut();
	if (!scr_test_expect_track(t, scr_convert_track(track, LITTLE_RAMP), LITTLE_RAMP, "the track converts", __FILE__,
	                           __LINE__))
	{
		scr_test_end();
		return;
	}
	reset_for_new_test(game);
	car_vars car = {0};
	for (int i = 0; i < 300 && (game->on_chains || !game->touching_road); ++i)
	{
		step_frame(&car, 0);
	}
	bool seen = false;
	for (int i = 0; i < 2000 && !seen && game->off_track_count <= OFF_TRACK_LIMIT; ++i)
	{
		step_frame(&car, KEY_P1_ACCEL | KEY_P1_LEFT);
		seen = game->any_wheel_off_road;
	}
	scr_test_expect_track(t, seen, LITTLE_RAMP, "a wheel off the road is seen after a step", __FILE__, __LINE__);
	scr_test_end();
}

/* A paused opponent gives no slipstream: the flag it set while moving does not outlive the pause. */
static void paused_opponent_gives_no_slipstream(dd_test* t)
{
	if (!scr_test_begin(t, 1))
	{
		return;
	}
	scr_track* track = scr_track_state_mut();
	scr_game* game = scr_game_state_mut();
	if (!scr_test_expect_track(t, scr_convert_track(track, LITTLE_RAMP), LITTLE_RAMP, "the track converts", __FILE__,
	                           __LINE__))
	{
		scr_test_end();
		return;
	}
	reset_for_new_test(game);
	car_vars car = {0};
	step_frame(&car, 0);
	game->player_close_to_opponent = true;
	(void)scr_opponent_behaviour(track, game, true);
	dd_test_expect(t, !game->player_close_to_opponent, "pausing the opponent ends the slipstream", __FILE__, __LINE__);
	scr_test_end();
}

/* The opponent's shadow is stored with the race: a quad on the road under the car, as the original drew it. */
static void opponent_shadow_follows_the_car(dd_test* t)
{
	if (!scr_test_begin(t, 1))
	{
		return;
	}
	scr_game_reset_all(1);
	scr_coord3 quad[4];
	dd_test_expect(t, !scr_opponent_shadow(quad), "no shadow before a race", __FILE__, __LINE__);
	if (!dd_test_expect(t, scr_start_race(LITTLE_RAMP, false, false), "the race starts", __FILE__, __LINE__))
	{
		scr_test_end();
		return;
	}
	const scr_keys keys = {0};
	scr_game_step(&keys);
	const bool shown = scr_opponent_shadow(quad);
	dd_test_expect(t, shown, "the opponent has a shadow on Little Ramp's start", __FILE__, __LINE__);
	if (shown)
	{
		const scr_view view = scr_view_state();
		double cx = 0.0, cz = 0.0;
		for (int i = 0; i < 4; ++i)
		{
			cx += quad[i].x / 4.0;
			cz += quad[i].z / 4.0;
		}
		const double width = fabs(quad[1].x - quad[0].x) + fabs(quad[1].z - quad[0].z);
		const double length = fabs(quad[2].x - quad[0].x) + fabs(quad[2].z - quad[0].z);
		const double size = width > length ? width : length;
		dd_test_expect(t, width > 0.0 && length > 0.0, "the shadow has a width and a length", __FILE__, __LINE__);
		dd_test_expect(t, fabs(cx - view.opponent_x) < size && fabs(cz - view.opponent_z) < size,
		               "the shadow is under the opponent", __FILE__, __LINE__);
	}
	scr_game_back_to_menu();
	scr_test_end();
}

/* An angle within 0x200 of another, the short way round the circle. */
static bool near_angle(const double a, const double b)
{
	double d = fmod(a - b, (double)MAX_ANGLE);
	if (d > MAX_ANGLE / 2)
	{
		d -= MAX_ANGLE;
	}
	if (d < -MAX_ANGLE / 2)
	{
		d += MAX_ANGLE;
	}
	return fabs(d) < 0x200;
}

/* Reversing a car turns it round where it stands, so a slope it faced down it now faces up: its pitch changes sign. Its
   roll does too, but the suspension levels that within the step. */
static void reversed_car_turns_its_pitch(dd_test* t)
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
	game->player_x_angle = 0x400;
	scr_app_step(&none);
	const double pitch = game->player_x_angle;

	scr_game_set_paused(true);
	scr_game_reverse_car();
	scr_game_set_paused(false);
	scr_app_step(&none);
	DD_EXPECT(t, near_angle(game->player_x_angle, -pitch));
	scr_game_back_to_menu();
	scr_test_end();
}

static const dd_test_case kPhysicsCases[] = {
	{"chain_drop_onto_track", chain_drop_onto_track},
	{"straight_segment_selection", straight_segment_selection},
	{"drive_and_land_on_each_track", drive_and_land_on_each_track},
	{"malformed_track_refused", malformed_track_refused},
	{"wheel_off_road_is_observed", wheel_off_road_is_observed},
	{"paused_opponent_gives_no_slipstream", paused_opponent_gives_no_slipstream},
	{"opponent_shadow_follows_the_car", opponent_shadow_follows_the_car},
	{"reversed_car_turns_its_pitch", reversed_car_turns_its_pitch},
};

const dd_test_suite scr_physics_suite = {"physics", kPhysicsCases, sizeof kPhysicsCases / sizeof kPhysicsCases[0]};
