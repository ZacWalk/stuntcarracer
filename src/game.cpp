//
// game.cpp — Top-level game simulation, state transitions, camera viewpoints
// and audio lifecycle (free of UI menus and scene/HUD drawing).
//
// Responsibilities:
//   - Simulation entry points: AppInit / AppStep / AppStepsPerSecond / AppShutdown / AppHandleKeyDown
//   - Frame update (OnFrameMove, AfterFrameMove) and agent state description (AppDescribe)
//   - Simulation control actions and read-only GameViewState snapshot for game_view.cpp
//   - Sound buffer setup and teardown
//   - Viewpoint calculation for menu, preview and in-game camera
//   - 3D rotation helpers (CalcYXZTrigCoefficients, WorldOffset, LockViewpointToTarget)
//

#include <algorithm>
#include <cmath>
#include <ctime>
#include <format>

#include "game.h"

#include "libdesktop/core/json_writer.h"

constexpr int32_t DEFAULT_FRAME_GAP = 4;
constexpr double SIMULATION_STEP_SECONDS = 1.0 / 25.0;

// Inside-view camera height above the car body, in render-space world units.
// The original 100 sat the eye very close to the road; combined with
// the road being a single-sided surface, suspension dives and bump tilts could
// pop the eye through the tarmac and the road would vanish (back-face culled).
// 180 keeps the view feeling first-person while leaving headroom for normal
// suspension travel.
constexpr int32_t HEIGHT_ABOVE_ROAD = 180;

// Hard floor: the eye is never allowed closer than this many world units to the
// road surface beneath the car. Belt-and-braces against the see-through-track
// artefact even if HEIGHT_ABOVE_ROAD is reduced or a future change lets the
// car body sink further than LimitViewpointY currently permits.
constexpr int32_t MIN_EYE_ABOVE_ROAD = 60;

GameState g_gameState;
TrackState g_trackState;
SoundState g_soundState;
bool g_soundAvailable = true;

GameModeType g_gameMode = TRACK_MENU;

static uint32_t lastInput = 0;
static bool ctrlHeld = false;

static int32_t frameGap = DEFAULT_FRAME_GAP;
static bool bFrameMoved = false;

static bool bPaused = false;
static bool bPlayerPaused = false;
static bool bOpponentPaused = false;
static bool bOutsideView = false;
static double gameStartTime = 0.0;
static double gameEndTime = 0.0;
static uint64_t g_trackRevision = 0;

// game.cpp's local mirror of the player car's pose. Position is in render-space
// world units; angles are in MAX_ANGLE units (Amiga convention).
static double player1_x = 0.0, player1_y = 0.0, player1_z = 0.0;
static double player1_x_angle = 0.0;
static double player1_y_angle = 0.0;
static double player1_z_angle = 0.0;

// game.cpp's local mirror of the opponent's pose. Position is in render-space
// world units; angles are in MAX_ANGLE units (Amiga convention) inherited
// directly from OpponentPose.
static double opponent_x = 0, opponent_y = 0, opponent_z = 0;
static double opponent_x_angle = 0.0f, opponent_y_angle = 0.0f, opponent_z_angle = 0.0f;

// Viewpoint position, in render-space world units. The viewpoint calculators
// below produce render-space coordinates directly so the renderer (matView,
// vEyePt, DrawBackdrop) can consume them without any further scale conversion.
static double viewpoint1_x, viewpoint1_y, viewpoint1_z;
// Viewpoint orientation, in double radians. Set by the per-frame viewpoint
// calculators and consumed directly by the renderer (Mat4RotationX/Y/Z and
// DrawBackdrop), so no further unit conversion is required.
static double viewpoint1_x_angle = 0.0f, viewpoint1_y_angle = 0.0f, viewpoint1_z_angle = 0.0f;
// Camera lookat target, also in render-space world units (matches viewpoint1_*).
static double target_x, target_y, target_z;

// Render-only smoothed pitch/roll for the car body and trailing camera.
// Driven toward the road-surface plane (derived from the three wheel
// road-height samples) when the car is grounded, or toward the car's physics
// angles when airborne. Keeps the visible orientation flush with the track
// even though the underlying spring-damper physics angles can lag.
static double render_x_angle = 0;
static double render_z_angle = 0;

// Render-only car height (world-space, +Y up) used by SetCarWorldTransform.
static double render_wheel_y[4] = {};
// When grounded it is anchored to the road plane sampled under the wheels so
// the visible car sits flush with the track instead of following the lagged
// physics player_y (which is allowed to sink up to MAX_BELOW_ROAD into the
// surface). Driven by UpdateRenderAngles each frame.
static double render_car_y = 0;

// Compute the angle (in MAX_ANGLE units) whose sine equals s. Used to convert
// a road-plane slope into an Amiga-style angle.
static double AngleFromSin(double s)
{
	if (s > 1.0) s = 1.0;
	else if (s < -1.0) s = -1.0;
	const double rads = std::asin(s);
	return rads * MAX_ANGLE / (2.0 * PI);
}

