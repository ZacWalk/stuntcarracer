/* Stunt Car Racer's simulation: the track, the player's car, the opponent, the race and the sounds they make. Each
   module keeps its state in statics of its own file, and each has a reset that puts every one back to its starting
   value, so a race replayed in one process runs as a fresh process does.

   Angles are doubles in Amiga units, a full circle MAX_ANGLE; world coordinates and rotation components are doubles
   in physical units. The physics' arithmetic keeps a fixed order and fixed types: a seeded race gives the bits of the
   golden digests (tests/race_tests.c). */

#ifndef SCR_GAME_H
#define SCR_GAME_H

#include "dd.h"

#include "libdesktop/platform/audio.h"

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

/* ---- Constants ---------------------------------------------------------------------------------------------------- */

enum
{
	AMIGA_PAL_HZ = 3546895,
	WINDOW_WIDTH = 640,
	WINDOW_HEIGHT = 480,
	SCR_BASE_COLOUR = 26,
	PRECISION = 16384,
	LOG_PRECISION = 14,
	PC_FACTOR = 2,
	MAX_POLY_SIDES = 8,
	AMIGA_VOLUME_MAX = 64,

	MAX_ANGLE = 65536,
	DEGREES_360 = MAX_ANGLE,
	DEGREES_270 = 3 * MAX_ANGLE / 4,
	DEGREES_180 = MAX_ANGLE / 2,
	DEGREES_90 = MAX_ANGLE / 4,
	DEGREES_0 = 0,

	X_X_COMP = 0,
	X_Y_COMP = 1,
	X_Z_COMP = 2,
	Y_X_COMP = 3,
	Y_Y_COMP = 4,
	Y_Z_COMP = 5,
	Z_X_COMP = 6,
	Z_Y_COMP = 7,
	Z_Z_COMP = 8,
	NUM_TRIG_COEFFS = Z_Z_COMP + 1,

	NO_OPPONENT = -1,
	NUM_OPPONENTS = 11,

	MAX_PIECES_PER_TRACK = 100,
	MAX_SEGMENTS_PER_PIECE = 13,
	/* Four corners at each end of each segment: a piece's coords. */
	MAX_COORDS_PER_PIECE = (MAX_SEGMENTS_PER_PIECE + 1) * 4,
	NUM_TRACK_CUBES = 16,
	CUBE_SIZE = 0x04000000, /* (0x800 * PC_FACTOR * PRECISION) */
	LOG_CUBE_SIZE = 26,
	TRACK_BOTTOM_Y = 0,

	/* Track numbers do not correspond to track league positions. */
	NO_TRACK = -1,
	LITTLE_RAMP = 0,
	STEPPING_STONES = 1,
	HUMP_BACK = 2,
	BIG_RAMP = 3,
	SKI_JUMP = 4,
	DRAW_BRIDGE = 5,
	HIGH_JUMP = 6,
	ROLLER_COASTER = 7,
	NUM_TRACKS = 8,

	CAR_WIDTH = 64,
	CAR_LENGTH = 128,

	KEY_P1_LEFT = 0x00000001,
	KEY_P1_RIGHT = 0x00000002,
	KEY_P1_BRAKE = 0x00000008,
	KEY_P1_ACCEL = 0x00000010,
	KEY_P1_BOOST = 0x00000020,

	REDUCTION = 238, /* (238/256) */
	INCREASE = 276,  /* (276/256) */

	MAX_AMIGA_VOLUME = 64,
	DIRECTX_VOLUME_FACTOR = 100, /* hundredths of decibels */
	GRAVITY_ACCELERATION = 317,
	ROAD_WIDTH = 0x0180,
	SURFACE_SIZE = 1024,
	LOG_SURFACE_SIZE = 10,
	OFF_ROAD_HEIGHT = 0x1000,
	OFF_TRACK_LIMIT = 64, /* count after which player is put back on track */
	LOCAL_Y_FACTOR = 4,

