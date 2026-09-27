/* The game: its modes and their steps, the cameras of the menu, the preview and the race, the sounds' lifecycle, the
   state the view draws and the agent reads, and the rotation helpers the physics shares. A step runs its parts in a
   fixed order, which the golden digests record. */

#include "scr_game.h"

#include "libdesktop/sys/heap.h"
#include "libdesktop/sys/resources.h"
#include "libdesktop/sys/time.h"
#include "libdesktop/text/json_write.h"
#include "libdesktop/ui/types.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* Inside-view camera height above the car body, in render-space world units. The original 100 sat the eye very close
   to the road; with the road a single-sided surface, suspension dives and bump tilts could pop the eye through the
   tarmac. 180 keeps the view first-person while leaving headroom for normal suspension travel. */
enum
{
	HEIGHT_ABOVE_ROAD = 180,
	/* Hard floor: the eye is never closer than this to the road surface beneath the car. */
	MIN_EYE_ABOVE_ROAD = 60,
	FINISH_COAST_STEPS = 150, /* six seconds at race speed */
};

static scr_game g_gameState;
static scr_track g_trackState;
static scr_sound g_soundState;
static bool g_soundAvailable = true;

static scr_mode g_gameMode = TRACK_MENU;

static uint32_t lastInput = 0;
static bool ctrlHeld = false;

static int32_t frameGap = DEFAULT_FRAME_GAP;
static bool bFrameMoved = false;

static bool bPaused = false;
static bool bPlayerPaused = false;
static bool bOpponentPaused = false;
static bool bOutsideView = false;
static double gameEndTime = 0.0;
/* The race's steps taken unpaused: the clock the opponent's name is shown by, so a pause holds it. */
static int32_t raceSteps = 0;
static uint32_t finish_coast_steps = 0;
static uint64_t g_trackRevision = 0;

/* The player car's pose as the game keeps it: render-space world units, angles in MAX_ANGLE units. */
static double player1_x = 0.0, player1_y = 0.0, player1_z = 0.0;
static double player1_x_angle = 0.0;
static double player1_y_angle = 0.0;
static double player1_z_angle = 0.0;

/* The opponent's pose: render-space world units, angles as scr_opponent_behaviour returns them. */
static double opponent_x = 0, opponent_y = 0, opponent_z = 0;
static double opponent_x_angle = 0.0, opponent_y_angle = 0.0, opponent_z_angle = 0.0;

/* The viewpoint, in render-space world units, and its orientation in radians. */
static double viewpoint1_x, viewpoint1_y, viewpoint1_z;
static double viewpoint1_x_angle = 0.0, viewpoint1_y_angle = 0.0, viewpoint1_z_angle = 0.0;
/* The camera's look-at target, in the viewpoint's units. */
static double target_x, target_y, target_z;

/* The car body's pitch and roll as drawn, smoothed toward the road plane under the wheels when grounded and toward the
   physics angles when airborne, so the drawn car and the trailing camera sit flush with the track. */
static double render_x_angle = 0;
static double render_z_angle = 0;
static double render_wheel_y[4] = {0};
/* The drawn car's height: anchored to the road plane under the wheels when grounded. */
static double render_car_y = 0;

/* The track menu's orbiting camera. */
static double circle_y_angle = 0.0;

/* ---- Random numbers ---------------------------------------------------------------------------------------------- */

static uint32_t rand_seed = 1;

void scr_srand(const uint32_t seed)
{
	rand_seed = seed;
}

int32_t scr_rand(void)
{
	rand_seed = rand_seed * 214013u + 2531011u;
	return (int32_t)((rand_seed >> 16) & 0x7fffu);
}

/* ---- The drawn car's pose ---------------------------------------------------------------------------------------- */

/* The angle, in MAX_ANGLE units, whose sine is s: a road plane's slope as an Amiga angle. */
static double AngleFromSin(double s)
{
	if (s > 1.0)
	{
		s = 1.0;
	}
	else if (s < -1.0)
	{
		s = -1.0;
	}
	const double rads = asin(s);
	return rads * MAX_ANGLE / (2.0 * PI);
}

/* An angle delta wrapped into [-MAX_ANGLE/2, MAX_ANGLE/2], so a lerp takes the short way across the seam. */
static double WrapAngleSigned(double a)
{
	a = scr_wrap_angle(a);
	if (a >= MAX_ANGLE / 2)
	{
		a -= MAX_ANGLE;
	}
	return a;
}

/* The car's origin height that puts a wheel's bottom on its road sample, transformed Z then X as the drawn car is. */
static double RequiredOrigin(const double road_height, const double x, const double z, const double sin_x,
                             const double cos_x, const double sin_z, const double cos_z)
{
	const double wheel_bottom_y = -VCAR_HEIGHT / 4.0;
	const double after_z_y = x * sin_z + wheel_bottom_y * cos_z;
	const double rotated_y = after_z_y * cos_x - z * sin_x;
	return road_height / 16.0 - rotated_y;
}

static double ClampD(const double v, const double lo, const double hi)
{
	return v < lo ? lo : hi < v ? hi : v;
}

/* render_x_angle and render_z_angle: toward the road plane of the three wheels' road heights when grounded (inverting
   CalculateActualWheelHeights), toward the physics angles when airborne. */
