/* The sky and ground about the horizon, and the scenery on it: hills, mountains, buildings and a lake, in 2D through
   the scene's screen-space fans and rectangles. */

#include "scr_game.h"
#include "scr_scene.h"

#include <math.h>

enum
{
	SKY_COLOUR = SCR_BASE_COLOUR + 7,
	GROUND_COLOUR = SCR_BASE_COLOUR + 13,
	MIN_SCENERY_TYPE = 0,
	MAX_SCENERY_TYPE = 4,
};

static int32_t current_scenery_type = MAX_SCENERY_TYPE;

// ─── ClipLine ───────────────────────────────────────────────────────────────

typedef struct ClipLineResult
{
	bool on_screen;
	int32_t x1, y1, x2, y2;
} ClipLineResult;

static ClipLineResult ClipLine(int32_t x1, int32_t y1, int32_t x2, int32_t y2, const int32_t screen_width,
                               const int32_t screen_height)
{
	const int32_t max_x = screen_width - 1;
	const int32_t max_y = screen_height - 1;

	do
	{
		// clip x1
		if (x1 < 0)
		{
			if (x2 < 0)
			{
				break;
			}
			y1 -= (int32_t)((double)(x1) * (y2 - (double)(y1)) / (x2 - (double)(x1)));
			x1 = 0;
		}
		else if (x1 > max_x)
		{
			if (x2 > max_x)
			{
				break;
			}
			y1 -= (int32_t)((x1 - (double)(max_x)) * (y2 - (double)(y1)) / (x2 - (double)(x1)));
			x1 = max_x;
		}

		// clip y1
		if (y1 < 0)
		{
			if (y2 < 0)
			{
				break;
			}
			x1 -= (int32_t)((double)(y1) * (x2 - (double)(x1)) / (y2 - (double)(y1)));
			y1 = 0;
			if (x1 < 0 || x1 > max_x)
			{
				break;
			}
		}
		else if (y1 > max_y)
		{
			if (y2 > max_y)
			{
				break;
			}
			x1 -= (int32_t)((y1 - (double)(max_y)) * (x2 - (double)(x1)) / (y2 - (double)(y1)));
			y1 = max_y;
			if (x1 < 0 || x1 > max_x)
			{
				break;
			}
		}

		// clip x2
		if (x2 < 0)
		{
			y2 -= (int32_t)((double)(x2) * (y1 - (double)(y2)) / (x1 - (double)(x2)));
			x2 = 0;
		}
		else if (x2 > max_x)
		{
			y2 -= (int32_t)((x2 - (double)(max_x)) * (y1 - (double)(y2)) / (x1 - (double)(x2)));
			x2 = max_x;
		}

		// clip y2
		if (y2 < 0)
		{
			x2 -= (int32_t)((double)(y2) * (x1 - (double)(x2)) / (y1 - (double)(y2)));
			y2 = 0;
			if (x2 < 0 || x2 > max_x)
			{
				break;
			}
		}
		else if (y2 > max_y)
		{
			x2 -= (int32_t)((y2 - (double)(max_y)) * (x1 - (double)(x2)) / (y1 - (double)(y2)));
			y2 = max_y;
			if (x2 < 0 || x2 > max_x)
			{
				break;
			}
		}

		return (ClipLineResult){true, x1, y1, x2, y2};
	} while (false);

	return (ClipLineResult){false, x1, y1, x2, y2};
}

// ─── Scenery accessors ──────────────────────────────────────────────────────

void scr_next_scenery(void)
{
	current_scenery_type++;
	if (current_scenery_type > MAX_SCENERY_TYPE)
	{
		current_scenery_type = MIN_SCENERY_TYPE;
	}
}

int32_t scr_scenery(void)
{
	return current_scenery_type;
}

void scr_set_scenery(const int32_t type)
{
	if (type >= MIN_SCENERY_TYPE && type <= MAX_SCENERY_TYPE)
	{
		current_scenery_type = type;
	}
}

// The focal length for the window's size: the smaller of two floats, computed and compared in float.
static double Focal(const int32_t screen_width, const int32_t screen_height)
{
	const float a = (float)screen_height * 512.f / 480.f;
	const float b = (float)screen_width * 512.f / 640.f;
	return (double)(b < a ? b : a);
}

