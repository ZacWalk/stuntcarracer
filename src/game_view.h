#pragma once

//
// game_view.h — Presentation, 3D scene/HUD draw orchestration, and drawn UI
// menu construction over the simulation module (game.h).
//

// The game is a ui application: the shared platform owns the window and the drawn menu bar.
enum class icon_index : int
{
	none
};

#include "game.h"

#include "libdesktop/ui.h"
#include "libdesktop/ui/menu_bar.h"

#include <string>
#include <string_view>
#include <vector>

// A menu command's id names it to an agent and to the self-tests. Each is the name an agent read from the menu and
// row before commands had ids, so a session's names stayed the same. A track's is track_ and its name,
// track_little_ramp, and a scenery's view_scenery_1 to view_scenery_5.
constexpr std::string_view IDM_START_RACE = "game_start_race";
constexpr std::string_view IDM_RESTART_RACE = "game_restart_race";
constexpr std::string_view IDM_BACK_TO_MENU = "game_back_to_menu";
constexpr std::string_view IDM_PAUSE = "game_pause";
constexpr std::string_view IDM_RESUME = "game_resume";
constexpr std::string_view IDM_REVERSE_CAR = "game_reverse_car";
constexpr std::string_view IDM_EXIT = "game_exit";

constexpr std::string_view IDM_OUTSIDE_VIEW = "view_outside_camera";
constexpr std::string_view IDM_SHOW_STATS = "view_show_stats";

constexpr std::string_view IDM_SPEED_INCREASE = "speed_increase_speed";
constexpr std::string_view IDM_SPEED_DECREASE = "speed_decrease_speed";

constexpr std::string_view IDM_PAUSE_PLAYER = "debug_pause_player";
constexpr std::string_view IDM_PAUSE_OPPONENT = "debug_pause_opponent";

// Closes the ui frame that owns the game window (implemented in main.cpp).
void GameClose();

// Window presentation policy kept independent of ui frame and native window objects.
std::string GameWindowTitle(bool sound_available);

// View and renderer resource lifecycle driven by main.cpp.
void AppViewInit();
void AppViewShutdown();
void CreateResources();
void FreeResources();

// Makes the frame for a client area of bounds and draws it there.
void AppDraw(render::draw_context& dc, core::recti bounds);
void AppHandleFrameSize(int cx, int cy);
void OnFrameRender(const TrackState& t, GameModeType GameMode, double fTime);

// The drawn menu bar, with its accelerators. The ui app owns the returned commands.
std::vector<ui::command_ptr> BuildGameMenu();
