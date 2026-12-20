/* Stunt Car Racer's presentation: the scene a frame is drawn into, the car's model, the road textures, the HUD, and the
   application's tables - its commands, their state and its menus - which the window's menu bar, the canvas's keys and
   the agent all run. */

#ifndef SCR_VIEW_H
#define SCR_VIEW_H

#include "scr_game.h"

#include "libdesktop/base.h"
#include "libdesktop/draw.h"
#include "libdesktop/ui/command.h"

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

/* The commands, by id: their table is in this order, one after another from 1. */
enum
{
	SCR_CMD_START_RACE = 1,
	SCR_CMD_RESTART_RACE,
	SCR_CMD_BACK_TO_MENU,
	SCR_CMD_PAUSE,
	SCR_CMD_RESUME,
	SCR_CMD_REVERSE_CAR,
	SCR_CMD_EXIT,
	SCR_CMD_TRACK_FIRST,
	SCR_CMD_TRACK_LAST = SCR_CMD_TRACK_FIRST + NUM_TRACKS - 1,
	SCR_CMD_OUTSIDE_VIEW,
	SCR_CMD_SHOW_STATS,
	SCR_CMD_SCENERY_FIRST,
	SCR_CMD_SCENERY_LAST = SCR_CMD_SCENERY_FIRST + 4,
	SCR_CMD_SPEED_INCREASE,
	SCR_CMD_SPEED_DECREASE,
	SCR_CMD_PAUSE_PLAYER,
	SCR_CMD_PAUSE_OPPONENT,
	SCR_COMMAND_COUNT = SCR_CMD_PAUSE_OPPONENT
};

/* The menus, by id; SCR_MENU_BAR is the menu bar. */
enum
{
	SCR_MENU_BAR = 1,
	SCR_MENU_GAME,
	SCR_MENU_TRACK,
	SCR_MENU_VIEW,
	SCR_MENU_SPEED,
	SCR_MENU_DEBUG
};

/* The scene, the car's model and the road textures, from the embedded Bitmap\ files: false when the scene's block is
   refused. A road texture that cannot be read is logged and drawn as no texture. */
bool scr_view_init(const dd_allocator* alloc);
void scr_view_shutdown(void);

/* Draws the frame into rec over pixels, the canvas's bounds in the layer's pixels. */
void scr_view_paint(draw_recorder* rec, ld_rect pixels);

/* The application's tables, which platform hands to every window. */
const ui_app_def* scr_view_tables(void);
/* Writes the commands' states from the game's: true when one changed, for ui_commands_changed. */
bool scr_view_refresh_commands(void);
/* Runs a command: false for one the view does not run - Exit, which the application's window does - or no command. */
bool scr_view_run_command(uint32_t id);
/* The command a plain key runs from the menus' table, or 0. */
uint32_t scr_view_command_for_key(uint16_t key);

dd_string scr_window_title(bool sound_available);

#ifdef __cplusplus
}
#endif

#endif
