/* Stunt Car Racer's tests: the suites, run headless with the repository as their --data folder, which holds the
   tracks and the golden digests. */
#include <stdio.h>
#include <string.h>

#include "dd_test.h"
#include "scr_game.h"
#include "stuntcarracer_tests.h"

const char* const scr_test_track_files[NUM_TRACKS] = {
	"Tracks/LittleRamp.bin", "Tracks/SteppingStones.bin", "Tracks/HumpBack.bin", "Tracks/BigRamp.bin",
	"Tracks/SkiJump.bin",    "Tracks/DrawBridge.bin",     "Tracks/HighJump.bin", "Tracks/RollerCoaster.bin",
};

bool scr_test_begin(dd_test* t, const uint32_t seed)
{
	dd_view_u8 files[NUM_TRACKS];
	bool ok = true;
	for (int32_t i = 0; i < NUM_TRACKS; ++i)
	{
		files[i] = dd_test_fixture(t, scr_test_track_files[i]);
		ok = ok && files[i].len != 0;
	}
	if (!ok)
	{
		scr_test_end();
		return false;
	}
	scr_set_track_files(files);
	scr_game_reset_all(seed);
	return true;
}

void scr_test_end(void)
{
	dd_view_u8 none[NUM_TRACKS];
	memset(none, 0, sizeof none);
	scr_set_track_files(none);
}

bool scr_test_expect_track(dd_test* t, const bool ok, const int32_t track, const char* what, const char* file,
                           const int line)
{
	char text[256];
	(void)snprintf(text, sizeof text, "%s (track %d, %s)", what, (int)track, scr_track_name(track));
	return dd_test_expect(t, ok, text, file, line);
}

int main(int argc, char** argv)
{
	static const dd_test_suite* const kSuites[] = {&scr_physics_suite, &scr_commands_suite, &scr_scene_suite,
	                                               &scr_race_suite};
	return dd_test_main(argc, argv, kSuites, sizeof kSuites / sizeof kSuites[0]);
}

/* The crash handlers, which need the system's headers. */
#define DD_TEST_MAIN 1
#include "dd_test.h"
