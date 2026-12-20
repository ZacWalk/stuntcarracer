/* The game's 3D scene, drawn as draw-list polygons by the painter's algorithm. Each face is lit, clipped and projected
   as the game draws it, and a frame's faces are sorted from far to near and drawn over one another: the 2D backdrop
   before them, the HUD after. */

#ifndef SCR_SCENE_H
#define SCR_SCENE_H

#include "scr_game.h"

#include "libdesktop/draw.h"

#include <math.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

typedef struct scr_v3
{
	double x, y, z;
} scr_v3;

static inline scr_v3 scr_v3_make(const double x, const double y, const double z)
{
	scr_v3 v;
	v.x = x;
	v.y = y;
	v.z = z;
	return v;
}

static inline scr_v3 scr_v3_add(const scr_v3 a, const scr_v3 b)
{
	return scr_v3_make(a.x + b.x, a.y + b.y, a.z + b.z);
}

static inline scr_v3 scr_v3_sub(const scr_v3 a, const scr_v3 b)
{
	return scr_v3_make(a.x - b.x, a.y - b.y, a.z - b.z);
}

static inline scr_v3 scr_v3_scale(const scr_v3 a, const double s)
{
	return scr_v3_make(a.x * s, a.y * s, a.z * s);
}

/* By multiplying with the reciprocal, not dividing: a frame's rounding depends on it. */
static inline scr_v3 scr_v3_div(const scr_v3 a, const double s)
{
	const double inv = 1.0 / s;
	return scr_v3_make(a.x * inv, a.y * inv, a.z * inv);
}

