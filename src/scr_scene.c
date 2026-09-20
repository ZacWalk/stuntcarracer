/* The painter's algorithm over draw's polygons: faces are lit, clipped and projected as the game draws them, then
   sorted from far to near and drawn over one another. */

#include "scr_scene.h"

#include <float.h>
#include <math.h>
#include <string.h>

/* A vertex in clip space, with its texture's u. */
typedef struct scr_clip_vertex
{
	double x, y, z, w, u;
} scr_clip_vertex;

/* Where a face falls in the painter's order: by its group's place, then the group's faces in turn. */
typedef struct scr_face_order
{
	double group_key;
	uint32_t group;
	double part_key;
} scr_face_order;

/* A face waiting for the frame's faces to be sorted. */
typedef struct scr_pending_face
{
	scr_face_order order;
	uint32_t sequence;
	uint32_t first;
	uint32_t count;
	uint32_t color;
} scr_pending_face;

/* A convex part of the open group, placed among the group's other parts once the group is complete. */
typedef struct scr_part
{
	size_t first_face;
	size_t face_count;
	size_t first_vertex;
	size_t vertex_count;
	size_t first_plane;
	size_t plane_count;
	double distance;
} scr_part;

/* A part's face plane, its normal facing out of the part. */
typedef struct scr_plane
{
	scr_v3 normal;
	double offset;
} scr_plane;

typedef struct scr_command
{
	bool polygon;
	uint32_t color;
	uint32_t first;
	uint32_t count;
	ld_rect rect;
} scr_command;

typedef struct scr_group_pair
{
	uint32_t first;
	uint32_t second;
} scr_group_pair;

typedef struct scr_edge
{
	int32_t first;
	int32_t second;
} scr_edge;

/* A group's faces were drawn together, so they lie together in the order drawn. */
typedef struct scr_group_faces
{
	double key;
	size_t first;
	size_t count;
	uint32_t waiting;
	bool ready;
	bool drawn;
} scr_group_faces;

typedef struct scr_pointd
{
	double x, y;
} scr_pointd;

/* A growing array of the scene's, from its allocator. */
typedef struct scr_array
{
	void* p;
	size_t len;
	size_t cap;
} scr_array;

struct scr_scene
{
	const dd_allocator* alloc;

	int32_t width;
	int32_t height;

	scr_m4 world;
	scr_m4 view;
	scr_m4 proj;
	scr_m4 world_view;
	scr_m4 world_view_proj;
	bool matrices_dirty;

	scr_v3 light_dir;
	double ambient_intensity;
	double diffuse_intensity;

	/* Near-plane clip distance in clip-space w, derived from the projection matrix in scr_scene_set_projection. */
	double near_clip_w;

	scr_array points;   /* scr_pointd */
	scr_array pending;  /* scr_pending_face */
	scr_array commands; /* scr_command */
	uint32_t sequence;
	uint32_t next_group;

	bool in_group;
	scr_placement placement;
	uint32_t group;
	size_t group_first;
	double group_near;
	double group_far;
	/* The open group is a solid's surface, around this centre in view space. */
	bool solid;
	scr_v3 solid_centre;
	scr_array parts;         /* scr_part */
	scr_array part_vertices; /* scr_v3 */
	scr_array part_planes;   /* scr_plane */
	/* Pairs of groups, the first drawn before the second. */
	scr_array group_order; /* scr_group_pair */

	/* Scratch for ordering parts and groups, and for drawing. */
	scr_array first;   /* uint8_t */
	scr_array drawn;   /* uint8_t */
	scr_array groups;  /* scr_group_faces */
	scr_array local;   /* int32_t */
	scr_array edges;   /* scr_edge */
	scr_array outline; /* ld_pointf */
};

/* How far past the frame's edges, as a share of its half width and height, a face is drawn before it is cut: far
   enough that no cut edge shows, near enough that a face reaching behind the eye keeps its precision. */
static const double kGuardBand = 1.25;

/* Faces of a group that are not part of a convex part come before all of its parts: a solid's faces turned from the
   eye first, then those turned to it. */
static const double kBeforeParts = (double)INFINITY;
static const double kFacingFaces = DBL_MAX;

/* A vertex this close to a part's face plane counts as on its outer side, so parts that touch still separate. */
static const double kPlaneTolerance = 1e-6;

/* Every vertex of a clipped triangle: three, one more for each of the seven planes that can cut it. */
enum
{
	kMaxClipVertices = 16
};

/* Room for at least need elements of size, keeping what is there; false, and nothing changed, when refused. */
static bool scr_array_reserve(const scr_scene* s, scr_array* a, const size_t need, const size_t size)
{
	if (need <= a->cap)
	{
		return true;
	}

	size_t cap = a->cap != 0 ? a->cap : 64;
	while (cap < need)
	{
		if (!dd_mul_size(cap, 2, &cap))
		{
			return false;
		}
	}

	size_t bytes;
	if (!dd_mul_size(cap, size, &bytes))
	{
		return false;
	}

	void* p = dd_alloc(s->alloc, bytes);
	if (p == NULL)
	{
		return false;
	}

	if (a->len != 0)
	{
		memcpy(p, a->p, a->len * size);
	}
	dd_free(s->alloc, a->p, a->cap * size);
	a->p = p;
	a->cap = cap;
	return true;
}

static void scr_array_free(const scr_scene* s, scr_array* a, const size_t size)
{
	dd_free(s->alloc, a->p, a->cap * size);
	a->p = NULL;
	a->len = 0;
	a->cap = 0;
}

static scr_pointd* scr_points(const scr_scene* s)
{
	return (scr_pointd*)s->points.p;
}

static scr_pending_face* scr_pending(const scr_scene* s)
{
	return (scr_pending_face*)s->pending.p;
}

static scr_command* scr_commands(const scr_scene* s)
{
	return (scr_command*)s->commands.p;
}

static scr_part* scr_parts(const scr_scene* s)
{
	return (scr_part*)s->parts.p;
}

static scr_v3* scr_part_vertices(const scr_scene* s)
{
	return (scr_v3*)s->part_vertices.p;
}

static scr_plane* scr_part_planes(const scr_scene* s)
{
	return (scr_plane*)s->part_planes.p;
}

static void scr_push_command(scr_scene* s, const scr_command* c)
{
	if (scr_array_reserve(s, &s->commands, s->commands.len + 1, sizeof(scr_command)))
	{
		scr_commands(s)[s->commands.len++] = *c;
	}
}

static bool scr_push_point(scr_scene* s, const double x, const double y)
{
	if (!scr_array_reserve(s, &s->points, s->points.len + 1, sizeof(scr_pointd)))
	{
		return false;
	}
	scr_pointd* p = &scr_points(s)[s->points.len++];
	p->x = x;
	p->y = y;
	return true;
}

/* ---- Matrices ---------------------------------------------------------------------------------------------------- */

static scr_m4 scr_m4_zero(void)
{
	scr_m4 r;
	memset(&r, 0, sizeof(r));
	return r;
}

scr_m4 scr_m4_identity(void)
{
	scr_m4 r = scr_m4_zero();
	r.m[0][0] = 1.0;
	r.m[1][1] = 1.0;
	r.m[2][2] = 1.0;
	r.m[3][3] = 1.0;
	return r;
}

scr_m4 scr_m4_multiply(const scr_m4* a, const scr_m4* b)
{
	scr_m4 r;
	for (int i = 0; i < 4; i++)
	{
		for (int j = 0; j < 4; j++)
		{
			r.m[i][j] = a->m[i][0] * b->m[0][j] + a->m[i][1] * b->m[1][j] + a->m[i][2] * b->m[2][j] +
			            a->m[i][3] * b->m[3][j];
		}
	}
	return r;
}

scr_m4 scr_m4_rotation_x(const double angle)
{
	scr_m4 r = scr_m4_identity();
	const double c = cos(angle);
	const double s = sin(angle);
	r.m[1][1] = c;
	r.m[1][2] = s;
	r.m[2][1] = -s;
	r.m[2][2] = c;
	return r;
}