// Wrap an angle delta into the range [-MAX_ANGLE/2, +MAX_ANGLE/2] so that
// shortest-path lerping works across the 0/MAX_ANGLE seam.
static double WrapAngleSigned(double a)
{
	a = WrapAngle(a);
	if (a >= MAX_ANGLE / 2) a -= MAX_ANGLE;
	return a;
}

// Update render_x_angle / render_z_angle. When grounded, target = road plane
// derived from the three wheel road-height samples (inverting the math in
// CalculateActualWheelHeights). When airborne, target = physics angles.
static void UpdateRenderAngles()
{
	double target_x_angle = player1_x_angle;
	double target_z_angle = player1_z_angle;

	const bool grounded = g_gameState.touching_road &&
	                      g_gameState.front_left_road_height != GameState::OFF_ROAD_HEIGHT &&
	                      g_gameState.front_right_road_height != GameState::OFF_ROAD_HEIGHT &&
	                      g_gameState.rear_road_height != GameState::OFF_ROAD_HEIGHT;

	if (grounded)
	{
		// Inverting CalculateActualWheelHeights():
		//   front_avg_road - rear_road = sin_x * 4096   (road_height units)
		//   front_left_road - front_right_road = sin_z * 2048
		const double front_avg_road = (g_gameState.front_left_road_height + g_gameState.front_right_road_height) / 2;
		const double pitch_sin = (front_avg_road - g_gameState.rear_road_height) / 4096.0;
		const double roll_sin = (g_gameState.front_left_road_height - g_gameState.front_right_road_height) / 2048.0;
		// DrawWorld uses the opposite X/Z rotation convention from the physics
		// coefficients, just as CarBehaviour's returned airborne angles do.
		target_x_angle = WrapAngle(-AngleFromSin(pitch_sin));
		target_z_angle = WrapAngle(-AngleFromSin(roll_sin));
	}

	if (g_gameState.on_chains)
	{
		// A respawn is a new placement, not a continuation of the crash pose.
		render_x_angle = target_x_angle;
		render_z_angle = target_z_angle;
	}
	else
	{
		// Shortest-path lerp toward target with a moderate time constant.
		constexpr double kSmoothingFactor = 0.25; // 1/4 step per frame; ~4 frames to settle
		const double dx = WrapAngleSigned(target_x_angle - render_x_angle);
		const double dz = WrapAngleSigned(target_z_angle - render_z_angle);
		render_x_angle = WrapAngle(render_x_angle + dx * kSmoothingFactor);
		render_z_angle = WrapAngle(render_z_angle + dz * kSmoothingFactor);
	}

	// Drive the render-only car height. When grounded, place the origin high
	// enough for every transformed wheel-bottom point to clear its road sample.
	// When airborne, fall back to the physics height with the original offset.
	if (grounded)
	{
		const double x_angle = render_x_angle * ANGLE_TO_RADIANS;
		const double z_angle = render_z_angle * ANGLE_TO_RADIANS;
		const double sin_x = std::sin(x_angle);
		const double cos_x = std::cos(x_angle);
		const double sin_z = std::sin(z_angle);
		const double cos_z = std::cos(z_angle);

		// The visual pitch/roll deliberately lags the road plane. At an abrupt
		// ramp transition, centring the model on the average road height lets
		// its still-level front wheels pass below the rising road. Choose the
		// origin height required by the highest of the three wheel-bottom points,
		// transformed in the same Z-then-X order as SetCarWorldTransform.
		auto requiredOrigin = [&](const double road_height, const double x, const double z)
		{
			constexpr double wheel_bottom_y = -VCAR_HEIGHT / 4.0;
			const double after_z_y = x * sin_z + wheel_bottom_y * cos_z;
			const double rotated_y = after_z_y * cos_x - z * sin_x;
			return road_height / 16.0 - rotated_y;
		};

		const double rear_left_origin = requiredOrigin(g_gameState.rear_road_height, -VCAR_WIDTH * 3.0 / 8.0,
		                                               -VCAR_LENGTH / 2.0);
		const double rear_right_origin = requiredOrigin(g_gameState.rear_road_height, VCAR_WIDTH * 3.0 / 8.0,
		                                                -VCAR_LENGTH / 2.0);
		const double front_right_origin = requiredOrigin(g_gameState.front_right_road_height, VCAR_WIDTH * 3.0 / 8.0,
		                                                 VCAR_LENGTH / 2.0);
		const double front_left_origin = requiredOrigin(g_gameState.front_left_road_height, -VCAR_WIDTH * 3.0 / 8.0,
		                                                VCAR_LENGTH / 2.0);
		constexpr double visualRideClearance = 2.0;
		render_car_y = std::max({rear_left_origin, rear_right_origin, front_right_origin, front_left_origin}) +
		               visualRideClearance;

		constexpr double maxSuspensionDrop = 14.0;
		const double wheelOrigins[] = {rear_left_origin, rear_right_origin, front_left_origin, front_right_origin};
		for (int wheel = 0; wheel < 4; ++wheel)
			render_wheel_y[wheel] = std::clamp(wheelOrigins[wheel] - render_car_y, -maxSuspensionDrop, 0.0);
	}
	else
	{
		render_car_y = -player1_y + VCAR_HEIGHT * 3 / 8;
		std::ranges::fill(render_wheel_y, 0.0);
	}
}