static void UpdateRenderAngles(void)
{
	double target_x_angle = player1_x_angle;
	double target_z_angle = player1_z_angle;

	const bool grounded = g_gameState.touching_road && g_gameState.front_left_road_height != OFF_ROAD_HEIGHT &&
	                      g_gameState.front_right_road_height != OFF_ROAD_HEIGHT &&
	                      g_gameState.rear_road_height != OFF_ROAD_HEIGHT;

	if (grounded)
	{
		/* front_avg_road - rear_road = sin_x * 4096; front_left_road - front_right_road = sin_z * 2048. */
		const double front_avg_road = (g_gameState.front_left_road_height + g_gameState.front_right_road_height) / 2;
		const double pitch_sin = (front_avg_road - g_gameState.rear_road_height) / 4096.0;
		const double roll_sin = (g_gameState.front_left_road_height - g_gameState.front_right_road_height) / 2048.0;
		/* The drawing turns X and Z the other way from the physics, as scr_car_behaviour's airborne angles do. */
		target_x_angle = scr_wrap_angle(-AngleFromSin(pitch_sin));
		target_z_angle = scr_wrap_angle(-AngleFromSin(roll_sin));
	}

	if (g_gameState.on_chains)
	{
		/* A respawn is a new placement, not a continuation of the crash pose. */
		render_x_angle = target_x_angle;
		render_z_angle = target_z_angle;
	}
	else
	{
		/* A quarter of the way each step: about four steps to settle. */
		const double kSmoothingFactor = 0.25;
		const double dx = WrapAngleSigned(target_x_angle - render_x_angle);
		const double dz = WrapAngleSigned(target_z_angle - render_z_angle);
		render_x_angle = scr_wrap_angle(render_x_angle + dx * kSmoothingFactor);
		render_z_angle = scr_wrap_angle(render_z_angle + dz * kSmoothingFactor);
	}

	if (grounded)
	{
		const double x_angle = render_x_angle * ANGLE_TO_RADIANS;
		const double z_angle = render_z_angle * ANGLE_TO_RADIANS;
		const double sin_x = sin(x_angle);
		const double cos_x = cos(x_angle);
		const double sin_z = sin(z_angle);
		const double cos_z = cos(z_angle);

		/* The drawn pitch and roll lag the road plane, so the origin is the one the highest wheel bottom needs. */
		const double rear_left_origin = RequiredOrigin(g_gameState.rear_road_height, -VCAR_WIDTH * 3.0 / 8.0,
		                                               -VCAR_LENGTH / 2.0, sin_x, cos_x, sin_z, cos_z);
		const double rear_right_origin = RequiredOrigin(g_gameState.rear_road_height, VCAR_WIDTH * 3.0 / 8.0,
		                                                -VCAR_LENGTH / 2.0, sin_x, cos_x, sin_z, cos_z);
		const double front_right_origin = RequiredOrigin(g_gameState.front_right_road_height, VCAR_WIDTH * 3.0 / 8.0,
		                                                 VCAR_LENGTH / 2.0, sin_x, cos_x, sin_z, cos_z);
		const double front_left_origin = RequiredOrigin(g_gameState.front_left_road_height, -VCAR_WIDTH * 3.0 / 8.0,
		                                                VCAR_LENGTH / 2.0, sin_x, cos_x, sin_z, cos_z);
		const double visualRideClearance = 2.0;
		double highest = rear_left_origin;
		if (highest < rear_right_origin)
		{
			highest = rear_right_origin;
		}
		if (highest < front_right_origin)
		{
			highest = front_right_origin;
		}
		if (highest < front_left_origin)
		{
			highest = front_left_origin;
		}
		render_car_y = highest + visualRideClearance;

		const double maxSuspensionDrop = 14.0;
		const double wheelOrigins[4] = {rear_left_origin, rear_right_origin, front_left_origin, front_right_origin};
		for (int wheel = 0; wheel < 4; ++wheel)
		{
			render_wheel_y[wheel] = ClampD(wheelOrigins[wheel] - render_car_y, -maxSuspensionDrop, 0.0);
		}
	}
	else
	{
		render_car_y = -player1_y + VCAR_HEIGHT * 3 / 8;
		for (int wheel = 0; wheel < 4; ++wheel)
		{
			render_wheel_y[wheel] = 0.0;
		}
	}
}

/* ---- The cameras ------------------------------------------------------------------------------------------------- */

static void CalcTrackMenuViewpoint(void)
{
	/* Centre and orbit radius in render-space world units. */
	const double centre_r = NUM_TRACK_CUBES * WORLD_CUBE_SIZE / 2.0;
	const double radius_r = (NUM_TRACK_CUBES - 2) * WORLD_CUBE_SIZE;

	target_x = centre_r;
	target_y = 0;
	target_z = centre_r;

	if (!bPaused)
	{
		circle_y_angle += 128;
	}
	circle_y_angle = scr_wrap_angle(circle_y_angle);

	const double circle_rad = circle_y_angle * ANGLE_TO_RADIANS;
	const double s = sin(circle_rad);
	const double c = cos(circle_rad);

	viewpoint1_x = centre_r + s * radius_r;
	viewpoint1_y = -3.0 * WORLD_CUBE_SIZE;
	viewpoint1_z = centre_r + c * radius_r;

	const scr_view_angle trackMenuView = scr_lock_viewpoint(viewpoint1_x, viewpoint1_y, viewpoint1_z, target_x,
	                                                        target_y, target_z);
	viewpoint1_x_angle = trackMenuView.x_angle;
	viewpoint1_y_angle = trackMenuView.y_angle;
	viewpoint1_z_angle = 0.0;
}

static void CalcTrackPreviewViewpoint(const scr_track* t)
{
	target_x = opponent_x;
	target_y = opponent_y;
	target_z = opponent_z;

	const double centre_r = NUM_TRACK_CUBES * WORLD_CUBE_SIZE / 2.0;

	viewpoint1_x = centre_r;

	if (t->track_id == DRAW_BRIDGE)
	{
		viewpoint1_y = target_y - WORLD_CUBE_SIZE * 5.0 / 2.0;
	}
	else
	{
		viewpoint1_y = target_y - WORLD_CUBE_SIZE / 2.0;
	}

	viewpoint1_z = centre_r;

	viewpoint1_x += (target_x - viewpoint1_x) / 2;
	viewpoint1_z += (target_z - viewpoint1_z) / 2;

	const scr_view_angle previewView = scr_lock_viewpoint(viewpoint1_x, viewpoint1_y, viewpoint1_z, target_x, target_y,
	                                                      target_z);
	viewpoint1_x_angle = previewView.x_angle;
	viewpoint1_y_angle = previewView.y_angle;
	viewpoint1_z_angle = 0.0;
}