scr_m4 scr_m4_rotation_y(const double angle)
{
	scr_m4 r = scr_m4_identity();
	const double c = cos(angle);
	const double s = sin(angle);
	r.m[0][0] = c;
	r.m[0][2] = -s;
	r.m[2][0] = s;
	r.m[2][2] = c;
	return r;
}

scr_m4 scr_m4_rotation_z(const double angle)
{
	scr_m4 r = scr_m4_identity();
	const double c = cos(angle);
	const double s = sin(angle);
	r.m[0][0] = c;
	r.m[0][1] = s;
	r.m[1][0] = -s;
	r.m[1][1] = c;
	return r;
}

scr_m4 scr_m4_translation(const double x, const double y, const double z)
{
	scr_m4 r = scr_m4_identity();
	r.m[3][0] = x;
	r.m[3][1] = y;
	r.m[3][2] = z;
	return r;
}

scr_m4 scr_m4_perspective(const double fov_y, const double aspect, const double zn, const double zf)
{
	/* Reversed-Z left-handed: view-space z = zn maps to ndc z = 1 and z = zf to 0. The faces are ordered by distance,
	   not depth, but the far plane still culls by ndc z below 0. */
	scr_m4 r = scr_m4_zero();
	const double y_scale = 1.0 / tan(fov_y / 2.0);
	const double x_scale = y_scale / aspect;
	r.m[0][0] = x_scale;
	r.m[1][1] = y_scale;
	r.m[2][2] = zn / (zn - zf);
	r.m[2][3] = 1.0;
	r.m[3][2] = zn * zf / (zf - zn);
	return r;
}

scr_m4 scr_m4_look_at(const scr_v3* eye, const scr_v3* at, const scr_v3* up)
{
	const scr_v3 zaxis = scr_v3_normalize(scr_v3_sub(*at, *eye));
	const scr_v3 xaxis = scr_v3_normalize(scr_v3_cross(*up, zaxis));
	const scr_v3 yaxis = scr_v3_cross(zaxis, xaxis);

	scr_m4 r = scr_m4_zero();
	r.m[0][0] = xaxis.x;
	r.m[0][1] = yaxis.x;
	r.m[0][2] = zaxis.x;
	r.m[0][3] = 0;
	r.m[1][0] = xaxis.y;
	r.m[1][1] = yaxis.y;
	r.m[1][2] = zaxis.y;
	r.m[1][3] = 0;
	r.m[2][0] = xaxis.z;
	r.m[2][1] = yaxis.z;
	r.m[2][2] = zaxis.z;
	r.m[2][3] = 0;
	r.m[3][0] = -scr_v3_dot(xaxis, *eye);
	r.m[3][1] = -scr_v3_dot(yaxis, *eye);
	r.m[3][2] = -scr_v3_dot(zaxis, *eye);
	r.m[3][3] = 1.0;
	return r;
}

/* ---- Clipping ---------------------------------------------------------------------------------------------------- */

static scr_clip_vertex scr_clip_lerp(const scr_clip_vertex* a, const scr_clip_vertex* b, const double t)
{
	scr_clip_vertex r;
	r.x = a->x + (b->x - a->x) * t;
	r.y = a->y + (b->y - a->y) * t;
	r.z = a->z + (b->z - a->z) * t;
	r.w = a->w + (b->w - a->w) * t;
	r.u = a->u + (b->u - a->u) * t;
	return r;
}

/* Whether b comes before a, by x, then y, z, w and u. */
static bool scr_clip_before(const scr_clip_vertex* b, const scr_clip_vertex* a)
{
	const double bv[5] = {b->x, b->y, b->z, b->w, b->u};
	const double av[5] = {a->x, a->y, a->z, a->w, a->u};
	for (int i = 0; i < 5; ++i)
	{
		if (bv[i] < av[i])
		{
			return true;
		}
		if (av[i] < bv[i])
		{
			return false;
		}
	}
	return false;
}

/* Where the edge from a to b crosses a plane, a and b at signed distances da and db from it. The same end starts the
   interpolation whichever way round the edge is met, so faces that share the edge are cut at the very same point and
   meet with neither gap nor overlap. */
static scr_clip_vertex scr_crossing(const scr_clip_vertex* a, const scr_clip_vertex* b, const double da,
                                    const double db)
{
	if (scr_clip_before(b, a))
	{
		return scr_clip_lerp(b, a, db / (db - da));
	}
	return scr_clip_lerp(a, b, da / (da - db));
}

typedef enum scr_clip_plane
{
	SCR_CLIP_BAND_START,
	SCR_CLIP_BAND_END,
	SCR_CLIP_NEAR,
	SCR_CLIP_RIGHT,
	SCR_CLIP_LEFT,
	SCR_CLIP_TOP,
	SCR_CLIP_BOTTOM
} scr_clip_plane;

/* A vertex's signed distance from the plane, param a band's edge or the near plane's w. */
static double scr_clip_distance(const scr_clip_vertex* v, const scr_clip_plane plane, const double param)
{
	switch (plane)
	{
	case SCR_CLIP_BAND_START: return v->u - param;
	case SCR_CLIP_BAND_END: return param - v->u;
	case SCR_CLIP_NEAR: return v->w - param;
	case SCR_CLIP_RIGHT: return kGuardBand * v->w - v->x;
	case SCR_CLIP_LEFT: return kGuardBand * v->w + v->x;
	case SCR_CLIP_TOP: return kGuardBand * v->w - v->y;
	case SCR_CLIP_BOTTOM: return kGuardBand * v->w + v->y;
	}
	return 0.0;
}

/* Sutherland-Hodgman: the part of a convex polygon where the distance from the plane is not negative. */
static int32_t scr_clip_polygon(const scr_clip_vertex* in, const int32_t count, scr_clip_vertex* out,
                                const scr_clip_plane plane, const double param)
{
	int32_t n = 0;

	for (int32_t i = 0; i < count; ++i)
	{
		const scr_clip_vertex* a = &in[i];
		const scr_clip_vertex* b = &in[i + 1 == count ? 0 : i + 1];
		const double da = scr_clip_distance(a, plane, param);
		const double db = scr_clip_distance(b, plane, param);

		if (da >= 0.0)
		{
			out[n++] = *a;
		}
		if ((da >= 0.0) != (db >= 0.0))
		{
			out[n++] = scr_crossing(a, b, da, db);
		}
	}

	return n;
}

static draw_color scr_to_color(const uint32_t argb)
{
	return draw_color_rgba8(argb >> 16 & 0xFF, argb >> 8 & 0xFF, argb & 0xFF, argb >> 24 & 0xFF);
}

/* The opaque colour the game means by an AARRGGBB value, whatever its alpha byte holds. */
static uint32_t scr_opaque(const uint32_t argb)
{
	return argb | 0xFF000000u;
}

void scr_road_texture_from_row(scr_road_texture* texture, const uint32_t* row, const int32_t width)
{
	texture->count = 0;

	for (int32_t x = 0; x < width && texture->count < SCR_ROAD_TEXTURE_BANDS;)
	{
		const uint32_t colour = scr_opaque(row[x]);
		int32_t end = x + 1;
		while (end < width && scr_opaque(row[end]) == colour)
		{
			++end;
		}
		scr_band* band = &texture->bands[texture->count++];
		band->u0 = (double)x / width;
		band->u1 = (double)end / width;
		band->color = colour;
		x = end;
	}

	/* A road coordinate a hair outside 0 to 1 still finds the colour at its edge. */
	if (texture->count > 0)
	{
		texture->bands[0].u0 = -1.0;
		texture->bands[texture->count - 1].u1 = 2.0;
	}
}

/* ---- The scene --------------------------------------------------------------------------------------------------- */

scr_scene* scr_scene_create(const dd_allocator* alloc)
{
	scr_scene* s = (scr_scene*)dd_alloc(alloc, sizeof(scr_scene));
	if (s == NULL)
	{
		return NULL;
	}

	memset(s, 0, sizeof(*s));
	s->alloc = alloc;
	s->light_dir = scr_v3_normalize(scr_v3_make((double)0.3f, (double)0.8f, (double)0.5f));
	s->ambient_intensity = (double)0.45f;
	s->diffuse_intensity = (double)0.55f;
	s->near_clip_w = 0.01;
	s->world = scr_m4_identity();
	s->view = scr_m4_identity();
	s->proj = scr_m4_identity();
	s->world_view = scr_m4_identity();
	s->world_view_proj = scr_m4_identity();
	s->matrices_dirty = true;
	s->placement = SCR_PLACE_FARTHEST;
	return s;
}