	VCAR_WIDTH = 162,  /* ((width 27+27 * segment width 384) / surface factor 256) * PC_FACTOR */
	VCAR_LENGTH = 256, /* ((length 128 * segment length 256) / surface factor 256) * PC_FACTOR */
	VCAR_HEIGHT = 162,

	ENGINE_SOUNDS = 8,
	DEFAULT_FRAME_GAP = 4,
};

static const double PI = 3.14159265358979323846;
static const double SCR_PI = 3.14159265358979323846;
static const double FURTHEST_Z = 131072.0;
static const double ANGLE_TO_RADIANS = 2.0 * 3.14159265358979323846 / 65536;
/* Cube size in render-space world units (CUBE_SIZE / PRECISION): the step from a piece's cube index to a world
   offset. */
static const double WORLD_CUBE_SIZE = 67108864.0 / 16384;
static const double SIMULATION_STEP_SECONDS = 1.0 / 25.0;
static const float PAN_LEFT = -1.0f;
static const float PAN_CENTER = 0.0f;
static const float PAN_RIGHT = 1.0f;

/* ---- Small value types -------------------------------------------------------------------------------------------- */

typedef struct scr_palette_colour
{
	uint8_t r, g, b;
} scr_palette_colour;

typedef struct scr_point
{
	int32_t x, y;
} scr_point;

typedef struct scr_size
{
	int32_t width;
	int32_t height;
} scr_size;

/* The driving keys held at a step: the arrows steer, accelerate and brake, and Ctrl boosts while accelerating. */
typedef struct scr_keys
{
	bool left;
	bool right;
	bool up;
	bool down;
	bool ctrl;
} scr_keys;

typedef struct scr_coord3
{
	double x;
	double y;
	double z;
} scr_coord3;

typedef struct scr_coord2
{
	int32_t x;
	int32_t y;
} scr_coord2;

typedef struct scr_coord_xz
{
	double x;
	double z;
} scr_coord_xz;

typedef struct scr_coord_y
{
	double y;
} scr_coord_y;

/* View angles in radians, from scr_lock_viewpoint, for the renderer. */
typedef struct scr_view_angle
{
	double x_angle;
	double y_angle;
} scr_view_angle;

/* A 3x3 rotation, its components in [-1, 1], from scr_yxz_rotation. */
typedef struct scr_rotation
{
	double coeffs[NUM_TRIG_COEFFS];
} scr_rotation;

/* A world-space displacement. */
typedef struct scr_vec3
{
	double x, y, z;
} scr_vec3;

/* A car's place: world units, and angles in MAX_ANGLE units for the player, radians for the opponent. */
typedef struct scr_pose
{
	double x;
	double y;
	double z;
	double x_angle;
	double y_angle;
	double z_angle;
} scr_pose;

typedef enum scr_mode
{
	TRACK_MENU = 0,
	TRACK_PREVIEW,
	GAME_IN_PROGRESS,
	GAME_OVER
} scr_mode;

typedef enum scr_car
{
	OPPONENT = 0,
	PLAYER,
	NUM_CARS
} scr_car;

/* ---- Track -------------------------------------------------------------------------------------------------------- */

typedef struct scr_piece
{
	int32_t x, y, z;           /* front left corner, within world */
	int32_t rough_piece_angle; /* 0, 90, 180, 270 degrees (internal angle format) */
	int32_t opposite_direction;
	int32_t curve_to_left;
	int32_t type; /* 0x00 STRAIGHT, 0x40 DIAGONAL, 0x80 CURVE RIGHT, 0xC0 CURVE LEFT */
	int32_t length_reduction;
	int32_t steering_amount;
	int32_t num_segments;
	int32_t first_segment;
	int32_t initial_colour;
	uint8_t road_colour[MAX_SEGMENTS_PER_PIECE];
	uint8_t sides_colour;
	/* A piece uses (num_segments + 1) * 4 of these; every piece has room for the most any piece uses. */
	scr_coord3 coords[MAX_COORDS_PER_PIECE];
} scr_piece;