static inline scr_v3 scr_v3_cross(const scr_v3 a, const scr_v3 b)
{
	return scr_v3_make(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}

static inline double scr_v3_dot(const scr_v3 a, const scr_v3 b)
{
	return a.x * b.x + a.y * b.y + a.z * b.z;
}

static inline double scr_v3_length(const scr_v3 v)
{
	return sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
}

static inline scr_v3 scr_v3_normalize(const scr_v3 v)
{
	const double len = scr_v3_length(v);
	if (len < (double)1e-8f)
	{
		return scr_v3_make(0, 0, 0);
	}
	return scr_v3_div(v, len);
}

/* A 4x4 row-major matrix. */
typedef struct scr_m4
{
	double m[4][4];
} scr_m4;

scr_m4 scr_m4_identity(void);
scr_m4 scr_m4_multiply(const scr_m4* a, const scr_m4* b);
scr_m4 scr_m4_rotation_x(double angle);
scr_m4 scr_m4_rotation_y(double angle);
scr_m4 scr_m4_rotation_z(double angle);
scr_m4 scr_m4_translation(double x, double y, double z);
/* Reversed-Z, left-handed. */
scr_m4 scr_m4_perspective(double fov_y, double aspect, double zn, double zf);
scr_m4 scr_m4_look_at(const scr_v3* eye, const scr_v3* at, const scr_v3* up);

/* A vertex of the game's models: its position, AARRGGBB colour, and road texture coordinates. */
typedef struct scr_vertex
{
	scr_v3 pos;
	uint32_t color;
	double tu, tv;
} scr_vertex;

enum
{
	/* The road textures are 400 texels wide: at most one run of colour each. */
	SCR_ROAD_TEXTURE_BANDS = 400,
	SCR_ROAD_TEXTURES = 6,
};

typedef struct scr_band
{
	double u0, u1;
	uint32_t color;
} scr_band;

/* A road texture as the scene draws it: the runs of colour across its first row. The road takes tv = 0, so the other
   rows are never seen, and each run is drawn as a polygon of its own colour. */
typedef struct scr_road_texture
{
	scr_band bands[SCR_ROAD_TEXTURE_BANDS];
	int32_t count;
} scr_road_texture;

/* From a row of AARRGGBB texels. */
void scr_road_texture_from_row(scr_road_texture* texture, const uint32_t* row, int32_t width);

/* How a group of faces takes its place among the others: a stretch of track by its farthest point, so a car on it
   comes after it; a car by its nearest. */
typedef enum scr_placement
{
	SCR_PLACE_FARTHEST,
	SCR_PLACE_NEAREST
} scr_placement;

typedef struct scr_scene scr_scene;

/* An empty scene from alloc, its arrays growing from alloc as frames need them: null when refused. */
scr_scene* scr_scene_create(const dd_allocator* alloc);
void scr_scene_destroy(scr_scene* s);

/* The size, in pixels, of the frames made from now on. */
void scr_scene_resize(scr_scene* s, int32_t width, int32_t height);
int32_t scr_scene_width(const scr_scene* s);
int32_t scr_scene_height(const scr_scene* s);

/* Starts a new frame, dropping the last. */
void scr_scene_begin_frame(scr_scene* s);

void scr_scene_set_world(scr_scene* s, const scr_m4* m);
void scr_scene_set_view(scr_scene* s, const scr_m4* m);
void scr_scene_set_projection(scr_scene* s, const scr_m4* m);

/* The faces drawn until scr_scene_end_group take one place in the painter's order, by placement, and are drawn in the
   order they come - a stretch of track's walls before its road, a car's shadow before the car. A face drawn outside a
   group takes a place of its own, by its farthest point. Returns the group, for scr_scene_order_groups. */
uint32_t scr_scene_begin_group(scr_scene* s, scr_placement placement);
/* A group that is the surface of a convex solid around centre - a stretch of track, open at its ends - placed by its
   farthest point. Its faces turned from the eye come first and those turned to it last, each in the order drawn. */
uint32_t scr_scene_begin_solid(scr_scene* s, const scr_v3* centre);
void scr_scene_end_group(scr_scene* s);
/* Draws first before second whatever their places say. */
void scr_scene_order_groups(scr_scene* s, uint32_t first, uint32_t second);

/* tex may be null. */
void scr_scene_triangles(scr_scene* s, const scr_vertex* verts, int32_t start_vertex, int32_t num_triangles,
                         const scr_road_texture* tex);
void scr_scene_indexed_triangles(scr_scene* s, const scr_vertex* verts, const uint32_t* indices, int32_t start_index,
                                 int32_t num_triangles, const scr_road_texture* tex);
/* A convex part of the current group - a wheel, a car's body. Its faces turned from the eye are not drawn. A group's
   parts come after its other faces, each drawn whole, a part behind another before it. */
void scr_scene_convex_part(scr_scene* s, const scr_vertex* verts, int32_t start_vertex, int32_t num_triangles);

/* How far a point is from the eye, under the current world and view. */
double scr_scene_view_distance(scr_scene* s, const scr_v3* p);
/* Whether the plane through a, b and c has the eye on one side and point on the other. True when point lies in it. */
bool scr_scene_is_eye_across(scr_scene* s, const scr_v3* a, const scr_v3* b, const scr_v3* c, const scr_v3* point);

/* 2D, in the frame's pixels with inclusive corners, over everything drawn before. */
void scr_scene_triangle_fan(scr_scene* s, const scr_point* pts, int32_t num_points, uint32_t color);
void scr_scene_fill_rect(scr_scene* s, int32_t x1, int32_t y1, int32_t x2, int32_t y2, uint32_t color);
void scr_scene_blend_rect(scr_scene* s, int32_t x1, int32_t y1, int32_t x2, int32_t y2, uint32_t color,
                          uint8_t opacity);
/* The 8x8 font, ASCII, each of its pixels scale pixels square. */
void scr_scene_text(scr_scene* s, int32_t x, int32_t y, dd_string text, uint32_t color, int32_t scale);
void scr_scene_text_centered(scr_scene* s, int32_t y, dd_string text, uint32_t color, int32_t scale);

/* Records the frame with its top left at (x, y). */
void scr_scene_draw(scr_scene* s, draw_recorder* rec, int32_t x, int32_t y);

/* ---- The track and the cars, drawn into a scene (scr_track.c, scr_view.c) ----------------------------------------- */

void scr_track_vertices_create(const scr_track* t);
void scr_track_vertices_free(void);
void scr_draw_track(const scr_track* t, scr_mode mode, scr_scene* r, int32_t player_current_piece,
                    int32_t player_current_segment, const scr_road_texture road_textures[SCR_ROAD_TEXTURES]);
/* The opponent's shadow, on the road under the car; drawn with the car, before it. */
void scr_draw_opponent_shadow(scr_scene* r);
void scr_shadow_clear(void);
void scr_shadow_store(const scr_v3* v1, const scr_v3* v2, const scr_v3* v3, int32_t other_colour);
void scr_draw_car(scr_scene* r);
void scr_draw_backdrop(scr_scene* r, double viewpoint_y, double viewpoint_x_angle, double viewpoint_y_angle,
                       double viewpoint_z_angle);
/* The palette's AARRGGBB. */
uint32_t scr_rgb(int32_t colour_index);

#ifdef __cplusplus
}
#endif

#endif