void scr_scene_destroy(scr_scene* s)
{
	if (s == NULL)
	{
		return;
	}

	scr_array_free(s, &s->points, sizeof(scr_pointd));
	scr_array_free(s, &s->pending, sizeof(scr_pending_face));
	scr_array_free(s, &s->commands, sizeof(scr_command));
	scr_array_free(s, &s->parts, sizeof(scr_part));
	scr_array_free(s, &s->part_vertices, sizeof(scr_v3));
	scr_array_free(s, &s->part_planes, sizeof(scr_plane));
	scr_array_free(s, &s->group_order, sizeof(scr_group_pair));
	scr_array_free(s, &s->first, sizeof(uint8_t));
	scr_array_free(s, &s->drawn, sizeof(uint8_t));
	scr_array_free(s, &s->groups, sizeof(scr_group_faces));
	scr_array_free(s, &s->local, sizeof(int32_t));
	scr_array_free(s, &s->edges, sizeof(scr_edge));
	scr_array_free(s, &s->outline, sizeof(ld_pointf));
	dd_free(s->alloc, s, sizeof(scr_scene));
}

void scr_scene_resize(scr_scene* s, const int32_t width, const int32_t height)
{
	s->width = width;
	s->height = height;
}

int32_t scr_scene_width(const scr_scene* s)
{
	return s->width;
}

int32_t scr_scene_height(const scr_scene* s)
{
	return s->height;
}

void scr_scene_begin_frame(scr_scene* s)
{
	s->points.len = 0;
	s->pending.len = 0;
	s->commands.len = 0;
	s->parts.len = 0;
	s->part_vertices.len = 0;
	s->part_planes.len = 0;
	s->in_group = false;
	s->sequence = 0;
	s->next_group = 0;
}

void scr_scene_set_world(scr_scene* s, const scr_m4* m)
{
	s->world = *m;
	s->matrices_dirty = true;
}

void scr_scene_set_view(scr_scene* s, const scr_m4* m)
{
	s->view = *m;
	s->matrices_dirty = true;
}

void scr_scene_set_projection(scr_scene* s, const scr_m4* m)
{
	s->proj = *m;
	s->matrices_dirty = true;

	/* The projection's near plane, so the near-plane clipper matches the frustum: of the view z at ndc z = 0 and at
	   ndc z = 1 (ndc z = m22 + m32 / z, as w = z), the smaller, in either convention. Clip-space w is view-space z, so
	   faces are clipped against w >= zn, a little above it. */
	const double m22 = m->m[2][2];
	const double m32 = m->m[3][2];
	if (fabs(m22) > (double)1e-12f && fabs(1.0 - m22) > 1e-12)
	{
		const double z_at_ndc0 = -m32 / m22;
		const double z_at_ndc1 = m32 / (1.0 - m22);
		const double zn = (z_at_ndc0 < z_at_ndc1) ? z_at_ndc0 : z_at_ndc1;
		s->near_clip_w = zn > 0.0 ? zn * (double)1.001f : (double)0.01f;
	}
}

static void scr_update_combined_matrix(scr_scene* s)
{
	if (s->matrices_dirty)
	{
		s->world_view = scr_m4_multiply(&s->world, &s->view);
		s->world_view_proj = scr_m4_multiply(&s->world_view, &s->proj);
		s->matrices_dirty = false;
	}
}

static scr_v3 scr_to_view(const scr_scene* s, const scr_v3* p)
{
	const double (*m)[4] = s->world_view.m;
	return scr_v3_make(p->x * m[0][0] + p->y * m[1][0] + p->z * m[2][0] + m[3][0],
	                   p->x * m[0][1] + p->y * m[1][1] + p->z * m[2][1] + m[3][1],
	                   p->x * m[0][2] + p->y * m[1][2] + p->z * m[2][2] + m[3][2]);
}

static scr_clip_vertex scr_to_clip(const scr_scene* s, const scr_vertex* v)
{
	const double (*m)[4] = s->world_view_proj.m;
	const double x = v->pos.x;
	const double y = v->pos.y;
	const double z = v->pos.z;
	scr_clip_vertex r;
	r.x = x * m[0][0] + y * m[1][0] + z * m[2][0] + m[3][0];
	r.y = x * m[0][1] + y * m[1][1] + z * m[2][1] + m[3][1];
	r.z = x * m[0][2] + y * m[1][2] + z * m[2][2] + m[3][2];
	r.w = x * m[0][3] + y * m[1][3] + z * m[2][3] + m[3][3];
	r.u = v->tu;
	return r;
}

double scr_scene_view_distance(scr_scene* s, const scr_v3* p)
{
	scr_update_combined_matrix(s);
	return scr_v3_length(scr_to_view(s, p));
}

bool scr_scene_is_eye_across(scr_scene* s, const scr_v3* a, const scr_v3* b, const scr_v3* c, const scr_v3* point)
{
	scr_update_combined_matrix(s);
	const scr_v3 va = scr_to_view(s, a);
	const scr_v3 normal = scr_v3_normalize(
		scr_v3_cross(scr_v3_sub(scr_to_view(s, b), va), scr_v3_sub(scr_to_view(s, c), va)));
	const double point_side = scr_v3_dot(normal, scr_v3_sub(scr_to_view(s, point), va));
	if (fabs(point_side) < kPlaneTolerance)
	{
		return true;
	}

	/* The eye is at the origin of view space. */
	const double eye_side = -scr_v3_dot(normal, va);
	return (eye_side > 0.0) != (point_side > 0.0);
}

static uint32_t scr_scale_channel(const uint32_t c, const double intensity)
{
	int32_t v = (int32_t)((double)c * intensity);
	if (v < 0)
	{
		v = 0;
	}
	if (v > 255)
	{
		v = 255;
	}
	return (uint32_t)v;
}

static uint32_t scr_lit_color(const scr_scene* s, const scr_v3* p0, const scr_v3* p1, const scr_v3* p2,
                              const uint32_t color)
{
	/* The face's normal in object space. */
	const scr_v3 edge1 = scr_v3_sub(*p1, *p0);
	const scr_v3 edge2 = scr_v3_sub(*p2, *p0);
	scr_v3 n = scr_v3_cross(edge1, edge2);
	const double len = scr_v3_length(n);
	if (len < (double)1e-8f)
	{
		return color;
	}
	n = scr_v3_div(n, len);

	/* In world space, by the world matrix's rotation. */
	const double (*w)[4] = s->world.m;
	scr_v3 wn;
	wn.x = n.x * w[0][0] + n.y * w[1][0] + n.z * w[2][0];
	wn.y = n.x * w[0][1] + n.y * w[1][1] + n.z * w[2][1];
	wn.z = n.x * w[0][2] + n.y * w[1][2] + n.z * w[2][2];
	wn = scr_v3_normalize(wn);

	/* A face wound away from the light is lit by the ambient alone. */
	double n_dot_l = scr_v3_dot(wn, s->light_dir);
	if (n_dot_l < 0.0)
	{
		n_dot_l = 0.0;
	}
	double intensity = s->ambient_intensity + s->diffuse_intensity * n_dot_l;
	if (intensity > 1.0)
	{
		intensity = 1.0;
	}

	return scr_xrgb(scr_scale_channel(color >> 16 & 0xFF, intensity), scr_scale_channel(color >> 8 & 0xFF, intensity),
	                scr_scale_channel(color & 0xFF, intensity));
}

static void scr_order_parts(scr_scene* s);

uint32_t scr_scene_begin_group(scr_scene* s, const scr_placement placement)
{
	scr_scene_end_group(s);
	s->in_group = true;
	s->placement = placement;
	s->group = s->next_group++;
	s->group_first = s->pending.len;
	s->group_near = (double)INFINITY;
	s->group_far = 0.0;
	s->solid = false;
	return s->group;
}