static void ProjectHorizonEndpoints(double viewpoint_y, double viewpoint_x_angle, double viewpoint_z_angle,
                                    int32_t screen_width, int32_t screen_height, scr_coord2 screen_coords[2])
{
	const scr_coord3 plane[2] = {
		{-65536.0, 0.0, 65536.0},
		{65536.0, 0.0, 65536.0},
	};
	const bool inverted_pitch = viewpoint_x_angle >= 0.5 * SCR_PI && viewpoint_x_angle < 1.5 * SCR_PI;
	double y_adjust = inverted_pitch ? viewpoint_y : -viewpoint_y;
	y_adjust *= 0.5;

	const double sin_x = sin(viewpoint_x_angle);
	const double cos_x = cos(viewpoint_x_angle);
	const double sin_z = sin(viewpoint_z_angle);
	const double cos_z = cos(viewpoint_z_angle);
	const double focal = Focal(screen_width, screen_height);

	for (int32_t i = 0; i < 2; i++)
	{
		const double x = plane[i].x;
		const double y0 = plane[i].y + y_adjust;
		const double z = plane[i].z;
		const double rot_y_x = y0 * cos_x - z * sin_x;
		const double rot_z = y0 * sin_x + z * cos_x;
		const double rot_x = x * cos_z - rot_y_x * sin_z;
		const double rot_y = x * sin_z + rot_y_x * cos_z;

		double zd = rot_z / focal;
		if (fabs(zd) < 1.0)
		{
			zd = (zd < 0.0) ? -1.0 : 1.0;
		}

		screen_coords[i].x = (int32_t)(rot_x / zd) + screen_width / 2;
		screen_coords[i].y = (int32_t)(rot_y / zd) + screen_height / 2;
	}
}

static void FillHorizonBands(scr_scene* r, bool on_screen, bool upside_down, int32_t x1, int32_t y1, int32_t x2,
                             int32_t y2, int32_t max_x, int32_t max_y)
{
	enum
	{
		min_x = 0
	};
	int32_t colour_index = 0;

	if (!on_screen)
	{
		const bool off_top = y1 <= 0 && y2 <= 0;
		const bool off_bottom = y1 >= max_y && y2 >= max_y;
		const bool off_left = x1 <= min_x && x2 <= min_x;
		const bool off_right = x1 >= max_x && x2 >= max_x;

		if (off_top)
		{
			colour_index = upside_down ? SKY_COLOUR : GROUND_COLOUR;
		}
		else if (off_bottom)
		{
			colour_index = upside_down ? GROUND_COLOUR : SKY_COLOUR;
		}
		else if (off_left)
		{
			colour_index = y1 > y2 ? GROUND_COLOUR : SKY_COLOUR;
		}
		else if (off_right)
		{
			colour_index = y1 > y2 ? SKY_COLOUR : GROUND_COLOUR;
		}

		scr_scene_fill_rect(r, min_x, 0, max_x, max_y, scr_rgb(colour_index));
		return;
	}

	const int32_t xs = y2 < y1 ? x2 : x1;
	const int32_t ys = y2 < y1 ? y2 : y1;
	const int32_t xl = y2 < y1 ? x1 : x2;
	const int32_t yl = y2 < y1 ? y1 : y2;

	int32_t ytop = 0, ybottom = 0;
	bool draw = false;
	if (!upside_down)
	{
		colour_index = SKY_COLOUR;
		if (ys != yl)
		{
			ybottom = xl > min_x && xl < max_x ? yl : yl - 1;
			draw = true;
		}
		else if (ys > 0)
		{
			ybottom = (xs == min_x && xl == max_x) || (xs == max_x && xl == min_x) ? ys - 1 : ys;
			draw = true;
		}
	}
	else
	{
		colour_index = GROUND_COLOUR;
		if (ys != yl)
		{
			if (ys > 0)
			{
				ybottom = ys - 1;
				draw = true;
			}
		}
		else if ((xs == min_x && xl == max_x) || (xs == max_x && xl == min_x))
		{
			ybottom = ys;
			draw = true;
		}
	}

	if (draw)
	{
		scr_scene_fill_rect(r, min_x, ytop, max_x, ybottom, scr_rgb(colour_index));
	}
	colour_index = colour_index == SKY_COLOUR ? GROUND_COLOUR : SKY_COLOUR;
	if (!draw)
	{
		scr_scene_fill_rect(r, min_x, 0, max_x, max_y, scr_rgb(colour_index));
	}
	else if (ybottom < max_y)
	{
		scr_scene_fill_rect(r, min_x, ybottom + 1, max_x, max_y, scr_rgb(colour_index));
	}
}

