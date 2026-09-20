/* Stunt Car Racer's presentation: the frame drawn into the scene - backdrop, track, the cars, the HUD - the car's
   model, the road textures read from the embedded bitmaps, and the commands and menus that run the game. It reads the
   game through scr_game.h and runs its commands through the same. */

#include "scr_view.h"

#include "scr_scene.h"

#include "libdesktop/platform/app.h"
#include "libdesktop/sys/log.h"
#include "libdesktop/sys/resources.h"
#include "libdesktop/sys/time.h"
#include "libdesktop/ui/agent.h"
#include "libdesktop/ui/types.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* ---- The palette ------------------------------------------------------------------------------------------------- */

enum
{
	NUM_PALETTE_ENTRIES = 42
};

/* Amiga-style palette for game colours. */
static const scr_palette_colour SCPalette[NUM_PALETTE_ENTRIES] = {
	{0x00, 0x00, 0x00},
	{0x00, 0x00, 0x00},
	{0x00, 0x00, 0x00},
	{0x00, 0x00, 0x00},
	{0x00, 0x00, 0x00},
	{0x00, 0x00, 0x00},
	{0x00, 0x00, 0x00},
	{0x00, 0x00, 0x00},
	{0x00, 0x00, 0x00},
	{0x00, 0x00, 0x00},

	/* car colours 1 */
	{0x00, 0x00, 0x00},
	{0x88, 0x00, 0x22},
	{0xaa, 0x00, 0x33},
	{0xcc, 0x00, 0x44},
	{0xee, 0x00, 0x55},
	{0x22, 0x22, 0x33},
	{0x44, 0x44, 0x44},
	{0x33, 0x33, 0x33},

	/* car colours 2 */
	{0x00, 0x00, 0x00},
	{0x22, 0x00, 0x88},
	{0x33, 0x00, 0xaa},
	{0x44, 0x00, 0xcc},
	{0x55, 0x00, 0xee},
	{0x22, 0x22, 0x33},
	{0x44, 0x44, 0x44},
	{0x33, 0x33, 0x33},

	/* track colours (i.e. Stunt Car Racer car colours) */
	{0x00, 0x00, 0x00},
	{0x99, 0x99, 0x77},
	{0xbb, 0xbb, 0x99},
	{0xff, 0xff, 0x00},
	{0x99, 0xbb, 0x33},
	{0x55, 0x77, 0x77},
	{0x55, 0xbb, 0xff},
	{0x55, 0x99, 0xff},
	{0x33, 0x55, 0x77},
	{0x55, 0x00, 0x00},
	{0x77, 0x33, 0x33},
	{0x99, 0x55, 0x55},
	{0xdd, 0x99, 0x99},
	{0x77, 0x77, 0x55},
	{0xbb, 0xbb, 0xbb},
	{0xff, 0xff, 0xff},
};

uint32_t scr_rgb(const int32_t colour_index)
{
	return scr_xrgb(SCPalette[colour_index].r, SCPalette[colour_index].g, SCPalette[colour_index].b);
}

dd_string scr_window_title(const bool sound_available)
{
	return sound_available ? dd_string_cstr("Stunt Car Racer") : dd_string_cstr("Stunt Car Racer (no sound)");
}

/* ---- The view's state -------------------------------------------------------------------------------------------- */

enum
{
	/* The 8x8 font is drawn a whole multiple of its size, one more for each TEXT_SCALE_HEIGHT pixels of height to the
	   nearest, so the text keeps its size against the picture as the window grows and stays crisp. */
	TEXT_SCALE_HEIGHT = 400,
	MAX_VERTICES_PER_CAR = 142 * 3,
	/* The car's model, as CreateCarInVB lays it out: four wheels, then the body, then the cockpit on it. Each is
	   convex, so each is drawn as a part of its own. */
	kWheelTriangles = 24,
	kWheelVertices = kWheelTriangles * 3,
	kBodyTriangles = 12,
	MIN_RENDER_SIZE = 64,
	HUD_LINE_CAP = 64
};

static scr_scene* g_renderer = NULL;
static scr_road_texture g_roadTexture[SCR_ROAD_TEXTURES];
static scr_vertex g_carVertices[MAX_VERTICES_PER_CAR];
static int32_t numCarVertices = 0;

static bool g_showStats = false;
static double g_fpsTime = 0.0;
static int32_t g_fpsFrameCount = 0;
static double g_fps = 0.0;
static uint64_t g_syncedTrackRevision = 0;

static double NowSeconds(void)
{
	return (double)sys_monotonic_ns() / 1e9;
}

static void LogWarning(const char* message)
{
	sys_log_write(pf_log(), SYS_LOG_MESSAGE, dd_string_cstr("stuntcarracer"), dd_string_cstr(message));
}

/* ---- The car's model --------------------------------------------------------------------------------------------- */

static void StoreCarTriangle(const scr_coord3* c1, const scr_coord3* c2, const scr_coord3* c3, scr_vertex* pVertices,
                             const uint32_t colour)
{
	const scr_coord3* corners[3] = {c1, c2, c3};
	if (numCarVertices + 3 > MAX_VERTICES_PER_CAR)
	{
		LogWarning("Exceeded numCarVertices in StoreCarTriangle");
		return;
	}
	for (int i = 0; i < 3; ++i)
	{
		pVertices[numCarVertices].pos = scr_v3_make(corners[i]->x, corners[i]->y, corners[i]->z);
		pVertices[numCarVertices].color = colour;
		pVertices[numCarVertices].tu = 0;
		pVertices[numCarVertices].tv = 0;
		++numCarVertices;
	}
}

static void StoreCarQuad(const scr_coord3* c0, const scr_coord3* c1, const scr_coord3* c2, const scr_coord3* c3,
                         scr_vertex* pVertices, const uint32_t colour)
{
	StoreCarTriangle(c0, c1, c2, pVertices, colour);
	StoreCarTriangle(c0, c2, c3, pVertices, colour);
}

enum
{
	WHEEL_SIDES = 6
};