typedef struct scr_track
{
	int32_t track_id;
	scr_piece pieces[MAX_PIECES_PER_TRACK];
	int32_t map[NUM_TRACK_CUBES][NUM_TRACK_CUBES];
	int32_t num_pieces;
	int32_t num_segments;
	int32_t players_start_piece;
	int32_t start_line_piece;
	int32_t half_a_lap_piece;
	int32_t standard_boost;
	int32_t super_boost;
	uint8_t sections_car_can_be_put_on[16];
} scr_track;

/* ---- The race ------------------------------------------------------------------------------------------------------ */

typedef struct scr_game
{
	int32_t player_current_piece;
	int32_t player_current_segment;
	int32_t players_distance_into_section;
	int32_t players_road_x_position;
	int32_t rear_wheel_surface_x_position;
	double player_y;
	double player_z_speed;

	int32_t front_left_damage;
	int32_t front_right_damage;
	int32_t rear_damage;
	int32_t damaged;
	int32_t new_damage;

	double car_collision_x_acceleration;
	double car_collision_y_acceleration;
	double car_collision_z_acceleration;

	int32_t boost_reserve;
	int32_t boost_unit;
	int32_t initialise_player;

	bool drop_start_done;
	bool touching_road;

	double player_x, player_z;
	double player_x_angle, player_y_angle, player_z_angle;
	double player_world_x_speed, player_world_y_speed, player_world_z_speed;
	double player_x_speed, player_y_speed;

	int32_t accelerate, brake;
	int32_t accelerating; /* previous control state */

	int32_t engine_power;     /* (240 standard, 320 super) */
	int32_t boost_unit_value; /* (16 standard, 12 super) */

	int32_t left_right_value;
	double engine_z_acceleration;
	int32_t boost_activated;

	double rear_wheel_x_offset, rear_wheel_z_offset;
	double front_left_wheel_x_offset, front_left_wheel_z_offset;
	double front_right_wheel_x_offset, front_right_wheel_z_offset;

	double front_left_road_height;
	double front_right_road_height;
	double rear_road_height;

	double front_left_actual_height;
	double front_right_actual_height;
	double rear_actual_height;

	int32_t off_left, off_right;
	int32_t wheel_off_road;  /* the wheel being sampled; CalculateRoadWheelHeight clears it */
	bool any_wheel_off_road; /* any of the three wheels, at the last road-height sample */
	double distance_off_road;
	int32_t at_side_byte, which_side_byte;
	int32_t smaller_limit_required;

	int32_t wreck_wheel_height_reduction; /* 0x200 if wrecked */

	int32_t on_chains;
	double chain_height_remaining;

	double player_distance_off_road;
	int32_t off_map_status;

	int32_t off_track_count;

	double gravity_x_acceleration, gravity_y_acceleration, gravity_z_acceleration;

	int32_t grounded_delay;
	int32_t grounded_count;
	int32_t damage_value;
	int32_t damaged_count;

	double front_left_amount_below_road, front_right_amount_below_road, rear_amount_below_road;
	double old_front_left_difference, old_front_right_difference, old_rear_difference;

	int32_t smashed_countdown;

	double car_to_road_collision_z_acceleration;

	double player_x_acceleration, player_y_acceleration, player_z_acceleration;
	double total_world_x_acceleration, total_world_y_acceleration, total_world_z_acceleration;
	double player_x_rotation_speed, player_y_rotation_speed, player_z_rotation_speed;
	double player_final_x_rotation_speed, player_final_y_rotation_speed, player_final_z_rotation_speed;
	double player_x_rotation_acceleration, player_y_rotation_acceleration, player_z_rotation_acceleration;

	bool race_finished;
	bool race_won;
	int32_t lap_number[NUM_CARS];
	bool new_game;

	int32_t opponents_id;
	int32_t opponents_current_piece;
	bool player_close_to_opponent;
	bool opponent_behind_player;
} scr_game;