void InitialiseData(TrackState& t)
{
	ConvertAmigaTrack(t, LITTLE_RAMP);
	++g_trackRevision;
	srand(static_cast<unsigned>(std::time(nullptr)));
}

void FreeData(SoundState& s, TrackState& t)
{
	FreeTrackData(t);
	DestroySoundBuffers(s);
}

static void CalcTrackMenuViewpoint()
{
	static double circle_y_angle = 0.0;

	// Centre and orbit radius in render-space world units.
	constexpr double centre_r = NUM_TRACK_CUBES * WORLD_CUBE_SIZE / 2.0;
	constexpr double radius_r = (NUM_TRACK_CUBES - 2) * WORLD_CUBE_SIZE;

	target_x = centre_r;
	target_y = 0;
	target_z = centre_r;

	// Orbit camera around the track
	if (!bPaused) circle_y_angle += 128;
	circle_y_angle = WrapAngle(circle_y_angle);

	const double circle_rad = circle_y_angle * ANGLE_TO_RADIANS;
	const double sin = std::sin(circle_rad);
	const double cos = std::cos(circle_rad);

	viewpoint1_x = centre_r + sin * radius_r;
	viewpoint1_y = -3.0 * WORLD_CUBE_SIZE;
	viewpoint1_z = centre_r + cos * radius_r;

	const auto trackMenuView = LockViewpointToTarget(viewpoint1_x, viewpoint1_y, viewpoint1_z, target_x, target_y,
	                                                 target_z);
	viewpoint1_x_angle = trackMenuView.x_angle;
	viewpoint1_y_angle = trackMenuView.y_angle;
	viewpoint1_z_angle = 0.0f;
}

static void CalcTrackPreviewViewpoint(const TrackState& t)
{
	// opponent_x/y/z are render-space already.
	target_x = opponent_x;
	target_y = opponent_y;
	target_z = opponent_z;

	constexpr double centre_r = NUM_TRACK_CUBES * WORLD_CUBE_SIZE / 2.0;

	viewpoint1_x = centre_r;

	if (t.TrackID == DRAW_BRIDGE) viewpoint1_y = target_y - WORLD_CUBE_SIZE * 5.0 / 2.0;
	else viewpoint1_y = target_y - WORLD_CUBE_SIZE / 2.0;

	viewpoint1_z = centre_r;

	viewpoint1_x += (target_x - viewpoint1_x) / 2;
	viewpoint1_z += (target_z - viewpoint1_z) / 2;

	const auto previewView = LockViewpointToTarget(viewpoint1_x, viewpoint1_y, viewpoint1_z, target_x, target_y,
	                                               target_z);
	viewpoint1_x_angle = previewView.x_angle;
	viewpoint1_y_angle = previewView.y_angle;
	viewpoint1_z_angle = 0.0f;
}

static void CalcGameViewpoint()
{
	if (bOutsideView)
	{
		// Trailing camera: keep the camera level so the horizon remains stable.
		const auto rot = CalcYXZTrigCoefficients(0, player1_y_angle, 0);

		const auto offset = WorldOffset(rot, 0.0, 0xc0, 0x300);
		// player1_x/y/z and offset are both render-space; subtract directly.
		viewpoint1_x = player1_x - offset.x;
		viewpoint1_y = player1_y - offset.y;
		viewpoint1_z = player1_z - offset.z;

		viewpoint1_x_angle = 0.0f;
		viewpoint1_y_angle = AngleToRadians(player1_y_angle);
		viewpoint1_z_angle = 0.0f;
	}
	else
	{
		viewpoint1_x = player1_x;
		viewpoint1_y = player1_y - static_cast<double>(HEIGHT_ABOVE_ROAD);
		viewpoint1_z = player1_z;

		// Clamp the eye so it can't sink below the road surface near the car.
		// Road heights live in "internal" Amiga units; the conversion to external
		// player_y coords (where MORE NEGATIVE == HIGHER in world) is
		//   external_y = -road_height * 256 * LOCAL_Y_FACTOR  ==  -road_height << 10
		// (matching the reverse calc in LimitViewpointY). Bigger road_height ==
		// higher road surface, so to keep the eye above ALL nearby road we clamp
		// against the MAXIMUM of the three wheel road-height samples (front-left,
		// front-right, rear). Using min() instead would only protect against the
		// lower side of a banked turn / the lower end on a hill crest, leaving
		// the eye free to dive through the higher side.
		// Skip the clamp when every sample is the off-road sentinel (car is in
		// the void), otherwise it would shove the eye absurdly high.
		const double road_heights[] = {
			g_gameState.front_left_road_height,
			g_gameState.front_right_road_height,
			g_gameState.rear_road_height,
		};
		double road_height = 0;
		bool road_found = false;
		for (const double sample : road_heights)
		{
			if (sample != GameState::OFF_ROAD_HEIGHT && (!road_found || sample > road_height))
			{
				road_height = sample;
				road_found = true;
			}
		}
		if (road_found)
		{
			// road_height is in road_height units (256-per-render-Y). The matching
			// render-space external y is -road_height / 16.
			const double road_external_y_render = -road_height / 16.0;
			const double max_viewpoint_y = road_external_y_render - static_cast<double>(MIN_EYE_ABOVE_ROAD);
			if (viewpoint1_y > max_viewpoint_y) viewpoint1_y = max_viewpoint_y;
		}

		viewpoint1_x_angle = AngleToRadians(player1_x_angle);
		viewpoint1_y_angle = AngleToRadians(player1_y_angle);
		viewpoint1_z_angle = AngleToRadians(player1_z_angle);
	}
}