uint32_t scr_scene_begin_solid(scr_scene* s, const scr_v3* centre)
{
	const uint32_t group = scr_scene_begin_group(s, SCR_PLACE_FARTHEST);
	scr_update_combined_matrix(s);
	s->solid = true;
	s->solid_centre = scr_to_view(s, centre);
	return group;
}

void scr_scene_order_groups(scr_scene* s, const uint32_t first, const uint32_t second)
{
	if (first != second && scr_array_reserve(s, &s->group_order, s->group_order.len + 1, sizeof(scr_group_pair)))
	{
		scr_group_pair* pair = &((scr_group_pair*)s->group_order.p)[s->group_order.len++];
		pair->first = first;
		pair->second = second;
	}
}

void scr_scene_end_group(scr_scene* s)
{
	if (!s->in_group)
	{
		return;
	}
	s->in_group = false;

	scr_order_parts(s);

	const double key = s->placement == SCR_PLACE_NEAREST ? s->group_near : s->group_far;
	scr_pending_face* pending = scr_pending(s);
	for (size_t i = s->group_first; i < s->pending.len; ++i)
	{
		pending[i].order.group_key = key;
	}

	s->parts.len = 0;
	s->part_vertices.len = 0;
	s->part_planes.len = 0;
}

static scr_face_order scr_place(scr_scene* s, const scr_v3* e0, const scr_v3* e1, const scr_v3* e2)
{
	const double d0 = scr_v3_length(*e0);
	const double d1 = scr_v3_length(*e1);
	const double d2 = scr_v3_length(*e2);
	scr_face_order order;

	if (s->in_group)
	{
		const double ds[3] = {d0, d1, d2};
		for (int i = 0; i < 3; ++i)
		{
			if (ds[i] < s->group_near)
			{
				s->group_near = ds[i];
			}
			if (s->group_far < ds[i])
			{
				s->group_far = ds[i];
			}
		}

		double part_key = kBeforeParts;
		if (s->solid)
		{
			/* Out of a convex solid is away from its centre, whichever way round the face is wound; the eye is at
			   the origin of view space. */
			scr_v3 normal = scr_v3_cross(scr_v3_sub(*e1, *e0), scr_v3_sub(*e2, *e0));
			const scr_v3 face_centre = scr_v3_div(scr_v3_add(scr_v3_add(*e0, *e1), *e2), 3.0);
			if (scr_v3_dot(normal, scr_v3_sub(face_centre, s->solid_centre)) < 0.0)
			{
				normal = scr_v3_scale(normal, -1.0);
			}
			if (scr_v3_dot(normal, *e0) < 0.0)
			{
				part_key = kFacingFaces;
			}
		}

		order.group_key = 0.0;
		order.group = s->group;
		order.part_key = part_key;
		return order;
	}

	double farthest = d0;
	if (farthest < d1)
	{
		farthest = d1;
	}
	if (farthest < d2)
	{
		farthest = d2;
	}
	order.group_key = farthest;
	order.group = s->next_group++;
	order.part_key = 0.0;
	return order;
}

static void scr_add_face(scr_scene* s, const scr_clip_vertex* verts, const int32_t count, const uint32_t color,
                         const scr_face_order* order)
{
	scr_clip_vertex a[kMaxClipVertices];
	scr_clip_vertex b[kMaxClipVertices];

	/* Against w >= near_clip_w: what survives never projects behind the eye. */
	int32_t n = scr_clip_polygon(verts, count, a, SCR_CLIP_NEAR, s->near_clip_w);
	if (n < 3)
	{
		return;
	}

	/* Reversed-Z: past the far plane, ndc z is below 0. */
	bool beyond = true;
	for (int32_t i = 0; i < n && beyond; ++i)
	{
		beyond = a[i].z < 0.0;
	}
	if (beyond)
	{
		return;
	}

	n = scr_clip_polygon(a, n, b, SCR_CLIP_RIGHT, 0.0);
	n = scr_clip_polygon(b, n, a, SCR_CLIP_LEFT, 0.0);
	n = scr_clip_polygon(a, n, b, SCR_CLIP_TOP, 0.0);
	n = scr_clip_polygon(b, n, a, SCR_CLIP_BOTTOM, 0.0);
	if (n < 3)
	{
		return;
	}

	if (!scr_array_reserve(s, &s->points, s->points.len + (size_t)n, sizeof(scr_pointd)) ||
	    !scr_array_reserve(s, &s->pending, s->pending.len + 1, sizeof(scr_pending_face)))
	{
		return;
	}

	const uint32_t first_point = (uint32_t)s->points.len;

	for (int32_t i = 0; i < n; ++i)
	{
		const double inv_w = 1.0 / a[i].w;
		scr_push_point(s, (a[i].x * inv_w + 1.0) * 0.5 * s->width, (1.0 - a[i].y * inv_w) * 0.5 * s->height);
	}

	scr_pending_face* face = &scr_pending(s)[s->pending.len++];
	face->order = *order;
	face->sequence = s->sequence++;
	face->first = first_point;
	face->count = (uint32_t)n;
	face->color = scr_opaque(color);
}

static void scr_add_triangle(scr_scene* s, const scr_vertex* v0, const scr_vertex* v1, const scr_vertex* v2,
                             const scr_road_texture* tex, const scr_face_order* order)
{
	const scr_clip_vertex triangle[3] = {scr_to_clip(s, v0), scr_to_clip(s, v1), scr_to_clip(s, v2)};

	if (tex != NULL && tex->count > 0)
	{
		/* Each run of the texture's colour is a polygon of its own, cut from the triangle where the run starts and
		   ends; a textured road is drawn unlit. */
		for (int32_t i = 0; i < tex->count; ++i)
		{
			const scr_band* band = &tex->bands[i];
			scr_clip_vertex from[kMaxClipVertices];
			scr_clip_vertex to[kMaxClipVertices];
			int32_t n = scr_clip_polygon(triangle, 3, from, SCR_CLIP_BAND_START, band->u0);
			n = scr_clip_polygon(from, n, to, SCR_CLIP_BAND_END, band->u1);
			if (n >= 3)
			{
				scr_add_face(s, to, n, band->color, order);
			}
		}
	}
	else
	{
		scr_add_face(s, triangle, 3, scr_lit_color(s, &v0->pos, &v1->pos, &v2->pos, v0->color), order);
	}
}

void scr_scene_triangles(scr_scene* s, const scr_vertex* verts, const int32_t start_vertex, const int32_t num_triangles,
                         const scr_road_texture* tex)
{
	scr_update_combined_matrix(s);

	for (int32_t i = 0; i < num_triangles; i++)
	{
		const scr_vertex* v0 = &verts[start_vertex + i * 3 + 0];
		const scr_vertex* v1 = &verts[start_vertex + i * 3 + 1];
		const scr_vertex* v2 = &verts[start_vertex + i * 3 + 2];
		const scr_v3 e0 = scr_to_view(s, &v0->pos);
		const scr_v3 e1 = scr_to_view(s, &v1->pos);
		const scr_v3 e2 = scr_to_view(s, &v2->pos);
		const scr_face_order order = scr_place(s, &e0, &e1, &e2);
		scr_add_triangle(s, v0, v1, v2, tex, &order);
	}
}

void scr_scene_indexed_triangles(scr_scene* s, const scr_vertex* verts, const uint32_t* indices,
                                 const int32_t start_index, const int32_t num_triangles, const scr_road_texture* tex)
{
	scr_update_combined_matrix(s);

	for (int32_t i = 0; i < num_triangles; i++)
	{
		const scr_vertex* v0 = &verts[indices[start_index + i * 3 + 0]];
		const scr_vertex* v1 = &verts[indices[start_index + i * 3 + 1]];
		const scr_vertex* v2 = &verts[indices[start_index + i * 3 + 2]];
		const scr_v3 e0 = scr_to_view(s, &v0->pos);
		const scr_v3 e1 = scr_to_view(s, &v1->pos);
		const scr_v3 e2 = scr_to_view(s, &v2->pos);
		const scr_face_order order = scr_place(s, &e0, &e1, &e2);
		scr_add_triangle(s, v0, v1, v2, tex, &order);
	}
}

