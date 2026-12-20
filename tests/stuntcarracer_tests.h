/* Stunt Car Racer's test suites, which stuntcarracer_tests_main.c runs, and the fixture they share. */
#ifndef SCR_TESTS_H
#define SCR_TESTS_H

#include <stdbool.h>
#include <stdint.h>

#include "dd_test.h"
#include "scr_game.h"

extern const dd_test_suite scr_physics_suite;
extern const dd_test_suite scr_commands_suite;
extern const dd_test_suite scr_scene_suite;
extern const dd_test_suite scr_race_suite;

/* The tracks' files, in the game's track order, as the --data folder holds them. */
extern const char* const scr_test_track_files[NUM_TRACKS];

/* Reads the eight tracks from the --data folder and hands them to the game, then puts every piece of the game's state
   back as a new process has it, the random numbers seeded with seed. False, with the test failed, when a track cannot
   be read. The tracks are the test's fixtures, so a case calls scr_test_end before it returns. */
bool scr_test_begin(dd_test* t, uint32_t seed);

/* Takes the tracks back from the game, before the test's fixtures are freed. */
void scr_test_end(void);

/* A check whose words name the track it was made on. */
bool scr_test_expect_track(dd_test* t, bool ok, int32_t track, const char* what, const char* file, int line);

#endif
