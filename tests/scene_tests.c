/* The scene: 3D faces drawn as 2D polygons by the painter's algorithm, recorded in a draw list and read back from it -
   the farther face first, crisp edges, a face through the eye cut at the near plane, a car after the road it rests
   on, a convex part's hidden faces dropped, a road texture's runs where they fall across the road - and a whole
   track menu frame, rasterised with no window, showing the sky, the ground and the track. */
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "dd_test.h"
#include "libdesktop/draw.h"
#include "libdesktop/draw/raster.h"
#include "scr_game.h"
#include "scr_scene.h"
#include "scr_view.h"
#include "stuntcarracer_tests.h"

enum
{
	kSide = 200,
	kFrameWidth = 320,
	kFrameHeight = 240,
	kBoxVertices = 36
};

static uint32_t red(void)
{
	return scr_xrgb(255, 0, 0);
}

static uint32_t green(void)
{
	return scr_xrgb(0, 255, 0);
}

static uint32_t blue(void)
{
	return scr_xrgb(0, 0, 255);
}

static scr_vertex vertex(const double x, const double y, const double z, const uint32_t colour, const double tu)
{
	scr_vertex v;
	v.pos = scr_v3_make(x, y, z);
	v.color = colour;
	v.tu = tu;
	v.tv = 0.0;
	return v;
}

/* A scene 200 pixels square, its eye at eye looking at at. */
static void set_up_scene(scr_scene* s, const scr_v3 eye, const scr_v3 at)
{
	const scr_v3 up = scr_v3_make(0.0, 1.0, 0.0);
	scr_scene_resize(s, kSide, kSide);
	scr_scene_begin_frame(s);
	const scr_m4 projection = scr_m4_perspective(SCR_PI / 2.0, 1.0, 1.0, 10000.0);
	const scr_m4 view = scr_m4_look_at(&eye, &at, &up);
	const scr_m4 world = scr_m4_identity();
	scr_scene_set_projection(s, &projection);
	scr_scene_set_view(s, &view);
	scr_scene_set_world(s, &world);
}

/* A scene's frame as a draw list, read back polygon by polygon. */
typedef struct recorded
{
	dd_arena arena;
	draw_list list;
} recorded;

static bool record_scene(dd_test* t, scr_scene* s, recorded* r)
{
	dd_arena_init_growable(&r->arena, t->alloc, 65536);
	draw_recorder rec = draw_list_begin(&r->list, &r->arena);
	scr_scene_draw(s, &rec, 0, 0);
	return DD_EXPECT_OK(t, draw_list_end(&rec));
}

static void recorded_free(recorded* r)
{
	dd_arena_free(&r->arena);
}

/* The polygons, in the order drawn: the nth, or null past the last. */
static const draw_cmd* polygon_at(const recorded* r, const size_t n)
{
	const draw_cmd_view commands = draw_list_commands(&r->list);
	size_t seen = 0;
	for (size_t i = 0; i < commands.len; ++i)
	{
		if (commands.p[i].op == DRAW_OP_POLYGON)
		{
			if (seen == n)
			{
				return &commands.p[i];
			}
			++seen;
		}
	}
	return NULL;
}

static size_t polygon_count(const recorded* r)
{
	size_t n = 0;
	while (polygon_at(r, n) != NULL)
	{
		++n;
	}
	return n;
}

/* Lighting scales a colour's channels alike, so a pure red, green or blue face stays one. */
static bool is_colour(const recorded* r, const draw_cmd* cmd, const uint32_t colour)
{
	if (cmd == NULL)
	{
		return false;
	}
	const draw_color c = draw_list_polygon_style(&r->list, cmd)->fill.from_colour;
	return (c.r > 0.0f) == ((colour >> 16 & 0xFF) != 0) && (c.g > 0.0f) == ((colour >> 8 & 0xFF) != 0) &&
	       (c.b > 0.0f) == ((colour & 0xFF) != 0);
}

