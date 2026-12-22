/* The level's terrain as GPU buffers, and the vertex stage in C (#356; step 2
 * of the GPU terrain trial, docs/terrain-gpu.md). Nothing in the game calls
 * this yet.
 *
 * A level's sectors, as func_800258F0 (src/game/env_hand.c) reads them,
 * become two vertex buffers (high-poly, HP; low-poly, LP) and one index
 * buffer. The vertices are in level coordinates, so a draw needs no constants
 * of its sector. Each sector keeps its own range in every buffer, so a frame
 * copies the visible sectors' indices, and a sector whose geometry the game
 * animates is decoded again on its own (terrain_mesh_refill).
 *
 * Plain C for every target: no GL, no allocation, no assumption about the
 * size of a pointer. Level data is read by its game addresses, each checked
 * against the block the caller names. A malformed sector gets empty ranges
 * and is marked TERRAIN_SEC_BAD (the game's own code still draws it).
 *
 * Units: HP units, the high-poly transform's (g_Camera's position >> 2). LP
 * vertices are scaled to them. */
#ifndef PSX_TERRAIN_H
#define PSX_TERRAIN_H

#include <stddef.h>
#include <stdint.h>

/* ---- the level's data ---- */

/* mem holds size bytes, the first at game address addr: what the game's
 * 32-bit pointer slots hold for it (P32_ENC(mem), the offset in the offset
 * model). sectors is the game address of the table of sector addresses
 * (g_Environment.m_SectorPointer), count its length, tiles the number of
 * textures (m_TextureCount). */
typedef struct {
  const uint8_t *mem;
  uint32_t addr, size;
  uint32_t sectors, count;
  uint32_t tiles;
} TerrainLevel;

/* ---- the buffers ---- */

/* An HP vertex, 32 bytes. Four a quad, three a triangle: a face's vertices
 * are its own, since its centroid decides its slot, band and fog row. */
typedef struct {
  float pos[3];       /* level coordinates: whole numbers under 2^18 */
  uint8_t near_c[3];  /* the colour up close */
  uint8_t bias;       /* OT slots added to the face's (0..28) */
  uint8_t far_c[3];   /* the colour at the far end of the fade */
  uint8_t nofade;     /* 0, or 255: no fog and no fade */
  int16_t centre[3];  /* from pos to the face's centroid */
  uint8_t tile;       /* the texture, 0..127 (0 in an untextured face) */
  uint8_t nosub;      /* 0, or 255: the game never cuts this face up */
  uint16_t uv[2];     /* the corner in its 32x32 tile, 0 or 31 a side; the
                         renderer adds the tile's place in its atlas */
} TerrainHpVertex;

/* An LP vertex, 24 bytes: untextured, one colour, fog already in it. */
typedef struct {
  float pos[3];
  uint8_t c[3];
  uint8_t bias;       /* OT slots added, in eights (0..31: 0..248 slots) */
  int16_t centre[3];
  uint8_t near_bias;  /* the face's own shift of the LP's near limit, in
                         eights of a slot's depth (0..31) */
  uint8_t pad;
} TerrainLpVertex;

/* The draws: one program and one cull setting each. */
enum {
  TERRAIN_HP_TEX,     /* textured, back faces culled */
  TERRAIN_HP_TEX_2S,  /* textured, double-sided */
  TERRAIN_HP_FLAT,    /* no texture */
  TERRAIN_HP_FLAT_2S,
  TERRAIN_LP,
  TERRAIN_LP_2S,
  TERRAIN_CLASSES
};
#define TERRAIN_CLASS_IS_LP(k) ((k) >= TERRAIN_LP)

typedef struct {
  uint32_t first, count;
} TerrainRange;

enum {
  TERRAIN_SEC_NO_LP = 1,     /* the game never draws its LP */
  TERRAIN_SEC_NO_HP = 2,     /* ... its HP */
  TERRAIN_SEC_ALWAYS_LP = 4, /* its LP at any distance */
  TERRAIN_SEC_BAD = 8        /* malformed: nothing decoded */
};

typedef struct {
  uint16_t sphere[3], radius; /* the bounding sphere, as the game stores it */
  uint32_t flags;             /* TERRAIN_SEC_* */
  uint32_t face_flags;        /* its first face's byte in the game's table of
                                 drawn faces (D_8006FCF4 + this) */
  TerrainRange hp, lp;        /* its vertices */
  TerrainRange idx[TERRAIN_CLASSES]; /* its indices */
  TerrainRange hp_semi, lp_semi;     /* its semi-transparent faces, in
                                        TerrainMesh.semi: left to the CPU */
} TerrainSector;