static void StopEngineSound()
{
	if (g_soundState.engineSoundPlaying)
	{
		for (int i = 0; i < 8; i++) SoundStop(g_soundState.EngineSoundBuffers[i]);

		g_soundState.engineSoundPlaying = false;
	}
}

void OnFrameMove(const double /*fTime*/, const TrackState& t, const GameState& /*p*/)
{
	const uint32_t input = lastInput; // take copy of user input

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

	if (t.TrackID == NO_TRACK) return;

	// Track preview and game mode run on the fixed simulation clock.
	if (g_gameMode == TRACK_PREVIEW || g_gameMode == GAME_IN_PROGRESS)
	{
		if (g_gameMode == GAME_IN_PROGRESS)
		{
			// Advance engine and wheel state once per fixed simulation tick.
			if (!bPaused) FramesWheelsEngine(g_soundState, g_soundState.EngineSoundBuffers);
		}
	}
	else if (g_gameMode == TRACK_MENU)
	{
		StopEngineSound();
	}

	if (!bPaused) MoveDrawBridge(g_trackState, g_gameState);

	// CarBehaviour
	if (g_gameMode == TRACK_PREVIEW || g_gameMode == GAME_IN_PROGRESS)
	{
		if (!bPaused)
		{
			if (g_gameMode == GAME_IN_PROGRESS && !bPlayerPaused)
			{
				const auto carPose = CarBehaviour(g_trackState, g_gameState, g_soundState, input, player1_x, player1_y,
				                                  player1_z, player1_x_angle, player1_y_angle, player1_z_angle);
				player1_x = carPose.x;
				player1_y = carPose.y;
				player1_z = carPose.z;
				player1_x_angle = carPose.x_angle;
				player1_y_angle = carPose.y_angle;
				player1_z_angle = carPose.z_angle;
			}

			const auto oppPose = OpponentBehaviour(g_trackState, g_gameState, bOpponentPaused);
			opponent_x = oppPose.x;
			opponent_y = oppPose.y;
			opponent_z = oppPose.z;
			opponent_x_angle = oppPose.x_angle;
			opponent_y_angle = oppPose.y_angle;
			opponent_z_angle = oppPose.z_angle;
		}

		player1_y = LimitViewpointY(g_trackState, g_gameState, player1_y);

		// Smooth render-only orientation toward the road plane so the trailing
		// camera and visible car body sit flush with the track surface.
		UpdateRenderAngles();
	}

	if (g_gameMode == TRACK_MENU) CalcTrackMenuViewpoint();
	else if (g_gameMode == TRACK_PREVIEW) CalcTrackPreviewViewpoint(t);
	else if (g_gameMode == GAME_IN_PROGRESS) CalcGameViewpoint();

	if (!bPaused) bFrameMoved = true;
}

// A pause belongs to the race or preview it was taken in. Carried over, the
// next screen comes up frozen with nothing on it to say why.
static void StartGame()
{
	g_gameState.bNewGame = true;
	g_gameMode = GAME_IN_PROGRESS;
	ResetLapData(g_gameState, OPPONENT);
	ResetLapData(g_gameState, PLAYER);
	gameStartTime = core::now();
	gameEndTime = 0.0;
	g_gameState.boostReserve = g_trackState.StandardBoost;
	g_gameState.boostUnit = 0;
	bPlayerPaused = bOpponentPaused = bPaused = false;
}

static void SelectTrack()
{
	g_gameState.bNewGame = true;
	ResetPlayer(g_gameState);
	g_gameMode = TRACK_PREVIEW;
	bPlayerPaused = bOpponentPaused = bPaused = false;
}