/* The indexes of the first and last polygon of a colour, or -1. */
static void colour_span(const recorded* r, const uint32_t colour, int64_t* first, int64_t* last)
{
	*first = -1;
	*last = -1;
	for (size_t i = 0; polygon_at(r, i) != NULL; ++i)
	{
		if (is_colour(r, polygon_at(r, i), colour))
		{
			if (*first < 0)
			{
				*first = (int64_t)i;
			}
			*last = (int64_t)i;
		}
	}
}

/* The twelve triangles of a box, half wound one way and half the other: a convex part needs neither. */
static void make_box(scr_vertex out[kBoxVertices], const scr_v3 lo, const scr_v3 hi, const uint32_t colour)
{
	const scr_v3 c[8] = {
		scr_v3_make(lo.x, lo.y, lo.z), scr_v3_make(hi.x, lo.y, lo.z), scr_v3_make(lo.x, hi.y, lo.z),
		scr_v3_make(hi.x, hi.y, lo.z), scr_v3_make(lo.x, lo.y, hi.z), scr_v3_make(hi.x, lo.y, hi.z),
		scr_v3_make(lo.x, hi.y, hi.z), scr_v3_make(hi.x, hi.y, hi.z),
	};
	static const int faces[6][4] = {{0, 1, 3, 2}, {4, 6, 7, 5}, {0, 2, 6, 4}, {1, 5, 7, 3}, {0, 4, 5, 1}, {2, 3, 7, 6}};
	int n = 0;
	for (int f = 0; f < 6; ++f)
	{
		const int a = faces[f][0];
		const int b = f % 2 ? faces[f][3] : faces[f][2];
		const int d = f % 2 ? faces[f][2] : faces[f][3];
		const int tri[6] = {faces[f][0], faces[f][1], faces[f][2], a, b, d};
		for (int i = 0; i < 6; ++i)
		{
			out[n++] = vertex(c[tri[i]].x, c[tri[i]].y, c[tri[i]].z, colour, 0.0);
		}
	}
}

static void scene_painter_order(dd_test* t)
{
	scr_scene* s = scr_scene_create(t->alloc);
	if (!DD_EXPECT(t, s != NULL))
	{
		return;
	}
	recorded r;

	/* The near triangle is drawn first; the far one, behind it, must come out first. */
	set_up_scene(s, scr_v3_make(0, 0, 0), scr_v3_make(0, 0, 1));
	const scr_vertex near_triangle[3] = {vertex(-20, -20, 50, red(), 0), vertex(20, -20, 50, red(), 0),
	                                     vertex(0, 20, 50, red(), 0)};
	const scr_vertex far_triangle[3] = {vertex(-60, -60, 100, blue(), 0), vertex(60, -60, 100, blue(), 0),
	                                    vertex(0, 60, 100, blue(), 0)};
	scr_scene_triangles(s, near_triangle, 0, 1, NULL);
	scr_scene_triangles(s, far_triangle, 0, 1, NULL);
	if (record_scene(t, s, &r))
	{
		DD_EXPECT_EQ_U64(t, 2, polygon_count(&r));
		DD_EXPECT(t, is_colour(&r, polygon_at(&r, 0), blue()) && is_colour(&r, polygon_at(&r, 1), red()));
		/* Neighbouring faces meet with neither gap nor overlap. */
		DD_EXPECT(t, polygon_at(&r, 0) != NULL && draw_list_polygon_style(&r.list, polygon_at(&r, 0))->crisp);
	}
	recorded_free(&r);

	/* A face straddling the eye is cut at the near plane, and what is behind the eye is not drawn. */
	set_up_scene(s, scr_v3_make(0, 0, 0), scr_v3_make(0, 0, 1));
	const scr_vertex straddling[3] = {vertex(-50, -10, -100, green(), 0), vertex(50, -10, -100, green(), 0),
	                                  vertex(0, -10, 200, green(), 0)};
	const scr_vertex behind[3] = {vertex(-50, 0, -100, red(), 0), vertex(50, 0, -100, red(), 0),
	                              vertex(0, 50, -50, red(), 0)};
	scr_scene_triangles(s, straddling, 0, 1, NULL);
	scr_scene_triangles(s, behind, 0, 1, NULL);
	if (record_scene(t, s, &r))
	{
		const draw_cmd* cut = polygon_at(&r, 0);
		bool on_screen = polygon_count(&r) == 1 && cut != NULL;
		if (on_screen)
		{
			const draw_pointf_view points = draw_list_points(&r.list, cut);
			for (size_t i = 0; i < points.len; ++i)
			{
				const ld_pointf p = points.p[i];
				on_screen = on_screen && isfinite(p.x) && isfinite(p.y) && p.x > -200 && p.x < 400 && p.y > -200 &&
				            p.y < 400;
			}
		}
		DD_EXPECT(t, on_screen && is_colour(&r, cut, green()));
	}
	recorded_free(&r);
	scr_scene_destroy(s);
}