static void CalcGameViewpoint(void)
{
	if (bOutsideView)
	{
		/* The trailing camera is kept level, so the horizon stays still. */
		const scr_rotation rot = scr_yxz_rotation(0, player1_y_angle, 0);

		const scr_vec3 offset = scr_world_offset(&rot, 0.0, 0xc0, 0x300);
		viewpoint1_x = player1_x - offset.x;
		viewpoint1_y = player1_y - offset.y;
		viewpoint1_z = player1_z - offset.z;

		viewpoint1_x_angle = 0.0;
		viewpoint1_y_angle = scr_angle_to_radians(player1_y_angle);
		viewpoint1_z_angle = 0.0;
	}
	else
	{
		viewpoint1_x = player1_x;
		viewpoint1_y = player1_y - (double)(HEIGHT_ABOVE_ROAD);
		viewpoint1_z = player1_z;

		/* The eye is kept above the highest of the three wheels' road samples (external y = -road_height / 16 in
		   render space, more negative higher), unless every sample is off the road. */
		const double road_heights[3] = {
			g_gameState.front_left_road_height,
			g_gameState.front_right_road_height,
			g_gameState.rear_road_height,
		};
		double road_height = 0;
		bool road_found = false;
		for (int i = 0; i < 3; ++i)
		{
			const double sample = road_heights[i];
			if (sample != OFF_ROAD_HEIGHT && (!road_found || sample > road_height))
			{
				road_height = sample;
				road_found = true;
			}
		}
		if (road_found)
		{
			const double road_external_y_render = -road_height / 16.0;
			const double max_viewpoint_y = road_external_y_render - (double)(MIN_EYE_ABOVE_ROAD);
			if (viewpoint1_y > max_viewpoint_y)
			{
				viewpoint1_y = max_viewpoint_y;
			}
		}

		viewpoint1_x_angle = scr_angle_to_radians(player1_x_angle);
		viewpoint1_y_angle = scr_angle_to_radians(player1_y_angle);
		viewpoint1_z_angle = scr_angle_to_radians(player1_z_angle);
	}
}

/* ---- The step ---------------------------------------------------------------------------------------------------- */

static void StopEngineSound(void)
{
	if (g_soundState.engine_playing)
	{
		for (int i = 0; i < ENGINE_SOUNDS; i++)
		{
			scr_sound_stop(&g_soundState.engine[i]);
		}

		g_soundState.engine_playing = false;
	}
}

static void FrameMove(const scr_track* t)
{
	const uint32_t input = lastInput;

	bFrameMoved = false;

	if (g_gameMode == GAME_OVER)
	{
		StopEngineSound();
		return;
	}

	if (bPaused)
	{
		StopEngineSound();
	}

	if (t->track_id == NO_TRACK)
	{
		return;
	}

	if (g_gameMode == TRACK_PREVIEW || g_gameMode == GAME_IN_PROGRESS)
	{
		if (g_gameMode == GAME_IN_PROGRESS)
		{
			/* The engine and the wheels advance once a step. */
			if (!bPaused)
			{
				scr_frames_wheels_engine(&g_soundState);
			}
		}
	}
	else if (g_gameMode == TRACK_MENU)
	{
		StopEngineSound();
	}

	if (!bPaused)
	{
		scr_move_draw_bridge(&g_trackState, &g_gameState);
	}

	if (g_gameMode == TRACK_PREVIEW || g_gameMode == GAME_IN_PROGRESS)
	{
		if (!bPaused)
		{
			if (g_gameMode == GAME_IN_PROGRESS && !bPlayerPaused)
			{
				const scr_pose carPose = scr_car_behaviour(&g_trackState, &g_gameState, &g_soundState, input, player1_x,
				                                           player1_y, player1_z, player1_x_angle, player1_y_angle,
				                                           player1_z_angle);
				player1_x = carPose.x;
				player1_y = carPose.y;
				player1_z = carPose.z;
				player1_x_angle = carPose.x_angle;
				player1_y_angle = carPose.y_angle;
				player1_z_angle = carPose.z_angle;
			}

			const scr_pose oppPose = scr_opponent_behaviour(&g_trackState, &g_gameState, bOpponentPaused);
			opponent_x = oppPose.x;
			opponent_y = oppPose.y;
			opponent_z = oppPose.z;
			opponent_x_angle = oppPose.x_angle;
			opponent_y_angle = oppPose.y_angle;
			opponent_z_angle = oppPose.z_angle;
		}

		/* A paused race, or a paused car, holds its pose and its render state: they move only with the steps that move
		   the car. */
		if (!bPaused && !(g_gameMode == GAME_IN_PROGRESS && bPlayerPaused))
		{
			player1_y = scr_limit_viewpoint_y(&g_trackState, &g_gameState, player1_y);

			UpdateRenderAngles();
		}
	}

	if (g_gameMode == TRACK_MENU)
	{
		CalcTrackMenuViewpoint();
	}
	else if (g_gameMode == TRACK_PREVIEW)
	{
		CalcTrackPreviewViewpoint(t);
	}
	else if (g_gameMode == GAME_IN_PROGRESS)
	{
		CalcGameViewpoint();
	}

	if (!bPaused)
	{
		bFrameMoved = true;
		if (g_gameMode == GAME_IN_PROGRESS)
		{
			++raceSteps;
		}
	}
}

static double NowSeconds(void)
{
	return (double)sys_monotonic_ns() / 1e9;
}

/* The statics every race starts from, as a fresh process has them: the physics', the opponent's and the Draw Bridge's
   clock. The engine is stopped first, so that its looping sample is not left playing once its state is reset. */
