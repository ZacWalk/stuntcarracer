/* Seeded races replayed step by step, the state after every step folded into one FNV-1a digest, and compared with the
   digests the C++ game gives for the same races: the simulation must match them bit for bit.

   tests/data/golden/races.digest (MSVC/UCRT on Windows) and tests/data/golden/races.glibc.digest (glibc on Linux) hold
   the races, one a line - "<track> <seed> <steps> <script> <digest>" - and the digest is 16 hex digits. Missing or
   placeholder ("-") goldens fail the test; platforms with another C library skip with "no golden for this C library".
   Lines starting '#' are comments.

   A race: every piece of the game's state put back as a new process has it, the random numbers seeded with the seed
   (srand(seed) after AppInit, in the C++), then scr_start_race(track, false, false), then steps of scr_game_step with the
   script's keys for the step, the state folded in after each step. The digest starts at the FNV-1a offset basis,
   0xcbf29ce484222325, and takes each byte b as h = (h ^ b) * 0x100000001b3. An int32_t is its four bytes, least
   significant first; a double its IEEE-754 bits as a uint64_t, eight bytes least significant first; a bool one byte, 0
   or 1. fold_state lists the fields in order, with their C++ names where they differ. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "dd_test.h"
#include "scr_game.h"
#include "stuntcarracer_tests.h"

typedef enum race_script
{
	SCRIPT_IDLE,
	SCRIPT_ACCEL,
	SCRIPT_BOOST,
	SCRIPT_BRAKE,
	SCRIPT_WEAVE,
	SCRIPT_COUNT
} race_script;

static const char* const kScriptNames[SCRIPT_COUNT] = {"idle", "accel", "boost", "brake", "weave"};

/* The tracks by the names of their files. */
static const char* const kTrackNames[NUM_TRACKS] = {
	"LittleRamp", "SteppingStones", "HumpBack", "BigRamp", "SkiJump", "DrawBridge", "HighJump", "RollerCoaster",
};

/* The keys held at step n, counted from 0:
   idle  - none;
   accel - Up;
   boost - Up and Ctrl;
   brake - Up for the first 150 steps, then Down;
   weave - Up; Left where (n / 40) % 4 is 1, Right where it is 3; Ctrl where (n / 100) % 2 is 1. */
static scr_keys script_keys(const race_script script, const uint32_t n)
{
	scr_keys keys;
	memset(&keys, 0, sizeof keys);
	switch (script)
	{
	case SCRIPT_IDLE: break;
	case SCRIPT_ACCEL: keys.up = true; break;
	case SCRIPT_BOOST:
		keys.up = true;
		keys.ctrl = true;
		break;
	case SCRIPT_BRAKE:
		keys.up = n < 150;
		keys.down = n >= 150;
		break;
	case SCRIPT_WEAVE:
		keys.up = true;
		keys.left = (n / 40) % 4 == 1;
		keys.right = (n / 40) % 4 == 3;
		keys.ctrl = (n / 100) % 2 == 1;
		break;
	case SCRIPT_COUNT: break;
	}
	return keys;
}

typedef struct fnv
{
	uint64_t h;
} fnv;

static void fnv_byte(fnv* f, const uint8_t b)
{
	f->h = (f->h ^ b) * 0x100000001b3ull;
}

static void fnv_u64(fnv* f, const uint64_t v)
{
	for (int i = 0; i < 8; ++i)
	{
		fnv_byte(f, (uint8_t)(v >> (8 * i)));
	}
}

static void fnv_i32(fnv* f, const int32_t v)
{
	const uint32_t u = (uint32_t)v;
	for (int i = 0; i < 4; ++i)
	{
		fnv_byte(f, (uint8_t)(u >> (8 * i)));
	}
}

static void fnv_f64(fnv* f, const double v)
{
	uint64_t bits;
	memcpy(&bits, &v, sizeof bits);
	fnv_u64(f, bits);
}

static void fnv_bool(fnv* f, const bool v)
{
	fnv_byte(f, (uint8_t)(v ? 1u : 0u));
}

/* The state after a step: the race's (GetGameState() in the C++) and the view's snapshot (GetGameViewState()), whose
   times are the clock's and left out. */