static void AddPoint(scr_point* points, int32_t* sides, const int32_t px, const int32_t py)
{
	points[*sides].x = px;
	points[*sides].y = py;
	++*sides;
}

static void DrawSlopingGround(scr_scene* r, int32_t x1, int32_t y1, int32_t x2, int32_t y2, int32_t max_x)
{
	enum
	{
		min_x = 0
	};
	int32_t sides = 0;
	scr_point points[MAX_POLY_SIDES];

	const bool ground_left = y1 < y2;
	const int32_t edge_x = ground_left ? min_x : (max_x + 1);
	if (ground_left)
	{
		++y2;
	}
	else
	{
		++y1;
	}

	if (ground_left ? (x1 > edge_x) : (x1 < edge_x))
	{
		AddPoint(points, &sides, edge_x, y1);
	}
	AddPoint(points, &sides, x1, y1);
	AddPoint(points, &sides, x2, y2);
	if (ground_left ? (x2 > edge_x) : (x2 < edge_x))
	{
		AddPoint(points, &sides, edge_x, y2);
	}

	if (sides >= 3)
	{
		scr_scene_triangle_fan(r, points, sides, scr_rgb(GROUND_COLOUR));
	}
}

static void DrawHorizon(scr_scene* r, double viewpoint_y, double viewpoint_x_angle, double viewpoint_z_angle)
{
	const int32_t screen_width = scr_scene_width(r);
	const int32_t screen_height = scr_scene_height(r);
	scr_coord2 screen_coords[2];
	ProjectHorizonEndpoints(viewpoint_y, viewpoint_x_angle, viewpoint_z_angle, screen_width, screen_height,
	                        screen_coords);

	int32_t x1 = screen_coords[0].x;
	int32_t y1 = screen_coords[0].y;
	int32_t x2 = screen_coords[1].x;
	int32_t y2 = screen_coords[1].y;
	const bool upside_down = x1 > x2 || (x1 == x2 && y1 > y2);

	const ClipLineResult clip = ClipLine(x1, y1, x2, y2, screen_width, screen_height);
	x1 = clip.x1;
	y1 = clip.y1;
	x2 = clip.x2;
	y2 = clip.y2;
	const bool on_screen = clip.on_screen && !(x1 == x2 && y1 == y2);

	const int32_t max_x = screen_width - 1;
	const int32_t max_y = screen_height - 1;
	FillHorizonBands(r, on_screen, upside_down, x1, y1, x2, y2, max_x, max_y);
	if (on_screen && y1 != y2)
	{
		DrawSlopingGround(r, x1, y1, x2, y2, max_x);
	}
}

// ─── Scenery data ───────────────────────────────────────────────────────────

enum
{
	NUM_SCENERY_OBJECTS = 32,
	MAX_SCENERY_COORDS = 7,
	SCENERY_X_Y_SCALE_FACTOR = 64, // z of 0x00010000 / (4 * FOCUS)
	Z_FAR = 0x00010000,
};

typedef struct Scenery
{
	const scr_coord3* coords;
	int32_t numCoords;
	int32_t numPolygons;
	const int32_t* polygons;
} Scenery;

// clang-format off
// Scenery angular positions around the horizon (range 0-255)
static const int32_t scenery_positions[NUM_SCENERY_OBJECTS] = {
	0x05, 0x0f, 0x15, 0x1f, 0x25, 0x2f, 0x35, 0x3f,
	0x45, 0x4f, 0x55, 0x5f, 0x65, 0x6f, 0x75, 0x7f,
	0x85, 0x8f, 0x95, 0x9f, 0xa5, 0xaf, 0xb5, 0xbf,
	0xc5, 0xcf, 0xd5, 0xdf, 0xe5, 0xef, 0xf5, 0xff
};