static void ResetRaceStatics(void)
{
	StopEngineSound();
	scr_drive_reset();
	scr_opponent_reset();
	scr_draw_bridge_reset_clock();
	/* A race started paused is drawn before its first step gives the opponent a pose. */
	opponent_x = opponent_y = opponent_z = 0.0;
	opponent_x_angle = opponent_y_angle = opponent_z_angle = 0.0;
}

/* The car's pose, render state and camera as a step would leave them, for a race that has not stepped yet. */
static void PresentCar(void)
{
	const scr_pose pose = scr_car_pose(&g_gameState);
	scr_set_player_pose(&pose);
	player1_y = scr_limit_viewpoint_y(&g_trackState, &g_gameState, player1_y);
	UpdateRenderAngles();
	CalcGameViewpoint();
}

static void SelectTrack(void)
{
	ResetRaceStatics();
	g_gameState.new_game = true;
	scr_reset_player(&g_gameState);
	g_gameMode = TRACK_PREVIEW;
	bPlayerPaused = bOpponentPaused = bPaused = false;
}

/* A pause belongs to the race or preview it was taken in: carried over, the next screen would come up frozen with
   nothing on it to say why. A race starts as a fresh process's does, whatever the race before left: its car waits on
   the crane, where a race started paused shows it, and its first step drops it. */
static void StartGame(void)
{
	ResetRaceStatics();
	scr_game_init(&g_gameState);
	g_gameState.new_game = true;
	g_gameMode = GAME_IN_PROGRESS;
	scr_reset_lap_data(&g_gameState, OPPONENT);
	scr_reset_lap_data(&g_gameState, PLAYER);
	raceSteps = 0;
	gameEndTime = 0.0;
	finish_coast_steps = 0;
	g_gameState.boost_reserve = g_trackState.standard_boost;
	g_gameState.boost_unit = 0;
	bPlayerPaused = bOpponentPaused = bPaused = false;
	if (g_trackState.track_id != NO_TRACK)
	{
		scr_place_on_chains(&g_trackState, &g_gameState, g_trackState.players_start_piece);
		scr_players_road_position(&g_trackState, &g_gameState);
		PresentCar();
	}
}

/* What the original drew with each frame of the race, which is the game's step. A paused race draws nothing: its
   sparks and dust draw random numbers and play sounds, which must wait for the race to move again. */
static void AfterFrameMove(void)
{
	if (g_gameMode == GAME_IN_PROGRESS && bFrameMoved)
	{
		scr_draw_other_graphics(&g_gameState, &g_soundState);
		scr_update_damage(&g_gameState, &g_soundState);
		scr_update_lap_data(&g_gameState, &g_trackState);
	}
}

/* AppHandleKeyDown: the keys the game reads itself. */
static void HandleKeyDown(const uint32_t code)
{
	if (code >= '1' && code <= '8')
	{
		if (g_gameMode == TRACK_MENU)
		{
			/* A track that fails to convert leaves the menu as it was. */
			(void)scr_game_select_track((int32_t)(code - '1'));
		}
		return;
	}

	if (code == UI_KEY_LEFT)
	{
		if (g_gameMode == TRACK_MENU)
		{
			int32_t newTrack = g_trackState.track_id == NO_TRACK ? 0 : g_trackState.track_id - 1;
			if (newTrack < 0)
			{
				newTrack = NUM_TRACKS - 1;
			}
			(void)scr_game_select_track(newTrack);
		}
		else
		{
			lastInput |= KEY_P1_LEFT;
		}
		return;
	}
	if (code == UI_KEY_RIGHT)
	{
		if (g_gameMode == TRACK_MENU)
		{
			int32_t newTrack = g_trackState.track_id == NO_TRACK ? 0 : g_trackState.track_id + 1;
			if (newTrack >= NUM_TRACKS)
			{
				newTrack = 0;
			}
			(void)scr_game_select_track(newTrack);
		}
		else
		{
			lastInput |= KEY_P1_RIGHT;
		}
		return;
	}
	if (code == UI_KEY_CONTROL)
	{
		ctrlHeld = true;
		if (lastInput & KEY_P1_ACCEL)
		{
			lastInput |= KEY_P1_BOOST;
		}
		return;
	}
	if (code == UI_KEY_UP)
	{
		if (g_gameMode == TRACK_MENU)
		{
			scr_next_scenery();
		}
		else
		{
			lastInput |= KEY_P1_ACCEL;
			if (ctrlHeld)
			{
				lastInput |= KEY_P1_BOOST;
			}
		}
		return;
	}
	if (code == UI_KEY_DOWN)
	{
		if (g_gameMode == TRACK_MENU)
		{
			scr_next_scenery();
		}
		else
		{
			lastInput |= KEY_P1_BRAKE;
		}
		return;
	}
	if (code == UI_KEY_SPACE || code == 'S')
	{
		if (g_gameMode == GAME_IN_PROGRESS)
		{
			bOutsideView = !bOutsideView;
		}
		if (g_gameMode == TRACK_PREVIEW && g_trackState.track_id != NO_TRACK)
		{
			StartGame();
		}
		/* Without a track to preview, S and Space leave the menu as it was, as Start Race does. */
		if (g_gameMode == TRACK_MENU && g_trackState.track_id != NO_TRACK)
		{
			SelectTrack();
		}
	}
}

bool scr_key_down(const uint32_t key)
{
	const uint32_t code = key & UI_KEY_MASK;
	const bool is_driving_key = code == UI_KEY_LEFT || code == UI_KEY_RIGHT || code == UI_KEY_UP ||
	                            code == UI_KEY_DOWN || code == UI_KEY_CONTROL;
	const bool is_direct_game_key = (code >= '1' && code <= '8') || code == UI_KEY_SPACE || code == 'S' ||
	                                is_driving_key;

	/* Alt's chords belong to the window. The menus' keys are the commands', and a disabled command's do nothing. */
	if ((key & UI_MOD_ALT) != 0)
	{
		return false;
	}

	/* A held arrow keeps cycling tracks or scenery in the track menu, but a repeat must not toggle screens. */
	if ((key & UI_MOD_REPEAT) != 0)
	{
		if (is_driving_key)
		{
			HandleKeyDown(code);
		}
		return is_direct_game_key;
	}

	if (is_direct_game_key)
	{
		HandleKeyDown(code);
		return true;
	}
	return false;
}