static void StoreWheel(const double x0, const double x1, const double z, scr_vertex* pVertices, const bool hubAtX0)
{
	const double centreY = -VCAR_HEIGHT / 8.0;
	const double sqrtThree = 1.7320508075688772;
	const double verticalRadius = VCAR_HEIGHT / (4.0 * sqrtThree);
	const double longitudinalRadius = 24.0;
	const uint32_t tire = scr_rgb(SCR_BASE_COLOUR + 0);
	scr_coord3 inner[WHEEL_SIDES];
	scr_coord3 outer[WHEEL_SIDES];
	for (int side = 0; side < WHEEL_SIDES; ++side)
	{
		const double angle = side * 2.0 * PI / WHEEL_SIDES;
		const double y = centreY + sin(angle) * verticalRadius;
		const double wheelZ = z + cos(angle) * longitudinalRadius;
		inner[side] = (scr_coord3){x0, y, wheelZ};
		outer[side] = (scr_coord3){x1, y, wheelZ};
	}
	for (int side = 0; side < WHEEL_SIDES; ++side)
	{
		const int next = (side + 1) % WHEEL_SIDES;
		StoreCarQuad(&inner[side], &inner[next], &outer[next], &outer[side], pVertices, tire);
	}
	for (int side = 1; side < WHEEL_SIDES - 1; ++side)
	{
		StoreCarTriangle(&inner[0], &inner[side + 1], &inner[side], pVertices, tire);
		StoreCarTriangle(&outer[0], &outer[side], &outer[side + 1], pVertices, tire);
	}

	/* A smaller hex on the outward face reads as a hub at low resolution. */
	const double hubX = hubAtX0 ? x0 - 0.5 : x1 + 0.5;
	const uint32_t hub = scr_rgb(SCR_BASE_COLOUR + 7);
	scr_coord3 hubVertices[WHEEL_SIDES];
	for (int side = 0; side < WHEEL_SIDES; ++side)
	{
		const double angle = side * 2.0 * PI / WHEEL_SIDES;
		hubVertices[side] = (scr_coord3){
			hubX,
			centreY + sin(angle) * verticalRadius * 0.48,
			z + cos(angle) * longitudinalRadius * 0.48,
		};
	}
	for (int side = 1; side < WHEEL_SIDES - 1; ++side)
	{
		if (hubAtX0)
		{
			StoreCarTriangle(&hubVertices[0], &hubVertices[side + 1], &hubVertices[side], pVertices, hub);
		}
		else
		{
			StoreCarTriangle(&hubVertices[0], &hubVertices[side], &hubVertices[side + 1], pVertices, hub);
		}
	}
}

static void CreateCarInVB(scr_vertex* pVertices)
{
	/* The body's points, rear then front; the divisions are integer divisions. */
	static const scr_coord3 car[8] = {
		{-VCAR_WIDTH / 4, -VCAR_HEIGHT / 8, -VCAR_LENGTH / 2}, /* car rear points */
		{-(3 * VCAR_WIDTH) / 16, VCAR_HEIGHT / 4, -VCAR_LENGTH / 2},
		{3 * VCAR_WIDTH / 16, VCAR_HEIGHT / 4, -VCAR_LENGTH / 2},
		{VCAR_WIDTH / 4, -VCAR_HEIGHT / 8, -VCAR_LENGTH / 2},

		{-VCAR_WIDTH / 4, -VCAR_HEIGHT / 8, VCAR_LENGTH / 2}, /* car front points */
		{-VCAR_WIDTH / 4, 0, VCAR_LENGTH / 2},
		{VCAR_WIDTH / 4, 0, VCAR_LENGTH / 2},
		{VCAR_WIDTH / 4, -VCAR_HEIGHT / 8, VCAR_LENGTH / 2},
	};

	StoreWheel(-VCAR_WIDTH / 2.0, -VCAR_WIDTH / 4.0, -VCAR_LENGTH / 2.0, pVertices, true);
	StoreWheel(VCAR_WIDTH / 4.0, VCAR_WIDTH / 2.0, -VCAR_LENGTH / 2.0, pVertices, false);
	StoreWheel(-VCAR_WIDTH / 2.0, -VCAR_WIDTH / 4.0, VCAR_LENGTH / 2.0, pVertices, true);
	StoreWheel(VCAR_WIDTH / 4.0, VCAR_WIDTH / 2.0, VCAR_LENGTH / 2.0, pVertices, false);

	/* car left side */
	uint32_t colour = scr_rgb(SCR_BASE_COLOUR + 12);
	StoreCarTriangle(&car[4], &car[5], &car[1], pVertices, colour);
	StoreCarTriangle(&car[4], &car[1], &car[0], pVertices, colour);
	/* car right side */
	StoreCarTriangle(&car[3], &car[2], &car[6], pVertices, colour);
	StoreCarTriangle(&car[3], &car[6], &car[7], pVertices, colour);

	/* car back */
	colour = scr_rgb(SCR_BASE_COLOUR + 10);
	StoreCarTriangle(&car[0], &car[1], &car[2], pVertices, colour);
	StoreCarTriangle(&car[0], &car[2], &car[3], pVertices, colour);
	/* car front */
	StoreCarTriangle(&car[7], &car[6], &car[5], pVertices, colour);
	StoreCarTriangle(&car[7], &car[5], &car[4], pVertices, colour);

	/* car top */
	colour = scr_rgb(SCR_BASE_COLOUR + 15);
	StoreCarTriangle(&car[1], &car[5], &car[6], pVertices, colour);
	StoreCarTriangle(&car[1], &car[6], &car[2], pVertices, colour);
	/* car bottom */
	colour = scr_rgb(SCR_BASE_COLOUR + 9);
	StoreCarTriangle(&car[3], &car[7], &car[4], pVertices, colour);
	StoreCarTriangle(&car[3], &car[4], &car[0], pVertices, colour);

	/* Raised cockpit: a compact contrasting cabin breaks up the original wedge. */
	static const scr_coord3 cockpit[8] = {{-24, 30, -42}, {24, 30, -42}, {-24, 30, 48}, {24, 30, 48},
	                                      {-15, 64, -24}, {15, 64, -24}, {-15, 58, 30}, {15, 58, 30}};
	colour = scr_rgb(SCR_BASE_COLOUR + 6);
	StoreCarQuad(&cockpit[0], &cockpit[4], &cockpit[6], &cockpit[2], pVertices, colour);
	StoreCarQuad(&cockpit[1], &cockpit[3], &cockpit[7], &cockpit[5], pVertices, colour);
	StoreCarQuad(&cockpit[0], &cockpit[1], &cockpit[5], &cockpit[4], pVertices, colour);
	StoreCarQuad(&cockpit[2], &cockpit[6], &cockpit[7], &cockpit[3], pVertices, colour);
	colour = scr_rgb(SCR_BASE_COLOUR + 15);
	StoreCarQuad(&cockpit[4], &cockpit[5], &cockpit[7], &cockpit[6], pVertices, colour);
}

static void DrawCarBody(scr_scene* r)
{
	const int32_t bodyFirstVertex = 4 * kWheelVertices;
	const int32_t cockpitFirstVertex = bodyFirstVertex + kBodyTriangles * 3;
	scr_scene_convex_part(r, g_carVertices, bodyFirstVertex, kBodyTriangles);
	scr_scene_convex_part(r, g_carVertices, cockpitFirstVertex, (numCarVertices - cockpitFirstVertex) / 3);
}