/* A car placed by its nearest point comes after the road it rests on. */
static void scene_object_on_surface(dd_test* t)
{
	scr_scene* s = scr_scene_create(t->alloc);
	if (!DD_EXPECT(t, s != NULL))
	{
		return;
	}
	set_up_scene(s, scr_v3_make(0, 150, -200), scr_v3_make(0, 0, 200));

	scr_vertex box[kBoxVertices];
	make_box(box, scr_v3_make(-20, 0, 180), scr_v3_make(20, 40, 220), red());
	(void)scr_scene_begin_group(s, SCR_PLACE_NEAREST);
	scr_scene_convex_part(s, box, 0, 12);
	scr_scene_end_group(s);

	const scr_vertex road[6] = {vertex(-100, 0, 0, green(), 0),  vertex(100, 0, 0, green(), 0),
	                            vertex(100, 0, 400, green(), 0), vertex(-100, 0, 0, green(), 0),
	                            vertex(100, 0, 400, green(), 0), vertex(-100, 0, 400, green(), 0)};
	(void)scr_scene_begin_group(s, SCR_PLACE_FARTHEST);
	scr_scene_triangles(s, road, 0, 2, NULL);
	scr_scene_end_group(s);

	recorded r;
	if (record_scene(t, s, &r))
	{
		int64_t road_first, road_last, box_first, box_last;
		colour_span(&r, green(), &road_first, &road_last);
		colour_span(&r, red(), &box_first, &box_last);
		DD_EXPECT(t, road_first >= 0 && box_first >= 0 && road_last < box_first);
	}
	recorded_free(&r);
	scr_scene_destroy(s);
}

static void scene_convex_parts(dd_test* t)
{
	scr_scene* s = scr_scene_create(t->alloc);
	if (!DD_EXPECT(t, s != NULL))
	{
		return;
	}
	scr_vertex box[kBoxVertices];
	make_box(box, scr_v3_make(-50, -50, 250), scr_v3_make(50, 50, 350), red());
	recorded r;

	/* Seen face on, a box draws the one face turned to the eye. */
	set_up_scene(s, scr_v3_make(0, 0, 0), scr_v3_make(0, 0, 300));
	scr_scene_convex_part(s, box, 0, 12);
	if (record_scene(t, s, &r))
	{
		DD_EXPECT_EQ_U64(t, 2, polygon_count(&r));
	}
	recorded_free(&r);

	/* Seen from a corner it draws three, however its faces are wound. */
	set_up_scene(s, scr_v3_make(300, 300, 0), scr_v3_make(0, 0, 300));
	scr_scene_convex_part(s, box, 0, 12);
	if (record_scene(t, s, &r))
	{
		DD_EXPECT_EQ_U64(t, 6, polygon_count(&r));
	}
	recorded_free(&r);

	/* A cabin on a long body, the eye just above the body's top and in front of it. The cabin's centre is farther than
	   the body's, but the plane of the body's top separates them, and the eye is on the cabin's side of it: the body
	   is drawn first. */
	set_up_scene(s, scr_v3_make(0, 25, -400), scr_v3_make(0, 20, 0));
	scr_vertex body[kBoxVertices];
	scr_vertex cabin[kBoxVertices];
	make_box(body, scr_v3_make(-100, 0, -200), scr_v3_make(100, 20, 200), blue());
	make_box(cabin, scr_v3_make(-30, 20, 150), scr_v3_make(30, 60, 190), red());
	(void)scr_scene_begin_group(s, SCR_PLACE_NEAREST);
	scr_scene_convex_part(s, cabin, 0, 12);
	scr_scene_convex_part(s, body, 0, 12);
	scr_scene_end_group(s);
	if (record_scene(t, s, &r))
	{
		int64_t body_first, body_last, cabin_first, cabin_last;
		colour_span(&r, blue(), &body_first, &body_last);
		colour_span(&r, red(), &cabin_first, &cabin_last);
		DD_EXPECT(t, body_first >= 0 && cabin_first >= 0 && body_last < cabin_first);
	}
	recorded_free(&r);
	scr_scene_destroy(s);
}