static void ResetInput(void)
{
	lastInput = 0;
	ctrlHeld = false;
}

bool scr_game_is_paused(void)
{
	return bPaused;
}

bool scr_sound_available(void)
{
	return g_soundAvailable;
}

scr_view scr_view_state(void)
{
	scr_view view;
	memset(&view, 0, sizeof view);
	view.mode = g_gameMode;
	view.paused = bPaused;
	view.player_paused = bPlayerPaused;
	view.opponent_paused = bOpponentPaused;
	view.outside_view = bOutsideView;
	view.frame_gap = frameGap;
	view.race_steps = raceSteps;
	view.game_end_time = gameEndTime;
	view.track_revision = g_trackRevision;

	view.viewpoint_x = viewpoint1_x;
	view.viewpoint_y = viewpoint1_y;
	view.viewpoint_z = viewpoint1_z;
	view.viewpoint_x_angle = viewpoint1_x_angle;
	view.viewpoint_y_angle = viewpoint1_y_angle;
	view.viewpoint_z_angle = viewpoint1_z_angle;
	view.target_x = target_x;
	view.target_y = target_y;
	view.target_z = target_z;

	view.player_x = player1_x;
	view.player_y = player1_y;
	view.player_z = player1_z;
	view.player_yaw_angle = player1_y_angle;
	view.render_car_y = render_car_y;
	view.render_x_angle = render_x_angle;
	view.render_z_angle = render_z_angle;
	for (int i = 0; i < 4; ++i)
	{
		view.render_wheel_y[i] = render_wheel_y[i];
	}

	view.opponent_x = opponent_x;
	view.opponent_y = opponent_y;
	view.opponent_z = opponent_z;
	view.opponent_x_angle = opponent_x_angle;
	view.opponent_y_angle = opponent_y_angle;
	view.opponent_z_angle = opponent_z_angle;
	return view;
}

const scr_game* scr_game_state(void)
{
	return &g_gameState;
}

const scr_track* scr_track_state(void)
{
	return &g_trackState;
}

scr_game* scr_game_state_mut(void)
{
	return &g_gameState;
}

scr_track* scr_track_state_mut(void)
{
	return &g_trackState;
}

scr_sound* scr_sound_state(void)
{
	return &g_soundState;
}

scr_pose scr_player_pose(void)
{
	return (scr_pose){player1_x, player1_y, player1_z, player1_x_angle, player1_y_angle, player1_z_angle};
}

void scr_set_player_pose(const scr_pose* pose)
{
	player1_x = pose->x;
	player1_y = pose->y;
	player1_z = pose->z;
	player1_x_angle = pose->x_angle;
	player1_y_angle = pose->y_angle;
	player1_z_angle = pose->z_angle;
}

scr_pose scr_opponent_pose(void)
{
	return (scr_pose){opponent_x, opponent_y, opponent_z, opponent_x_angle, opponent_y_angle, opponent_z_angle};
}

/* ---- The commands ------------------------------------------------------------------------------------------------ */

void scr_game_start_or_preview(void)
{
	if (g_gameMode == TRACK_MENU && g_trackState.track_id != NO_TRACK)
	{
		SelectTrack();
	}
	else if (g_gameMode == TRACK_PREVIEW)
	{
		StartGame();
	}
}

void scr_game_restart_race(void)
{
	StartGame();
}

void scr_game_back_to_menu(void)
{
	if (g_gameMode != TRACK_MENU)
	{
		g_gameMode = TRACK_MENU;
		g_gameState.opponents_id = NO_OPPONENT;
		scr_reset_draw_bridge(&g_trackState, &g_gameState);
		bPaused = false;
	}
}

void scr_game_set_paused(const bool paused)
{
	bPaused = paused;
}

void scr_game_reverse_car(void)
{
	if (g_gameMode == GAME_IN_PROGRESS)
	{
		player1_y_angle = scr_wrap_angle(player1_y_angle + DEGREES_180);
		g_gameState.initialise_player = true;
	}
}

bool scr_game_select_track(const int32_t track_id)
{
	if (!scr_convert_track(&g_trackState, track_id))
	{
		return false;
	}
	++g_trackRevision;
	return true;
}

void scr_game_toggle_outside_view(void)
{
	bOutsideView = !bOutsideView;
}

void scr_game_increase_speed(void)
{
	if (frameGap > 1)
	{
		--frameGap;
	}
}

void scr_game_decrease_speed(void)
{
	++frameGap;
}

void scr_game_toggle_pause_player(void)
{
	bPlayerPaused = !bPlayerPaused;
}

void scr_game_toggle_pause_opponent(void)
{
	bOpponentPaused = !bOpponentPaused;
}

/* ---- The description --------------------------------------------------------------------------------------------- */

/* Text appended to out, cut where it does not fit. */
typedef struct scr_text
{
	char* p;
	size_t cap;
	size_t len;
} scr_text;

static void text_add(scr_text* t, const char* s)
{
	if (t->cap == 0)
	{
		return;
	}
	const size_t room = t->cap - 1 - t->len;
	size_t n = strlen(s);
	if (n > room)
	{
		n = room;
	}
	memcpy(t->p + t->len, s, n);
	t->len += n;
	t->p[t->len] = '\0';
}

static void text_add_int(scr_text* t, const char* before, const int32_t value)
{
	char number[48];
	(void)snprintf(number, sizeof number, "%s%d", before, (int)value);
	text_add(t, number);
}