// What the original drew with each frame of the race, which is the game's step.
static void AfterFrameMove()
{
	if (g_gameMode == GAME_IN_PROGRESS)
	{
		DrawOtherGraphics(g_gameState, g_soundState);

		if (bFrameMoved) UpdateDamage(g_gameState, g_soundState);

		UpdateLapData(g_gameState, g_trackState);
		if (g_gameState.raceFinished && gameEndTime == 0.0) gameEndTime = core::now();
	}
}

void AppHandleKeyDown(const platform::key nChar)
{
	// Track selection keys in TRACK_MENU mode.
	if (nChar >= platform::key::d1 && nChar <= platform::key::d8)
	{
		if (g_gameMode == TRACK_MENU)
		{
			const int32_t track_number = static_cast<int32_t>(std::to_underlying(nChar) -
			                                                  std::to_underlying(platform::key::d1));
			if (!GameSelectTrack(track_number))
			{
				ShowError(L"Failed to convert track", L"Error");
				return;
			}
		}
		return;
	}

	// Controls for CarBehaviour, Player 1. Key values are platform variables rather
	// than compile-time VK constants, so compare them instead of using switch labels.
	if (nChar == platform::key::left)
	{
		if (g_gameMode == TRACK_MENU)
		{
			int32_t newTrack = g_trackState.TrackID == NO_TRACK ? 0 : g_trackState.TrackID - 1;
			if (newTrack < 0) newTrack = NUM_TRACKS - 1;
			GameSelectTrack(newTrack);
		}
		else
		{
			lastInput |= KEY_P1_LEFT;
		}
		return;
	}
	if (nChar == platform::key::right)
	{
		if (g_gameMode == TRACK_MENU)
		{
			int32_t newTrack = g_trackState.TrackID == NO_TRACK ? 0 : g_trackState.TrackID + 1;
			if (newTrack >= NUM_TRACKS) newTrack = 0;
			GameSelectTrack(newTrack);
		}
		else
		{
			lastInput |= KEY_P1_RIGHT;
		}
		return;
	}
	if (nChar == platform::key::control)
	{
		ctrlHeld = true;
		if (lastInput & KEY_P1_ACCEL) lastInput |= KEY_P1_BOOST;
		return;
	}
	if (nChar == platform::key::up)
	{
		if (g_gameMode == TRACK_MENU) NextSceneryType();
		else
		{
			lastInput |= KEY_P1_ACCEL;
			if (ctrlHeld) lastInput |= KEY_P1_BOOST;
		}
		return;
	}
	if (nChar == platform::key::down)
	{
		if (g_gameMode == TRACK_MENU) NextSceneryType();
		else lastInput |= KEY_P1_BRAKE;
		return;
	}
	if (nChar == platform::key::space || nChar == platform::key::s)
	{
		if (g_gameMode == GAME_IN_PROGRESS) bOutsideView = !bOutsideView;
		if (g_gameMode == TRACK_PREVIEW && g_trackState.TrackID != NO_TRACK) StartGame();
		if (g_gameMode == TRACK_MENU) SelectTrack();
	}
}

static void ResetInput()
{
	lastInput = 0;
	ctrlHeld = false;
}

bool GameIsPaused()
{
	return bPaused;
}

GameViewState GetGameViewState()
{
	GameViewState view;
	view.mode = g_gameMode;
	view.paused = bPaused;
	view.playerPaused = bPlayerPaused;
	view.opponentPaused = bOpponentPaused;
	view.outsideView = bOutsideView;
	view.frameGap = frameGap;
	view.gameStartTime = gameStartTime;
	view.gameEndTime = gameEndTime;
	view.trackRevision = g_trackRevision;

	view.viewpointX = viewpoint1_x;
	view.viewpointY = viewpoint1_y;
	view.viewpointZ = viewpoint1_z;
	view.viewpointXAngle = viewpoint1_x_angle;
	view.viewpointYAngle = viewpoint1_y_angle;
	view.viewpointZAngle = viewpoint1_z_angle;
	view.targetX = target_x;
	view.targetY = target_y;
	view.targetZ = target_z;

	view.playerX = player1_x;
	view.playerY = player1_y;
	view.playerZ = player1_z;
	view.playerYawAngle = player1_y_angle;
	view.renderCarY = render_car_y;
	view.renderXAngle = render_x_angle;
	view.renderZAngle = render_z_angle;
	for (int i = 0; i < 4; ++i) view.renderWheelY[i] = render_wheel_y[i];

	view.opponentX = opponent_x;
	view.opponentY = opponent_y;
	view.opponentZ = opponent_z;
	view.opponentXAngle = opponent_x_angle;
	view.opponentYAngle = opponent_y_angle;
	view.opponentZAngle = opponent_z_angle;
	return view;
}

const GameState& GetGameState()
{
	return g_gameState;
}

const TrackState& GetTrackState()
{
	return g_trackState;
}