static void scene_road_bands(dd_test* t)
{
	/* Edge lines a quarter of the road wide each side of a grey road. */
	static scr_road_texture texture;
	const uint32_t grey = scr_xrgb(128, 128, 128);
	const uint32_t row[8] = {red(), red(), grey, grey, grey, grey, red(), red()};
	scr_road_texture_from_row(&texture, row, 8);
	DD_EXPECT_EQ_I64(t, 3, texture.count);
	DD_EXPECT(t, texture.bands[1].u0 == 0.25 && texture.bands[1].u1 == 0.75);

	scr_scene* s = scr_scene_create(t->alloc);
	if (!DD_EXPECT(t, s != NULL))
	{
		return;
	}
	/* A road square on to the eye: u runs from 0 at its left to 1 at its right. */
	set_up_scene(s, scr_v3_make(0, 0, 0), scr_v3_make(0, 0, 1));
	const scr_vertex road[6] = {vertex(-100, -100, 100, 0, 0), vertex(100, -100, 100, 0, 1),
	                            vertex(100, 100, 100, 0, 1),   vertex(-100, -100, 100, 0, 0),
	                            vertex(100, 100, 100, 0, 1),   vertex(-100, 100, 100, 0, 0)};
	scr_scene_triangles(s, road, 0, 2, &texture);

	recorded r;
	if (record_scene(t, s, &r))
	{
		double grey_left = 1e9;
		double grey_right = -1e9;
		int reds = 0;
		for (size_t i = 0; polygon_at(&r, i) != NULL; ++i)
		{
			const draw_cmd* cmd = polygon_at(&r, i);
			if (is_colour(&r, cmd, red()))
			{
				++reds;
				continue;
			}
			const draw_pointf_view points = draw_list_points(&r.list, cmd);
			for (size_t k = 0; k < points.len; ++k)
			{
				const double x = (double)points.p[k].x;
				grey_left = x < grey_left ? x : grey_left;
				grey_right = x > grey_right ? x : grey_right;
			}
		}
		/* The road fills the frame's 200 pixels across; the grey runs from a quarter to three quarters of it. */
		DD_EXPECT(t, reds > 0);
		DD_EXPECT_NEAR(t, 50.0, grey_left, 1e-4);
		DD_EXPECT_NEAR(t, 150.0, grey_right, 1e-4);
	}
	recorded_free(&r);
	scr_scene_destroy(s);
}

/* A track menu frame, drawn and rasterised with no window, shows the sky, the ground and the track; and the view's
   snapshot follows a track switch and the camera. */