static void member_text(txt_json_writer* json, const char* key, const char* value)
{
	txt_json_writer_member_text(json, dd_string_cstr(key), dd_string_cstr(value));
}

static void member_int(txt_json_writer* json, const char* key, const int32_t value)
{
	txt_json_writer_member_integer(json, dd_string_cstr(key), value);
}

static void member_bool(txt_json_writer* json, const char* key, const bool value)
{
	txt_json_writer_member_boolean(json, dd_string_cstr(key), value);
}

static const char* PieceKind(const int32_t type)
{
	if (type == 0x00)
	{
		return "straight";
	}
	if (type == 0x40)
	{
		return "diagonal";
	}
	if (type == 0x80)
	{
		return "curve_right";
	}
	if (type == 0xC0)
	{
		return "curve_left";
	}
	return "other";
}

size_t scr_describe(txt_json_writer* json, const bool telemetry, char* out, const size_t out_size)
{
	scr_text text = {out, out_size, 0};
	if (out_size > 0)
	{
		out[0] = '\0';
	}

	const char* screen = g_gameMode == TRACK_MENU         ? "track menu"
	                     : g_gameMode == TRACK_PREVIEW    ? "preview"
	                     : g_gameMode == GAME_IN_PROGRESS ? "race"
	                                                      : "game over";
	const char* track = g_trackState.track_id != NO_TRACK ? scr_track_name(g_trackState.track_id) : "";
	member_text(json, "screen", screen);
	if (track[0] != '\0')
	{
		member_text(json, "track", track);
	}
	member_bool(json, "paused", bPaused);

	text_add(&text, screen);
	if (track[0] != '\0')
	{
		text_add(&text, ": ");
		text_add(&text, track);
	}
	const bool racing = g_gameMode == GAME_IN_PROGRESS || g_gameMode == GAME_OVER;
	const scr_game* game = &g_gameState;
	if (racing)
	{
		if (game->opponents_id != NO_OPPONENT)
		{
			member_text(json, "opponent", scr_opponent_name(game->opponents_id));
		}
		member_int(json, "lap", game->lap_number[PLAYER]);
		member_int(json, "speed", scr_display_speed(game));
		member_int(json, "boost", game->boost_reserve);
		member_int(json, "damage", game->new_damage);
		member_int(json, "opponent_distance", scr_opponents_distance(game));
		member_bool(json, "outside_camera", bOutsideView);
		if (game->race_finished)
		{
			member_text(json, "result", game->race_won ? "won" : "lost");
		}
		text_add_int(&text, ", lap ", game->lap_number[PLAYER]);
		text_add_int(&text, ", speed ", scr_display_speed(game));
		text_add_int(&text, ", boost ", game->boost_reserve);
		text_add_int(&text, ", damage ", game->new_damage);
		text_add_int(&text, ", opponent distance ", scr_opponents_distance(game));
		if (game->race_finished)
		{
			text_add(&text, game->race_won ? ", race won" : ", race lost");
		}
	}
	if (bPaused)
	{
		text_add(&text, " (paused)");
	}

	if (!telemetry)
	{
		return text.len;
	}
	member_int(json, "track_id", g_trackState.track_id);
	if (!racing)
	{
		return text.len;
	}

	const scr_track* t = &g_trackState;
	const double heading_deg = scr_wrap_angle(game->player_y_angle) * 360.0 / (double)(MAX_ANGLE);
	member_int(json, "piece", game->player_current_piece);
	member_int(json, "piece_count", t->num_pieces);
	member_int(json, "segment", game->player_current_segment);
	member_int(json, "road_x", game->players_road_x_position);
	member_int(json, "road_width", ROAD_WIDTH);
	member_bool(json, "touching_road", game->touching_road);
	member_bool(json, "on_chains", game->on_chains != 0);
	member_bool(json, "drop_start_done", game->drop_start_done);
	member_bool(json, "off_left", game->off_left != 0);
	member_bool(json, "off_right", game->off_right != 0);
	member_bool(json, "wheel_off_road", game->any_wheel_off_road);
	txt_json_writer_member_number(json, dd_string_cstr("heading_deg"), round(heading_deg * 10.0) / 10.0);

	txt_json_writer_key(json, dd_string_cstr("upcoming_pieces"));
	txt_json_writer_array(json);
	if (t->num_pieces > 0)
	{
		for (int32_t i = 0; i < 3; ++i)
		{
			const int32_t idx = (game->player_current_piece + i) % t->num_pieces;
			const scr_piece* p = &t->pieces[idx];
			txt_json_writer_object(json);
			member_int(json, "index", idx);
			member_text(json, "type", PieceKind(p->type));
			member_int(json, "steering_amount", p->steering_amount);
			member_int(json, "segments", p->num_segments);
			txt_json_writer_end_object(json);
		}
	}
	txt_json_writer_end_array(json);
	text_add_int(&text, " [piece ", game->player_current_piece);
	text_add_int(&text, "/", t->num_pieces);
	text_add_int(&text, ", road_x ", game->players_road_x_position);
	text_add_int(&text, "/", ROAD_WIDTH);
	text_add(&text, game->touching_road ? ", on road]" : ", airborne]");
	return text.len;
}

/* ---- Running ----------------------------------------------------------------------------------------------------- */

bool scr_start_race(const int32_t track_id, const bool wait_for_drop, const bool pause_after)
{
	if (track_id < 0 || track_id >= NUM_TRACKS)
	{
		return false;
	}
	if (!scr_game_select_track(track_id))
	{
		return false;
	}
	SelectTrack();
	StartGame();
	bPaused = false;
	if (wait_for_drop)
	{
		/* The car is on the crane from the start; the first step lowers it. */
		const scr_keys none = {0};
		scr_app_step(&none);
		for (int i = 0; i < 120 && (g_gameState.on_chains || !g_gameState.drop_start_done); ++i)
		{
			scr_app_step(&none);
		}
	}
	bPaused = pause_after;
	return true;
}