void scr_draw_car(scr_scene* r)
{
	if (numCarVertices < 3)
	{
		return;
	}
	for (int32_t wheel = 0; wheel < 4; ++wheel)
	{
		scr_scene_convex_part(r, g_carVertices, wheel * kWheelVertices, kWheelTriangles);
	}
	DrawCarBody(r);
}

/* ---- The transforms ---------------------------------------------------------------------------------------------- */

static scr_m4 Multiply(const scr_m4 a, const scr_m4 b)
{
	return scr_m4_multiply(&a, &b);
}

static scr_m4 BuildViewMatrix(const scr_view* view, const scr_mode mode)
{
	if (mode == TRACK_MENU || mode == TRACK_PREVIEW)
	{
		/* viewpoint* and target* are render-space world units; look_at uses +Y up while world coordinates store
		   higher altitudes as more-negative Y. */
		const scr_v3 vUpVec = scr_v3_make(0.0, 1.0, 0.0);
		const scr_v3 vEyePt = scr_v3_make(view->viewpoint_x, -view->viewpoint_y, view->viewpoint_z);
		const scr_v3 vLookatPt = scr_v3_make(view->target_x, -view->target_y, view->target_z);
		return scr_m4_look_at(&vEyePt, &vLookatPt, &vUpVec);
	}

	/* Translate, then rotate. */
	const scr_m4 matTrans = scr_m4_translation(-view->viewpoint_x, view->viewpoint_y, -view->viewpoint_z);
	scr_m4 matRot = scr_m4_identity();
	matRot = Multiply(matRot, scr_m4_rotation_y(-view->viewpoint_y_angle));
	matRot = Multiply(matRot, scr_m4_rotation_x(-view->viewpoint_x_angle));
	matRot = Multiply(matRot, scr_m4_rotation_z(-view->viewpoint_z_angle));
	return Multiply(matTrans, matRot);
}

static scr_m4 BuildOpponentCarTransform(const scr_view* view)
{
	scr_m4 matRot = scr_m4_identity();
	matRot = Multiply(matRot, scr_m4_rotation_z(view->opponent_z_angle));
	matRot = Multiply(matRot, scr_m4_rotation_x(view->opponent_x_angle));
	matRot = Multiply(matRot, scr_m4_rotation_y(view->opponent_y_angle));
	const scr_m4 matTrans = scr_m4_translation(view->opponent_x, -view->opponent_y + VCAR_HEIGHT / 4, view->opponent_z);
	return Multiply(matRot, matTrans);
}

/* The render angles - road-aligned when grounded - so the car sits flush with the track in the outside view. Yaw
   still comes from the physics. */
static void BuildPlayerCarTransforms(const scr_view* view, scr_m4* matWorldCar, scr_m4 matWorldCarWheels[4])
{
	const double xa = scr_angle_to_radians(view->render_x_angle);
	const double ya = scr_angle_to_radians(view->player_yaw_angle);
	const double za = scr_angle_to_radians(view->render_z_angle);
	scr_m4 matRot = scr_m4_identity();
	matRot = Multiply(matRot, scr_m4_rotation_z(za));
	matRot = Multiply(matRot, scr_m4_rotation_x(xa));
	matRot = Multiply(matRot, scr_m4_rotation_y(ya));
	const scr_m4 matTrans = scr_m4_translation(view->player_x, view->render_car_y, view->player_z);
	*matWorldCar = Multiply(matRot, matTrans);
	for (int32_t wheel = 0; wheel < 4; ++wheel)
	{
		matWorldCarWheels[wheel] = Multiply(scr_m4_translation(0.0, view->render_wheel_y[wheel], 0.0), *matWorldCar);
	}
}

static void DrawPlayerCar(scr_scene* r, const scr_view* view)
{
	if (numCarVertices < 3)
	{
		return;
	}

	scr_m4 matWorldCar;
	scr_m4 matWorldCarWheels[4];
	BuildPlayerCarTransforms(view, &matWorldCar, matWorldCarWheels);

	(void)scr_scene_begin_group(r, SCR_PLACE_NEAREST);
	for (int32_t wheel = 0; wheel < 4; ++wheel)
	{
		scr_scene_set_world(r, &matWorldCarWheels[wheel]);
		scr_scene_convex_part(r, g_carVertices, wheel * kWheelVertices, kWheelTriangles);
	}
	scr_scene_set_world(r, &matWorldCar);
	DrawCarBody(r);
	scr_scene_end_group(r);
}

/* ---- The HUD ----------------------------------------------------------------------------------------------------- */

typedef struct hud
{
	scr_scene* r;
	int32_t screenW;
	int32_t screenH;
	int32_t scale;
	int32_t textWidth;
	int32_t textHeight;
	int32_t hudPadding;
	int32_t hudRowHeight;
	uint32_t textColor;
} hud;

static int32_t TextLength(const char* text)
{
	return (int32_t)strlen(text);
}

static void DrawText(const hud* h, const int32_t x, const int32_t y, const char* text, const uint32_t color)
{
	scr_scene_text(h->r, x, y, dd_string_cstr(text), color, h->scale);
}

static void DrawTextRightAligned(const hud* h, const int32_t right, const int32_t y, const char* text,
                                 const uint32_t color)
{
	DrawText(h, right - TextLength(text) * h->textWidth, y, text, color);
}

static void DrawTextCentered(const hud* h, const int32_t y, const char* text, const uint32_t color)
{
	const int32_t width = TextLength(text) * h->textWidth;
	DrawText(h, (h->screenW - width) / 2, y, text, color);
}

static void DrawTitle(const hud* h, const char* text, const uint32_t color)
{
	const int32_t fit = (h->screenW - 2 * h->hudPadding) / (8 * TextLength(text));
	const int32_t scale = fit < 1 ? 1 : (fit < 2 * h->scale ? fit : 2 * h->scale);
	scr_scene_text_centered(h->r, 10 * h->scale, dd_string_cstr(text), color, scale);
}

/* What the keys do on a screen with no HUD, on the HUD's band: the first of the hints that fits the width. */
static void DrawHint(const hud* h, const char* const* hints, const int count)
{
	for (int i = 0; i < count; ++i)
	{
		if (TextLength(hints[i]) * h->textWidth > h->screenW - h->hudPadding * 2)
		{
			continue;
		}
		const int32_t top = h->screenH - h->hudPadding * 2 - h->textHeight;
		scr_scene_blend_rect(h->r, 0, top, h->screenW - 1, h->screenH - 1, scr_xrgb(0, 0, 0), 128);
		DrawTextCentered(h, top + h->hudPadding, hints[i], h->textColor);
		return;
	}
}