void GameStartOrPreview()
{
	if (g_gameMode == TRACK_MENU && g_trackState.TrackID != NO_TRACK)
	{
		SelectTrack();
	}
	else if (g_gameMode == TRACK_PREVIEW)
	{
		StartGame();
	}
}

void GameRestartRace()
{
	StartGame();
}

void GameBackToMenu()
{
	if (g_gameMode != TRACK_MENU)
	{
		g_gameMode = TRACK_MENU;
		g_gameState.opponentsID = NO_OPPONENT;
		ResetDrawBridge(g_trackState, g_gameState);
		bPaused = false;
	}
}

void GameSetPaused(const bool paused)
{
	bPaused = paused;
}

void GameReverseCar()
{
	if (g_gameMode == GAME_IN_PROGRESS)
	{
		player1_y_angle = WrapAngle(player1_y_angle + DEGREES_180);
		g_gameState.INITIALISE_PLAYER = true;
	}
}

bool GameSelectTrack(const int32_t trackId)
{
	if (!ConvertAmigaTrack(g_trackState, trackId)) return false;
	++g_trackRevision;
	return true;
}

void GameToggleOutsideView()
{
	bOutsideView = !bOutsideView;
}

void GameIncreaseSpeed()
{
	if (frameGap > 1) --frameGap;
}

void GameDecreaseSpeed()
{
	++frameGap;
}

void GameTogglePausePlayer()
{
	bPlayerPaused = !bPlayerPaused;
}

void GameTogglePauseOpponent()
{
	bOpponentPaused = !bOpponentPaused;
}

std::string AppDescribe(core::json::writer& json)
{
	const char* screen = g_gameMode == TRACK_MENU         ? "track menu"
	                     : g_gameMode == TRACK_PREVIEW    ? "preview"
	                     : g_gameMode == GAME_IN_PROGRESS ? "race"
	                                                      : "game over";
	const auto track = g_trackState.TrackID != NO_TRACK
	                       ? core::utf16_to_utf8(std::wstring_view(GetTrackName(g_trackState.TrackID)))
	                       : std::string();
	json.text("screen", screen);
	if (!track.empty()) json.text("track", track);
	json.boolean("paused", bPaused);

	std::string text = track.empty() ? std::string(screen) : std::format("{}: {}", screen, track);
	if (g_gameMode == GAME_IN_PROGRESS || g_gameMode == GAME_OVER)
	{
		const GameState& game = g_gameState;
		const auto opponent = game.opponentsID != NO_OPPONENT ? core::utf16_to_utf8(GetOpponentName(game.opponentsID))
		                                                      : std::string();
		if (!opponent.empty()) json.text("opponent", opponent);
		json.integer("lap", game.lapNumber[PLAYER]);
		json.integer("speed", CalculateDisplaySpeed(game));
		json.integer("boost", game.boostReserve);
		json.integer("damage", game.new_damage);
		json.integer("opponent_distance", CalculateOpponentsDistance(game));
		json.boolean("outside_camera", bOutsideView);
		if (game.raceFinished) json.text("result", game.raceWon ? "won" : "lost");
		text += std::format(", lap {}, speed {}, boost {}, damage {}, opponent distance {}", game.lapNumber[PLAYER],
		                    CalculateDisplaySpeed(game), game.boostReserve, game.new_damage,
		                    CalculateOpponentsDistance(game));
		if (game.raceFinished) text += game.raceWon ? ", race won" : ", race lost";
	}
	if (bPaused) text += " (paused)";
	return text;
}

std::string AppDescribeTelemetry(core::json::writer& json)
{
	auto text = AppDescribe(json);
	json.integer("track_id", g_trackState.TrackID);
	if (g_gameMode != GAME_IN_PROGRESS && g_gameMode != GAME_OVER) return text;

	const GameState& game = g_gameState;
	const TrackState& track = g_trackState;
	const double heading_deg = WrapAngle(game.player_y_angle) * 360.0 / static_cast<double>(MAX_ANGLE);
	json.integer("piece", game.player_current_piece)
		.integer("piece_count", track.NumTrackPieces)
		.integer("segment", game.player_current_segment)
		.integer("road_x", game.players_road_x_position)
		.integer("road_width", GameState::ROAD_WIDTH)
		.boolean("touching_road", game.touching_road)
		.boolean("on_chains", game.on_chains != 0)
		.boolean("drop_start_done", game.drop_start_done)
		.boolean("off_left", game.off_left != 0)
		.boolean("off_right", game.off_right != 0)
		.boolean("wheel_off_road", game.wheel_off_road != 0)
		.number("heading_deg", std::round(heading_deg * 10.0) / 10.0);

	json.key("upcoming_pieces").array();
	if (track.NumTrackPieces > 0)
	{
		for (int i = 0; i < 3; ++i)
		{
			const int idx = (game.player_current_piece + i) % track.NumTrackPieces;
			const auto& p = track.Track[idx];
			const char* kind = p.type == 0x00   ? "straight"
			                   : p.type == 0x40 ? "diagonal"
			                   : p.type == 0x80 ? "curve_right"
			                   : p.type == 0xC0 ? "curve_left"
			                                    : "other";
			json.object()
				.integer("index", idx)
				.text("type", kind)
				.integer("steering_amount", p.steeringAmount)
				.integer("segments", p.numSegments)
				.end_object();
		}
	}
	json.end_array();
	text += std::format(" [piece {}/{}, road_x {}/{}, {}]", game.player_current_piece, track.NumTrackPieces,
	                    game.players_road_x_position, GameState::ROAD_WIDTH,
	                    game.touching_road ? "on road" : "airborne");
	return text;
}

