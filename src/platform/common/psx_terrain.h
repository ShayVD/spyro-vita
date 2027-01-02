/* The level's terrain as GPU buffers, and the vertex stage in C (#356; step 2
 * of the GPU terrain trial, docs/terrain-gpu.md); below them what
 * terrain_gpu=1 draws a frame with (#357, step 3): the level's buffers, the
 * frame's claim, the shader's text and the two renderers' interface.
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
  uint32_t hq; /* the records of the textures up close (m_HQTexturePointer), or 0:
                  a face near the camera is the CPU's */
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
                         renderer adds the tile's place in its atlas. A near
                         face's piece: its texel in the atlas of near
                         textures (tile 0) */
} TerrainHpVertex;

/* An LP vertex, 36 bytes: untextured, one colour, fog already in it. */
typedef struct {
  float pos[3];
  uint8_t c[3];
  uint8_t bias;       /* OT slots added, in eights (0..31: 0..248 slots) */
  int16_t centre[3];
  uint8_t near_bias;  /* the face's own shift of the LP's near limit, in
                         eights of a slot's depth (0..31) */
  uint8_t mark;       /* 0, or 255: no HP lies over it, so it keeps the near
                         limit of the game's own distance (#354,
                         terrain_fill.h). 0 from the decoder. */
  int16_t other[2][3]; /* from pos to two more of the face's corners. The
                          fourth is 4 * centre less both: the game drops a
                          face at the near limit when all four are too near
                          (#370) */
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
/* ... and one no mesh has: the pieces of near faces (TerrainCut) */
enum { TERRAIN_HP_NEAR = TERRAIN_CLASSES, TERRAIN_DRAWS };
#define TERRAIN_CLASS_IS_LP(k) ((k) == TERRAIN_LP || (k) == TERRAIN_LP_2S)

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
  int32_t lod1;         /* m_LodDistance as the game has it, when lod is a
                           longer one; else the same */
} TerrainCamera;