void scr_scene_convex_part(scr_scene* s, const scr_vertex* verts, const int32_t start_vertex,
                           const int32_t num_triangles)
{
	if (num_triangles <= 0)
	{
		return;
	}

	const size_t vertex_count = (size_t)num_triangles * 3;
	if (!scr_array_reserve(s, &s->parts, s->parts.len + 1, sizeof(scr_part)) ||
	    !scr_array_reserve(s, &s->part_vertices, s->part_vertices.len + vertex_count, sizeof(scr_v3)) ||
	    !scr_array_reserve(s, &s->part_planes, s->part_planes.len + (size_t)num_triangles, sizeof(scr_plane)))
	{
		return;
	}

	/* A part drawn alone is a group of its own, placed as an object is. */
	const bool alone = !s->in_group;
	if (alone)
	{
		scr_scene_begin_group(s, SCR_PLACE_NEAREST);
	}

	scr_update_combined_matrix(s);

	scr_part part;
	part.first_face = s->pending.len;
	part.face_count = 0;
	part.first_vertex = s->part_vertices.len;
	part.vertex_count = vertex_count;
	part.first_plane = s->part_planes.len;
	part.plane_count = 0;

	/* Every face of a convex part looks away from a point inside it, so the centre of its vertices tells each face's
	   outside from its inside whichever way round the face is wound. */
	scr_v3 centre = scr_v3_make(0, 0, 0);
	scr_v3* part_vertices = scr_part_vertices(s);
	for (int32_t i = 0; i < num_triangles * 3; ++i)
	{
		const scr_v3 p = scr_to_view(s, &verts[start_vertex + i].pos);
		part_vertices[s->part_vertices.len++] = p;
		centre = scr_v3_add(centre, p);
	}
	centre = scr_v3_div(centre, (double)part.vertex_count);
	part.distance = scr_v3_length(centre);

	for (int32_t i = 0; i < num_triangles; ++i)
	{
		const scr_v3* e0 = &part_vertices[part.first_vertex + (size_t)i * 3 + 0];
		const scr_v3* e1 = &part_vertices[part.first_vertex + (size_t)i * 3 + 1];
		const scr_v3* e2 = &part_vertices[part.first_vertex + (size_t)i * 3 + 2];
		const scr_face_order order = scr_place(s, e0, e1, e2);

		scr_v3 normal = scr_v3_cross(scr_v3_sub(*e1, *e0), scr_v3_sub(*e2, *e0));
		const double length = scr_v3_length(normal);
		if (length < 1e-12)
		{
			continue;
		}

		normal = scr_v3_div(normal, length);
		const scr_v3 face_centre = scr_v3_div(scr_v3_add(scr_v3_add(*e0, *e1), *e2), 3.0);
		if (scr_v3_dot(normal, scr_v3_sub(face_centre, centre)) < 0.0)
		{
			normal = scr_v3_scale(normal, -1.0);
		}
		scr_plane* plane = &scr_part_planes(s)[s->part_planes.len++];
		plane->normal = normal;
		plane->offset = scr_v3_dot(normal, *e0);

		/* The eye is at the origin of view space: a face it is not in front of is turned away. */
		if (scr_v3_dot(normal, *e0) >= 0.0)
		{
			continue;
		}

		scr_add_triangle(s, &verts[start_vertex + i * 3 + 0], &verts[start_vertex + i * 3 + 1],
		                 &verts[start_vertex + i * 3 + 2], NULL, &order);
	}

	part.face_count = s->pending.len - part.first_face;
	part.plane_count = s->part_planes.len - part.first_plane;
	scr_parts(s)[s->parts.len++] = part;

	if (alone)
	{
		scr_scene_end_group(s);
	}
}

/* Whether a face plane of a has all of b on its outer side, and if so, in a_first, whether a is drawn first: a ray
   from the eye crosses the plane once, so the part on the eye's side may hide the other but never the reverse. */
static bool scr_separated(const scr_scene* s, const scr_part* a, const scr_part* b, bool* a_first)
{
	const scr_plane* planes = scr_part_planes(s);
	const scr_v3* vertices = scr_part_vertices(s);

	for (size_t i = 0; i < a->plane_count; ++i)
	{
		const scr_plane* plane = &planes[a->first_plane + i];
		bool outside = true;

		for (size_t v = 0; v < b->vertex_count && outside; ++v)
		{
			outside = scr_v3_dot(plane->normal, vertices[b->first_vertex + v]) - plane->offset > -kPlaneTolerance;
		}

		if (outside)
		{
			/* The eye, at the origin, is on b's side: a is behind the plane. */
			*a_first = -plane->offset > 0.0;
			return true;
		}
	}

	return false;
}

static void scr_order_parts(scr_scene* s)
{
	const size_t count = s->parts.len;
	if (count == 0)
	{
		return;
	}

	size_t cells;
	if (!dd_mul_size(count, count, &cells) || !scr_array_reserve(s, &s->first, cells, 1) ||
	    !scr_array_reserve(s, &s->drawn, count, 1))
	{
		return;
	}

	const scr_part* parts = scr_parts(s);

	/* first[a * count + b]: part a is drawn before part b. */
	uint8_t* first = (uint8_t*)s->first.p;
	memset(first, 0, cells);

	for (size_t a = 0; a < count; ++a)
	{
		for (size_t b = a + 1; b < count; ++b)
		{
			bool a_first = false;
			bool b_first = false;

			if (!scr_separated(s, &parts[a], &parts[b], &a_first))
			{
				/* Parts no face separates are drawn the farther first. */
				a_first = scr_separated(s, &parts[b], &parts[a], &b_first) ? !b_first
				                                                           : parts[a].distance >= parts[b].distance;
			}

			first[a_first ? a * count + b : b * count + a] = 1;
		}
	}

	/* Each turn draws, of the parts that nothing still waiting must precede, the farthest; parts that each must
	   precede another all round are drawn the farthest first. */
	uint8_t* drawn = (uint8_t*)s->drawn.p;
	memset(drawn, 0, count);
	scr_pending_face* pending = scr_pending(s);

	for (size_t rank = 0; rank < count; ++rank)
	{
		size_t next = count;
		size_t farthest = count;

		for (size_t candidate = 0; candidate < count; ++candidate)
		{
			if (drawn[candidate])
			{
				continue;
			}

			if (farthest == count || parts[candidate].distance > parts[farthest].distance)
			{
				farthest = candidate;
			}

			bool waiting = false;
			for (size_t other = 0; other < count && !waiting; ++other)
			{
				waiting = other != candidate && !drawn[other] && first[other * count + candidate];
			}

			if (!waiting && (next == count || parts[candidate].distance > parts[next].distance))
			{
				next = candidate;
			}
		}

		if (next == count)
		{
			next = farthest;
		}
		drawn[next] = 1;

		const scr_part* part = &parts[next];
		for (size_t i = part->first_face; i < part->first_face + part->face_count; ++i)
		{
			pending[i].order.part_key = -(double)rank;
		}
	}
}

static bool scr_edge_less(const scr_edge* a, const scr_edge* b)
{
	return a->first != b->first ? a->first < b->first : a->second < b->second;
}

/* Whether face a is drawn before face b within a group. */
static bool scr_face_before(const scr_pending_face* a, const scr_pending_face* b)
{
	if (a->order.part_key != b->order.part_key)
	{
		return a->order.part_key > b->order.part_key;
	}
	return a->sequence < b->sequence;
}

/* An insertion sort: a group's faces come nearly in order, and every key is distinct, so the order is unique. */
static void scr_sort_faces(scr_pending_face* faces, const size_t count)
{
	for (size_t i = 1; i < count; ++i)
	{
		const scr_pending_face face = faces[i];
		size_t j = i;
		while (j > 0 && scr_face_before(&face, &faces[j - 1]))
		{
			faces[j] = faces[j - 1];
			--j;
		}
		faces[j] = face;
	}
}

static void scr_sort_edges(scr_edge* edges, const size_t count)
{
	for (size_t i = 1; i < count; ++i)
	{
		const scr_edge edge = edges[i];
		size_t j = i;
		while (j > 0 && scr_edge_less(&edge, &edges[j - 1]))
		{
			edges[j] = edges[j - 1];
			--j;
		}
		edges[j] = edge;
	}
}