static void fold_state(fnv* f)
{
	const scr_game* g = scr_game_state();
	const scr_view v = scr_view_state();

	fnv_i32(f, (int32_t)v.mode);
	fnv_i32(f, g->player_current_piece);
	fnv_i32(f, g->player_current_segment);
	fnv_i32(f, g->players_distance_into_section);
	fnv_i32(f, g->players_road_x_position);
	fnv_f64(f, g->player_x);
	fnv_f64(f, g->player_y);
	fnv_f64(f, g->player_z);
	fnv_f64(f, g->player_x_angle);
	fnv_f64(f, g->player_y_angle);
	fnv_f64(f, g->player_z_angle);
	fnv_f64(f, g->player_world_x_speed);
	fnv_f64(f, g->player_world_y_speed);
	fnv_f64(f, g->player_world_z_speed);
	fnv_f64(f, g->player_z_speed);
	fnv_f64(f, g->front_left_road_height);
	fnv_f64(f, g->front_right_road_height);
	fnv_f64(f, g->rear_road_height);
	fnv_f64(f, g->front_left_actual_height);
	fnv_f64(f, g->front_right_actual_height);
	fnv_f64(f, g->rear_actual_height);
	fnv_f64(f, g->chain_height_remaining);
	fnv_i32(f, g->front_left_damage);
	fnv_i32(f, g->front_right_damage);
	fnv_i32(f, g->rear_damage);
	fnv_i32(f, g->boost_reserve); /* boostReserve */
	fnv_i32(f, g->on_chains);
	fnv_i32(f, g->off_map_status);
	fnv_i32(f, g->off_track_count);
	fnv_i32(f, g->opponents_id); /* opponentsID */
	fnv_i32(f, g->opponents_current_piece);
	fnv_i32(f, g->lap_number[OPPONENT]); /* lapNumber[OPPONENT] */
	fnv_i32(f, g->lap_number[PLAYER]);   /* lapNumber[PLAYER] */
	fnv_bool(f, g->touching_road);
	fnv_bool(f, g->race_finished); /* raceFinished */
	fnv_bool(f, g->race_won);      /* raceWon */

	fnv_f64(f, v.viewpoint_x); /* viewpointX, and so on */
	fnv_f64(f, v.viewpoint_y);
	fnv_f64(f, v.viewpoint_z);
	fnv_f64(f, v.viewpoint_x_angle);
	fnv_f64(f, v.viewpoint_y_angle);
	fnv_f64(f, v.viewpoint_z_angle);
	fnv_f64(f, v.player_x);
	fnv_f64(f, v.player_y);
	fnv_f64(f, v.player_z);
	fnv_f64(f, v.player_yaw_angle);
	fnv_f64(f, v.render_car_y);
	fnv_f64(f, v.render_x_angle);
	fnv_f64(f, v.render_z_angle);
	for (int i = 0; i < 4; ++i)
	{
		fnv_f64(f, v.render_wheel_y[i]);
	}
	fnv_f64(f, v.opponent_x);
	fnv_f64(f, v.opponent_y);
	fnv_f64(f, v.opponent_z);
	fnv_f64(f, v.opponent_x_angle);
	fnv_f64(f, v.opponent_y_angle);
	fnv_f64(f, v.opponent_z_angle);
}

typedef struct race_line
{
	int32_t track;
	uint32_t seed;
	uint32_t steps;
	race_script script;
	bool has_digest;
	uint64_t digest;
} race_line;

/* Steps the race a line describes, from its start, folding each state into f. */
static void play_steps(const race_line* race, fnv* f)
{
	for (uint32_t n = 0; n < race->steps; ++n)
	{
		const scr_keys keys = script_keys(race->script, n);
		scr_game_step(&keys);
		fold_state(f);
	}
}

/* Plays a race and returns its digest; false when the track would not start. */
static bool run_race(const race_line* race, uint64_t* digest)
{
	scr_game_reset_all(race->seed);
	if (!scr_start_race(race->track, false, false))
	{
		return false;
	}
	fnv f = {0xcbf29ce484222325ull};
	play_steps(race, &f);
	scr_game_back_to_menu();
	*digest = f.h;
	return true;
}