bool AppStartRace(const int32_t trackId, const bool waitForDrop, const bool pauseAfter)
{
	if (trackId < 0 || trackId >= NUM_TRACKS) return false;
	if (!GameSelectTrack(trackId)) return false;
	SelectTrack();
	StartGame();
	bPaused = false;
	if (waitForDrop)
	{
		// First tick runs INITIALISE_PLAYER and places the car on the starting crane.
		AppStep({});
		for (int i = 0; i < 120 && (g_gameState.on_chains || !g_gameState.drop_start_done); ++i) AppStep({});
	}
	bPaused = pauseAfter;
	return true;
}

void AppStep(const DrivingKeys& keys)
{
	lastInput = 0;
	if (keys.left) lastInput |= KEY_P1_LEFT;
	if (keys.right) lastInput |= KEY_P1_RIGHT;
	if (keys.up) lastInput |= KEY_P1_ACCEL;
	if (keys.down) lastInput |= KEY_P1_BRAKE;
	ctrlHeld = keys.ctrl;
	if (ctrlHeld && (lastInput & KEY_P1_ACCEL)) lastInput |= KEY_P1_BOOST;

	OnFrameMove(core::now(), g_trackState, g_gameState);
	AfterFrameMove();
}

double AppStepsPerSecond()
{
	// The default frame gap runs the Amiga's 25 steps a second; the Speed menu moves it a step at a time.
	return (DEFAULT_FRAME_GAP + 1) / (SIMULATION_STEP_SECONDS * (frameGap + 1));
}

// Sound buffer setup — creates all game sound buffers using platform API
static platform::sound_buffer_ptr LoadSound(const std::string_view name)
{
	return platform::create_sound_buffer(platform::embedded_resource_data(name));
}

bool SetupSoundBuffers(SoundState& s)
{
	if ((s.WreckSoundBuffer = LoadSound("Wreck.wav")) == nullptr) return false;
	SoundSetPan(s.WreckSoundBuffer, PAN_RIGHT);
	SoundSetVolume(s.WreckSoundBuffer, 64);

	if ((s.HitCarSoundBuffer = LoadSound("HitCar.wav")) == nullptr) return false;
	SoundSetFrequency(s.HitCarSoundBuffer, AMIGA_PAL_HZ / 238);
	SoundSetPan(s.HitCarSoundBuffer, PAN_RIGHT);
	SoundSetVolume(s.HitCarSoundBuffer, 56);

	if ((s.GroundedSoundBuffer = LoadSound("Grounded.wav")) == nullptr) return false;
	SoundSetFrequency(s.GroundedSoundBuffer, AMIGA_PAL_HZ / 400);
	SoundSetPan(s.GroundedSoundBuffer, PAN_RIGHT);

	if ((s.CreakSoundBuffer = LoadSound("Creak.wav")) == nullptr) return false;
	SoundSetFrequency(s.CreakSoundBuffer, AMIGA_PAL_HZ / 238);
	SoundSetPan(s.CreakSoundBuffer, PAN_RIGHT);
	SoundSetVolume(s.CreakSoundBuffer, 64);

	if ((s.SmashSoundBuffer = LoadSound("Smash.wav")) == nullptr) return false;
	SoundSetFrequency(s.SmashSoundBuffer, AMIGA_PAL_HZ / 280);
	SoundSetPan(s.SmashSoundBuffer, PAN_LEFT);
	SoundSetVolume(s.SmashSoundBuffer, 64);

	if ((s.OffRoadSoundBuffer = LoadSound("OffRoad.wav")) == nullptr) return false;
	SoundSetPan(s.OffRoadSoundBuffer, PAN_RIGHT);
	SoundSetVolume(s.OffRoadSoundBuffer, 64);

	static const char* engineNames[] = {"TickOver.wav",     "EnginePitch2.wav", "EnginePitch3.wav", "EnginePitch4.wav",
	                                    "EnginePitch5.wav", "EnginePitch6.wav", "EnginePitch7.wav", "EnginePitch8.wav"};
	for (int i = 0; i < 8; i++)
	{
		if ((s.EngineSoundBuffers[i] = LoadSound(engineNames[i])) == nullptr) return false;
	}

	for (int i = 0; i < 8; i++)
	{
		SoundSetPan(s.EngineSoundBuffers[i], PAN_LEFT);
		SoundSetVolume(s.EngineSoundBuffers[i], 48 / 2);
	}

	return true;
}