/* The game runs happily with no audio device - and the headless tests never open one - so every sound call
   tolerates a sound that is not there (native 0). */
typedef struct scr_sound
{
	pf_sound wreck;
	pf_sound hit_car;
	pf_sound grounded;
	pf_sound creak;
	pf_sound smash;
	pf_sound off_road;
	pf_sound engine[ENGINE_SOUNDS];
	bool engine_playing;
} scr_sound;

/* Read-only snapshot of the simulation, for the view's drawing, the HUD and the menus' enabled and checked states. */
typedef struct scr_view
{
	scr_mode mode;
	bool paused;
	bool player_paused;
	bool opponent_paused;
	bool outside_view;
	int32_t frame_gap;
	int32_t race_steps; /* the unpaused steps of the race so far */
	double game_end_time;
	uint64_t track_revision;

	/* Viewpoint in render-space world units; angles in radians. */
	double viewpoint_x;
	double viewpoint_y;
	double viewpoint_z;
	double viewpoint_x_angle;
	double viewpoint_y_angle;
	double viewpoint_z_angle;
	/* LookAt target for the menu and preview, render-space world units (the same Y convention as viewpoint_y). */
	double target_x;
	double target_y;
	double target_z;

	/* Player car pose: world units, yaw, pitch and roll in MAX_ANGLE units. */
	double player_x;
	double player_y;
	double player_z;
	double player_yaw_angle;
	double render_car_y;
	double render_x_angle;
	double render_z_angle;
	double render_wheel_y[4];

	/* Opponent car pose: world units, angles in radians. */
	double opponent_x;
	double opponent_y;
	double opponent_z;
	double opponent_x_angle;
	double opponent_y_angle;
	double opponent_z_angle;
} scr_view;

/* ---- Helpers ------------------------------------------------------------------------------------------------------ */

/* Wraps an angle in MAX_ANGLE units into [0, MAX_ANGLE). */
static inline double scr_wrap_angle(double a)
{
	a = fmod(a, (double)MAX_ANGLE);
	if (a < 0)
	{
		a += MAX_ANGLE;
	}
	return a;
}

static inline int32_t scr_abs_i32(const int32_t v)
{
	return v < 0 ? -v : v;
}

static inline double scr_angle_to_radians(const double a)
{
	return a * ANGLE_TO_RADIANS;
}

/* The game's AARRGGBB packing. */
static inline uint32_t scr_argb(const uint32_t a, const uint32_t r, const uint32_t g, const uint32_t b)
{
	return (a & 0xff) << 24 | (r & 0xff) << 16 | (g & 0xff) << 8 | (b & 0xff);
}

static inline uint32_t scr_xrgb(const uint32_t r, const uint32_t g, const uint32_t b)
{
	return scr_argb(0xff, r, g, b);
}

static inline void scr_sound_play(pf_sound* s, const bool loop)
{
	if (s->native)
	{
		pf_sound_play(s, loop);
	}
}

static inline void scr_sound_stop(pf_sound* s)
{
	if (s->native)
	{
		pf_sound_stop(s);
	}
}

static inline void scr_sound_set_frequency(pf_sound* s, const uint32_t hz)
{
	if (s->native)
	{
		pf_sound_set_frequency(s, hz);
	}
}

static inline void scr_sound_set_pan(pf_sound* s, const float pan)
{
	if (s->native)
	{
		pf_sound_set_pan(s, pan);
	}
}

static inline void scr_sound_set_position(pf_sound* s, const uint32_t bytes)
{
	if (s->native)
	{
		pf_sound_set_position(s, bytes);
	}
}

/* Volumes are the Amiga's 0-64, a linear amplitude on a 6-bit DAC, so the platform's gain is a plain division. */
static inline void scr_sound_set_volume(pf_sound* s, const int32_t amiga_volume)
{
	if (!s->native)
	{
		return;
	}
	const int32_t clamped = amiga_volume < 0 || amiga_volume > AMIGA_VOLUME_MAX ? AMIGA_VOLUME_MAX : amiga_volume;
	pf_sound_set_volume(s, (float)clamped / AMIGA_VOLUME_MAX);
}