static void scr_flush(scr_scene* s)
{
	scr_scene_end_group(s);

	if (s->pending.len == 0)
	{
		s->group_order.len = 0;
		return;
	}

	scr_pending_face* pending = scr_pending(s);
	const uint32_t first_group = pending[0].order.group;
	const size_t local_count = (size_t)(pending[s->pending.len - 1].order.group - first_group) + 1;

	/* At most one group for each face. */
	if (!scr_array_reserve(s, &s->groups, s->pending.len, sizeof(scr_group_faces)) ||
	    !scr_array_reserve(s, &s->local, local_count, sizeof(int32_t)) ||
	    !scr_array_reserve(s, &s->edges, s->group_order.len, sizeof(scr_edge)) ||
	    !scr_array_reserve(s, &s->commands, s->commands.len + s->pending.len, sizeof(scr_command)))
	{
		s->pending.len = 0;
		s->group_order.len = 0;
		return;
	}

	scr_group_faces* groups = (scr_group_faces*)s->groups.p;
	int32_t* local = (int32_t*)s->local.p;
	scr_edge* edges = (scr_edge*)s->edges.p;
	size_t group_count = 0;
	size_t edge_count = 0;

	for (size_t i = 0; i < local_count; ++i)
	{
		local[i] = -1;
	}

	for (size_t i = 0; i < s->pending.len; ++i)
	{
		const scr_face_order* order = &pending[i].order;
		if (i == 0 || order->group != pending[i - 1].order.group)
		{
			local[order->group - first_group] = (int32_t)group_count;
			scr_group_faces* g = &groups[group_count++];
			g->key = order->group_key;
			g->first = i;
			g->count = 0;
			g->waiting = 0;
			g->ready = false;
			g->drawn = false;
		}
		++groups[group_count - 1].count;
	}

	/* The groups ordered against one another, as their first and second. */
	const scr_group_pair* pairs = (const scr_group_pair*)s->group_order.p;
	for (size_t i = 0; i < s->group_order.len; ++i)
	{
		const uint32_t first = pairs[i].first;
		const uint32_t second = pairs[i].second;
		if (first < first_group || second < first_group)
		{
			continue;
		}
		if (first - first_group >= local_count || second - first_group >= local_count)
		{
			continue;
		}
		const int32_t from = local[first - first_group];
		const int32_t to = local[second - first_group];
		if (from < 0 || to < 0)
		{
			continue;
		}
		edges[edge_count].first = from;
		edges[edge_count].second = to;
		++edge_count;
		++groups[to].waiting;
	}
	scr_sort_edges(edges, edge_count);
	s->group_order.len = 0;

	/* Each turn draws the farthest group that no group still to come must precede; groups that must each come before
	   another all round are drawn the farthest first. Groups at the same distance keep the order drawn. */
	for (size_t g = 0; g < group_count; ++g)
	{
		groups[g].ready = groups[g].waiting == 0;
	}

	for (size_t drawn_count = 0; drawn_count < group_count;)
	{
		int32_t g = -1;

		for (size_t candidate = 0; candidate < group_count; ++candidate)
		{
			if (groups[candidate].ready && !groups[candidate].drawn && (g < 0 || groups[candidate].key > groups[g].key))
			{
				g = (int32_t)candidate;
			}
		}

		if (g < 0)
		{
			for (size_t candidate = 0; candidate < group_count; ++candidate)
			{
				if (!groups[candidate].drawn && (g < 0 || groups[candidate].key > groups[g].key))
				{
					g = (int32_t)candidate;
				}
			}
		}

		scr_group_faces* group = &groups[g];
		group->drawn = true;
		++drawn_count;

		scr_pending_face* faces = &pending[group->first];
		scr_sort_faces(faces, group->count);

		for (size_t i = 0; i < group->count; ++i)
		{
			scr_command* c = &scr_commands(s)[s->commands.len++];
			c->polygon = true;
			c->color = faces[i].color;
			c->first = faces[i].first;
			c->count = faces[i].count;
			memset(&c->rect, 0, sizeof(c->rect));
		}

		/* The edges from g, sorted by their first. */
		size_t lo = 0;
		size_t hi = edge_count;
		while (lo < hi)
		{
			const size_t mid = lo + (hi - lo) / 2;
			if (edges[mid].first < g)
			{
				lo = mid + 1;
			}
			else
			{
				hi = mid;
			}
		}
		for (size_t e = lo; e < edge_count && edges[e].first == g; ++e)
		{
			scr_group_faces* after = &groups[edges[e].second];
			if (after->waiting > 0 && --after->waiting == 0 && !after->drawn)
			{
				after->ready = true;
			}
		}
	}

	s->pending.len = 0;
}

static void scr_add_rect(scr_scene* s, const int32_t left, const int32_t top, const int32_t right, const int32_t bottom,
                         const uint32_t color)
{
	scr_command c;
	c.polygon = false;
	c.color = color;
	c.first = 0;
	c.count = 0;
	c.rect.left = left;
	c.rect.top = top;
	c.rect.right = right;
	c.rect.bottom = bottom;
	scr_push_command(s, &c);
}

void scr_scene_triangle_fan(scr_scene* s, const scr_point* pts, const int32_t num_points, const uint32_t color)
{
	if (num_points < 3)
	{
		return;
	}
	scr_flush(s);

	/* Each triangle of the fan is drawn, so a polygon that is not convex covers what the fan always has. */
	for (int32_t i = 1; i < num_points - 1; i++)
	{
		if (!scr_array_reserve(s, &s->points, s->points.len + 3, sizeof(scr_pointd)))
		{
			return;
		}
		const uint32_t first_point = (uint32_t)s->points.len;
		scr_push_point(s, pts[0].x, pts[0].y);
		scr_push_point(s, pts[i].x, pts[i].y);
		scr_push_point(s, pts[i + 1].x, pts[i + 1].y);

		scr_command c;
		c.polygon = true;
		c.color = scr_opaque(color);
		c.first = first_point;
		c.count = 3;
		memset(&c.rect, 0, sizeof(c.rect));
		scr_push_command(s, &c);
	}
}

static int32_t scr_clamp_i32(const int32_t v, const int32_t lo, const int32_t hi)
{
	const int32_t m = v < hi ? v : hi;
	return m > lo ? m : lo;
}

void scr_scene_fill_rect(scr_scene* s, int32_t x1, int32_t y1, int32_t x2, int32_t y2, const uint32_t color)
{
	scr_flush(s);

	x1 = scr_clamp_i32(x1, 0, s->width - 1);
	x2 = scr_clamp_i32(x2, 0, s->width - 1);
	y1 = scr_clamp_i32(y1, 0, s->height - 1);
	y2 = scr_clamp_i32(y2, 0, s->height - 1);

	if (x1 <= x2 && y1 <= y2)
	{
		scr_add_rect(s, x1, y1, x2 + 1, y2 + 1, scr_opaque(color));
	}
}

void scr_scene_blend_rect(scr_scene* s, int32_t x1, int32_t y1, int32_t x2, int32_t y2, const uint32_t color,
                          const uint8_t opacity)
{
	if (s->width <= 0 || s->height <= 0 || x1 > x2 || y1 > y2 || opacity == 0)
	{
		return;
	}

	scr_flush(s);

	x1 = scr_clamp_i32(x1, 0, s->width - 1);
	x2 = scr_clamp_i32(x2, 0, s->width - 1);
	y1 = scr_clamp_i32(y1, 0, s->height - 1);
	y2 = scr_clamp_i32(y2, 0, s->height - 1);

	scr_add_rect(s, x1, y1, x2 + 1, y2 + 1, (color & 0x00FFFFFFu) | (uint32_t)opacity << 24);
}