/* Starts a race as the menu does, with the game left as it is: the random numbers are seeded as a fresh process's are,
   and whatever the race before left behind stays. */
static bool start_without_reset(const race_line* race, fnv* f)
{
	scr_srand(race->seed);
	if (!scr_start_race(race->track, false, false))
	{
		return false;
	}
	play_steps(race, f);
	return true;
}

/* ---- The golden file --------------------------------------------------------------------------------------------- */

typedef struct cursor
{
	const uint8_t* p;
	const uint8_t* end;
} cursor;

static bool is_space(const uint8_t c)
{
	return c == ' ' || c == '\t' || c == '\r';
}

/* The next word of the line, up to a space or the line's end. */
static dd_string next_word(cursor* c)
{
	while (c->p < c->end && is_space(*c->p))
	{
		++c->p;
	}
	const uint8_t* start = c->p;
	while (c->p < c->end && !is_space(*c->p) && *c->p != '\n')
	{
		++c->p;
	}
	const dd_string word = {start, (size_t)(c->p - start)};
	return word;
}

static bool word_is(const dd_string word, const char* text)
{
	const size_t n = strlen(text);
	return word.len == n && memcmp(word.p, text, n) == 0;
}

static bool parse_u32(const dd_string word, uint32_t* out)
{
	uint64_t v = 0;
	if (word.len == 0 || word.len > 10)
	{
		return false;
	}
	for (size_t i = 0; i < word.len; ++i)
	{
		if (word.p[i] < '0' || word.p[i] > '9')
		{
			return false;
		}
		v = v * 10 + (uint64_t)(word.p[i] - '0');
	}
	if (v > UINT32_MAX)
	{
		return false;
	}
	*out = (uint32_t)v;
	return true;
}

static bool parse_hex64(const dd_string word, uint64_t* out)
{
	uint64_t v = 0;
	if (word.len != 16)
	{
		return false;
	}
	for (size_t i = 0; i < word.len; ++i)
	{
		const uint8_t c = word.p[i];
		uint64_t d;
		if (c >= '0' && c <= '9')
		{
			d = (uint64_t)(c - '0');
		}
		else if (c >= 'a' && c <= 'f')
		{
			d = (uint64_t)(c - 'a' + 10);
		}
		else if (c >= 'A' && c <= 'F')
		{
			d = (uint64_t)(c - 'A' + 10);
		}
		else
		{
			return false;
		}
		v = v << 4 | d;
	}
	*out = v;
	return true;
}

/* One race line; false for a line that is not one. */
static bool parse_race(cursor* c, race_line* race)
{
	const dd_string track = next_word(c);
	const dd_string seed = next_word(c);
	const dd_string steps = next_word(c);
	const dd_string script = next_word(c);
	const dd_string digest = next_word(c);
	const dd_string rest = next_word(c);
	memset(race, 0, sizeof *race);
	race->track = -1;
	for (int32_t i = 0; i < NUM_TRACKS; ++i)
	{
		if (word_is(track, kTrackNames[i]))
		{
			race->track = i;
		}
	}
	race->script = SCRIPT_COUNT;
	for (int i = 0; i < SCRIPT_COUNT; ++i)
	{
		if (word_is(script, kScriptNames[i]))
		{
			race->script = (race_script)i;
		}
	}
	if (race->track < 0 || race->script == SCRIPT_COUNT || !parse_u32(seed, &race->seed) ||
	    !parse_u32(steps, &race->steps) || rest.len != 0)
	{
		return false;
	}
	race->has_digest = parse_hex64(digest, &race->digest);
	return race->has_digest;
}

static void skip_line(cursor* c)
{
	while (c->p < c->end && *c->p != '\n')
	{
		++c->p;
	}
	if (c->p < c->end)
	{
		++c->p;
	}
}

static const char* golden_fixture_path(void)
{
#if defined(_WIN32)
	return "tests/data/golden/races.digest";
#elif defined(__GLIBC__)
	return "tests/data/golden/races.glibc.digest";
#else
	return "";
#endif
}