static void DrawRaceHud(const hud* h, const double fTime, const scr_game* game, const scr_view* view,
                        const scr_mode GameMode)
{
	char lapText[16] = "  ";
	const char* title = "";
	uint32_t titleColor = h->textColor;
	char lapBoost[HUD_LINE_CAP];
	char opponentDistance[HUD_LINE_CAP];
	char speed[HUD_LINE_CAP];
	char damage[HUD_LINE_CAP];

	/* The opponent's name for four seconds of race at the start: 100 steps at 25 a second. */
	if (view->race_steps < 100 && game->opponents_id != NO_OPPONENT)
	{
		title = scr_opponent_name(game->opponents_id);
	}
	if (game->lap_number[PLAYER] > 0)
	{
		snprintf(lapText, sizeof lapText, "%d", (int)game->lap_number[PLAYER]);
	}

	const bool compactHud = h->screenW < 480 * h->scale;
	if (compactHud)
	{
		snprintf(lapBoost, sizeof lapBoost, "Lap %s  Boost %d", lapText, (int)game->boost_reserve);
		snprintf(opponentDistance, sizeof opponentDistance, "Opp. distance %d", (int)scr_opponents_distance(game));
		snprintf(speed, sizeof speed, "Speed %d", (int)scr_display_speed(game));
		snprintf(damage, sizeof damage, "Damage %d", (int)game->new_damage);
	}
	else
	{
		snprintf(lapBoost, sizeof lapBoost, "Lap: %s   Boost: %d", lapText, (int)game->boost_reserve);
		snprintf(opponentDistance, sizeof opponentDistance, "Opponent Distance: %d", (int)scr_opponents_distance(game));
		snprintf(speed, sizeof speed, "Speed: %d", (int)scr_display_speed(game));
		snprintf(damage, sizeof damage, "Damage: %d", (int)game->new_damage);
	}

	const int32_t hudRows = compactHud ? 4 : 2;
	const int32_t hudHeight = h->hudPadding * 2 + hudRows * h->hudRowHeight - (h->hudRowHeight - h->textHeight);
	const int32_t hudTop = h->screenH - hudHeight;
	scr_scene_blend_rect(h->r, 0, hudTop, h->screenW - 1, h->screenH - 1, scr_xrgb(0, 0, 0), 128);

	const int32_t row0 = hudTop + h->hudPadding;
	if (compactHud)
	{
		DrawText(h, h->hudPadding, row0, lapBoost, h->textColor);
		DrawText(h, h->hudPadding, row0 + h->hudRowHeight, opponentDistance, h->textColor);
		DrawText(h, h->hudPadding, row0 + h->hudRowHeight * 2, speed, h->textColor);
		DrawText(h, h->hudPadding, row0 + h->hudRowHeight * 3, damage, h->textColor);
	}
	else
	{
		DrawText(h, h->hudPadding, row0, lapBoost, h->textColor);
		DrawTextRightAligned(h, h->screenW - h->hudPadding, row0, speed, h->textColor);
		DrawText(h, h->hudPadding, row0 + h->hudRowHeight, opponentDistance, h->textColor);
		DrawTextRightAligned(h, h->screenW - h->hudPadding, row0 + h->hudRowHeight, damage, h->textColor);
	}

	if (game->race_finished)
	{
		const double finishTime = view->game_end_time > 0.0 ? view->game_end_time : fTime;
		const double elapsed = fTime - finishTime;
		const double diffTime = elapsed < 0.0 ? 0.0 : elapsed;

		if (GameMode == GAME_OVER)
		{
			title = game->race_won ? "RACE WON" : "RACE LOST";
			DrawTextCentered(h, 30 * h->scale,
			                 h->screenW >= 336 * h->scale ? "Game over - Z: restart   Esc: track menu"
			                                              : "Z: restart   Esc: menu",
			                 h->textColor);
		}
		else
		{
			const int32_t intTime = (int32_t)diffTime;
			titleColor = diffTime - (double)intTime < 0.5 ? scr_xrgb(255, 255, 255) : scr_xrgb(0, 0, 0);
			title = game->race_won ? "RACE WON" : "RACE LOST";
		}
	}
	if (title[0] != 0)
	{
		DrawTitle(h, title, titleColor);
	}
}

static void RenderText(const double fTime, const scr_track* track, const scr_game* game, const scr_view* view,
                       const scr_mode GameMode)
{
	hud h;
	h.r = g_renderer;
	h.screenW = scr_scene_width(g_renderer);
	h.screenH = scr_scene_height(g_renderer);
	const int32_t rounded = (int32_t)lround((double)h.screenH / TEXT_SCALE_HEIGHT);
	const int32_t fit = h.screenW / (8 * (2 + TextLength("1-8: track   S: preview")));
	const int32_t scale = rounded < fit ? rounded : fit;
	h.scale = scale < 1 ? 1 : scale;
	h.textWidth = 8 * h.scale;
	h.textHeight = 8 * h.scale;
	h.hudPadding = 8 * h.scale;
	h.hudRowHeight = 14 * h.scale;
	h.textColor = scr_xrgb(255, 255, 0);

	if (g_showStats)
	{
		char fps[HUD_LINE_CAP];
		snprintf(fps, sizeof fps, "FPS: %.1f", g_fps);
		DrawText(&h, h.hudPadding, 4 * h.scale, "Version 1.1", h.textColor);
		DrawTextRightAligned(&h, h.screenW - h.hudPadding, 4 * h.scale, fps, h.textColor);
	}

	switch (GameMode)
	{
	case TRACK_MENU:
	{
		static const char* const hints[] = {"1-8 or Left/Right: track   Up/Down: scenery   S: preview",
		                                    "1-8: track   S: preview"};
		DrawTitle(&h, track->track_id != NO_TRACK ? scr_track_name(track->track_id) : "Select a Track", h.textColor);
		DrawHint(&h, hints, 2);
		break;
	}
	case TRACK_PREVIEW:
	{
		static const char* const hints[] = {"S: start the race   Esc: track menu", "S: start   Esc: menu"};
		DrawTitle(&h, scr_track_name(track->track_id), h.textColor);
		if (!view->paused)
		{
			DrawHint(&h, hints, 2);
		}
		break;
	}
	case GAME_IN_PROGRESS:
	case GAME_OVER: DrawRaceHud(&h, fTime, game, view, GameMode); break;
	}

	/* A paused race or preview says so: otherwise it looks as if the game has hung. */
	if (view->paused && (GameMode == TRACK_PREVIEW || GameMode == GAME_IN_PROGRESS))
	{
		const int32_t top = h.screenH / 2 - h.textHeight * 3;
		scr_scene_blend_rect(g_renderer, 0, top, h.screenW - 1, top + h.hudPadding * 2 + h.textHeight * 4 - 1,
		                     scr_xrgb(0, 0, 0), 128);
		scr_scene_text_centered(g_renderer, top + h.hudPadding, dd_string_cstr("PAUSED"), h.textColor, 2 * h.scale);
		DrawTextCentered(&h, top + h.hudPadding + h.textHeight * 3, "O: resume", h.textColor);
	}
}