// Scenery object IDs per scenery type (range 0-24)
static const int32_t standard_numbers[NUM_SCENERY_OBJECTS] = {
	0, 13, 10, 11, 12, 5, 2, 3, 0, 1, 4, 5, 2, 1, 0, 5,
	2, 3, 4, 5, 0, 9, 6, 7, 8, 5, 0, 3, 4, 1, 2, 5
};
static const int32_t taller_numbers[NUM_SCENERY_OBJECTS] = {
	14, 15, 15, 14, 15, 14, 14, 15, 14, 15, 14, 15, 15, 14, 15, 14,
	14, 15, 15, 14, 15, 15, 14, 14, 15, 14, 15, 15, 14, 14, 14, 15
};
static const int32_t snowcapped_numbers[NUM_SCENERY_OBJECTS] = {
	16, 17, 18, 19, 17, 16, 17, 18, 18, 16, 19, 17, 19, 18, 18, 16,
	19, 17, 17, 18, 16, 16, 19, 18, 17, 16, 19, 19, 17, 18, 16, 19
};
static const int32_t building_numbers[NUM_SCENERY_OBJECTS] = {
	20, 21, 22, 23, 23, 21, 20, 20, 21, 22, 22, 20, 20, 21, 23, 22,
	21, 20, 21, 21, 23, 22, 20, 21, 23, 23, 22, 20, 21, 20, 21, 23
};
static const int32_t mixed_numbers[NUM_SCENERY_OBJECTS] = {
	16, 0, 18, 1, 17, 2, 17, 3, 18, 4, 19, 5, 20, 24, 21, 24,
	23, 22, 12, 19, 6, 16, 7, 18, 8, 16, 9, 19, 10, 18, 11, 19
};

static const int32_t* const scenery_types[] = {
	standard_numbers, taller_numbers, snowcapped_numbers, building_numbers, mixed_numbers
};

// Scenery coordinates — all share z = Z_FAR
// Standard hills (14 variants, 4 coords each)
static const scr_coord3 standard1_c[] = {{0, 0, Z_FAR}, {0x180, 0, Z_FAR}, {0x4b, 0x1c, Z_FAR}, {0x104, 0x10, Z_FAR}};
static const scr_coord3 standard2_c[] = {{0, 0, Z_FAR}, {0x100, 0, Z_FAR}, {0x7d, 0x12, Z_FAR}, {0xc0, 0x1e, Z_FAR}};
static const scr_coord3 standard3_c[] = {{0, 0, Z_FAR}, {0x180, 0, Z_FAR}, {0x64, 0x14, Z_FAR}, {0x136, 0x25, Z_FAR}};
static const scr_coord3 standard4_c[] = {{0, 0, Z_FAR}, {0x100, 0, Z_FAR}, {0x46, 0x18, Z_FAR}, {0xd8, 0x24, Z_FAR}};
static const scr_coord3 standard5_c[] = {{0, 0, Z_FAR}, {0x180, 0, Z_FAR}, {0xc8, 0x27, Z_FAR}, {0xf0, 0x1f, Z_FAR}};
static const scr_coord3 standard6_c[] = {{0, 0, Z_FAR}, {0x100, 0, Z_FAR}, {0x32, 0x0c, Z_FAR}, {0xa8, 0x1a, Z_FAR}};
static const scr_coord3 standard7_c[] = {{0, 0, Z_FAR}, {0x172, 0, Z_FAR}, {0x70, 0x19, Z_FAR}, {0xe6, 0x14, Z_FAR}};
static const scr_coord3 standard8_c[] = {{0, 0, Z_FAR}, {0xfa, 0, Z_FAR}, {0x64, 0x0c, Z_FAR}, {0xbb, 0x12, Z_FAR}};
static const scr_coord3 standard9_c[] = {{0, 0, Z_FAR}, {0x180, 0, Z_FAR}, {0xc6, 0x1c, Z_FAR}, {0x13b, 0x18, Z_FAR}};
static const scr_coord3 standard10_c[] = {{0, 0, Z_FAR}, {0x100, 0, Z_FAR}, {0x23, 0x28, Z_FAR}, {0x6e, 0x37, Z_FAR}};
static const scr_coord3 standard11_c[] = {{0, 0, Z_FAR}, {0x159, 0, Z_FAR}, {0x5c, 0x2a, Z_FAR}, {0xf0, 0x1e, Z_FAR}};
static const scr_coord3 standard12_c[] = {{0, 0, Z_FAR}, {0xfa, 0, Z_FAR}, {0x2d, 0x0f, Z_FAR}, {0x80, 0x0b, Z_FAR}};
static const scr_coord3 standard13_c[] = {{0, 0, Z_FAR}, {0x17c, 0, Z_FAR}, {0x88, 0x2b, Z_FAR}, {0xd2, 0x23, Z_FAR}};
static const scr_coord3 standard14_c[] = {{0, 0, Z_FAR}, {0x100, 0, Z_FAR}, {0x4b, 0x29, Z_FAR}, {0x9b, 0x37, Z_FAR}};