/* Every race of the golden file replays to the C++ game's digest. */
static void golden_races(dd_test* t)
{
	if (!scr_test_begin(t, 1))
	{
		return;
	}
	const char* const golden_path = golden_fixture_path();
	if (golden_path[0] == '\0')
	{
		dd_test_skip(t, "no golden for this C library");
		scr_test_end();
		return;
	}
	const dd_view_u8 file = dd_test_fixture(t, golden_path);
	uint32_t line_number = 0;
	uint32_t compared = 0;
	if (file.p != NULL && file.len > 0)
	{
		cursor c = {file.p, file.p + file.len};
		while (c.p < c.end)
		{
			++line_number;
			cursor line = c;
			skip_line(&c);
			while (line.p < c.p && is_space(*line.p))
			{
				++line.p;
			}
			if (line.p == c.p || *line.p == '#' || *line.p == '\n')
			{
				continue;
			}
			line.end = c.p;
			race_line race;
			char what[256];
			if (!parse_race(&line, &race))
			{
				(void)snprintf(what, sizeof what, "%s line %u has a valid race and 16-hex-digit digest", golden_path,
				               (unsigned)line_number);
				(void)dd_test_expect(t, false, what, __FILE__, __LINE__);
				continue;
			}
			uint64_t digest = 0;
			(void)snprintf(what, sizeof what, "%s line %u starts", golden_path, (unsigned)line_number);
			if (!dd_test_expect(t, run_race(&race, &digest), what, __FILE__, __LINE__))
			{
				continue;
			}
			(void)snprintf(what, sizeof what, "%s %u %u %s %016llx", kTrackNames[race.track], (unsigned)race.seed,
			               (unsigned)race.steps, kScriptNames[race.script], (unsigned long long)digest);
			++compared;
			char expected[384];
			(void)snprintf(expected, sizeof expected, "%s line %u: the simulation gives %s, the C++ game %016llx",
			               golden_path, (unsigned)line_number, what, (unsigned long long)race.digest);
			(void)dd_test_expect(t, digest == race.digest, expected, __FILE__, __LINE__);
		}
	}
	(void)dd_test_expect(t, compared > 0, "golden file lists at least one golden race", __FILE__, __LINE__);
	scr_test_end();
}

/* Everything a race depends on is put back between races: the same race twice gives the same digest, whatever ran
   before it. */
static void replay_is_repeatable(dd_test* t)
{
	if (!scr_test_begin(t, 1))
	{
		return;
	}
	for (int32_t track = 0; track < NUM_TRACKS; ++track)
	{
		const race_line race = {track, 7, 600, SCRIPT_WEAVE, false, 0};
		const race_line other = {(track + 1) % NUM_TRACKS, 3, 300, SCRIPT_BOOST, false, 0};
		uint64_t first = 0;
		uint64_t between = 0;
		uint64_t second = 0;
		const bool ran = run_race(&race, &first) && run_race(&other, &between) && run_race(&race, &second);
		scr_test_expect_track(t, ran, track, "the races start", __FILE__, __LINE__);
		scr_test_expect_track(t, first == second, track, "a race replays to the same digest", __FILE__, __LINE__);
	}
	scr_test_end();
}

/* A race started after another, or restarted mid-race, replays as a fresh process's race does with the same seed: nothing
   the race before left behind - the opponent's steering, the Draw Bridge, the car's tilt and contact flags - carries in. */
static void restart_replays_fresh_race(dd_test* t)
{
	if (!scr_test_begin(t, 1))
	{
		return;
	}
	for (int32_t track = 0; track < NUM_TRACKS; ++track)
	{
		const race_line race = {track, 7, 600, SCRIPT_WEAVE, false, 0};
		const race_line other = {(track + 1) % NUM_TRACKS, 3, 1500, SCRIPT_BOOST, false, 0};
		const race_line dirty = {track, 9, 1500, SCRIPT_BOOST, false, 0};
		uint64_t fresh = 0;
		uint64_t ignored = 0;
		const bool ran = run_race(&race, &fresh) && run_race(&other, &ignored);

		fnv after_other = {0xcbf29ce484222325ull};
		const bool started = ran && start_without_reset(&race, &after_other);
		scr_test_expect_track(t, started, track, "a race starts after another race", __FILE__, __LINE__);
		scr_test_expect_track(t, started && after_other.h == fresh, track,
		                      "a race started after another replays as a fresh one", __FILE__, __LINE__);

		fnv scratch = {0xcbf29ce484222325ull};
		fnv restarted = {0xcbf29ce484222325ull};
		const bool dirtied = start_without_reset(&dirty, &scratch);
		scr_srand(race.seed);
		scr_game_restart_race();
		play_steps(&race, &restarted);
		scr_game_back_to_menu();
		scr_test_expect_track(t, dirtied && restarted.h == fresh, track,
		                      "a race restarted mid-race replays as a fresh one", __FILE__, __LINE__);
	}
	scr_test_end();
}