/* ---- The frame --------------------------------------------------------------------------------------------------- */

/* Fill the entire canvas - never letterbox - and adjust the projection to reveal more world than the original 4:3
   view, never less: wider than 4:3 keeps the reference vertical field of view, taller keeps the horizontal. */
static void HandleFrameSize(const int32_t cx, const int32_t cy)
{
	const int32_t renderW = cx < MIN_RENDER_SIZE ? MIN_RENDER_SIZE : cx;
	const int32_t renderH = cy < MIN_RENDER_SIZE ? MIN_RENDER_SIZE : cy;
	const double refAspect = (double)WINDOW_WIDTH / (double)WINDOW_HEIGHT;
	const double refFovY = SCR_PI / 4.0;

	double aspect = (double)renderW / (double)renderH;
	aspect = aspect < 0.5 ? 0.5 : (aspect > 3.0 ? 3.0 : aspect);
	double fovY;
	if (aspect >= refAspect)
	{
		fovY = refFovY;
	}
	else
	{
		fovY = 2.0 * atan(tan(refFovY * 0.5) * refAspect / aspect);
	}

	scr_scene_resize(g_renderer, renderW, renderH);
	const scr_m4 matProj = scr_m4_perspective(fovY, aspect, 0.5, FURTHEST_Z);
	scr_scene_set_projection(g_renderer, &matProj);
}

/* The opponent's shadow as the original stored it each step: two triangles over the road. Road heights are twice
   the render units, and the shadow sits 7 above the road so that the road clips less of it. */
static void StoreOpponentShadow(void)
{
	scr_shadow_clear();
	scr_coord3 quad[4];
	if (!scr_opponent_shadow(quad))
	{
		return;
	}
	scr_v3 v[4];
	for (int32_t i = 0; i < 4; ++i)
	{
		v[i] = scr_v3_make(quad[i].x, 7.0 + quad[i].y / 2.0, quad[i].z);
	}
	const scr_v3* rear_left = &v[0];
	const scr_v3* rear_right = &v[1];
	const scr_v3* front_left = &v[2];
	const scr_v3* front_right = &v[3];
	scr_shadow_store(rear_left, front_left, rear_right, 0);
	scr_shadow_store(front_left, front_right, rear_right, 0);
}

static void OnFrameRender(const scr_track* t, const scr_mode GameMode, const double fTime)
{
	const scr_view view = scr_view_state();
	const scr_game* game = scr_game_state();

	if (g_syncedTrackRevision != view.track_revision)
	{
		scr_track_vertices_create(t);
		g_syncedTrackRevision = view.track_revision;
	}

	scr_scene_begin_frame(g_renderer);
	const scr_m4 matView = BuildViewMatrix(&view, GameMode);
	scr_scene_set_view(g_renderer, &matView);

	scr_draw_backdrop(g_renderer, view.viewpoint_y, view.viewpoint_x_angle, view.viewpoint_y_angle,
	                  view.viewpoint_z_angle);

	const scr_m4 matWorldTrack = scr_m4_identity();
	scr_scene_set_world(g_renderer, &matWorldTrack);
	scr_draw_track(t, GameMode, g_renderer, game->player_current_piece, game->player_current_segment, g_roadTexture);

	switch (GameMode)
	{
	case TRACK_MENU: break;
	case TRACK_PREVIEW:
	case GAME_IN_PROGRESS:
	case GAME_OVER:
	{
		/* The opponent's car, over its shadow on the road. */
		StoreOpponentShadow();
		(void)scr_scene_begin_group(g_renderer, SCR_PLACE_NEAREST);
		scr_scene_set_world(g_renderer, &matWorldTrack);
		scr_draw_opponent_shadow(g_renderer);
		const scr_m4 matOpponent = BuildOpponentCarTransform(&view);
		scr_scene_set_world(g_renderer, &matOpponent);
		scr_draw_car(g_renderer);
		scr_scene_end_group(g_renderer);

		if (GameMode != TRACK_PREVIEW && view.outside_view)
		{
			DrawPlayerCar(g_renderer, &view);
		}
		break;
	}
	}

	RenderText(fTime, t, game, &view, GameMode);
}

void scr_view_paint(draw_recorder* rec, const ld_rect pixels)
{
	if (g_renderer == NULL)
	{
		draw_list_fill_rect(rec, pixels, draw_color_rgba8(0, 0, 0, 255));
		return;
	}
	const int32_t width = pixels.right - pixels.left;
	const int32_t height = pixels.bottom - pixels.top;
	if (width != scr_scene_width(g_renderer) || height != scr_scene_height(g_renderer))
	{
		HandleFrameSize(width, height);
	}

	const double fTime = NowSeconds();
	OnFrameRender(scr_track_state(), scr_view_state().mode, fTime);
	scr_scene_draw(g_renderer, rec, pixels.left, pixels.top);

	/* The frame rate Show Stats shows. */
	g_fpsFrameCount++;
	if (fTime - g_fpsTime >= 1.0)
	{
		g_fps = (double)g_fpsFrameCount / (fTime - g_fpsTime);
		g_fpsFrameCount = 0;
		g_fpsTime = fTime;
	}
}

/* ---- The road textures ------------------------------------------------------------------------------------------- */