void scr_scene_draw(scr_scene* s, draw_recorder* rec, const int32_t x, const int32_t y)
{
	scr_flush(s);

	const scr_command* commands = scr_commands(s);
	const scr_pointd* points = scr_points(s);

	for (size_t i = 0; i < s->commands.len; ++i)
	{
		const scr_command* command = &commands[i];
		const draw_color colour = scr_to_color(command->color);

		if (command->polygon)
		{
			if (!scr_array_reserve(s, &s->outline, command->count, sizeof(ld_pointf)))
			{
				continue;
			}
			ld_pointf* outline = (ld_pointf*)s->outline.p;
			for (uint32_t p = 0; p < command->count; ++p)
			{
				outline[p].x = (float)(points[command->first + p].x + x);
				outline[p].y = (float)(points[command->first + p].y + y);
			}

			draw_polygon_style style;
			memset(&style, 0, sizeof(style));
			style.fill = draw_paint_solid(colour);
			style.crisp = true;
			draw_pointf_view view;
			view.p = outline;
			view.len = command->count;
			draw_list_polygon(rec, view, &style);
		}
		else
		{
			ld_rect r = command->rect;
			r.left += x;
			r.right += x;
			r.top += y;
			r.bottom += y;
			draw_list_fill_rect(rec, r, colour);
		}
	}
}

/* ---- Text -------------------------------------------------------------------------------------------------------- */