static void scene_frame(dd_test* t)
{
	static uint8_t pixels[kFrameWidth * kFrameHeight * 4];
	if (!scr_test_begin(t, 1))
	{
		return;
	}
	if (!DD_EXPECT(t, scr_view_init(t->alloc)))
	{
		scr_test_end();
		return;
	}
	const scr_keys none = {0};
	DD_EXPECT(t, scr_view_state().mode == TRACK_MENU && scr_track_state()->track_id == LITTLE_RAMP);
	scr_app_step(&none);

	dd_arena arena;
	dd_arena_init_growable(&arena, t->alloc, 262144);
	draw_list list;
	draw_recorder rec = draw_list_begin(&list, &arena);
	const ld_rect bounds = {0, 0, kFrameWidth, kFrameHeight};
	scr_view_paint(&rec, bounds);
	if (DD_EXPECT_OK(t, draw_list_end(&rec)))
	{
		dd_arena scratch;
		dd_arena_init_growable(&scratch, t->alloc, 262144);
		memset(pixels, 0, sizeof pixels);
		draw_frame frame;
		memset(&frame, 0, sizeof frame);
		frame.target.pixels = pixels;
		frame.target.stride = kFrameWidth * 4;
		frame.target.width = kFrameWidth;
		frame.target.height = kFrameHeight;
		frame.target.format = DD_PIXEL_BGRX8;
		frame.damage = bounds;
		frame.list = &list;
		frame.kernels = DRAW_KERNELS_PLAIN;
		if (DD_EXPECT_OK(t, draw_raster(&frame, &scratch, NULL)))
		{
			const uint32_t sky_colour = scr_rgb(SCR_BASE_COLOUR + 7);
			const uint32_t ground_colour = scr_rgb(SCR_BASE_COLOUR + 13);
			int32_t sky = 0;
			int32_t ground = 0;
			int32_t other = 0;
			for (size_t i = 0; i < sizeof pixels; i += 4)
			{
				const uint32_t pixel = scr_xrgb(pixels[i + 2], pixels[i + 1], pixels[i]);
				if (pixel == sky_colour)
				{
					++sky;
				}
				else if (pixel == ground_colour)
				{
					++ground;
				}
				else
				{
					++other;
				}
			}
			DD_EXPECT(t, sky > 0 && ground > 0 && other > kFrameWidth * kFrameHeight / 50);
		}
		dd_arena_free(&scratch);
	}
	dd_arena_free(&arena);

	const uint64_t revision = scr_view_state().track_revision;
	DD_EXPECT(t, scr_game_select_track(BIG_RAMP) && scr_view_state().track_revision > revision &&
	                 scr_track_state()->track_id == BIG_RAMP);
	const bool outside = scr_view_state().outside_view;
	scr_game_toggle_outside_view();
	DD_EXPECT(t, scr_view_state().outside_view != outside);
	scr_game_toggle_outside_view();
	(void)scr_game_select_track(LITTLE_RAMP);

	scr_view_shutdown();
	scr_test_end();
}

static void portrait_title_and_hint_fit(dd_test* t)
{
	if (!scr_test_begin(t, 1))
	{
		return;
	}
	if (!DD_EXPECT(t, scr_view_init(t->alloc)))
	{
		scr_test_end();
		return;
	}
	DD_EXPECT(t, scr_game_select_track(ROLLER_COASTER));
	scr_app_step(&(scr_keys){0});

	dd_arena arena;
	dd_arena_init_growable(&arena, t->alloc, 262144);
	draw_list list;
	draw_recorder rec = draw_list_begin(&list, &arena);
	const ld_rect bounds = {0, 0, 320, 850};
	scr_view_paint(&rec, bounds);
	if (DD_EXPECT_OK(t, draw_list_end(&rec)))
	{
		const draw_cmd_view commands = draw_list_commands(&list);
		bool title = false, hint = false, fits = true;
		for (size_t i = 0; i < commands.len; ++i)
		{
			const draw_cmd* cmd = &commands.p[i];
			if (cmd->op != DRAW_OP_FILL_RECT || cmd->p.rect.colour.r < 0.99f || cmd->p.rect.colour.g < 0.99f ||
			    cmd->p.rect.colour.b != 0.0f)
			{
				continue;
			}
			const ld_rect glyph = cmd->p.rect.rect;
			title = title || glyph.bottom < 60;
			hint = hint || glyph.top >= bounds.bottom - 30;
			fits = fits && glyph.left > bounds.left && glyph.right < bounds.right;
		}
		DD_EXPECT(t, title && hint && fits);
	}
	dd_arena_free(&arena);
	scr_view_shutdown();
	scr_test_end();
}

static const dd_test_case kSceneCases[] = {
	{"painter_order", scene_painter_order},
	{"object_on_surface", scene_object_on_surface},
	{"convex_parts", scene_convex_parts},
	{"road_bands", scene_road_bands},
	{"frame", scene_frame},
	{"portrait_title_and_hint_fit", portrait_title_and_hint_fit},
};

const dd_test_suite scr_scene_suite = {"scene", kSceneCases, sizeof kSceneCases / sizeof kSceneCases[0]};