// Taller peaks (2 variants, 4 coords each)
static const scr_coord3 taller1_c[] = {{0, 0, Z_FAR}, {0x17c, 0, Z_FAR}, {0x88, 0, Z_FAR}, {0x2b, 0xd2, Z_FAR}};
static const scr_coord3 taller2_c[] = {{0, 0, Z_FAR}, {0x100, 0, Z_FAR}, {0x4b, 0, Z_FAR}, {0x29, 0x9b, Z_FAR}};

// Snow-capped mountains (4 variants, 7 coords each)
static const scr_coord3 snowcapped1_c[] = {
	{0, 0, Z_FAR}, {0xfa, 0, Z_FAR}, {0x1a4, 0, Z_FAR}, {0x253, 0, Z_FAR},
	{0x181, 0x2e, Z_FAR}, {0x118, 0x34, Z_FAR}, {0x19f, 0x73, Z_FAR}
};
static const scr_coord3 snowcapped2_c[] = {
	{0, 0, Z_FAR}, {0x4b, 0, Z_FAR}, {0x127, 0, Z_FAR}, {0x1f4, 0, Z_FAR},
	{0xaf, 0x32, Z_FAR}, {0x87, 0x3c, Z_FAR}, {0xff, 0x48, Z_FAR}
};
static const scr_coord3 snowcapped3_c[] = {
	{0, 0, Z_FAR}, {0x87, 0, Z_FAR}, {0xc5, 0, Z_FAR}, {0xfa, 0, Z_FAR},
	{0x96, 0x46, Z_FAR}, {0x69, 0x50, Z_FAR}, {0xaa, 0x5f, Z_FAR}
};
static const scr_coord3 snowcapped4_c[] = {
	{0, 0, Z_FAR}, {0x87, 0, Z_FAR}, {0x113, 0, Z_FAR}, {0x1a9, 0, Z_FAR},
	{0x91, 0x2a, Z_FAR}, {0x3c, 0x32, Z_FAR}, {0x8c, 0x4d, Z_FAR}
};

// Buildings (4 variants, 6 coords each)
static const scr_coord3 building1_c[] = {
	{0, 0, Z_FAR}, {0x10, 0, Z_FAR}, {0x18, 0, Z_FAR},
	{0, 0x50, Z_FAR}, {0x10, 0x50, Z_FAR}, {0x18, 0x50, Z_FAR}
};
static const scr_coord3 building2_c[] = {
	{0, 0, Z_FAR}, {0x10, 0, Z_FAR}, {0x18, 0, Z_FAR},
	{0, 0x3c, Z_FAR}, {0x10, 0x3c, Z_FAR}, {0x18, 0x3c, Z_FAR}
};
static const scr_coord3 building3_c[] = {
	{0, 0, Z_FAR}, {0x28, 0, Z_FAR}, {0x3c, 0, Z_FAR},
	{0, 0x39, Z_FAR}, {0x28, 0x39, Z_FAR}, {0x3c, 0x39, Z_FAR}
};
static const scr_coord3 building4_c[] = {
	{0, 0, Z_FAR}, {0x69, 0, Z_FAR}, {0x7d, 0, Z_FAR},
	{0, 0x2a, Z_FAR}, {0x69, 0x2a, Z_FAR}, {0x7d, 0x2a, Z_FAR}
};

// Lake (1 variant, 4 coords)
static const scr_coord3 lake_c[] = {
	{0, 8, Z_FAR}, {0x32, 0, Z_FAR}, {0x28a, 0, Z_FAR}, {0x2bc, 8, Z_FAR}
};

// Polygon definitions: each is a sequence of {colour, numSides, vertexIndices...} repeated
static const int32_t standard_p[] = {5, 4, 1, 0, 2, 3};
static const int32_t taller_p[] = {4, 3, 2, 0, 3, 5, 3, 1, 2, 3};
static const int32_t snowcapped_p[] = {
	4, 4, 1, 0, 5, 4, 5, 3, 2, 1, 4, 5, 4, 3, 2, 4, 6, 15, 3, 4, 5, 6
};
static const int32_t building_p[] = {15, 4, 1, 0, 3, 4, 14, 4, 2, 1, 4, 5};
static const int32_t lake_p[] = {6, 4, 2, 1, 0, 3};
// clang-format on