/* The shader's constants. */
typedef struct {
  float cam[3];
  float rx[3], ry[3], rw[3]; /* clip x, y and w from position - cam */
  float key_mul, key_add;    /* depth = s * key_mul + key_add, from the slot
                                squeezed (terrain_mesh.c finish) */
  float hp_near, hp_far;     /* the bands drawn, on zsum: near <= z < far */
  float lp_near, lp_far;     /* ... in slots */
  float lp_near1;            /* the near limit of the marked faces (lod1) */
  float fade;                /* view z where the fade reaches its far end */
  float fog;                 /* the colour every fog palette ends in, 0..1 */
  float tex_v;               /* a texel's height in the HP's texture */
  float borrow;              /* the game packs a vertex as x + (y << 16), so a
                                negative x takes one unit from y: how much a
                                unit is here (HP 1, LP 4). Without it a GPU
                                face's edge lies up to 0.2 PS1 pixels off its
                                CPU neighbour's. */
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
/* What takes the near limit away from a face the game never cuts: its zsum is
 * below 0 when its middle is behind the camera (times nosub's 255) */
#define TERRAIN_NOSUB 16384
/* ... and a corner nearer than this makes it 4x4 pieces, not 2x2 */
#define TERRAIN_CUT4 0x140


/* The depth is terrain_gpu=3's key (psx_gpu.h): 1 - key / 65536, with key =
 * 2 * (TERRAIN_KEY_SLOT0 - slot) for whatever is in the slot. A face here
 * goes up to TERRAIN_KEY_IN of a key farther with its place inside its slot,
 * so terrain of one slot is ordered by its depth; it stays nearer than what
 * went into the slot before the terrain (a whole key farther), and farther
 * than all the rest of its slot. */
#define TERRAIN_KEY_SLOT0 2050
#define TERRAIN_KEY_IN 0.75f

/* ---- terrain_gpu=1 (#357, #358: steps 3 and 4) ---- */

/* The game thread builds a level's mesh from its data and claims sectors for
 * the GPU each frame (env_hand.c); the presenter claims its own for the
 * in-between frame, from the same mesh (its functions are named pres_, and
 * write only its own state). What the renderer needs goes to it in a packet,
 * in the list's walk as a split of its own (psx_gpu.h PSX_TERRAIN_TEXTURE).
 * Nothing is claimed until the renderer has the mesh in its buffers.
 *
 * A sector the game moves or recolours: whoever draws the frame compares its
 * vertices and colours with those the mesh was built from, and decodes the
 * faces that aren't the mesh's any more (in most levels a few lit ones of a
 * sector) into memory of its own, under a version made from the words that
 * differ. The renderer puts a version it doesn't have yet into a pool
 * (TerrainPool), and draws those faces from there and the sector's others
 * from the mesh; the level's own buffers are never written again. The
 * textures' records go along in the packet, so a frame's textures are its own
 * too. */

enum { TERRAIN_SECTORS = 255, TERRAIN_TILES = 128 };

typedef struct {
  uint32_t serial; /* 1 up, a new one each build; 0: nothing built */
  TerrainCounts n;
  TerrainMesh m;        /* lp[].mark is the renderer's to write */
  uint8_t *lp_face;     /* per LP vertex, its face's number in its sector */
  uint32_t tiles;
  uint8_t used[TERRAIN_TILES];     /* 1: an opaque HP face has this texture */
  uint32_t sum[TERRAIN_SECTORS];   /* of each sector's data but what moves */
  uint32_t *base;                  /* what can move, as built: the HP's words, then the LP's, */
  uint32_t base_at[TERRAIN_SECTORS]; /* ... a sector's from here */
  uint32_t head[TERRAIN_SECTORS][4]; /* its origin and counts */
  uint16_t reach[TERRAIN_SECTORS]; /* from the sphere's centre to the farthest vertex, LP units */
  uint8_t moved[2][TERRAIN_SECTORS]; /* 1: the game has written its HP, its LP since: compare them */
  uint8_t cpu[TERRAIN_SECTORS];   /* 1: the CPU's for the rest of the level */
  struct TerrainFace *face;       /* the faces the game cuts up when they are near, in the HP's order, */
  uint32_t face_at[TERRAIN_SECTORS + 1]; /* ... a sector's from here */
  struct TerrainCutAt *cut_at;    /* the renderer's, two a face: where its pieces are */
  size_t bytes;                   /* all of the arrays */
  int state;          /* TERRAIN_WAITING, _READY, _FAILED: the renderer writes it */
  const void *marks;  /* the renderer's: the marks its buffer has */
} TerrainLevelMesh;
enum { TERRAIN_WAITING, TERRAIN_READY, TERRAIN_FAILED };

/* What a picture's moved faces and near ones may take, and so the size of a
 * pool */
enum { TERRAIN_POOL_HP = 8192, TERRAIN_POOL_LP = 1024, TERRAIN_MOVED = 128 };

/* ---- near faces (#359, step 5) ----
 *
 * The game cuts a textured face with zsum under TERRAIN_CUT into 2x2 pieces,
 * or 4x4 when a corner is nearer than TERRAIN_CUT4, each with its own place in
 * the ordering table and its own part of a finer texture. Whoever draws the
 * frame picks those faces by the frame's own camera (side_cut), and leaves out
 * the ones outside the picture or facing away. The renderer makes a face's
 * pieces the first time a picture needs them and keeps them in the pool. */

typedef struct TerrainFace {
  uint16_t at;   /* its first vertex, from its sector's */
  uint8_t flags; /* the texture's rotation, and: */
  uint8_t tile;
} TerrainFace;
enum { TERRAIN_FACE_ROT = 3, TERRAIN_FACE_TRI = 4, TERRAIN_FACE_REV = 8, TERRAIN_FACE_2S = 16 };
typedef struct TerrainCutAt {
  uint32_t ver[2]; /* what they were made from: the moved sector's version, whole, */
  uint32_t tex;    /* ... and the texture's places; 0: nothing made yet */
  uint16_t first, gen; /* the pool's filling */
} TerrainCutAt;

/* A near face in a frame */
typedef struct {
  uint16_t face;  /* its number in the mesh's face[] */
  uint16_t first; /* the renderer's: its pieces' first vertex in the pool */
  uint16_t at;    /* its first vertex: the mesh's, or from the sector's moved ones on */
  uint8_t moved;  /* 0 the mesh's, or 1 + its sector's place in moved */
  uint8_t flags;
  uint8_t edges;  /* which of its edges get their triangles, in Shape4's order
                     (terrain_mesh.c) */
} TerrainCut;
enum { TERRAIN_CUT_4 = 1,    /* 4x4 pieces */
       TERRAIN_CUT_OWN = 2,  /* ... with pictures of their own, sixteen of 32x32 */
       TERRAIN_CUT_SOFT = 4  /* the renderer's: no room for its texture, so its part of the 32x32 one */ };
/* A picture's most: vertices, faces (a triangle in 2x2 has 12), indices (72 on
 * 16 vertices at the most), textures of 64x64 */
enum { TERRAIN_CUT_VERTS = 4096, TERRAIN_CUTS = TERRAIN_CUT_VERTS / 12 + 1, TERRAIN_CUT_INDICES = TERRAIN_CUT_VERTS / 2 * 9,
       TERRAIN_BLOCKS = 48 };

/* 64x64 of a near texture: four 32x32 ones, each with its record of the PS1's */
typedef struct {
  uint32_t rec[4][2];
  uint8_t tile, part; /* 0 the 2x2's; 1..4 a quarter of the 4x4's own */
} TerrainBlock;

/* The atlas of near textures: 8 x 8 places of 64x64. A place gets another
 * block, or its own as it is now, when the last picture drawn from it is
 * TERRAIN_FENCE swaps old. */
enum { TERRAIN_PLACES = 64, TERRAIN_NEAR_W = 512, TERRAIN_NEAR_H = 512 };
typedef struct {
  TerrainBlock b;
  uint32_t serial; /* 1 up a filling; 0: never used */
  uint32_t used;   /* the swap count at its last picture */
  uint8_t stale;   /* VRAM has changed under it */
  uint8_t dirty;   /* to be decoded (the renderer clears it) */
} TerrainPlace;
extern TerrainPlace g_terrain_places[TERRAIN_PLACES];
/* The CPU wrote this rectangle of VRAM. */
void terrain_places_vram(int x, int y, int w, int h);
/* Place k's 64x64 pixels into out, row_bytes a row */
void terrain_place_decode(int k, const uint16_t *vram, uint8_t *out, size_t row_bytes);

/* Vertices of a sector, whole faces, that aren't the mesh's any more: n from
 * its vertex `at` on */
typedef struct {
  uint16_t at, n;
} TerrainRun;

/* A moved sector in a frame, one model of it */
typedef struct {
  uint64_t ver;
  const void *from;      /* its moved vertices, one run after the other, */
  const TerrainRun *run; /* ... and the runs: the side's memory, until terrain_place */
  uint16_t n, nrun;
  uint16_t first, first_run; /* the renderer's: where they are in the pool */
  uint8_t s, lp;
} TerrainMoved;

/* A frame's claim. The sectors are in the order the game lists them. */
typedef struct {
  uint32_t id;     /* 1 up, 23 bits; TERRAIN_ID_PRES: the in-between frame's */
  uint32_t serial; /* its mesh's */
  TerrainLevelMesh *mesh;
  TerrainCamera cam; /* the HP's; cx, cy, hw, hh are the renderer's to set */
  float lp_pos[3];   /* the LP's coarser camera */
  const void *fill;  /* TerrainFill, or NULL: no marked faces this frame */
  uint32_t nhp, nlp;
  uint8_t hp[TERRAIN_SECTORS], lp[TERRAIN_SECTORS]; /* sector numbers */
  uint8_t lp_only[TERRAIN_SECTORS]; /* 1: only that LP's marked faces */
  uint32_t tex[TERRAIN_TILES][2]; /* each texture's record, the unfogged half: uv | CLUT, uv | page */
  uint32_t nmoved, moved_hp, moved_lp; /* and their vertices */
  uint8_t at[2][TERRAIN_SECTORS]; /* by sector, HP and LP: 0 the mesh's own, else 1 + its place in moved */
  TerrainMoved moved[TERRAIN_MOVED];
  uint32_t ncut, cut_verts; /* near faces, and their pieces' vertices */
  TerrainCut cut[TERRAIN_CUTS];
  uint32_t nblock;
  TerrainBlock block[TERRAIN_BLOCKS];
  uint8_t block_of[TERRAIN_TILES][2]; /* 1 + a texture's block; ... the first of its own 4x4's; 0 none */
  uint8_t place[TERRAIN_BLOCKS];      /* the renderer's: 1 + each block's place, 0 none, */
  uint32_t place_serial[TERRAIN_BLOCKS]; /* ... and which filling of it */
  uint8_t pool;      /* the renderer's (terrain_place): the pool they are in, */
  uint32_t pool_gen; /* ... and which filling of it */
  uint32_t verts;    /* what the GPU transforms for it: its sectors' vertices and its pieces'
                        (terrain_frame_end), for the distance's limiter (#360, lod.c) */
} TerrainPacket;
#define TERRAIN_ID_PRES 0x800000u

/* The game thread's side. */

/* This draw's packet, to be filled in, or NULL: all of the terrain is the
 * CPU's. *claim: 0 when the packet only takes the mesh to the renderer.
 * textures: the game address of the texture records (m_LQTexturePointer).
 * tick: g_GameTick, which starts again with each level. Reads the level's
 * data, so it goes before the frame's animations. */
TerrainPacket *terrain_frame(const TerrainLevel *lv, uint32_t textures, int level, int tick, int *claim);
/* First, for a draw whose list won't be shown (port_present_hidden): 1 if it
 * may call terrain_frame, the renderer having this level's mesh; else the
 * draw is the CPU's */
int terrain_frame_hidden(const TerrainLevel *lv, uint32_t textures, int level, int tick);
/* The game has just written sector s's animations into it: anims' low half
 * not 0xFFFF its LP's, the high half its HP's (SectorLists' word) */
void terrain_sector_moved(uint32_t s, uint32_t anims);
/* May the GPU draw sector s's HP (lp 0) or LP (1) as it is at game address
 * `at` in lv's block (NULL: the level's own), its sphere's centre depth away?
 * After its animations, and with the packet's cam filled in (r, pos, ofx, ofy,
 * h): its near faces are picked here. reach: to its farthest vertex as it is
 * now. */
enum { TERRAIN_CLAIMED, TERRAIN_CPU };
/* A sector this near may have faces the game cuts up: depth - reach, in the
 * culling's units (8 of them: its depth is cut to whole ones) */
#define TERRAIN_NEAR_DEPTH 0x208
int terrain_claim(TerrainPacket *p, const TerrainLevel *lv, uint32_t at, uint32_t s, int lp, int32_t depth,
                  uint32_t *reach);
/* The packet is filled in: its number for the list (native_draw.h OtSlots) */
uint32_t terrain_frame_end(TerrainPacket *p);

/* The presenter's side (#358). prepare: on the game thread, before the
 * presenter's frame starts and before the logic draws: which mesh it may
 * draw from, and what of the game's state it needs (on 0: none this frame;
 * 2: the frame is only compared with the game's, and never drawn).
 * The others are the presenter's, on its thread, as the game's. */
void pres_terrain_prepare(const TerrainLevel *lv, uint32_t textures, int level, int tick, int on);
TerrainPacket *pres_terrain_frame(int *claim);
void pres_terrain_sector_moved(uint32_t s, uint32_t anims);
int pres_terrain_claim(TerrainPacket *p, const TerrainLevel *lv, uint32_t at, uint32_t s, int lp, int32_t depth,
                       uint32_t *reach);
uint32_t pres_terrain_frame_end(TerrainPacket *p);

/* The renderer's side. */

/* Packet id, or NULL when it is too old to be there still. The renderer may
 * write only what is its own in it. */
TerrainPacket *terrain_packet(uint32_t id);
/* The renderer has taken up mesh `serial` (state then says if it can draw
 * it), and keeps nothing of any older one: they can be freed. */
void terrain_mesh_taken(TerrainLevelMesh *l, uint32_t serial, int state);

/* The moved sectors' vertices. TERRAIN_POOLS buffers of one picture's most,
 * filled one after the other, each from its start to its end: a vertex is
 * written once in a filling, before the first draw that reads it, and a pool
 * is filled again only when the last picture drawn from it is
 * TERRAIN_FENCE swaps old. vitaGL's own per-frame memory comes round after 3 (its
 * display queue holds the CPU no more than 2 ahead of the GPU). */
enum { TERRAIN_POOLS = 4, TERRAIN_FENCE = 3 };
typedef struct {
  TerrainHpVertex *hp; /* its memory: the renderer's buffers on the Vita, */
  TerrainLpVertex *lp; /* ... a copy of them elsewhere */
  TerrainRun run[(TERRAIN_POOL_HP + TERRAIN_POOL_LP) / 3 + 1]; /* (a face has 3 vertices or more) */
  uint32_t nhp, nlp, nrun; /* filled so far */
  uint32_t gen;        /* 1 up a filling */
  uint32_t used;       /* the swap count at its last picture */
} TerrainPool;
extern TerrainPool g_terrain_pool[TERRAIN_POOLS];
/* Memory for those that have none yet; 0: there isn't any, and the mesh is
 * refused */
int terrain_pools(void);
typedef struct {
  /* these vertices have been written (the PC sends them to its buffer) */
  void (*wrote)(int pool, int lp, uint32_t first, uint32_t count);
  /* pool k is due and a picture on its way may still read it: other memory
   * for it, or wait for the GPU */
  void (*busy)(int pool);
} TerrainPoolOps;
/* The packet's near textures into places, and its moved sectors and near faces
 * into the pools, those that aren't there yet; swaps: the pictures shown so
 * far. The side's memory is free again. ops,
 * and each of its members, may be NULL. */
void terrain_place(TerrainPacket *p, uint32_t swaps, const TerrainPoolOps *ops);
/* Are the packet's vertices and near textures still there? (a log's replay) */
int terrain_placed(const TerrainPacket *p);

/* The packet's indices, class by class, into out (cap of them); 0 when they
 * don't fit, which TERRAIN_INDICES of them always do; a renderer counts it as
 * a lost packet, so the CPU draws the next pictures. cls[0], top[0]: those of
 * the mesh's buffers; [1]: those of the packet's pool. top: each draw's
 * highest index. */
int terrain_indices(const TerrainPacket *p, uint16_t *out, uint32_t cap, TerrainRange cls[2][TERRAIN_DRAWS],
                    uint32_t top[2][TERRAIN_DRAWS]);
/* ... and the room they can take at the most */
#define TERRAIN_INDICES(l) ((l)->n.indices + TERRAIN_CUT_INDICES)
/* The vertices those count from */
static inline const TerrainHpVertex *terrain_hp(const TerrainPacket *p, int moved) {
  return moved ? g_terrain_pool[p->pool].hp : p->mesh->m.hp;
}
static inline const TerrainLpVertex *terrain_lp(const TerrainPacket *p, int moved) {
  return moved ? g_terrain_pool[p->pool].lp : p->mesh->m.lp;
}
/* lp[].mark brought up to the packet's marks; 1 if any changed. Before
 * terrain_place, which gives the moved ones theirs. */
int terrain_marks(const TerrainPacket *p);
/* The two views, for a picture whose centre and half size are these (game
 * pixels; hh < 0: its first row is the bottom one). A vertex lands where the
 * renderers draw a CPU one with subpixel=1. */
void terrain_views(const TerrainPacket *p, float cx, float cy, float hw, float hh, TerrainView *hp, TerrainView *lp);

/* A texture's place in the PS1 VRAM, from its record: its first texel in its
 * page, the page and the CLUT (words, lines); fmt 0 4-bit, 1 8-bit, 2 15-bit */
typedef struct {
  int u, v, px, py, fmt, cx, cy;
} TerrainTile;
TerrainTile terrain_tile(const uint32_t rec[2]);
/* Its 32x32 pixels from the PS1 VRAM (1024 words a row), as the renderers'
 * textures hold a 15-bit colour (8 * c, alpha 255); row_bytes from one row of
 * out to the next. */
void terrain_tile_decode(const uint32_t rec[2], const uint16_t *vram, uint8_t *out, size_t row_bytes);
/* Does VRAM's rectangle hold pixels or colours of the texture? */
int terrain_tile_in(const uint32_t rec[2], int x, int y, int w, int h);

/* Which of the mesh's textures the renderer has to decode again: those whose
 * record in the packet is another than the last one's, and those the CPU
 * wrote over. One for each renderer. */
typedef struct {
  uint32_t rec[TERRAIN_TILES][2];
  uint32_t ver[TERRAIN_TILES]; /* 1 up each time its pixels may have changed */
  uint8_t dirty[TERRAIN_TILES];
  uint32_t n; /* textures; 0: no mesh */
} TerrainTiles;
void terrain_tiles_new(TerrainTiles *t, const TerrainLevelMesh *l); /* all of them */
void terrain_tiles_vram(TerrainTiles *t, int x, int y, int w, int h);
/* Brought up to the packet: how many are dirty (the caller clears each) */
uint32_t terrain_tiles_packet(TerrainTiles *t, const TerrainPacket *p);

/* The atlas: 16 x 8 tiles. */
#define TERRAIN_ATLAS_W 512
#define TERRAIN_ATLAS_H 256

/* The log lines' numbers since the last call, the game's frames' and the
 * in-between ones' apart; the drawing side's and the renderer's parts are each
 * written by one thread. */
typedef struct {
  /* the drawing side's: the game thread's, or the presenter's */
  uint32_t frames, waited, hp_sectors, lp_sectors, whole, cpu_cut, cpu_level, cpu_room, faces;
  uint32_t moved, decoded; /* moved sectors drawn; ... of which decoded for that frame */
  uint32_t cuts, cut_verts, cut_max, blocks_max; /* near faces, their pieces' vertices, a frame's most, and textures */
  /* the renderer's */
  uint32_t packets, draws, indices, verts, verts_max, tiles, copies_max, index_max, draws_max;
  uint32_t sent, sent_bytes, sent_max; /* moved sectors put in a pool, with their bytes, and a picture's most */
  uint32_t tile_bytes; /* the textures' that changed */
  uint32_t cut_new, soft; /* near faces whose pieces were made; faces drawn with the 32x32 texture for want of a place */
  uint32_t fills, busy; /* pools begun, and those a picture on its way may still have read */
  /* since the start */
  uint32_t builds, refused, uploads, lost;
} TerrainStats;
extern TerrainStats g_terrain_stats, g_pres_terrain_stats; /* (lost: both sides' in the first) */
static inline TerrainStats *terrain_stats_of(const TerrainPacket *p) {
  return p->id & TERRAIN_ID_PRES ? &g_pres_terrain_stats : &g_terrain_stats;
}
/* 1: the renderer places the CPU's vertices as finely as the GPU's (the
 * vertex cache, subpixel=1). Without it nothing is claimed: faces side by
 * side would leave gaps between them. */
extern int g_terrain_exact;
/* pres 0: the game's frames' line, 1: the in-between ones' ("" when there
 * were none) */
void terrain_stats_line(int pres, char *out, size_t len);
/* One picture's, as terrain_indices gave it: its draws, and what Vita3K
 * copies for them (docs/terrain-gpu.md 5b). Returns the draws. */
uint32_t terrain_stats_draw(const TerrainPacket *p, TerrainRange cls[2][TERRAIN_DRAWS],
                            uint32_t top[2][TERRAIN_DRAWS]);

/* ---- the shader (GLSL ES 1.00; the C stage above, line for line) ----
 * No division, no mod(), no branch. u_cam: the camera, w the fade's end.
 * u_rx, u_ry, u_rw: the clip rows, w key_mul, key_add, fog. u_lim: HP near
 * and far and a texel's height in the texture, or LP near, far and the marked
 * faces' near; w the borrow. */
#define TERRAIN_VS_PLACE                                                       \
  "attribute vec3 a_pos;\n"                                                    \
  "attribute vec3 a_centre;\n"                                                 \
  "uniform vec4 u_cam;\n"                                                      \
  "uniform vec4 u_rx;\n"                                                       \
  "uniform vec4 u_ry;\n"                                                       \
  "uniform vec4 u_rw;\n"                                                       \
  "uniform vec4 u_lim;\n"                                                      \
  "vec4 finish(vec3 qd, float qs, float qkeep) {\n"                            \
  "  float qin = max(qs, 0.0);\n"                                              \
  "  float qk = min((qin - 0.625 * (qin - floor(qin))) * u_rx.w + u_ry.w, 65535.0 * (1.0 / 65536.0));\n" \
  "  float qw = dot(u_rw.xyz, qd);\n"                                          \
  "  vec4 qp = vec4(dot(u_rx.xyz, qd), dot(u_ry.xyz, qd), qk * qw, qw);\n"     \
  "  return qp * qkeep + vec4(2.0, 2.0, 2.0, 1.0) * (1.0 - qkeep);\n"          \
  "}\n"

/* a_near: near colour, OT bias. a_far: far colour, no fade. a_tile: the
 * texture, never cut. a_uv: the corner. */
#define TERRAIN_VS_HP                                                          \
  TERRAIN_VS_PLACE                                                             \
  "attribute vec4 a_near;\n"                                                   \
  "attribute vec4 a_far;\n"                                                    \
  "attribute vec2 a_tile;\n"                                                   \
  "attribute vec2 a_uv;\n"                                                     \
  "#ifdef TILE_PROBE\n"                                                        \
  "varying vec3 v_tile;\n"                                                     \
  "#endif\n"                                                                   \
  "varying vec2 v_uv;\n"                                                       \
  "varying vec3 v_a;\n"                                                        \
  "varying vec3 v_b;\n"                                                        \
  "void main() {\n"                                                            \
  "  vec3 qd = a_pos - u_cam.xyz;\n"                                           \
  "  qd.z += step(0.5, qd.y) * u_lim.w;\n"                                    \
  "  float qz = dot(u_rw.xyz, a_pos + a_centre - u_cam.xyz) * 4.0 - 2.0;\n"    \
  "  float qslot = qz * (1.0 / 128.0) + floor(a_near.w * 255.0 + 0.5);\n"      \
  "  float qkeep = step(u_lim.x - a_tile.y * 16384.0, qz) * (1.0 - step(u_lim.y, qz));\n" \
  "  float qfade = u_cam.w + a_far.w * 8192.0;\n"                              \
  "  float qn = clamp((qfade - dot(u_rw.xyz, qd)) * (1.0 / 4096.0), 0.0, 1.0);\n" \
  "  float qr = clamp((qz * 0.25 - qfade + 4096.0) * (1.0 / 4096.0), 0.0, 1.0);\n" \
  "  qr = max(min(floor(qr * 16.0), 15.0) * 0.0625 - 0.03125, 0.0);\n"        \
  "  vec3 qc = a_far.xyz + (a_near.xyz - a_far.xyz) * qn;\n"                   \
  "  gl_Position = finish(qd, qslot, qkeep);\n"                                \
  TERRAIN_VS_HP_OUT                                                            \
  "}\n"

#define TERRAIN_VS_HP_OUT                                                      \
  "#ifdef FLAT\n"                                                              \
  "  v_uv = vec2(0.0, 0.0);\n"                                                 \
  "  v_a = qc;\n"                                                              \
  "  v_b = vec3(0.0, 0.0, 0.0);\n"                                             \
  "#else\n"                                                                    \
  "  float qty = floor(a_tile.x * 0.0625 + 0.001);\n"                          \
  "  vec2 qt = vec2(a_tile.x - qty * 16.0, qty);\n"                            \
  "#ifdef TILE_PROBE\n"                                                        \
  "  v_tile = vec3(qt + floor(a_uv / 32.0), 1.0 / (32.0 * u_lim.z));\n"        \
  "#endif\n"                                                                   \
  "  v_uv = (qt * 32.0 + a_uv + 0.002) * vec2(1.0 / 512.0, u_lim.z);\n"        \
  "  v_a = qc * (255.0 / 128.0) * (1.0 - qr);\n"                               \
  "  v_b = qc * (255.0 / 128.0) * qr * u_rw.w;\n"                              \
  "#endif\n"

/* a_near: colour, OT bias. a_tile: the near limit's shift, marked. a_far and
 * a_uv: the two other corners (the HP's names, for their locations). qx, qy,
 * qv: the four corners' places, qw their depths; every vertex of a face has
 * the same four in another order, through the same sums. */
#define TERRAIN_VS_LP                                                          \
  TERRAIN_VS_PLACE                                                             \
  "attribute vec4 a_near;\n"                                                   \
  "attribute vec2 a_tile;\n"                                                   \
  "attribute vec3 a_far;\n"                                                    \
  "attribute vec3 a_uv;\n"                                                     \
  "varying vec3 v_a;\n"                                                        \
  "void main() {\n"                                                            \
  "  vec3 qd = a_pos - u_cam.xyz;\n"                                           \
  "  qd.z += step(0.5, qd.y) * u_lim.w;\n"                                    \
  "  float qs = (dot(u_rw.xyz, a_pos + a_centre - u_cam.xyz) * 4.0 - 8.0) * (1.0 / 128.0);\n" \
  "  float qnear = u_lim.x + (u_lim.z - u_lim.x) * (a_tile.y * (1.0 / 255.0));\n" \
  "  float qkeep = step(qnear, qs + a_tile.x * 8.0) * (1.0 - step(u_lim.y, qs));\n" \
  "  vec3 qo = a_centre * 4.0 - a_far - a_uv;\n"                              \
  "  vec4 qx = a_pos.x + vec4(0.0, a_far.x, a_uv.x, qo.x) - u_cam.x;\n"       \
  "  vec4 qy = a_pos.y + vec4(0.0, a_far.y, a_uv.y, qo.y) - u_cam.y;\n"       \
  "  vec4 qv = a_pos.z + vec4(0.0, a_far.z, a_uv.z, qo.z) - u_cam.z;\n"       \
  "  qv += step(vec4(0.5, 0.5, 0.5, 0.5), qy) * u_lim.w;\n"                   \
  "  vec4 qw = u_rw.x * qx + u_rw.y * qy + u_rw.z * qv;\n"                    \
  "  float qmost = max(max(qw.x, qw.y), max(qw.z, qw.w));\n"                  \
  "  qkeep *= step(qnear + 31.125, qmost * (1.0 / 32.0) + a_tile.x * 8.0);\n" \
  "  v_a = a_near.xyz;\n"                                                      \
  "  gl_Position = finish(qd, qs + floor(a_near.w * 255.0 + 0.5) * 8.0 + 64.0, qkeep);\n" \
  "}\n"

#define TERRAIN_FS_TEX                                                         \
  "#ifdef TILE_PROBE\n"                                                        \
  "varying vec3 v_tile;\n"                                                     \
  "#endif\n"                                                                   \
  "varying vec2 v_uv;\n"                                                       \
  "varying vec3 v_a;\n"                                                        \
  "varying vec3 v_b;\n"                                                        \
  "uniform sampler2D s_tex;\n"                                                 \
  "void main() {\n"                                                            \
  "#ifdef TILE_PROBE\n"                                                        \
  "  vec3 tile = floor(v_tile + 0.5);\n"                                       \
  "  vec2 sizeUV = vec2(16.0, tile.z);\n"                                      \
  "  vec2 delta = v_uv * sizeUV - tile.xy;\n"                                  \
  "  vec2 safeUV = (tile.xy + clamp(delta, 0.015625, 0.984375)) / sizeUV;\n"   \
  "  gl_FragColor = vec4(texture2D(s_tex, safeUV).xyz * v_a + v_b, 1.0);\n"    \
  "#ifdef TILE_MARK\n"                                                         \
  "  if (min(delta.x, delta.y) < 0.0 || max(delta.x, delta.y) >= 1.0)\n"       \
  "    gl_FragColor = vec4(1.0, 0.0, 1.0, 1.0);\n"                             \
  "#endif\n"                                                                   \
  "#else\n"                                                                    \
  "  gl_FragColor = vec4(texture2D(s_tex, v_uv).xyz * v_a + v_b, 1.0);\n"      \
  "#endif\n"                                                                   \
  "}\n"
#define TERRAIN_FS_FLAT                                                        \
  "varying vec3 v_a;\n"                                                        \
  "void main() {\n"                                                            \
  "  gl_FragColor = vec4(v_a, 1.0);\n"                                         \
  "}\n"

/* The attributes, in the order of their locations: what terrain_gl.c points
 * at the buffers' starts. The LP's last two are its other corners. */
enum { TERRAIN_A_POS, TERRAIN_A_CENTRE, TERRAIN_A_NEAR, TERRAIN_A_TILE, TERRAIN_A_FAR, TERRAIN_A_UV, TERRAIN_ATTRIBS };

/* The stage's constants as the shader's five vec4s: u_cam, u_rx, u_ry, u_rw,
 * u_lim */
void terrain_uniforms(const TerrainView *v, int lp, float u[5][4]);

/* ---- the renderers (vita/terrain_gl.c, pc/terrain_gl.c) ---- */

/* The programs; 0: they don't build, and terrain_gpu=1 can't be on. */
int terrain_gl_init(void);
/* Takes up the packet: its mesh if it is another, and its moved sectors.
 * Before the packet is kept for a log, and when the mesh is new between two
 * pictures. swaps: the pictures shown so far. Returns what it changed. */
enum { TERRAIN_GL_STATE = 1, /* buffers and textures bound */
       TERRAIN_GL_TARGET = 2 /* the target too (terrain_check=1 on the Vita) */ };
int terrain_gl_take(TerrainPacket *p, uint32_t swaps);
extern int g_terrain_check;
/* The check's draws. It draws each vertex three times with glDrawArrays, and
 * vitaGL's own list of indices for that holds 49,152 (MAX_IDX_NUMBER, 0xC000,
 * its source/shared.h): a longer draw reads past the list and nothing says so
 * (#388). So at most this many vertices a draw. */
enum { TERRAIN_CHECK_PART = 0xC000 / 3 };
#if TERRAIN_TEST
extern int g_terrain_mutant; /* 26, 27 here; the others are terrain_mesh.c's */
#define TERRAIN_PART_MUTANT(m) (g_terrain_mutant == (m))
#else
#define TERRAIN_PART_MUTANT(m) 0
#endif
/* The next part of n vertices: *first and *count, both 0 before the first.
 * 0: that was all. */
static inline int terrain_check_part(uint32_t n, uint32_t *first, uint32_t *count) {
  *first += *count + (TERRAIN_PART_MUTANT(27) && *count);
  if (*first >= n)
    return 0;
  *count = n - *first;
  if (*count > TERRAIN_CHECK_PART && !TERRAIN_PART_MUTANT(26))
    *count = TERRAIN_CHECK_PART;
  return 1;
}
/* Draws the packet into the bound target, depth test and write already set.
 * vram: the CPU's. Returns 1 if it drew (or had nothing to), 0 if it can't. */
int terrain_gl_draw(const TerrainPacket *p, float cx, float cy, float hw, float hh, const uint16_t *vram);
/* The CPU wrote this rectangle of VRAM. */
void terrain_gl_vram(int x, int y, int w, int h);
/* The mesh in its buffers, 0 none: a log's packet of another can't be
 * replayed any more. */
uint32_t terrain_gl_serial(void);

/* ---- the software rasterizer (linux32/gpu_soft.c) ---- */

/* The packet through the C stage above into the rasterizer's VRAM, at the
 * split's draw offset and inside its clip (GR_SetupClipMode). The triangles
 * after it are held to its depths until the next GR_UpdateVertexBuffer;
 * gpu_soft_depth(1) takes them up again. For the headless host, and for the
 * renderers' replay of their draws. */
void gpu_soft_terrain(const TerrainPacket *p);
void gpu_soft_depth(int on);

#endif