/* font8x8_basic: an 8x8 font for U+0000 to U+007F, basic Latin. */
static const uint8_t font8x8[128][8] = {
	{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /* U+0000 (nul) */
	{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /* U+0001 */
	{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /* U+0002 */
	{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /* U+0003 */
	{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /* U+0004 */
	{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /* U+0005 */
	{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /* U+0006 */
	{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /* U+0007 */
	{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /* U+0008 */
	{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /* U+0009 */
	{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /* U+000A */
	{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /* U+000B */
	{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /* U+000C */
	{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /* U+000D */
	{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /* U+000E */
	{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /* U+000F */
	{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /* U+0010 */
	{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /* U+0011 */
	{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /* U+0012 */
	{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /* U+0013 */
	{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /* U+0014 */
	{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /* U+0015 */
	{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /* U+0016 */
	{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /* U+0017 */
	{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /* U+0018 */
	{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /* U+0019 */
	{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /* U+001A */
	{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /* U+001B */
	{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /* U+001C */
	{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /* U+001D */
	{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /* U+001E */
	{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /* U+001F */
	{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /* U+0020 (space) */
	{0x18, 0x3C, 0x3C, 0x18, 0x18, 0x00, 0x18, 0x00}, /* U+0021 (!) */
	{0x36, 0x36, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /* U+0022 (") */
	{0x36, 0x36, 0x7F, 0x36, 0x7F, 0x36, 0x36, 0x00}, /* U+0023 (#) */
	{0x0C, 0x3E, 0x03, 0x1E, 0x30, 0x1F, 0x0C, 0x00}, /* U+0024 ($) */
	{0x00, 0x63, 0x33, 0x18, 0x0C, 0x66, 0x63, 0x00}, /* U+0025 (%) */
	{0x1C, 0x36, 0x1C, 0x6E, 0x3B, 0x33, 0x6E, 0x00}, /* U+0026 (&) */
	{0x06, 0x06, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00}, /* U+0027 (') */
	{0x18, 0x0C, 0x06, 0x06, 0x06, 0x0C, 0x18, 0x00}, /* U+0028 (() */
	{0x06, 0x0C, 0x18, 0x18, 0x18, 0x0C, 0x06, 0x00}, /* U+0029 ()) */
	{0x00, 0x66, 0x3C, 0xFF, 0x3C, 0x66, 0x00, 0x00}, /* U+002A (*) */
	{0x00, 0x0C, 0x0C, 0x3F, 0x0C, 0x0C, 0x00, 0x00}, /* U+002B (+) */
	{0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C, 0x06}, /* U+002C (,) */
	{0x00, 0x00, 0x00, 0x3F, 0x00, 0x00, 0x00, 0x00}, /* U+002D (-) */
	{0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C, 0x00}, /* U+002E (.) */
	{0x60, 0x30, 0x18, 0x0C, 0x06, 0x03, 0x01, 0x00}, /* U+002F (/) */
	{0x3E, 0x63, 0x73, 0x7B, 0x6F, 0x67, 0x3E, 0x00}, /* U+0030 (0) */
	{0x0C, 0x0E, 0x0C, 0x0C, 0x0C, 0x0C, 0x3F, 0x00}, /* U+0031 (1) */
	{0x1E, 0x33, 0x30, 0x1C, 0x06, 0x33, 0x3F, 0x00}, /* U+0032 (2) */
	{0x1E, 0x33, 0x30, 0x1C, 0x30, 0x33, 0x1E, 0x00}, /* U+0033 (3) */
	{0x38, 0x3C, 0x36, 0x33, 0x7F, 0x30, 0x78, 0x00}, /* U+0034 (4) */
	{0x3F, 0x03, 0x1F, 0x30, 0x30, 0x33, 0x1E, 0x00}, /* U+0035 (5) */
	{0x1C, 0x06, 0x03, 0x1F, 0x33, 0x33, 0x1E, 0x00}, /* U+0036 (6) */
	{0x3F, 0x33, 0x30, 0x18, 0x0C, 0x0C, 0x0C, 0x00}, /* U+0037 (7) */
	{0x1E, 0x33, 0x33, 0x1E, 0x33, 0x33, 0x1E, 0x00}, /* U+0038 (8) */
	{0x1E, 0x33, 0x33, 0x3E, 0x30, 0x18, 0x0E, 0x00}, /* U+0039 (9) */
	{0x00, 0x0C, 0x0C, 0x00, 0x00, 0x0C, 0x0C, 0x00}, /* U+003A (:) */
	{0x00, 0x0C, 0x0C, 0x00, 0x00, 0x0C, 0x0C, 0x06}, /* U+003B (;) */
	{0x18, 0x0C, 0x06, 0x03, 0x06, 0x0C, 0x18, 0x00}, /* U+003C (<) */
	{0x00, 0x00, 0x3F, 0x00, 0x00, 0x3F, 0x00, 0x00}, /* U+003D (=) */
	{0x06, 0x0C, 0x18, 0x30, 0x18, 0x0C, 0x06, 0x00}, /* U+003E (>) */
	{0x1E, 0x33, 0x30, 0x18, 0x0C, 0x00, 0x0C, 0x00}, /* U+003F (?) */
	{0x3E, 0x63, 0x7B, 0x7B, 0x7B, 0x03, 0x1E, 0x00}, /* U+0040 (@) */
	{0x0C, 0x1E, 0x33, 0x33, 0x3F, 0x33, 0x33, 0x00}, /* U+0041 (A) */
	{0x3F, 0x66, 0x66, 0x3E, 0x66, 0x66, 0x3F, 0x00}, /* U+0042 (B) */
	{0x3C, 0x66, 0x03, 0x03, 0x03, 0x66, 0x3C, 0x00}, /* U+0043 (C) */
	{0x1F, 0x36, 0x66, 0x66, 0x66, 0x36, 0x1F, 0x00}, /* U+0044 (D) */
	{0x7F, 0x46, 0x16, 0x1E, 0x16, 0x46, 0x7F, 0x00}, /* U+0045 (E) */
	{0x7F, 0x46, 0x16, 0x1E, 0x16, 0x06, 0x0F, 0x00}, /* U+0046 (F) */
	{0x3C, 0x66, 0x03, 0x03, 0x73, 0x66, 0x7C, 0x00}, /* U+0047 (G) */
	{0x33, 0x33, 0x33, 0x3F, 0x33, 0x33, 0x33, 0x00}, /* U+0048 (H) */
	{0x1E, 0x0C, 0x0C, 0x0C, 0x0C, 0x0C, 0x1E, 0x00}, /* U+0049 (I) */
	{0x78, 0x30, 0x30, 0x30, 0x33, 0x33, 0x1E, 0x00}, /* U+004A (J) */
	{0x67, 0x66, 0x36, 0x1E, 0x36, 0x66, 0x67, 0x00}, /* U+004B (K) */
	{0x0F, 0x06, 0x06, 0x06, 0x46, 0x66, 0x7F, 0x00}, /* U+004C (L) */
	{0x63, 0x77, 0x7F, 0x7F, 0x6B, 0x63, 0x63, 0x00}, /* U+004D (M) */
	{0x63, 0x67, 0x6F, 0x7B, 0x73, 0x63, 0x63, 0x00}, /* U+004E (N) */
	{0x1C, 0x36, 0x63, 0x63, 0x63, 0x36, 0x1C, 0x00}, /* U+004F (O) */
	{0x3F, 0x66, 0x66, 0x3E, 0x06, 0x06, 0x0F, 0x00}, /* U+0050 (P) */
	{0x1E, 0x33, 0x33, 0x33, 0x3B, 0x1E, 0x38, 0x00}, /* U+0051 (Q) */
	{0x3F, 0x66, 0x66, 0x3E, 0x36, 0x66, 0x67, 0x00}, /* U+0052 (R) */
	{0x1E, 0x33, 0x07, 0x0E, 0x38, 0x33, 0x1E, 0x00}, /* U+0053 (S) */
	{0x3F, 0x2D, 0x0C, 0x0C, 0x0C, 0x0C, 0x1E, 0x00}, /* U+0054 (T) */
	{0x33, 0x33, 0x33, 0x33, 0x33, 0x33, 0x3F, 0x00}, /* U+0055 (U) */
	{0x33, 0x33, 0x33, 0x33, 0x33, 0x1E, 0x0C, 0x00}, /* U+0056 (V) */
	{0x63, 0x63, 0x63, 0x6B, 0x7F, 0x77, 0x63, 0x00}, /* U+0057 (W) */
	{0x63, 0x63, 0x36, 0x1C, 0x1C, 0x36, 0x63, 0x00}, /* U+0058 (X) */
	{0x33, 0x33, 0x33, 0x1E, 0x0C, 0x0C, 0x1E, 0x00}, /* U+0059 (Y) */
	{0x7F, 0x63, 0x31, 0x18, 0x4C, 0x66, 0x7F, 0x00}, /* U+005A (Z) */
	{0x1E, 0x06, 0x06, 0x06, 0x06, 0x06, 0x1E, 0x00}, /* U+005B ([) */
	{0x03, 0x06, 0x0C, 0x18, 0x30, 0x60, 0x40, 0x00}, /* U+005C (\) */
	{0x1E, 0x18, 0x18, 0x18, 0x18, 0x18, 0x1E, 0x00}, /* U+005D (]) */
	{0x08, 0x1C, 0x36, 0x63, 0x00, 0x00, 0x00, 0x00}, /* U+005E (^) */
	{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF}, /* U+005F (_) */
	{0x0C, 0x0C, 0x18, 0x00, 0x00, 0x00, 0x00, 0x00}, /* U+0060 (`) */
	{0x00, 0x00, 0x1E, 0x30, 0x3E, 0x33, 0x6E, 0x00}, /* U+0061 (a) */
	{0x07, 0x06, 0x06, 0x3E, 0x66, 0x66, 0x3B, 0x00}, /* U+0062 (b) */
	{0x00, 0x00, 0x1E, 0x33, 0x03, 0x33, 0x1E, 0x00}, /* U+0063 (c) */
	{0x38, 0x30, 0x30, 0x3e, 0x33, 0x33, 0x6E, 0x00}, /* U+0064 (d) */
	{0x00, 0x00, 0x1E, 0x33, 0x3f, 0x03, 0x1E, 0x00}, /* U+0065 (e) */
	{0x1C, 0x36, 0x06, 0x0f, 0x06, 0x06, 0x0F, 0x00}, /* U+0066 (f) */
	{0x00, 0x00, 0x6E, 0x33, 0x33, 0x3E, 0x30, 0x1F}, /* U+0067 (g) */
	{0x07, 0x06, 0x36, 0x6E, 0x66, 0x66, 0x67, 0x00}, /* U+0068 (h) */
	{0x0C, 0x00, 0x0E, 0x0C, 0x0C, 0x0C, 0x1E, 0x00}, /* U+0069 (i) */
	{0x30, 0x00, 0x30, 0x30, 0x30, 0x33, 0x33, 0x1E}, /* U+006A (j) */
	{0x07, 0x06, 0x66, 0x36, 0x1E, 0x36, 0x67, 0x00}, /* U+006B (k) */
	{0x0E, 0x0C, 0x0C, 0x0C, 0x0C, 0x0C, 0x1E, 0x00}, /* U+006C (l) */
	{0x00, 0x00, 0x33, 0x7F, 0x7F, 0x6B, 0x63, 0x00}, /* U+006D (m) */
	{0x00, 0x00, 0x1F, 0x33, 0x33, 0x33, 0x33, 0x00}, /* U+006E (n) */
	{0x00, 0x00, 0x1E, 0x33, 0x33, 0x33, 0x1E, 0x00}, /* U+006F (o) */
	{0x00, 0x00, 0x3B, 0x66, 0x66, 0x3E, 0x06, 0x0F}, /* U+0070 (p) */
	{0x00, 0x00, 0x6E, 0x33, 0x33, 0x3E, 0x30, 0x78}, /* U+0071 (q) */
	{0x00, 0x00, 0x3B, 0x6E, 0x66, 0x06, 0x0F, 0x00}, /* U+0072 (r) */
	{0x00, 0x00, 0x3E, 0x03, 0x1E, 0x30, 0x1F, 0x00}, /* U+0073 (s) */
	{0x08, 0x0C, 0x3E, 0x0C, 0x0C, 0x2C, 0x18, 0x00}, /* U+0074 (t) */
	{0x00, 0x00, 0x33, 0x33, 0x33, 0x33, 0x6E, 0x00}, /* U+0075 (u) */
	{0x00, 0x00, 0x33, 0x33, 0x33, 0x1E, 0x0C, 0x00}, /* U+0076 (v) */
	{0x00, 0x00, 0x63, 0x6B, 0x7F, 0x7F, 0x36, 0x00}, /* U+0077 (w) */
	{0x00, 0x00, 0x63, 0x36, 0x1C, 0x36, 0x63, 0x00}, /* U+0078 (x) */
	{0x00, 0x00, 0x33, 0x33, 0x33, 0x3E, 0x30, 0x1F}, /* U+0079 (y) */
	{0x00, 0x00, 0x3F, 0x19, 0x0C, 0x26, 0x3F, 0x00}, /* U+007A (z) */
	{0x38, 0x0C, 0x0C, 0x07, 0x0C, 0x0C, 0x38, 0x00}, /* U+007B ({) */
	{0x18, 0x18, 0x18, 0x00, 0x18, 0x18, 0x18, 0x00}, /* U+007C (|) */
	{0x07, 0x0C, 0x0C, 0x38, 0x0C, 0x0C, 0x07, 0x00}, /* U+007D (}) */
	{0x6E, 0x3B, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /* U+007E (~) */
	{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}  /* U+007F */
};

static void scr_draw_text(scr_scene* s, const int32_t x, const int32_t y, const dd_string text, const uint32_t color,
                          const int32_t scale)
{
	scr_flush(s);

	const uint32_t colour = scr_opaque(color);
	int32_t cx = x;

	for (size_t i = 0; i < text.len; ++i)
	{
		const uint8_t ch = text.p[i];
		const uint8_t* glyph = font8x8[ch < 128 ? ch : 0];

		/* Each run of lit pixels along a glyph's row is one rectangle. */
		for (int32_t row = 0; row < 8; row++)
		{
			const uint32_t bits = glyph[row];
			for (int32_t col = 0; col < 8;)
			{
				if (!(bits & 1u << col))
				{
					++col;
					continue;
				}

				int32_t end = col + 1;
				while (end < 8 && (bits & 1u << end))
				{
					++end;
				}

				const int32_t top = y + row * scale;
				scr_add_rect(s, cx + col * scale, top, cx + end * scale, top + scale, colour);
				col = end;
			}
		}

		cx += 8 * scale;
	}
}

void scr_scene_text(scr_scene* s, const int32_t x, const int32_t y, const dd_string text, const uint32_t color,
                    const int32_t scale)
{
	scr_draw_text(s, x, y, text, color, scale);
}

void scr_scene_text_centered(scr_scene* s, const int32_t y, const dd_string text, const uint32_t color,
                             const int32_t scale)
{
	const int32_t text_width = (int32_t)text.len * 8 * scale;
	scr_draw_text(s, (s->width - text_width) / 2, y, text, color, scale);
}