static const Scenery scenery_objects[] = {
	{standard1_c, (int32_t)(sizeof standard1_c / sizeof standard1_c[0]), 1, standard_p},
	{standard2_c, (int32_t)(sizeof standard2_c / sizeof standard2_c[0]), 1, standard_p},
	{standard3_c, (int32_t)(sizeof standard3_c / sizeof standard3_c[0]), 1, standard_p},
	{standard4_c, (int32_t)(sizeof standard4_c / sizeof standard4_c[0]), 1, standard_p},
	{standard5_c, (int32_t)(sizeof standard5_c / sizeof standard5_c[0]), 1, standard_p},
	{standard6_c, (int32_t)(sizeof standard6_c / sizeof standard6_c[0]), 1, standard_p},
	{standard7_c, (int32_t)(sizeof standard7_c / sizeof standard7_c[0]), 1, standard_p},
	{standard8_c, (int32_t)(sizeof standard8_c / sizeof standard8_c[0]), 1, standard_p},
	{standard9_c, (int32_t)(sizeof standard9_c / sizeof standard9_c[0]), 1, standard_p},
	{standard10_c, (int32_t)(sizeof standard10_c / sizeof standard10_c[0]), 1, standard_p},
	{standard11_c, (int32_t)(sizeof standard11_c / sizeof standard11_c[0]), 1, standard_p},
	{standard12_c, (int32_t)(sizeof standard12_c / sizeof standard12_c[0]), 1, standard_p},
	{standard13_c, (int32_t)(sizeof standard13_c / sizeof standard13_c[0]), 1, standard_p},
	{standard14_c, (int32_t)(sizeof standard14_c / sizeof standard14_c[0]), 1, standard_p},
	{taller1_c, (int32_t)(sizeof taller1_c / sizeof taller1_c[0]), 2, taller_p},
	{taller2_c, (int32_t)(sizeof taller2_c / sizeof taller2_c[0]), 2, taller_p},
	{snowcapped1_c, (int32_t)(sizeof snowcapped1_c / sizeof snowcapped1_c[0]), 4, snowcapped_p},
	{snowcapped2_c, (int32_t)(sizeof snowcapped2_c / sizeof snowcapped2_c[0]), 4, snowcapped_p},
	{snowcapped3_c, (int32_t)(sizeof snowcapped3_c / sizeof snowcapped3_c[0]), 4, snowcapped_p},
	{snowcapped4_c, (int32_t)(sizeof snowcapped4_c / sizeof snowcapped4_c[0]), 4, snowcapped_p},
	{building1_c, (int32_t)(sizeof building1_c / sizeof building1_c[0]), 2, building_p},
	{building2_c, (int32_t)(sizeof building2_c / sizeof building2_c[0]), 2, building_p},
	{building3_c, (int32_t)(sizeof building3_c / sizeof building3_c[0]), 2, building_p},
	{building4_c, (int32_t)(sizeof building4_c / sizeof building4_c[0]), 2, building_p},
	{lake_c, (int32_t)(sizeof lake_c / sizeof lake_c[0]), 1, lake_p},
};

// ─── DrawScenery ────────────────────────────────────────────────────────────