/* The caller owns every array. The indices of an HP class count from hp[0],
 * those of an LP class from lp[0]. Triangles run clockwise on the screen when
 * they face the camera (glFrontFace(GL_CW)). A quad is cut along the diagonal
 * the PS1 cuts it. */
typedef struct {
  TerrainHpVertex *hp;
  TerrainLpVertex *lp;
  uint16_t *idx;
  uint8_t *semi; /* face numbers in their sector */
  TerrainSector *sec;
} TerrainMesh;

typedef struct {
  uint32_t sectors, bad;
  uint32_t hp_verts, lp_verts, indices, semi; /* the arrays' lengths */
  uint32_t faces[TERRAIN_CLASSES];
  uint32_t quads[TERRAIN_CLASSES]; /* ... of which quads */
  uint32_t hp_semi, lp_semi;
} TerrainCounts;

enum {
  TERRAIN_OK,
  TERRAIN_BAD_TABLE, /* the sector table is not in the block */
  TERRAIN_TOO_BIG,   /* over 65,536 vertices in one buffer */
  TERRAIN_NO_ROOM,   /* the caller's arrays are too short */
  TERRAIN_CHANGED    /* refill: the sector's shape is not what was built */
};

/* The lengths the arrays need. */
int terrain_mesh_count(const TerrainLevel *lv, TerrainCounts *n);
/* Fills the arrays. n: their lengths, from terrain_mesh_count. */
int terrain_mesh_build(const TerrainLevel *lv, const TerrainCounts *n, TerrainMesh *m);
/* Decodes sector i again, into hp (its sec[i].hp.count vertices) and lp
 * (sec[i].lp.count), either NULL to leave out. For the animated sectors: the
 * vertices land in the same order, so the indices stay. */
int terrain_mesh_refill(const TerrainLevel *lv, const TerrainMesh *m, uint32_t i, TerrainHpVertex *hp,
                        TerrainLpVertex *lp);

/* ---- the vertex stage ---- */

/* What the game's projection is made from. */
typedef struct {
  int16_t r[3][3];  /* g_Camera.m_ProjectionMatrix */
  float pos[3];     /* the camera, HP units: g_Camera.m_Position / 4 (whole
                       numbers to get the game's own integers) */
  float ofx, ofy, h;    /* SetGeomOffset, SetGeomScreen: 256, 120, 341 */
  float cx, cy, hw, hh; /* the picture's centre and half size, game pixels */
  int32_t lod, cull;    /* m_LodDistance, m_CullingDistance */
} TerrainCamera;

/* The shader's constants. */
typedef struct {
  float cam[3];
  float rx[3], ry[3], rw[3]; /* clip x, y and w from position - cam */
  float key_mul, key_add;    /* depth = slot * key_mul + key_add; the default
                                puts slots 0..2047 over -1..1 */
  float hp_near, hp_far;     /* the bands drawn, on zsum: near <= z < far */
  float lp_near, lp_far;     /* ... in slots */
  float fade;                /* view z where the fade reaches its far end */
  float fog;                 /* the colour every fog palette ends in, 0..1 */
} TerrainView;

void terrain_view_set(TerrainView *v, const TerrainCamera *c);

typedef struct {
  float pos[4];     /* clip space, y up; a face not drawn has every vertex at
                       (2, 2, 2, 1) */
  float a[3], b[3]; /* a textured pixel is texel * a + b, texels 0..1 */
  float rgb[3];     /* an untextured one, 0..1 */
  float uv[2];
  /* not the shader's outputs: for the tests and the pause screen's replay */
  float zsum;       /* the face's depth, the game's sum of four corners */
  float slot;       /* its place in the ordering table, with its fraction */
  float row;        /* the fog palette's row, 0..15 */
  float keep;       /* 1 drawn, 0 not */
} TerrainVsOut;

void terrain_vs_hp(const TerrainView *v, const TerrainHpVertex *in, TerrainVsOut *o);
void terrain_vs_lp(const TerrainView *v, const TerrainLpVertex *in, TerrainVsOut *o);

/* The HP bands' edges on zsum (func_800258F0). Under TERRAIN_CUT the game cuts
 * a face up. The GPU starts TERRAIN_BAND_SLACK lower, so that a face at the
 * edge is drawn twice, never missed. */
#define TERRAIN_CUT 0x2000
#define TERRAIN_BAND_SLACK 4

#endif