static inline uint32_t scr_sound_position(const pf_sound* s)
{
	uint32_t bytes = 0;
	if (!s->native || !pf_sound_position(s, &bytes))
	{
		return 0;
	}
	return bytes;
}

/* The game's random numbers: the MSVC C runtime's rand, so a seeded race draws the same numbers on every platform. */
void scr_srand(uint32_t seed);
int32_t scr_rand(void);

/* ---- Math (scr_game.c) -------------------------------------------------------------------------------------------- */

scr_rotation scr_yxz_rotation(double x_angle, double y_angle, double z_angle);
/* (x, y, z) from local space to world space, in render-space world units. */
scr_vec3 scr_world_offset(const scr_rotation* rot, double x, double y, double z);
scr_view_angle scr_lock_viewpoint(double viewpoint_x, double viewpoint_y, double viewpoint_z, double tgt_x,
                                  double tgt_y, double tgt_z);

/* ---- Track (scr_track.c) ------------------------------------------------------------------------------------------ */

/* The tracks' Amiga data, one view per track in NUM_TRACKS order, which the module keeps: the application's embedded
   resources or the tests' fixtures. An empty view leaves its track unavailable. */
void scr_set_track_files(const dd_view_u8 files[NUM_TRACKS]);
void scr_track_reset(scr_track* t);
const char* scr_track_name(int32_t track);
uint8_t scr_piece_angle_and_template(int32_t piece);
/* Converts track into t: false, leaving t as it was, when its data is missing or bad. */
bool scr_convert_track(scr_track* t, int32_t track);
void scr_free_track(scr_track* t);
void scr_move_draw_bridge(scr_track* t, const scr_game* p);
void scr_reset_draw_bridge(scr_track* t, scr_game* p);
/* The Draw Bridge's frame clock and offset back to a fresh race's values; the next step moves the bridge from them. */
void scr_draw_bridge_reset_clock(void);
/* The draw bridge's state and the track module's other statics, back to their starting values. */
void scr_track_module_reset(void);

/* ---- Car physics (scr_drive.c) ------------------------------------------------------------------------------------ */

/* A game's defaults: every member zero but these. */
void scr_game_init(scr_game* game);
void scr_reset_player(scr_game* player);
/* The car's pose as scr_car_behaviour returns it: the drawing's x and z angles, negated from the physics'. */
scr_pose scr_car_pose(const scr_game* game);
/* Puts the car above piece with its chains holding it up, ready for the drop, and samples its road for the drop. */
void scr_place_on_chains(scr_track* track, scr_game* game, int32_t piece);
double scr_limit_viewpoint_y(scr_track* track, scr_game* player, double y);
int32_t scr_display_speed(const scr_game* player);
void scr_frames_wheels_engine(scr_sound* sound);
void scr_players_road_position(scr_track* track, scr_game* player);
void scr_draw_other_graphics(scr_game* player, scr_sound* sound);
void scr_update_damage(scr_game* player, scr_sound* sound);
scr_pose scr_car_behaviour(scr_track* track, scr_game* player, scr_sound* sound, uint32_t input, double x, double y,
                           double z, double x_angle, double y_angle, double z_angle);
void scr_reset_lap_data(scr_game* game, int32_t car);
void scr_update_lap_data(scr_game* player, const scr_track* track);
void scr_drive_reset(void);

/* ---- Opponent (scr_opponent.c) ------------------------------------------------------------------------------------ */