void scr_game_step(const scr_keys* keys)
{
	lastInput = 0;
	if (keys->left)
	{
		lastInput |= KEY_P1_LEFT;
	}
	if (keys->right)
	{
		lastInput |= KEY_P1_RIGHT;
	}
	if (keys->up)
	{
		lastInput |= KEY_P1_ACCEL;
	}
	if (keys->down)
	{
		lastInput |= KEY_P1_BRAKE;
	}
	ctrlHeld = keys->ctrl;
	if (ctrlHeld && (lastInput & KEY_P1_ACCEL))
	{
		lastInput |= KEY_P1_BOOST;
	}

	FrameMove(&g_trackState);
	AfterFrameMove();
}

void scr_app_step(const scr_keys* keys)
{
	scr_game_step(keys);
	if (g_gameMode != GAME_IN_PROGRESS || !bFrameMoved || !g_gameState.race_finished)
	{
		return;
	}
	if (finish_coast_steps == 0)
	{
		gameEndTime = NowSeconds();
		finish_coast_steps = FINISH_COAST_STEPS;
	}
	else if (--finish_coast_steps == 0)
	{
		g_gameMode = GAME_OVER;
		StopEngineSound();
	}
}

int32_t scr_advance_frames(const int32_t frames, const scr_keys* keys)
{
	int32_t run = 0;
	while (run < frames)
	{
		scr_app_step(keys);
		++run;
		if (g_gameMode != GAME_IN_PROGRESS)
		{
			break;
		}
	}
	return run;
}

double scr_steps_per_second(void)
{
	/* The default frame gap runs the Amiga's 25 steps a second; the Speed menu moves it a step at a time. */
	return (DEFAULT_FRAME_GAP + 1) / (SIMULATION_STEP_SECONDS * (frameGap + 1));
}

/* ---- Sounds ------------------------------------------------------------------------------------------------------ */

/* One of the embedded WAVs, held by the mixer: false where it is missing or the mixer refuses it. */
static bool LoadSound(const char* name, pf_sound* out)
{
	const dd_view_u8 wav = sys_resource_bytes(dd_string_cstr(name));
	if (wav.len == 0)
	{
		return false;
	}
	return pf_sound_create(wav, sys_heap_allocator(), out) == DD_OK;
}

static void SoundDestroy(scr_sound* s)
{
	pf_sound* all[6] = {&s->wreck, &s->hit_car, &s->grounded, &s->creak, &s->smash, &s->off_road};
	for (int i = 0; i < 6; i++)
	{
		if (all[i]->native != 0)
		{
			pf_sound_destroy(all[i]);
		}
	}
	for (int i = 0; i < ENGINE_SOUNDS; i++)
	{
		if (s->engine[i].native != 0)
		{
			pf_sound_destroy(&s->engine[i]);
		}
	}
	s->engine_playing = false;
}

static bool SoundSetup(scr_sound* s)
{
	if (!LoadSound("Wreck.wav", &s->wreck))
	{
		return false;
	}
	scr_sound_set_pan(&s->wreck, PAN_RIGHT);
	scr_sound_set_volume(&s->wreck, 64);

	if (!LoadSound("HitCar.wav", &s->hit_car))
	{
		return false;
	}
	scr_sound_set_frequency(&s->hit_car, AMIGA_PAL_HZ / 238);
	scr_sound_set_pan(&s->hit_car, PAN_RIGHT);
	scr_sound_set_volume(&s->hit_car, 56);

	if (!LoadSound("Grounded.wav", &s->grounded))
	{
		return false;
	}
	scr_sound_set_frequency(&s->grounded, AMIGA_PAL_HZ / 400);
	scr_sound_set_pan(&s->grounded, PAN_RIGHT);

	if (!LoadSound("Creak.wav", &s->creak))
	{
		return false;
	}
	scr_sound_set_frequency(&s->creak, AMIGA_PAL_HZ / 238);
	scr_sound_set_pan(&s->creak, PAN_RIGHT);
	scr_sound_set_volume(&s->creak, 64);

	if (!LoadSound("Smash.wav", &s->smash))
	{
		return false;
	}
	scr_sound_set_frequency(&s->smash, AMIGA_PAL_HZ / 280);
	scr_sound_set_pan(&s->smash, PAN_LEFT);
	scr_sound_set_volume(&s->smash, 64);

	if (!LoadSound("OffRoad.wav", &s->off_road))
	{
		return false;
	}
	scr_sound_set_pan(&s->off_road, PAN_RIGHT);
	scr_sound_set_volume(&s->off_road, 64);

	static const char* const engineNames[ENGINE_SOUNDS] = {"TickOver.wav",     "EnginePitch2.wav", "EnginePitch3.wav",
	                                                       "EnginePitch4.wav", "EnginePitch5.wav", "EnginePitch6.wav",
	                                                       "EnginePitch7.wav", "EnginePitch8.wav"};
	for (int i = 0; i < ENGINE_SOUNDS; i++)
	{
		if (!LoadSound(engineNames[i], &s->engine[i]))
		{
			return false;
		}
	}

	for (int i = 0; i < ENGINE_SOUNDS; i++)
	{
		scr_sound_set_pan(&s->engine[i], PAN_LEFT);
		scr_sound_set_volume(&s->engine[i], 48 / 2);
	}

	return true;
}

/* InitialiseData: the first track converted, and the random numbers seeded from the clock's seconds, as
   srand(time(NULL)) seeds them. */
static void InitialiseData(void)
{
	(void)scr_convert_track(&g_trackState, LITTLE_RAMP);
	++g_trackRevision;
	/* time(NULL): sys's instants count 100 ns from 1601, the C runtime's seconds from 1970. */
	const int64_t unix_seconds = (sys_utc_now() - 116444736000000000) / 10000000;
	scr_srand((uint32_t)unix_seconds);
}