static void DrawScenery(scr_scene* r, const double viewpoint_y, const double viewpoint_x_angle,
                        const double viewpoint_y_angle, const double viewpoint_z_angle)
{
	const int32_t* scenery_numbers = scenery_types[current_scenery_type];

	scr_coord2 screen_coords[MAX_SCENERY_COORDS];
	scr_point points[MAX_POLY_SIDES];

	const int32_t screen_width = scr_scene_width(r);
	const int32_t screen_height = scr_scene_height(r);

	// x/z angles are fixed for all scenery objects
	const double sin_x = sin(viewpoint_x_angle);
	const double cos_x = cos(viewpoint_x_angle);
	const double sin_z = sin(viewpoint_z_angle);
	const double cos_z = cos(viewpoint_z_angle);
	const double focal = Focal(screen_width, screen_height);

	// Each scenery_positions[] entry is in the original Amiga 0..255 range,
	// representing a fraction of the full 360-degree circle around the camera.
	const double kSceneryAngleStep = 2.0 * SCR_PI / 256.0;

	// Far beyond any screen, yet small enough that adding half the width stays in int32_t.
	const double kMaxSceneryProjection = 1 << 24;

	// Shift scenery vertically with the viewpoint altitude. viewpoint_y is in
	// render-space world units (positive == below the horizon plane). The /2
	// matches the original Amiga "reduce using PC_FACTOR" rescale.
	const double vp_y_offset = viewpoint_y / 2;

	for (int32_t m = 0; m < NUM_SCENERY_OBJECTS; m++)
	{
		const int32_t number = scenery_numbers[m];
		const Scenery* scenery = &scenery_objects[number];

		// y angle for this object: viewpoint yaw + per-object azimuth, then
		// negated to match the original (clockwise) scenery orientation.
		const double y_angle = -(viewpoint_y_angle + scenery_positions[m] * kSceneryAngleStep);

		const double sin_y = sin(y_angle);
		const double cos_y = cos(y_angle);

		// Rotate scenery about y/x/z axes and perform perspective projection
		bool visible = true;
		for (int32_t i = 0; i < scenery->numCoords; i++)
		{
			double x = scenery->coords[i].x * SCENERY_X_Y_SCALE_FACTOR;
			double y = -(scenery->coords[i].y * SCENERY_X_Y_SCALE_FACTOR);
			double z = scenery->coords[i].z;

			y -= vp_y_offset;                  // reduce using PC_FACTOR
			y += 2 * SCENERY_X_Y_SCALE_FACTOR; // prevent sky showing through

			// rotate about y axis
			const double rot_x_y = x * cos_y + z * sin_y;
			const double rot_z_y = z * cos_y - x * sin_y;

			// rotate about x axis
			z = rot_z_y;
			const double rot_y_x = y * cos_x - z * sin_x;
			const double rot_z = y * sin_x + z * cos_x;

			// rotate about z axis
			x = rot_x_y;
			y = rot_y_x;
			const double rot_x = x * cos_z - y * sin_z;
			const double rot_y = x * sin_z + y * cos_z;

			// Skip this object if any z is negative (behind the camera)
			if (rot_z <= 0.0)
			{
				visible = false;
				break;
			}

			// perspective projection — see DrawHorizon for rationale.
			const double zd = rot_z / focal;
			const double inv_z = 1.0 / (zd > 0.0 ? zd : 1.0);
			const double sx = rot_x * inv_z;
			const double sy = rot_y * inv_z;

			// A vertex barely in front of the camera projects far off screen; beyond kMaxSceneryProjection it
			// cannot be converted to int32_t, so the object is skipped like one behind the camera.
			if (!(fabs(sx) <= kMaxSceneryProjection && fabs(sy) <= kMaxSceneryProjection))
			{
				visible = false;
				break;
			}

			screen_coords[i].x = (int32_t)sx + screen_width / 2;
			screen_coords[i].y = (int32_t)sy + screen_height / 2;
		}

		if (!visible)
		{
			continue;
		}

		// Draw scenery object polygons
		const int32_t* polygons = scenery->polygons;
		for (int32_t i = 0; i < scenery->numPolygons; i++)
		{
			const uint8_t colour = (uint8_t)(*polygons++);

			const int32_t sides = *polygons++;

			// store all polygon's points
			for (int32_t j = 0; j < sides; j++)
			{
				const int32_t offset = *polygons++;
				points[j].x = screen_coords[offset].x;
				points[j].y = screen_coords[offset].y;
			}

			// draw current polygon
			if (sides >= 3)
			{
				scr_scene_triangle_fan(r, points, sides, scr_rgb(SCR_BASE_COLOUR + colour));
			}
		}
	}
}

// ─── scr_draw_backdrop ──────────────────────────────────────────────────────

void scr_draw_backdrop(scr_scene* r, const double viewpoint_y, const double viewpoint_x_angle,
                       const double viewpoint_y_angle, const double viewpoint_z_angle)
{
	DrawHorizon(r, viewpoint_y, viewpoint_x_angle, viewpoint_z_angle);
	DrawScenery(r, viewpoint_y, viewpoint_x_angle, viewpoint_y_angle, viewpoint_z_angle);
}

void scr_backdrop_reset(void)
{
	current_scenery_type = MAX_SCENERY_TYPE;
}