const char* scr_opponent_name(int32_t opponent_id);
scr_pose scr_opponent_behaviour(scr_track* track, scr_game* game, bool opponent_paused);
void scr_car_to_car_collision(scr_game* player, scr_sound* sound);
int32_t scr_if_winning(const scr_track* track, const scr_game* game, int32_t start_finish_piece);
int32_t scr_opponents_distance(const scr_game* game);
/* The opponent's shadow on the road at the last step, as the original drew it: its rear left, rear right, front left
   and front right corners, x and z in render-space world units and y in road-height units. False when there is none
   to draw (either end of the car over a black segment, or no race yet). */
bool scr_opponent_shadow(scr_coord3 quad[4]);
/* The Draw Bridge sets the opponent's speeds for the pieces around it as it moves. */
void scr_opponent_set_speed_value(int32_t track, int32_t piece, uint8_t value);
uint8_t scr_opponent_speed_value(int32_t track, int32_t piece);
/* Restores the opponent's speed tables and the module's state. */
void scr_opponent_reset(void);

/* ---- Scenery (scr_backdrop.c) ------------------------------------------------------------------------------------- */

void scr_next_scenery(void);
int32_t scr_scenery(void);
void scr_set_scenery(int32_t type);
void scr_backdrop_reset(void);

/* ---- The game (scr_game.c) ---------------------------------------------------------------------------------------- */

/* sound: whether to open the sounds at all. False when the sounds could not be made: the game runs silent. */
bool scr_app_init(bool sound);
void scr_app_shutdown(void);
/* One fixed simulation step, as the golden digests record it: without scr_app_step's end-of-race transition. */
void scr_game_step(const scr_keys* keys);
/* One playing step, including the transition to the results screen. */
void scr_app_step(const scr_keys* keys);
/* Runs up to frames playing steps with the same keys, stopping once the race is no longer in progress (its results
   screen): the application's step and the agent's race_step both run them. Returns the steps run. */
int32_t scr_advance_frames(int32_t frames, const scr_keys* keys);
/* The fixed steps a second, which the Speed menu changes. */
double scr_steps_per_second(void);
/* A key pressed: a UI_KEY_ code or upper-case letter with UI_MOD_ flags. True when the game used it. */
bool scr_key_down(uint32_t key);
/* The window was minimised: the race stands still, and its engine falls silent. */
void scr_idle_minimized(void);
bool scr_sound_available(void);
bool scr_game_is_paused(void);

scr_view scr_view_state(void);
const scr_game* scr_game_state(void);
const scr_track* scr_track_state(void);
/* The simulation's own state, for the tests and the digest. */
scr_game* scr_game_state_mut(void);
scr_track* scr_track_state_mut(void);
scr_sound* scr_sound_state(void);

/* Every module's statics and the race back to their starting values, the random numbers seeded with seed: a fresh
   process, as the seeded races want it. */
void scr_game_reset_all(uint32_t seed);

void scr_game_start_or_preview(void);
void scr_game_restart_race(void);
void scr_game_back_to_menu(void);
void scr_game_set_paused(bool paused);
void scr_game_reverse_car(void);
bool scr_game_select_track(int32_t track_id);
void scr_game_toggle_outside_view(void);
void scr_game_increase_speed(void);
void scr_game_decrease_speed(void);
void scr_game_toggle_pause_player(void);
void scr_game_toggle_pause_opponent(void);

/* Selects track (0 to NUM_TRACKS - 1), starts the race, optionally runs past the crane drop, and sets the pause. */
bool scr_start_race(int32_t track_id, bool wait_for_drop, bool pause_after);

/* The player's car's pose as the game keeps it apart from scr_game: the tests' and the digest's view of it. */
scr_pose scr_player_pose(void);
void scr_set_player_pose(const scr_pose* pose);
scr_pose scr_opponent_pose(void);

/* What the window shows, for an agent: into an open JSON object, and as text into out. telemetry adds the driving
   telemetry race_state and race_step return. Returns the text's length. */
typedef struct txt_json_writer txt_json_writer;
size_t scr_describe(txt_json_writer* json, bool telemetry, char* out, size_t out_size);

#ifdef __cplusplus
}
#endif

#endif