bool scr_app_init(const bool sound)
{
	/* The game's and the track's starting state, and the statics every race starts from: the opponent's speed tables
	   included, which nothing else sets before the first race. */
	scr_game_init(&g_gameState);
	ResetRaceStatics();
	scr_track_reset(&g_trackState);
	InitialiseData();

	/* Without a usable audio device, or asked for none, the game runs silent and its title says so. A sound that cannot
	   be made leaves none of them held. */
	g_soundAvailable = sound && SoundSetup(&g_soundState);
	if (!g_soundAvailable)
	{
		SoundDestroy(&g_soundState);
		memset(&g_soundState, 0, sizeof g_soundState);
	}
	return true;
}

/* The race stands still while the window is minimised, so the engine must too: it is a looping sound, and only
   FrameMove would otherwise stop it. */
void scr_idle_minimized(void)
{
	StopEngineSound();
	ResetInput();
}

void scr_app_shutdown(void)
{
	scr_free_track(&g_trackState);
	SoundDestroy(&g_soundState);
	memset(&g_soundState, 0, sizeof g_soundState);
}

void scr_game_reset_all(const uint32_t seed)
{
	StopEngineSound();
	scr_drive_reset();
	scr_opponent_reset();
	scr_track_module_reset();
	scr_backdrop_reset();

	scr_game_init(&g_gameState);
	scr_free_track(&g_trackState);
	scr_track_reset(&g_trackState);
	g_gameMode = TRACK_MENU;
	ResetInput();
	frameGap = DEFAULT_FRAME_GAP;
	bFrameMoved = false;
	bPaused = bPlayerPaused = bOpponentPaused = bOutsideView = false;
	raceSteps = 0;
	gameEndTime = 0.0;
	finish_coast_steps = 0;
	player1_x = player1_y = player1_z = 0.0;
	player1_x_angle = player1_y_angle = player1_z_angle = 0.0;
	opponent_x = opponent_y = opponent_z = 0.0;
	opponent_x_angle = opponent_y_angle = opponent_z_angle = 0.0;
	viewpoint1_x = viewpoint1_y = viewpoint1_z = 0.0;
	viewpoint1_x_angle = viewpoint1_y_angle = viewpoint1_z_angle = 0.0;
	target_x = target_y = target_z = 0.0;
	render_x_angle = render_z_angle = render_car_y = 0.0;
	for (int i = 0; i < 4; ++i)
	{
		render_wheel_y[i] = 0.0;
	}
	circle_y_angle = 0.0;

	InitialiseData();
	scr_srand(seed);
}

/* ---- Rotation helpers -------------------------------------------------------------------------------------------- */

static double LockAngleRad(const double opposite, const double adjacent, const bool clockwise)
{
	/* atan2 handles all four quadrants and (0, 0), which is 0. */
	double radians = atan2(opposite, adjacent);
	if (clockwise)
	{
		radians = -radians;
	}
	return radians;
}

/* The rotation coefficients for the order Y, X, Z, anti-clockwise. */
scr_rotation scr_yxz_rotation(const double x_angle, const double y_angle, const double z_angle)
{
	const double rx = x_angle * ANGLE_TO_RADIANS;
	const double ry = y_angle * ANGLE_TO_RADIANS;
	const double rz = z_angle * ANGLE_TO_RADIANS;
	const double sin_x = sin(rx);
	const double cos_x = cos(rx);
	const double sin_y = sin(ry);
	const double cos_y = cos(ry);
	const double sin_z = sin(rz);
	const double cos_z = cos(rz);

	scr_rotation rot;

	rot.coeffs[X_X_COMP] = cos_y * cos_z + sin_x * sin_y * sin_z;
	rot.coeffs[X_Y_COMP] = -(cos_x * sin_z);
	rot.coeffs[X_Z_COMP] = -(sin_y * cos_z) + sin_x * cos_y * sin_z;

	rot.coeffs[Y_X_COMP] = cos_y * sin_z - sin_x * sin_y * cos_z;
	rot.coeffs[Y_Y_COMP] = cos_x * cos_z;
	rot.coeffs[Y_Z_COMP] = -(sin_y * sin_z) - sin_x * cos_y * cos_z;

	rot.coeffs[Z_X_COMP] = cos_x * sin_y;
	rot.coeffs[Z_Y_COMP] = sin_x;
	rot.coeffs[Z_Z_COMP] = cos_x * cos_y;

	return rot;
}

scr_vec3 scr_world_offset(const scr_rotation* rot, const double x, const double y, const double z)
{
	scr_vec3 result;

	result.x = x * rot->coeffs[X_X_COMP] + y * rot->coeffs[Y_X_COMP] + z * rot->coeffs[Z_X_COMP];
	result.y = x * rot->coeffs[X_Y_COMP] + y * rot->coeffs[Y_Y_COMP] + z * rot->coeffs[Z_Y_COMP];
	result.z = x * rot->coeffs[X_Z_COMP] + y * rot->coeffs[Y_Z_COMP] + z * rot->coeffs[Z_Z_COMP];

	return result;
}

/* The x and y angles, in radians, that point the viewpoint at the target. */
scr_view_angle scr_lock_viewpoint(const double viewpoint_x, const double viewpoint_y, const double viewpoint_z,
                                  const double tgt_x, const double tgt_y, const double tgt_z)
{
	scr_view_angle result;

	const double dx = tgt_x - viewpoint_x;
	const double dz = tgt_z - viewpoint_z;
	result.y_angle = LockAngleRad(dx, dz, false);

	/* Pitch, with the horizontal distance as the adjacent: atan2 needs no normalising. */
	const double horiz = sqrt(dx * dx + dz * dz);
	const double dy = tgt_y - viewpoint_y;
	result.x_angle = LockAngleRad(dy, horiz, false);

	return result;
}