static uint32_t ReadU32(const uint8_t* p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* The road takes only a texture's first row: read straight from the 24-bit uncompressed BMP, bottom-up or top-down,
   as the embedded files are. */
static bool LoadRoadTexture(scr_road_texture* texture, const char* name)
{
	static uint32_t row[SCR_ROAD_TEXTURE_BANDS];
	const dd_view_u8 data = sys_resource_bytes(dd_string_cstr(name));
	if (data.len < 54 || data.p[0] != 'B' || data.p[1] != 'M')
	{
		return false;
	}
	const uint32_t offset = ReadU32(data.p + 10);
	const int32_t width = (int32_t)ReadU32(data.p + 18);
	const int32_t height = (int32_t)ReadU32(data.p + 22);
	const uint32_t bits = (uint32_t)data.p[28] | ((uint32_t)data.p[29] << 8);
	const uint32_t compression = ReadU32(data.p + 30);
	if (bits != 24 || compression != 0 || width <= 0 || width > SCR_ROAD_TEXTURE_BANDS || height == 0)
	{
		return false;
	}
	const size_t stride = ((size_t)width * 3 + 3) & ~(size_t)3;
	const size_t top = height > 0 ? (size_t)(height - 1) * stride : 0;
	if (offset > data.len || data.len - offset < top + (size_t)width * 3)
	{
		return false;
	}
	const uint8_t* px = data.p + offset + top;
	for (int32_t x = 0; x < width; ++x)
	{
		const uint8_t* bgr = px + (size_t)x * 3;
		row[x] = scr_argb(0xFF, bgr[2], bgr[1], bgr[0]);
	}
	scr_road_texture_from_row(texture, row, width);
	return true;
}

static void CreateResources(void)
{
	static const char* const roadTexNames[SCR_ROAD_TEXTURES] = {"RoadYellowDark.bmp", "RoadYellowLight.bmp",
	                                                            "RoadRedDark.bmp",    "RoadRedLight.bmp",
	                                                            "RoadBlack.bmp",      "RoadWhite.bmp"};
	scr_track_vertices_create(scr_track_state());
	g_syncedTrackRevision = scr_view_state().track_revision;
	scr_shadow_clear();
	numCarVertices = 0;
	CreateCarInVB(g_carVertices);

	for (int i = 0; i < SCR_ROAD_TEXTURES; ++i)
	{
		memset(&g_roadTexture[i], 0, sizeof g_roadTexture[i]);
		if (!LoadRoadTexture(&g_roadTexture[i], roadTexNames[i]))
		{
			char message[96];
			snprintf(message, sizeof message, "Failed to load road texture: %s", roadTexNames[i]);
			LogWarning(message);
		}
	}
}

bool scr_view_init(const dd_allocator* alloc)
{
	g_renderer = scr_scene_create(alloc);
	if (g_renderer == NULL)
	{
		return false;
	}
	g_showStats = false;
	g_fpsTime = 0.0;
	g_fpsFrameCount = 0;
	g_fps = 0.0;
	HandleFrameSize(WINDOW_WIDTH, WINDOW_HEIGHT);
	CreateResources();
	(void)scr_view_refresh_commands();
	return true;
}

void scr_view_shutdown(void)
{
	scr_track_vertices_free();
	scr_shadow_clear();
	numCarVertices = 0;
	memset(g_roadTexture, 0, sizeof g_roadTexture);
	scr_scene_destroy(g_renderer);
	g_renderer = NULL;
}

/* ---- The commands and menus -------------------------------------------------------------------------------------- */

/* Start Race's S and Outside Camera's Space are the game's keys, which scr_key_down reads - S toggles the camera in a
   race - so the canvas, which takes every key, never runs them from the table: they are listed to be shown. */
static const ui_command kCommands[SCR_COMMAND_COUNT] = {
	{.id = SCR_CMD_START_RACE,
     .text = DD_STR("&Start Race"),
     .name = DD_STR("game_start_race"),
     .keys = {'S'},
     .tier = UI_AGENT_TIER_WRITE},
	{.id = SCR_CMD_RESTART_RACE,
     .text = DD_STR("&Restart Race"),
     .name = DD_STR("game_restart_race"),
     .keys = {'Z'},
     .tier = UI_AGENT_TIER_WRITE},
	{.id = SCR_CMD_BACK_TO_MENU,
     .text = DD_STR("Back to Track &Menu"),
     .name = DD_STR("game_back_to_menu"),
     .keys = {UI_KEY_ESCAPE},
     .tier = UI_AGENT_TIER_WRITE},
	{.id = SCR_CMD_PAUSE,
     .text = DD_STR("&Pause"),
     .name = DD_STR("game_pause"),
     .keys = {'P'},
     .tier = UI_AGENT_TIER_WRITE},
	{.id = SCR_CMD_RESUME,
     .text = DD_STR("R&esume"),
     .name = DD_STR("game_resume"),
     .keys = {'O'},
     .tier = UI_AGENT_TIER_WRITE},
	{.id = SCR_CMD_REVERSE_CAR,
     .text = DD_STR("Re&verse Car"),
     .name = DD_STR("game_reverse_car"),
     .keys = {'R'},
     .tier = UI_AGENT_TIER_WRITE},
	/* The session runs what the menus run, but Exit would end it: that is left to whoever watches a visible one. */
	{.id = SCR_CMD_EXIT,
     .text = DD_STR("E&xit"),
     .name = DD_STR("game_exit"),
     .tier = UI_AGENT_TIER_REFUSED,
     .role = UI_COMMAND_ROLE_QUIT},
	{.id = SCR_CMD_TRACK_FIRST + 0,
     .text = DD_STR("Little Ramp"),
     .name = DD_STR("track_little_ramp"),
     .flags = UI_COMMAND_CHECKABLE,
     .tier = UI_AGENT_TIER_WRITE},
	{.id = SCR_CMD_TRACK_FIRST + 1,
     .text = DD_STR("Stepping Stones"),
     .name = DD_STR("track_stepping_stones"),
     .flags = UI_COMMAND_CHECKABLE,
     .tier = UI_AGENT_TIER_WRITE},
	{.id = SCR_CMD_TRACK_FIRST + 2,
     .text = DD_STR("Hump Back"),
     .name = DD_STR("track_hump_back"),
     .flags = UI_COMMAND_CHECKABLE,
     .tier = UI_AGENT_TIER_WRITE},
	{.id = SCR_CMD_TRACK_FIRST + 3,
     .text = DD_STR("Big Ramp"),
     .name = DD_STR("track_big_ramp"),
     .flags = UI_COMMAND_CHECKABLE,
     .tier = UI_AGENT_TIER_WRITE},
	{.id = SCR_CMD_TRACK_FIRST + 4,
     .text = DD_STR("Ski Jump"),
     .name = DD_STR("track_ski_jump"),
     .flags = UI_COMMAND_CHECKABLE,
     .tier = UI_AGENT_TIER_WRITE},
	{.id = SCR_CMD_TRACK_FIRST + 5,
     .text = DD_STR("Draw Bridge"),
     .name = DD_STR("track_draw_bridge"),
     .flags = UI_COMMAND_CHECKABLE,
     .tier = UI_AGENT_TIER_WRITE},
	{.id = SCR_CMD_TRACK_FIRST + 6,
     .text = DD_STR("High Jump"),
     .name = DD_STR("track_high_jump"),
     .flags = UI_COMMAND_CHECKABLE,
     .tier = UI_AGENT_TIER_WRITE},
	{.id = SCR_CMD_TRACK_FIRST + 7,
     .text = DD_STR("Roller Coaster"),
     .name = DD_STR("track_roller_coaster"),
     .flags = UI_COMMAND_CHECKABLE,
     .tier = UI_AGENT_TIER_WRITE},
	{.id = SCR_CMD_OUTSIDE_VIEW,
     .text = DD_STR("&Outside Camera"),
     .name = DD_STR("view_outside_camera"),
     .keys = {UI_KEY_SPACE},
     .flags = UI_COMMAND_CHECKABLE,
     .tier = UI_AGENT_TIER_WRITE},
	{.id = SCR_CMD_SHOW_STATS,
     .text = DD_STR("Show S&tats"),
     .name = DD_STR("view_show_stats"),
     .keys = {UI_KEY_F1 + 4},
     .flags = UI_COMMAND_CHECKABLE,
     .tier = UI_AGENT_TIER_WRITE},
	{.id = SCR_CMD_SCENERY_FIRST + 0,
     .text = DD_STR("Scenery &1"),
     .name = DD_STR("view_scenery_1"),
     .flags = UI_COMMAND_RADIO,
     .tier = UI_AGENT_TIER_WRITE},
	{.id = SCR_CMD_SCENERY_FIRST + 1,
     .text = DD_STR("Scenery &2"),
     .name = DD_STR("view_scenery_2"),
     .flags = UI_COMMAND_RADIO,
     .tier = UI_AGENT_TIER_WRITE},
	{.id = SCR_CMD_SCENERY_FIRST + 2,
     .text = DD_STR("Scenery &3"),
     .name = DD_STR("view_scenery_3"),
     .flags = UI_COMMAND_RADIO,
     .tier = UI_AGENT_TIER_WRITE},
	{.id = SCR_CMD_SCENERY_FIRST + 3,
     .text = DD_STR("Scenery &4"),
     .name = DD_STR("view_scenery_4"),
     .flags = UI_COMMAND_RADIO,
     .tier = UI_AGENT_TIER_WRITE},
	{.id = SCR_CMD_SCENERY_FIRST + 4,
     .text = DD_STR("Scenery &5"),
     .name = DD_STR("view_scenery_5"),
     .flags = UI_COMMAND_RADIO,
     .tier = UI_AGENT_TIER_WRITE},
	{.id = SCR_CMD_SPEED_INCREASE,
     .text = DD_STR("&Increase Speed"),
     .name = DD_STR("speed_increase_speed"),
     .keys = {UI_KEY_F1 + 8},
     .tier = UI_AGENT_TIER_WRITE},
	{.id = SCR_CMD_SPEED_DECREASE,
     .text = DD_STR("&Decrease Speed"),
     .name = DD_STR("speed_decrease_speed"),
     .keys = {UI_KEY_F1 + 9},
     .tier = UI_AGENT_TIER_WRITE},
	{.id = SCR_CMD_PAUSE_PLAYER,
     .text = DD_STR("Pause &Player"),
     .name = DD_STR("debug_pause_player"),
     .keys = {UI_KEY_F1 + 5},
     .flags = UI_COMMAND_CHECKABLE,
     .tier = UI_AGENT_TIER_WRITE},
	{.id = SCR_CMD_PAUSE_OPPONENT,
     .text = DD_STR("Pause &Opponent"),
     .name = DD_STR("debug_pause_opponent"),
     .keys = {UI_KEY_F1 + 6},
     .flags = UI_COMMAND_CHECKABLE,
     .tier = UI_AGENT_TIER_WRITE},
};

static uint8_t g_commandStates[SCR_COMMAND_COUNT];

static const ui_menu_entry kGameEntries[] = {
	{.kind = UI_MENU_COMMAND, .command = SCR_CMD_START_RACE},
	{.kind = UI_MENU_COMMAND, .command = SCR_CMD_RESTART_RACE},
	{.kind = UI_MENU_COMMAND, .command = SCR_CMD_BACK_TO_MENU},
	{.kind = UI_MENU_SEPARATOR},
	{.kind = UI_MENU_COMMAND, .command = SCR_CMD_PAUSE},
	{.kind = UI_MENU_COMMAND, .command = SCR_CMD_RESUME},
	{.kind = UI_MENU_SEPARATOR},
	{.kind = UI_MENU_COMMAND, .command = SCR_CMD_REVERSE_CAR},
	{.kind = UI_MENU_SEPARATOR},
	{.kind = UI_MENU_COMMAND, .command = SCR_CMD_EXIT},
};

static const ui_menu_entry kTrackEntries[] = {
	{.kind = UI_MENU_COMMAND, .command = SCR_CMD_TRACK_FIRST + 0},
	{.kind = UI_MENU_COMMAND, .command = SCR_CMD_TRACK_FIRST + 1},
	{.kind = UI_MENU_COMMAND, .command = SCR_CMD_TRACK_FIRST + 2},
	{.kind = UI_MENU_COMMAND, .command = SCR_CMD_TRACK_FIRST + 3},
	{.kind = UI_MENU_COMMAND, .command = SCR_CMD_TRACK_FIRST + 4},
	{.kind = UI_MENU_COMMAND, .command = SCR_CMD_TRACK_FIRST + 5},
	{.kind = UI_MENU_COMMAND, .command = SCR_CMD_TRACK_FIRST + 6},
	{.kind = UI_MENU_COMMAND, .command = SCR_CMD_TRACK_FIRST + 7},
};

static const ui_menu_entry kViewEntries[] = {
	{.kind = UI_MENU_COMMAND, .command = SCR_CMD_OUTSIDE_VIEW},
	{.kind = UI_MENU_COMMAND, .command = SCR_CMD_SHOW_STATS},
	{.kind = UI_MENU_SEPARATOR},
	{.kind = UI_MENU_COMMAND, .command = SCR_CMD_SCENERY_FIRST + 0},
	{.kind = UI_MENU_COMMAND, .command = SCR_CMD_SCENERY_FIRST + 1},
	{.kind = UI_MENU_COMMAND, .command = SCR_CMD_SCENERY_FIRST + 2},
	{.kind = UI_MENU_COMMAND, .command = SCR_CMD_SCENERY_FIRST + 3},
	{.kind = UI_MENU_COMMAND, .command = SCR_CMD_SCENERY_FIRST + 4},
};

static const ui_menu_entry kSpeedEntries[] = {
	{.kind = UI_MENU_COMMAND, .command = SCR_CMD_SPEED_INCREASE},
	{.kind = UI_MENU_COMMAND, .command = SCR_CMD_SPEED_DECREASE},
};

static const ui_menu_entry kDebugEntries[] = {
	{.kind = UI_MENU_COMMAND, .command = SCR_CMD_PAUSE_PLAYER},
	{.kind = UI_MENU_COMMAND, .command = SCR_CMD_PAUSE_OPPONENT},
};

static const ui_menu_entry kBarEntries[] = {
	{.kind = UI_MENU_SUBMENU, .menu = SCR_MENU_GAME},  {.kind = UI_MENU_SUBMENU, .menu = SCR_MENU_TRACK},
	{.kind = UI_MENU_SUBMENU, .menu = SCR_MENU_VIEW},  {.kind = UI_MENU_SUBMENU, .menu = SCR_MENU_SPEED},
	{.kind = UI_MENU_SUBMENU, .menu = SCR_MENU_DEBUG},
};

static const ui_menu kMenus[] = {
	{.id = SCR_MENU_BAR,
     .text = DD_STR("Menu bar"),
     .entries = kBarEntries,
     .entry_count = sizeof kBarEntries / sizeof kBarEntries[0]},
	{.id = SCR_MENU_GAME,
     .text = DD_STR("&Game"),
     .entries = kGameEntries,
     .entry_count = sizeof kGameEntries / sizeof kGameEntries[0]},
	{.id = SCR_MENU_TRACK,
     .text = DD_STR("&Track"),
     .entries = kTrackEntries,
     .entry_count = sizeof kTrackEntries / sizeof kTrackEntries[0]},
	{.id = SCR_MENU_VIEW,
     .text = DD_STR("&View"),
     .entries = kViewEntries,
     .entry_count = sizeof kViewEntries / sizeof kViewEntries[0]},
	{.id = SCR_MENU_SPEED,
     .text = DD_STR("&Speed"),
     .entries = kSpeedEntries,
     .entry_count = sizeof kSpeedEntries / sizeof kSpeedEntries[0]},
	{.id = SCR_MENU_DEBUG,
     .text = DD_STR("&Debug"),
     .entries = kDebugEntries,
     .entry_count = sizeof kDebugEntries / sizeof kDebugEntries[0]},
};

static const ui_app_def kTables = {
	.name = DD_STR("Stunt Car Racer"),
	.command_count = SCR_COMMAND_COUNT,
	.commands = kCommands,
	.command_states = g_commandStates,
	.menus = kMenus,
	.menu_count = sizeof kMenus / sizeof kMenus[0],
	.menu_bar = SCR_MENU_BAR,
};

const ui_app_def* scr_view_tables(void)
{
	return &kTables;
}

static uint8_t CommandState(const bool enabled, const bool checked)
{
	return (uint8_t)((enabled ? 0u : (uint32_t)UI_COMMAND_DISABLED) | (checked ? (uint32_t)UI_COMMAND_CHECKED : 0u));
}

static void SetState(uint8_t* states, const uint32_t id, const bool enabled, const bool checked)
{
	states[id - 1] = CommandState(enabled, checked);
}

bool scr_view_refresh_commands(void)
{
	uint8_t states[SCR_COMMAND_COUNT];
	const scr_view state = scr_view_state();
	const scr_track* trackState = scr_track_state();
	const bool isMenu = state.mode == TRACK_MENU;
	const bool isPreview = state.mode == TRACK_PREVIEW;
	const bool isGame = state.mode == GAME_IN_PROGRESS;
	const bool isOver = state.mode == GAME_OVER;
	const bool hasTrack = trackState->track_id != NO_TRACK;

	SetState(states, SCR_CMD_START_RACE, (isMenu && hasTrack) || isPreview, false);
	/* A restart is a new race on the same track: lap count, boost and the finish banner go back to their starting
	   values along with the cars. */
	SetState(states, SCR_CMD_RESTART_RACE, isGame || isOver, false);
	SetState(states, SCR_CMD_BACK_TO_MENU, !isMenu, false);
	SetState(states, SCR_CMD_PAUSE, (isGame || isPreview) && !state.paused, false);
	SetState(states, SCR_CMD_RESUME, state.paused, false);
	SetState(states, SCR_CMD_REVERSE_CAR, isGame, false);
	SetState(states, SCR_CMD_EXIT, true, false);
	for (int32_t i = 0; i < NUM_TRACKS; ++i)
	{
		SetState(states, (uint32_t)(SCR_CMD_TRACK_FIRST + i), isMenu, trackState->track_id == i);
	}
	SetState(states, SCR_CMD_OUTSIDE_VIEW, isGame, state.outside_view);
	SetState(states, SCR_CMD_SHOW_STATS, true, g_showStats);
	for (int32_t i = 0; i < 5; ++i)
	{
		SetState(states, (uint32_t)(SCR_CMD_SCENERY_FIRST + i), true, scr_scenery() == i);
	}
	SetState(states, SCR_CMD_SPEED_INCREASE, state.frame_gap > 1, false);
	SetState(states, SCR_CMD_SPEED_DECREASE, true, false);
	SetState(states, SCR_CMD_PAUSE_PLAYER, true, state.player_paused);
	SetState(states, SCR_CMD_PAUSE_OPPONENT, true, state.opponent_paused);

	if (memcmp(states, g_commandStates, sizeof states) == 0)
	{
		return false;
	}
	memcpy(g_commandStates, states, sizeof states);
	return true;
}

bool scr_view_run_command(const uint32_t id)
{
	if (id >= SCR_CMD_TRACK_FIRST && id <= SCR_CMD_TRACK_LAST)
	{
		if (scr_view_state().mode == TRACK_MENU && !scr_game_select_track((int32_t)(id - SCR_CMD_TRACK_FIRST)))
		{
			LogWarning("Failed to convert track");
		}
		return true;
	}
	if (id >= SCR_CMD_SCENERY_FIRST && id <= SCR_CMD_SCENERY_LAST)
	{
		scr_set_scenery((int32_t)(id - SCR_CMD_SCENERY_FIRST));
		return true;
	}
	switch (id)
	{
	case SCR_CMD_START_RACE: scr_game_start_or_preview(); return true;
	case SCR_CMD_RESTART_RACE: scr_game_restart_race(); return true;
	case SCR_CMD_BACK_TO_MENU: scr_game_back_to_menu(); return true;
	case SCR_CMD_PAUSE: scr_game_set_paused(true); return true;
	case SCR_CMD_RESUME: scr_game_set_paused(false); return true;
	case SCR_CMD_REVERSE_CAR: scr_game_reverse_car(); return true;
	case SCR_CMD_OUTSIDE_VIEW: scr_game_toggle_outside_view(); return true;
	case SCR_CMD_SHOW_STATS: g_showStats = !g_showStats; return true;
	case SCR_CMD_SPEED_INCREASE: scr_game_increase_speed(); return true;
	case SCR_CMD_SPEED_DECREASE: scr_game_decrease_speed(); return true;
	case SCR_CMD_PAUSE_PLAYER: scr_game_toggle_pause_player(); return true;
	case SCR_CMD_PAUSE_OPPONENT: scr_game_toggle_pause_opponent(); return true;
	default: return false;
	}
}

uint32_t scr_view_command_for_key(const uint16_t key)
{
	for (int i = 0; i < SCR_COMMAND_COUNT; ++i)
	{
		if (key != 0 && kCommands[i].keys[0] == key)
		{
			return kCommands[i].id;
		}
	}
	return 0;
}