void DestroySoundBuffers(SoundState& s)
{
	s.WreckSoundBuffer.reset();
	s.HitCarSoundBuffer.reset();
	s.GroundedSoundBuffer.reset();
	s.CreakSoundBuffer.reset();
	s.SmashSoundBuffer.reset();
	s.OffRoadSoundBuffer.reset();
	for (int i = 0; i < 8; i++) s.EngineSoundBuffers[i].reset();
}

bool AppInit(const bool sound)
{
	// Perform application initialization
	InitialiseData(g_trackState);

	// Without a usable audio device, or asked for none, the game runs silent and
	// its title says so. A modal warning here stopped start-up before the window
	// existed; on a machine with no sound, such as a CI runner, the box was all
	// there was.
	g_soundAvailable = sound && platform::sound_init() && SetupSoundBuffers(g_soundState);
	return true;
}

// The race stands still while the window is minimised, so the engine must
// too: it is a looping sound, and only OnFrameMove would otherwise stop it.
void AppIdleMinimized()
{
	StopEngineSound();
	ResetInput();
}

void AppShutdown()
{
	FreeData(g_soundState, g_trackState);
	platform::sound_shutdown();
}

static double LockAngleRad(double opposite, double adjacent, bool clockwise);

// Calculate rotation coefficients for Y, X, Z rotation order.
// Uses anti-clockwise rotation convention.
RotationMatrix CalcYXZTrigCoefficients(const double x_angle, const double y_angle, const double z_angle)
{
	const double rx = x_angle * ANGLE_TO_RADIANS;
	const double ry = y_angle * ANGLE_TO_RADIANS;
	const double rz = z_angle * ANGLE_TO_RADIANS;
	const double sin_x = std::sin(rx);
	const double cos_x = std::cos(rx);
	const double sin_y = std::sin(ry);
	const double cos_y = std::cos(ry);
	const double sin_z = std::sin(rz);
	const double cos_z = std::cos(rz);

	RotationMatrix rot;

	// Rotated x coefficients
	rot.coeffs[X_X_COMP] = cos_y * cos_z + sin_x * sin_y * sin_z;
	rot.coeffs[X_Y_COMP] = -(cos_x * sin_z);
	rot.coeffs[X_Z_COMP] = -(sin_y * cos_z) + sin_x * cos_y * sin_z;

	// Rotated y coefficients
	rot.coeffs[Y_X_COMP] = cos_y * sin_z - sin_x * sin_y * cos_z;
	rot.coeffs[Y_Y_COMP] = cos_x * cos_z;
	rot.coeffs[Y_Z_COMP] = -(sin_y * sin_z) - sin_x * cos_y * cos_z;

	// Rotated z coefficients
	rot.coeffs[Z_X_COMP] = cos_x * sin_y;
	rot.coeffs[Z_Y_COMP] = sin_x;
	rot.coeffs[Z_Z_COMP] = cos_x * cos_y;

	return rot;
}

// Transform local-space vector to world-space using rotation coefficients.
// Returns render-space world units (matching the viewpoint pipeline).
WorldVec3 WorldOffset(const RotationMatrix& rot, const double x, const double y, const double z)
{
	WorldVec3 result;

	result.x = x * rot[X_X_COMP] + y * rot[Y_X_COMP] + z * rot[Z_X_COMP];
	result.y = x * rot[X_Y_COMP] + y * rot[Y_Y_COMP] + z * rot[Z_Y_COMP];
	result.z = x * rot[X_Z_COMP] + y * rot[Y_Z_COMP] + z * rot[Z_Z_COMP];

	return result;
}

// Calculate x/y angles to point viewpoint toward target. Returns double radians.
ViewAngle LockViewpointToTarget(const double viewpoint_x, const double viewpoint_y, const double viewpoint_z,
                                const double tgt_x, const double tgt_y, const double tgt_z)
{
	ViewAngle result;

	// y angle: yaw between viewpoint and target in the XZ plane.
	const double dx = tgt_x - viewpoint_x;
	const double dz = tgt_z - viewpoint_z;
	result.y_angle = LockAngleRad(dx, dz, false);

	// x angle: pitch using horizontal distance as the adjacent. atan2 is
	// scale-invariant, so we don't need to apply any unit normalisation.
	const double horiz = sqrt(dx * dx + dz * dz);
	const double dy = tgt_y - viewpoint_y;
	result.x_angle = LockAngleRad(dy, horiz, false);

	return result;
}

static double LockAngleRad(const double opposite, const double adjacent, const bool clockwise)
{
	// atan2 handles all four quadrants and (0,0) (returns 0).
	double radians = std::atan2(opposite, adjacent);
	if (clockwise) radians = -radians;
	return radians;
}