static void read_speed_tables(uint8_t out[NUM_TRACKS][MAX_PIECES_PER_TRACK])
{
	for (int32_t track = 0; track < NUM_TRACKS; ++track)
	{
		for (int32_t piece = 0; piece < MAX_PIECES_PER_TRACK; ++piece)
		{
			out[track][piece] = scr_opponent_speed_value(track, piece);
		}
	}
}

static void clear_speed_tables(void)
{
	for (int32_t track = 0; track < NUM_TRACKS; ++track)
	{
		for (int32_t piece = 0; piece < MAX_PIECES_PER_TRACK; ++piece)
		{
			scr_opponent_set_speed_value(track, piece, 0);
		}
	}
}

/* An unseeded race, after the application starts, has the opponent's speed tables: a table left zero brakes the
   opponent to a stop, so the opponent must drive on. */
static void unseeded_race_drives_opponent(dd_test* t)
{
	if (!scr_test_begin(t, 1))
	{
		return;
	}
	static uint8_t seeded[NUM_TRACKS][MAX_PIECES_PER_TRACK];
	static uint8_t tables[NUM_TRACKS][MAX_PIECES_PER_TRACK];
	scr_game_reset_all(1);
	read_speed_tables(seeded);

	clear_speed_tables();
	if (DD_EXPECT(t, scr_app_init(false)))
	{
		read_speed_tables(tables);
		DD_EXPECT(t, memcmp(tables, seeded, sizeof seeded) == 0);
	}

	clear_speed_tables();
	if (DD_EXPECT(t, scr_start_race(LITTLE_RAMP, true, false)))
	{
		read_speed_tables(tables);
		DD_EXPECT(t, memcmp(tables, seeded, sizeof seeded) == 0);

		const scr_keys none = {0};
		int32_t piece = scr_game_state()->opponents_current_piece;
		int passed = 0;
		for (int step = 0; step < 300; ++step)
		{
			scr_app_step(&none);
			if (scr_game_state()->opponents_current_piece != piece)
			{
				piece = scr_game_state()->opponents_current_piece;
				++passed;
			}
		}
		DD_EXPECT(t, passed >= 3);
	}
	scr_app_shutdown();
	scr_test_end();
}

/* A step run stops once the race it is in has reached its results screen, which comes 150 steps after the finish. */
static void advance_frames_stops_at_game_over(dd_test* t)
{
	if (!scr_test_begin(t, 1))
	{
		return;
	}
	const scr_keys none = {0};
	if (!DD_EXPECT(t, scr_start_race(LITTLE_RAMP, true, false)))
	{
		scr_test_end();
		return;
	}
	DD_EXPECT_EQ_I64(t, 10, scr_advance_frames(10, &none));
	scr_game_state_mut()->race_finished = true;
	const int32_t run = scr_advance_frames(400, &none);
	DD_EXPECT(t, scr_view_state().mode == GAME_OVER && run == 151);
	scr_game_back_to_menu();
	scr_test_end();
}

static const dd_test_case kRaceCases[] = {
	{"golden_races", golden_races},
	{"replay_is_repeatable", replay_is_repeatable},
	{"restart_replays_fresh_race", restart_replays_fresh_race},
	{"unseeded_race_drives_opponent", unseeded_race_drives_opponent},
	{"advance_frames_stops_at_game_over", advance_frames_stops_at_game_over},
};

const dd_test_suite scr_race_suite = {"race", kRaceCases, sizeof kRaceCases / sizeof kRaceCases[0]};
