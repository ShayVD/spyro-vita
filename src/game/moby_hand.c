/* The moby (object) renderers of asm/renderers/r_moby.s (hand-written asm in
 * the original), written by hand from the asm as C (decisions D72, the D33
 * method), and since D124 as readable C (render_hand.h). Each replaces its
 * mips2c translation (render_hand.h HAND_RENDERER); fast_render=0 runs the
 * translation, which stays linked as <name>_gen. Checked against the
 * translation by --fast-render-check and the oracle replay's shadow, which
 * run it beside every call, and against PCSX-Redux by the oracle replay
 * (docs/translation-log.md).
 *
 * func_8001F798 draws the regular mobys. The cull pass, func_8001F158 (still
 * translated), leaves one MobyRecord per moby it kept at D_8006FCF4+0x1600;
 * for each, this draw loop puts the moby's frame into the GTE (blending two
 * animation frames with INTPL when the moby is between them), transforms the
 * vertices into the scratchpad, picks the high- or low-detail faces and
 * colours (fading between them, or into the fog colour), then sorts each
 * visible face into a small bucket table by depth and links the buckets into
 * the world OT.
 *
 * func_80022A2C draws the lit mobys and the HUD's models (further down);
 * func_80020F34 the specular ones, on func_8001F798's set-up.
 *
 * All three as readable C (D80 made func_8001F798's vertex transform,
 * colour fades and back-face NCLIPs native maths, D124 the rest). The
 * control registers are moved as the asm moves them (the matrices and
 * translations, the back and far colours that carry the depth parameters
 * and the colour fades, the light matrices, the specular normal's diagonal)
 * and every command is native maths on values: the frame blends, the
 * lighting, the sprites, the specular and metal faces too. No data
 * register, no sync. */
#define RENDER_READABLE 1 /* render_hand.h: no GTE data registers, scratchpad or spill area (D124) */
#include "render_hand.h"
#include "region.h"
#include "psx_vcache.h" /* PSX_VC_DERIVE (#243: the sprites; #310: saturated vertices) */

/* #376: the draws' corners handed to the walk (psx_vcache.h) */
#if RENDER_PRES
#define psx_vc_hand_begin pres_vc_hand_begin
#define psx_vc_hand_end pres_vc_hand_end
#define g_vc_handover g_pres_vc_handover
#endif

extern char D_8006FCF4[];       /* the moby renderers' tables (TBL_*) */
extern char D_800757B0[];       /* the primitive buffer's next free byte */
extern char g_SkipLowPolyWorld[];
extern char g_Cyclorama[];      /* word 4: the sky's fog colour */
extern char g_WorldOT[];

/* GTE commands, as the asm's opcodes (gte_inline.h). */
#define gte_gpf0() m2c_gte_0x190003D()  /* GPF, sf 0 */
#define gte_intpl() m2c_gte_0x980011()  /* INTPL, sf 1 */
#define gte_dpcs() m2c_gte_0x780010()   /* DPCS, sf 1 */

/* The face loop's helpers, inlined into the loops that use them. */
#define HAND_INLINE static inline __attribute__((always_inline))

/* D_8006FCF4's tables (byte offsets). */
enum {
  TBL_BUCKETS = 0x0000,    /* depth buckets, 8 bytes: last primitive, first */
  TBL_BIG_DEPTHS = 0x0900, /* vertex depths of models over 0x80 vertices */
  TBL_COLOURS = 0x1100,    /* vertex colours faded for this moby */
  TBL_RECORDS = 0x1600,    /* func_8001F158's MobyRecords, 0-ended */
  TBL_FACE_SAVE = 0x2A00,  /* faces a frame replaced: addr << 8 | count, the
                              words; 0-ended */
};
/* The scratchpad: each vertex's screen position (or clip word), then from
 * 0x200 their depths when there are 0x80 or fewer. */
#define SCRATCH_DEPTHS 0x200u

/* What func_8001F158 leaves for each moby it kept (0x38 bytes). */
typedef struct {
  u32 m_Flags;     /* REC_*, depth scale << 24, depth offset << 16 (signed),
                      frame progress << 8, scale override */
  u32 m_Anim;      /* the animation's header (MobyAnim) */
  u32 m_Frame;     /* its current frame (MobyFrame) */
  u32 m_NextFrame; /* the frame it blends into, 0 when progress is 0 */
  u32 m_Pos[3];    /* the moby relative to the camera, camera axes */
  u32 m_Matrix[5]; /* its rotation in camera space, the GTE's layout (R11R12
                      to R33); the last word's high half is the detail: how
                      far inside its draw distance it is */
  u32 m_Specular;  /* specular mobys' records (func_800208FC): the moby's
                      m_SpecularMetalColor and m_SpecularMetalType */
  u32 m_Moby;
} MobyRecord;
_Static_assert(sizeof(MobyRecord) == 0x38, "MobyRecord");
#define REC_CLIP 0x80000000u /* partly off screen: clip-test the vertices */

/* An animation's header (the decomp's AnimationHeader, include/moby.h, with
 * the pointers as the PS1 addresses they are). */
typedef struct {
  s16 m_NumFrames;
  u16 m_NumColors;
  u8 m_IsSpyroAnimation, m_Scale, m_ShortEncodeShift, m_Radius;
  u8 m_VertCount[2]; /* vertices of the high- and the low-detail model */
  u8 m_Padding2, m_DepthScale;
  u8 m_ProgressPerTick, m_Padding3;
  u16 m_Padding4;
  u32 m_AnimationVertices;
  u32 m_Faces, m_Colors, m_LpFaces, m_LpColors;
} MobyAnim;

/* An animation frame (AnimationFrame). */
typedef struct {
  u32 m_Data;              /* low 21 bits: the vertices' RAM address */
  u16 m_VertexColorOffset; /* here: word offset of the frame's face
                              replacements, 0 for none */
  u8 m_Shadow;
  u8 m_ShortOffset;        /* word offset of the delta (half-word) stream */
} MobyFrame;

/* A face's first word: the vertices' byte offsets into the vertex lists at
 * bits 22-30, 13-21 and 4-12, and these. The second holds the colours'
 * byte offsets (bits 19-27, 10-18, 1-9), semi-transparency (bit 0) and a
 * signed depth bias (bits 28-31); a quad's third, its fourth vertex (bits
 * 2-10) and colour (bits 11-19). Textured faces have three texture words
 * more (uv0 | clut, uv1 | tpage, uv2 | uv3 << 16). */
enum {
  FACE_TWO_SIDED = 0x1,
  FACE_TEXTURED = 0x2,
  FACE_SPRITE = 0x4, /* a quad: a screen-facing square at its first vertex */
  FACE_SPECULAR = 0x4, /* a triangle in func_80020F34: lit or metal */
  FACE_HIDDEN = 0x8,
  FACE_QUAD = 0x80000000,
};

/* A frame's vertex: three fields of a word (z 11 bits, x 11, y 12 with the
 * delta flag in its bit 0, signed), or a delta from the one before: a half
 * word of 5-bit fields scaled by the frame's shift. */
typedef struct {
  u32 z, x, y;
} Vtx;

static inline void VtxLoad(Vtx *v, u32 w) {
  v->z = (u32)((s32)w >> 21);
  v->x = (u32)((s32)(w << 10) >> 21);
  v->y = (u32)((s32)(w << 20) >> 19);
}

static inline void VtxStep(Vtx *v, u32 h, u32 shift) {
  v->z += (u32)((s32)h >> 11) << shift;
  v->x -= (u32)((s32)(h << 21) >> 27) << shift;
  v->y -= (u32)((s32)(h << 26) >> 27) << shift;
}

/* A frame's two vertex streams; bit 0 of each vertex says which the next
 * one comes from. */
typedef struct {
  const u32 *word;
  const s16 *half;
} VtxStream;

static inline u32 StreamNext(VtxStream *s, u32 delta) {
  return delta ? (u32)(s32)*s->half++ : *s->word++;
}

static inline void VtxNext(Vtx *v, u32 raw, u32 delta, u32 shift) {
  if (delta)
    VtxStep(v, raw, shift);
  else
    VtxLoad(v, raw);
}

/* #310: a vertex whose projection saturated (the GTE's FLAG: IR1 or IR2
 * saturated, SZ3 or the divide overflowed, SX2 or SY2 saturated) lands on a
 * key other clamped points share: a far moby's vertices pile onto a few
 * keys, so the vertex cache can't tell from the screen which point a face's
 * vertex is. While the cache records, each such projection is named for it
 * (vcache.c VCD_NAMED, who VCD_WHO_N: past psx_vcache.h's list) under the
 * moby drawn and the vertex's index, the moment it is made, and once the
 * record's transform is done its other vertices too (SatNameRest: a face's
 * vertex that is not saturated may share a saturated one's key); each face
 * drawn then keeps its vertices at their named projections, under its
 * vertices' keys mixed (VCD_PIECE_V, u/v 0: an untextured face has none the
 * walk could read) and the vertex's place in the primitive. Calls only:
 * nothing the game reads changes. */
#define VCD_NAMED VCD_WHO_N
#define NGTE_SAT ((1u << 24) | (1u << 23) | (1u << 18) | (1u << 17) | (1u << 14) | (1u << 13))
#define MOBY_NAME(seq, j) (0x40000000u | ((seq) & 0xFFFFu) << 9 | (u32)(j)) /* (j < 0x200) */
/* A record's names (on its draw's stack: no state outlives the call): the
 * vertices named by index, the names' seq (the record's address and which
 * draw: a moby's names are its own in the frame), whether one was named */
typedef struct {
  u32 bits[0x200 / 32];
  u32 seq;
  int any;
} SatState;

/* the projection t of vertex i just made: named if it saturated */
static inline void SatName(SatState *ss, const NgteRtp *t, u32 i) {
  if (__builtin_expect(ss != NULL, 0) && (t->flag & NGTE_SAT)) {
    ss->bits[i >> 5] |= 1u << (i & 31);
    ss->any = 1;
    PSX_VC_DERIVE(VCD(VCD_PERSP, VCD_NAMED) | VCD_SELF, t->sxy, t->sxy, MOBY_NAME(ss->seq, i), 0,
                  0);
  }
}

/* #310: a record whose transform named a vertex: every other vertex named too,
 * by its projection n - 1 - i back (the transform's, nothing projected
 * since), so a face's vertex that shares a saturated point's key is found
 * as well; xy the transform's screen words or clip words */
static void SatNameRest(const SatState *ss, const u32 *xy, u32 n, int clip) {
  u32 i;
  for (i = 0; i < n; i++)
    if (!((ss->bits[i >> 5] >> (i & 31)) & 1)) {
      const u32 k = clip ? (u32)((s32)xy[i] >> 5) : xy[i];
      PSX_VC_DERIVE(VCD(VCD_PERSP, VCD_NAMED) | VCD_SELF, k, k, MOBY_NAME(ss->seq, i),
                    (int)(n - 1u - i), 0);
    }
}

/* #376: with handover=2 a draw's corners go to the walk with their records:
 * each vertex's exact place is kept as its entry and nothing is recorded in
 * the vertex cache's table. The draw (MobyDraw, SpecDraw) is one range of the
 * set; each moby asks for its own room (named), and without it is recorded as
 * with handover=0. On the draw's stack: no state outlives the call. */
typedef struct {
  VcHand *set;
  u32 first, n; /* the moby's entries: its vertices' */
  int named;    /* ... it has them */
  u32 made;     /* the draw's projections */
  u32 near_[0x100 / 32]; /* its vertices nearer than H / 2, drawn at the GTE's cap ... */
  float cam[0x100][3];   /* ... and their camera-space points (a sprite's centre, D327) */
} MobyHand;

/* The draw begins, if its corners are handed over (else NULL) */
static inline MobyHand *HandBegin(MobyHand *h) {
  u32 first;
  if (__builtin_expect(g_vc_handover < 2, 1) || !g_nd.on || !g_nd.base || !g_psyxRtpDeriveHook)
    return NULL;
  h->set = psx_vc_hand_begin(g_nd.base, (size_t)(g_nd.lim - g_nd.base) * sizeof(u32), g_nd.wp, 0, 0, 0, &first);
  if (!h->set)
    return NULL;
  g_nd.wp += VC_HAND_HEAD;
  h->made = 0;
  return h;
}

/* A moby of n vertices, its faces the face words' bytes: its entries, a
 * sprite's own, and the most its records can take (an untextured triangle's
 * two words come to a G3's record with its names). Without room h->named is
 * 0, and it is counted. */
static inline void HandMoby(MobyHand *h, u32 n, u32 bytes) {
  const u32 words = bytes / 4;
  h->n = n;
  h->named = n <= 0x100 && psx_vc_hand_model(h->set, g_nd.wp, n, words / 5, words / 2 * (2 + 6 + VC_HAND_NAMES),
                                             &h->first);
  if (!h->named)
    psx_vc_hand_full(h->set);
  memset(h->near_, 0, sizeof h->near_);
}

static inline void HandVertex(MobyHand *h, const NgteRtp *t, u32 i) {
  float cam[3];
  if (__builtin_expect(psx_vc_hand_vert(h->set, h->first + i, t->m1, t->m2, t->m3, t->sz3, t->flag, t->sxy, cam), 0)) {
    memcpy(h->cam[i], cam, sizeof cam);
    h->near_[i / 32] |= 1u << (i % 32);
  }
}

/* the RTPS of vertex i: its entry (hand), or recorded in the vertex cache */
static inline NgteRtp Project(const NgteProj *P, u32 vxy, u32 vz, MobyHand *hand, u32 i) {
  if (hand) {
    const NgteRtp t = ngte_rtps(P, ngte_vx(vxy), ngte_vy(vxy), ngte_vz(vz));
    HandVertex(hand, &t, i);
    return t;
  }
  return ngte_rtps_w(P, vxy, vz);
}

/* before a moby's projections: the projection they are made with */
static inline void HandProj(MobyHand *hand, const NgteProj *P, u32 n) {
  if (hand) {
    psx_vc_hand_proj(hand->set, P->ofx, P->ofy, P->h);
    hand->made += n;
  }
}

/* Clip flags below a screen x/y word shifted left 5: above, below, left of
 * and right of the screen. */
static inline u32 ClipFlags(u32 sxy) {
  u32 flags = sxy << 5;
  if ((s32)(sxy - 0x10000u) <= 0)
    flags |= 1;
  if ((s32)(sxy - 0x1000000u) >= 0)
    flags |= 2;
  if ((s32)(sxy << 16) <= 0)
    flags |= 4;
  if ((s32)((sxy << 16) - 0x2000000u) >= 0)
    flags |= 8;
  return flags;
}


static inline void SetFarColour(u32 c) {
  CTC2((c << 4) & 0xFF0, 21);
  CTC2((c >> 4) & 0xFF0, 22);
  CTC2((c >> 12) & 0xFF0, 23);
}

/* Transform a frame's n vertices: screen positions (or, with clip, clip
 * words) to xy, depths to depth. The asm loads the next vertex into V0 while
 * the GTE works on the current one, so V0 ends up holding the vertex after
 * the last; so does this. With clip, 0 when every vertex is off the same
 * side of the screen. */

/* Transform, native: the projection read after the record's set-up; the
 * last four RTPS and the vertex left in V0 go to the sync. */
static inline int TransformN(const NgteProj *P, NgteSync *sync, VtxStream cur, u32 n, u32 shift,
                             u32 *xy, u32 *depth, int clip, SatState *sat, MobyHand *hand) {
  u32 all_out = ~0u, raw = *cur.word++, delta = raw & 1, i = 0;
  Vtx v;
  VtxLoad(&v, raw);
  HandProj(hand, P, n); /* #376 */
  ngte_rtps_run(sync, n);
  do {
    const u32 vxy = v.x + (v.y << 16), vz = v.z;
    const NgteRtp t = Project(P, vxy, vz, hand, i);
    SatName(sat, &t, i); /* #310 */
    if (i + 4 >= n)
      ngte_rtps_rec(sync, vxy, vz, NGTE_RD_SZ3);
    raw = StreamNext(&cur, delta);
    VtxNext(&v, raw, delta, shift);
    depth[i] = t.sz3;
    delta = raw & 1;
    if (clip) {
      u32 flags = ClipFlags(t.sxy);
      all_out &= flags;
      xy[i] = flags;
    } else {
      xy[i] = t.sxy;
    }
  } while (++i != n);
  ngte_v0(sync, v.x + (v.y << 16), v.z);
  return !clip || (s32)(all_out & 0x1F) <= 0;
}

/* fast_render=3: TransformBlend below as values. The far colour (the next
 * frame's vertex, INTPL's target) is left as the asm leaves it, the one
 * after the last; V0's vertex (the blend after the last) goes to SYNC for a
 * sprite's projection. */
static inline int TransformBlendN(NgteSync *sync, VtxStream cur, VtxStream next, u32 n, u32 progress,
                                  u32 shift, u32 *xy, u32 *depth, int clip, SatState *sat,
                                  MobyHand *hand) {
  const NgteProj P = ngte_proj_get();
  const int ir0 = (s16)progress;
  u32 all_out = ~0u, i = 0;
  u32 raw = *cur.word++, delta = raw & 1;
  u32 nraw = *next.word++, ndelta = nraw & 1;
  u32 vz, vxy;
  Vtx v, nv;
  NgteCol b;
  HandProj(hand, &P, n); /* #376 */
  VtxLoad(&v, raw);
  VtxLoad(&nv, nraw);
  b = ngte_intpl((s16)v.z, (s16)v.x, (s16)v.y, ir0, (s32)nv.z, (s32)nv.x, (s32)nv.y, 0);
  vz = (u32)b.mac1;
  vxy = (u32)b.mac2 + ((u32)b.mac3 << 16);
  raw = StreamNext(&cur, delta);
  do {
    const NgteRtp t = Project(&P, vxy, vz, hand, i);
    SatName(sat, &t, i); /* #310 */
    nraw = StreamNext(&next, ndelta);
    VtxNext(&v, raw, delta, shift);
    delta = raw & 1;
    VtxNext(&nv, nraw, ndelta, shift);
    b = ngte_intpl((s16)v.z, (s16)v.x, (s16)v.y, ir0, (s32)nv.z, (s32)nv.x, (s32)nv.y, 0);
    vz = (u32)b.mac1;
    vxy = (u32)b.mac2 + ((u32)b.mac3 << 16);
    raw = StreamNext(&cur, delta);
    ndelta = nraw & 1;
    depth[i] = t.sz3;
    if (clip) {
      u32 flags = ClipFlags(t.sxy);
      all_out &= flags;
      xy[i] = flags;
    } else {
      xy[i] = t.sxy;
    }
  } while (++i != n);
  CTC2(nv.z, 21);
  CTC2(nv.x, 22);
  CTC2(nv.y, 23);
  ngte_v0(sync, vxy, vz);
  return !clip || (s32)(all_out & 0x1F) <= 0;
}

/* What the face loop works with (the asm's registers). */
typedef struct {
  u32 prim;          /* t8: the next primitive */
  u32 buckets;       /* s3: bucket 0 */
  u32 lowest;        /* s4: the lowest bucket used (from bucket 0x120) */
  u32 highest;       /* s5: the highest (from bucket 0) */
  u32 bias;          /* s6: subtracted from the depths */
  u32 zshift;        /* s7: depth to bucket */
  u32 tex_bias;      /* s2: added to the first texture word */
  const u8 *colours; /* t9 */
  const u8 *depth;   /* gp: the vertex depths */
  const u8 *xy;      /* sp: the screen positions or clip words */
  int clip;          /* s7's sign */
  NgteSync *sync;    /* native GTE commands pending, or 0: the register file */
  /* #243, for the vertex cache: the record's vertices (each projected once,
   * in order, before the faces) and the sprites' projections since */
  u32 nvert, nspr;
  /* #310: the record named its vertices (every face's are kept), and the
   * names' seq */
  int sat;
  u32 seq;
  MobyHand *hand; /* #376: the draw's corners are handed to the walk (else NULL) */
} FaceCtx;

/* #376: the names of the next record's corners (their vertices' byte offsets,
 * in the primitive's order), in the pool in front of it. at: the entry that
 * names them all instead (a sprite's centre), or HAND_EACH */
#define HAND_EACH 0xFFFFFFFFu
static inline void HandNames(const FaceCtx *c, u32 i0, u32 i1, u32 i2, u32 i3, u32 at) {
  const MobyHand *const h = c->hand;
  if (__builtin_expect(h == NULL, 1) || g_nd.wp >= g_nd.lim)
    return;
  if (!h->named || i0 >> 2 >= h->n || i1 >> 2 >= h->n || i2 >> 2 >= h->n || i3 >> 2 >= h->n)
    psx_vc_hand_unnamed(h->set, g_nd.wp);
  else if (at != HAND_EACH)
    psx_vc_hand_name(h->set, g_nd.wp, at, at, at, at);
  else
    psx_vc_hand_name(h->set, g_nd.wp, h->first + (i0 >> 2), h->first + (i1 >> 2), h->first + (i2 >> 2),
                     h->first + (i3 >> 2));
  g_nd.wp += VC_HAND_NAMES;
}

/* #376: a triangle dropped with no area (m, its NCLIP), its corners in the
 * order in which it would face the camera; a two-sided one does in both */
static inline void HandDrop(const FaceCtx *c, u32 m, u32 two, u32 i0, u32 i1, u32 i2, u32 xy0, u32 xy1, u32 xy2) {
  const MobyHand *const h = c->hand;
  if (m != 0 || __builtin_expect(h == NULL, 1))
    return;
  if (!h->named || i0 >> 2 >= h->n || i1 >> 2 >= h->n || i2 >> 2 >= h->n)
    return;
  i0 = h->first + (i0 >> 2), i1 = h->first + (i1 >> 2), i2 = h->first + (i2 >> 2);
  psx_vc_hand_pin(h->set, i0, i1, i2, xy0, xy1, xy2, two != 0);
}

/* #310: a face drawn (n vertices at byte offsets iv, index * 4, and screen
 * words xy, in the primitive's order) of a record that named its vertices:
 * each kept at its name, under its vertices' keys mixed (VCD_PIECE_V, u/v 0).
 * #325: and kept a second time under its keys and hw mixed: hw[k] the
 * halfword the walk reads after vertex k's x/y (a textured face's u/v, an
 * untextured one's next colour's red and green), the primitive's last
 * vertex's 0 (an untextured face's lies past it). A far moby's faces whose
 * keys are all the same have different u/v or lighting, so where two names
 * under the keys alone leave neither (vcache.c nm_put), the walk looks here */
static void SatKeep(const FaceCtx *c, u32 n, const u32 *iv, const u32 *xy, const u32 *hw) {
  u32 an = 0, ah = 0, k;
  for (k = 0; k < n; k++) {
    an ^= VCD_PIECE_V(xy[k], 0, k);
    ah ^= VCD_PIECE_V(xy[k], k + 1 < n ? hw[k] : 0, k);
  }
  for (k = 0; k < n; k++)
    PSX_VC_DERIVE(VCD(VCD_PERSP, VCD_NAMED) | VCD_SELF | VCD_KEEP, xy[k], xy[k],
                    MOBY_NAME(c->seq, iv[k] >> 2), 0, (int)VCD_CORNER(an, k));
  if (ah != an) /* (#325) */
    for (k = 0; k < n; k++)
      PSX_VC_DERIVE(VCD(VCD_PERSP, VCD_NAMED) | VCD_SELF | VCD_KEEP, xy[k], xy[k],
                    MOBY_NAME(c->seq, iv[k] >> 2), 0, (int)VCD_CORNER(ah, k));
}
/* the indices, the screen words, then the halfwords (#325) */
#define SAT_KEEP(c, n, ...)                                                                        \
  do {                                                                                             \
    if (__builtin_expect((c)->sat, 0)) {                                                   \
      const u32 kv_[] = {__VA_ARGS__};                                                             \
      SatKeep((c), (n), kv_, kv_ + (n), kv_ + 2 * (n));                                            \
    }                                                                                              \
  } while (0)

/* Put the next primitive (size bytes, an ND_K_* kind) at the end of a
 * bucket's chain. With native_draw=1 (decisions D82, native_draw.h) it goes
 * as the vertices PsyCross would make of it: into the marker at the
 * bucket's tail, or as a marker linked in its place. */
HAND_INLINE void LinkTo(FaceCtx *c, u32 bucket, u32 size) {
  u32 *b = (u32 *)P32_DEC((uintptr_t)bucket);
  u32 last = b[0];
  b[0] = c->prim;
  if (last) {
    u32 t = MIPS_KUSEG(last);
    AT16(t) = (u16)c->prim;
    AT8(t + 2) = (u8)(c->prim >> 16);
  } else {
    if ((s32)(c->lowest - bucket) > 0)
      c->lowest = bucket;
    b[1] = c->prim;
    if ((s32)(c->highest - bucket) < 0)
      c->highest = bucket;
  }
  c->prim += size;
}

HAND_INLINE void Link(FaceCtx *c, u32 bucket, u32 size, int kind) {
  if (g_nd.on && nd_take(kind, *(u32 *)P32_DEC((uintptr_t)bucket), c->prim)) {
    c->prim += size;
    return;
  }
  LinkTo(c, bucket, size);
}

/* Link for a record built from values (D86, nd_open's r): the primitive's
 * stores after the face's last check are skipped. */
HAND_INLINE void LinkRec(FaceCtx *c, u32 bucket, u32 size, u32 *r) {
  if (nd_commit(r, *(u32 *)P32_DEC((uintptr_t)bucket), c->prim)) {
    c->prim += size;
    return;
  }
  LinkTo(c, bucket, size);
}

/* A face's depth bias, bits 28-31 of its colour word, doubled. */
#define FACE_ZOFF(cw) ((u32)((s32)(cw) >> 28) << 1)
/* A colour, by its byte offset into the colour table. */
#define COLOUR(c, off) WORD_AT((c)->colours, (off))
/* A vertex's depth (i: its byte offset into the xy list): a word per vertex
 * in the regular draw loop; in the specular one (wide), the half word that
 * starts an 8-byte entry, its camera-space position after it. */
#define VERT_DEPTH(c, i, wide)                                                 \
  ((wide) ? (u32) * (const u16 *)((c)->depth + (i) * 2) : WORD_AT((c)->depth, (i)))

/* A Gouraud triangle (POLY_G3) or a textured one (POLY_GT3), its vertices'
 * byte offsets i0-i2 and colours col0 (code byte clear)-col2. tex: the
 * face's texture words end there. uv3: the second half of a quad, whose
 * first vertex is the quad's fourth: its uv3 replaces uv0. The asm stores a
 * G3's colours before it knows the face is in front of the camera. */
HAND_INLINE void EmitTriangle(FaceCtx *c, const u32 *tex, u32 i0, u32 i1, u32 i2, u32 col0,
                              u32 col1, u32 col2, u32 cw, u32 textured, int uv3, int wide) {
  const u32 p = c->prim;
  u32 z0 = VERT_DEPTH(c, i0, wide), z1 = VERT_DEPTH(c, i1, wide), z2 = VERT_DEPTH(c, i2, wide);
  u32 sum = z0 + (z0 >> 1) - c->bias + z1 + (z1 >> 1) + z2, key;
  u32 *r;
  if (!textured) {
    AT32(p + 0x4) = col0 + 0x30000000u;
    AT32(p + 0xC) = col1;
    AT32(p + 0x14) = col2;
    if ((s32)sum < 0)
      return;
    key = (u32)((s32)sum >> c->zshift) + FACE_ZOFF(cw);
    if ((s32)key < 0)
      return;
    SAT_KEEP(c, 3, i0, i1, i2, AT32(p + 0x8), AT32(p + 0x10), AT32(p + 0x18), col1 & 0xFFFFu,
             col2 & 0xFFFFu, 0); /* #310, #325 */
    HandNames(c, i0, i1, i2, i0, HAND_EACH); /* #376 */
    if ((r = nd_open(3)) != NULL) {
      nd_mk_g3(r, col0 + 0x30000000u, AT32(p + 0x8), col1, AT32(p + 0x10), col2, AT32(p + 0x18));
      LinkRec(c, (key << 3) + c->buckets, 0x1C, r);
      return;
    }
    AT32(p) = 0x06000000u;
    Link(c, (key << 3) + c->buckets, 0x1C, ND_K_G3);
  } else {
    u32 tex2;
    if ((s32)sum < 0)
      return;
    key = (u32)((s32)sum >> c->zshift) + FACE_ZOFF(cw);
    if ((s32)key < 0)
      return;
    tex2 = tex[-1];
    SAT_KEEP(c, 3, i0, i1, i2, AT32(p + 0x8), AT32(p + 0x14), AT32(p + 0x20),
             (uv3 ? tex2 >> 16 : tex[-3] + c->tex_bias) & 0xFFFFu, tex[-2] & 0xFFFFu,
             tex2 & 0xFFFFu); /* #310, #325 */
    HandNames(c, i0, i1, i2, i0, HAND_EACH); /* #376 */
    if ((r = nd_open(3)) != NULL) {
      /* the record from the values (D86); the xy the face loop stored */
      u32 uv0 = tex[-3] + c->tex_bias;
      if (uv3)
        uv0 = (uv0 & 0xFFFF0000u) | (tex2 >> 16);
      nd_mk_gt3(r, col0 + 0x34000000u + ((cw & 1) << 25), AT32(p + 0x8), uv0, col1, AT32(p + 0x14),
                tex[-2], col2, AT32(p + 0x20), tex2);
      LinkRec(c, (key << 3) + c->buckets, 0x28, r);
      return;
    }
    AT32(p + 0x1C) = col2;
    AT32(p + 0x10) = col1;
    AT32(p + 0x4) = col0 + 0x34000000u + ((cw & 1) << 25);
    AT32(p + 0xC) = tex[-3] + c->tex_bias;
    if (uv3)
      AT16(p + 0xC) = (u16)(tex2 >> 16);
    AT32(p) = 0x09000000u;
    AT32(p + 0x18) = tex[-2];
    AT32(p + 0x24) = tex2;
    Link(c, (key << 3) + c->buckets, 0x28, ND_K_GT3);
  }
}

/* A whole quad: POLY_G4 or POLY_GT4. The asm stores a G4's colours, and its
 * tag, before it has the last depth check. */
HAND_INLINE void EmitQuad(FaceCtx *c, const u32 *tex, u32 i0, u32 i1, u32 i2, u32 i3, u32 c0,
                          u32 c1, u32 c3, u32 cw, u32 textured, int wide) {
  const u32 p = c->prim;
  u32 col0 = (COLOUR(c, c0) << 8) >> 8;
  u32 col1 = COLOUR(c, c1), col2 = COLOUR(c, (cw << 1) & 0x7FC);
  u32 col3 = COLOUR(c, c3);
  u32 sum = VERT_DEPTH(c, i0, wide) - c->bias + VERT_DEPTH(c, i1, wide) + VERT_DEPTH(c, i2, wide) +
            VERT_DEPTH(c, i3, wide);
  u32 zoff = FACE_ZOFF(cw) << c->zshift;
  u32 *r;
  if (!textured) {
    AT32(p + 0x4) = col0 + 0x38000000u;
    AT32(p + 0xC) = col1;
    AT32(p + 0x14) = col2;
    AT32(p + 0x1C) = col3;
    if ((s32)sum < 0)
      return;
    AT32(p) = 0x08000000u;
    sum += zoff;
    if ((s32)sum < 0)
      return;
    SAT_KEEP(c, 4, i0, i1, i2, i3, AT32(p + 0x8), AT32(p + 0x10), AT32(p + 0x18),
             AT32(p + 0x20), col1 & 0xFFFFu, col2 & 0xFFFFu, col3 & 0xFFFFu, 0); /* #310, #325 */
    HandNames(c, i0, i1, i2, i3, HAND_EACH); /* #376 */
    if ((r = nd_open(4)) != NULL) {
      nd_mk_g4(r, col0 + 0x38000000u, AT32(p + 0x8), col1, AT32(p + 0x10), col2, AT32(p + 0x18),
               col3, AT32(p + 0x20));
      LinkRec(c, ((u32)((s32)sum >> c->zshift) << 3) + c->buckets, 0x24, r);
      return;
    }
    Link(c, ((u32)((s32)sum >> c->zshift) << 3) + c->buckets, 0x24, ND_K_G4);
  } else {
    u32 tex2;
    if ((s32)sum < 0)
      return;
    sum += zoff;
    if ((s32)sum < 0)
      return;
    tex2 = tex[-1];
    SAT_KEEP(c, 4, i0, i1, i2, i3, AT32(p + 0x8), AT32(p + 0x14), AT32(p + 0x20),
             AT32(p + 0x2C), (tex[-3] + c->tex_bias) & 0xFFFFu, tex[-2] & 0xFFFFu,
             tex2 & 0xFFFFu, tex2 >> 16); /* #310, #325 */
    HandNames(c, i0, i1, i2, i3, HAND_EACH); /* #376 */
    if ((r = nd_open(4)) != NULL) {
      nd_mk_gt4(r, col0 + 0x3C000000u + ((cw & 1) << 25), AT32(p + 0x8), tex[-3] + c->tex_bias, col1,
                AT32(p + 0x14), tex[-2], col2, AT32(p + 0x20), tex2, col3, AT32(p + 0x2C),
                tex2 >> 16);
      LinkRec(c, ((u32)((s32)sum >> c->zshift) << 3) + c->buckets, 0x34, r);
      return;
    }
    AT32(p + 0x28) = col3;
    AT32(p + 0x1C) = col2;
    AT32(p + 0x10) = col1;
    AT32(p + 0x4) = col0 + 0x3C000000u + ((cw & 1) << 25);
    AT32(p) = 0x0C000000u;
    AT32(p + 0xC) = tex[-3] + c->tex_bias;
    AT32(p + 0x18) = tex[-2];
    AT32(p + 0x24) = tex2;
    AT32(p + 0x30) = tex2 >> 16;
    Link(c, ((u32)((s32)sum >> c->zshift) << 3) + c->buckets, 0x34, ND_K_GT4);
  }
}

/* With clip, the xy list holds clip words: a face whose vertices are all
 * off the same side isn't drawn, the others get their positions back. */
#define CLIP_OUT(flags) ((s32)((flags) & 0x1F) > 0)
#define CLIP_XY(w) ((u32)((s32)(w) >> 5))

/* A triangle (face word bit 31 clear): 2 words, 5 textured. */
HAND_INLINE const u32 *DrawTriangle(FaceCtx *c, const u32 *f) {
  const u32 fw = f[0], cw = f[1], textured = fw & FACE_TEXTURED;
  const u32 i0 = (fw >> 20) & 0x7FC, i1 = (fw >> 11) & 0x7FC, i2 = (fw >> 2) & 0x7FC;
  const u32 *next = f + (textured ? 5 : 2);
  const u32 p = c->prim;
  u32 xy0 = WORD_AT(c->xy, i0), xy1 = WORD_AT(c->xy, i1), xy2 = WORD_AT(c->xy, i2), m;
  if (c->clip) {
    if (CLIP_OUT(xy0 & xy1 & xy2))
      return next;
    xy0 = CLIP_XY(xy0);
    xy1 = CLIP_XY(xy1);
    xy2 = CLIP_XY(xy2);
  }
  ngte_sxy(c->sync, xy0, xy1, xy2);
  m = (u32)ngte_nclip_s(c->sync);
  AT32(p + 0x8) = xy0;
  if (textured) {
    AT32(p + 0x14) = xy1;
    AT32(p + 0x20) = xy2;
  } else {
    AT32(p + 0x10) = xy1;
    AT32(p + 0x18) = xy2;
  }
  if (fw & FACE_HIDDEN)
    return next;
  HandDrop(c, m, fw & FACE_TWO_SIDED, i0, i1, i2, xy0, xy1, xy2); /* #376 */
  if (fw & FACE_TWO_SIDED ? m == 0 : (s32)m <= 0)
    return next; /* edge-on, or facing away */
  EmitTriangle(c, next, i0, i1, i2, (COLOUR(c, (cw >> 17) & 0x7FC) << 8) >> 8,
               COLOUR(c, (cw >> 8) & 0x7FC), COLOUR(c, (cw << 1) & 0x7FC), cw, textured, 0, 0);
  return next;
}

/* A quad (face word bit 31): 3 words, 6 textured. It's tested as two
 * triangles, (0 1 2) and (3 1 2); when only one faces the camera, that one
 * is drawn as a triangle. */
HAND_INLINE const u32 *DrawQuad(FaceCtx *c, const u32 *f) {
  const u32 fw = f[0], cw = f[1], w2 = f[2], textured = fw & FACE_TEXTURED;
  const u32 i0 = (fw >> 20) & 0x7FC, i1 = (fw >> 11) & 0x7FC, i2 = (fw >> 2) & 0x7FC;
  const u32 i3 = w2 & 0x7FC;
  const u32 *next = f + (textured ? 6 : 3);
  const u32 p = c->prim;
  u32 xy0 = WORD_AT(c->xy, i0), xy1 = WORD_AT(c->xy, i1), xy2 = WORD_AT(c->xy, i2);
  u32 xy3 = WORD_AT(c->xy, i3), m, m2, c0, c1, c3;
  if (c->clip) {
    if (CLIP_OUT(xy0 & xy1 & xy2 & xy3))
      return next;
    xy0 = CLIP_XY(xy0);
    xy1 = CLIP_XY(xy1);
    xy2 = CLIP_XY(xy2);
    xy3 = CLIP_XY(xy3);
  }
  ngte_sxy(c->sync, xy0, xy1, xy2);
  if (fw & FACE_HIDDEN)
    return next;
  m = (u32)ngte_nclip_s(c->sync);
  AT32(p + 0x8) = xy0;
  if (textured) {
    AT32(p + 0x14) = xy1;
    AT32(p + 0x20) = xy2;
    AT32(p + 0x2C) = xy3;
  } else {
    AT32(p + 0x10) = xy1;
    AT32(p + 0x18) = xy2;
    AT32(p + 0x20) = xy3;
  }
  ngte_sxy0(c->sync, xy3);
  if ((fw & FACE_TWO_SIDED) && (s32)m > 0)
    m = 0u - m;
  m2 = (u32)ngte_nclip_s(c->sync);
  if ((fw & FACE_TWO_SIDED) && (s32)m2 < 0)
    m2 = 0u - m2;
  HandDrop(c, m, fw & FACE_TWO_SIDED, i1, i0, i2, xy1, xy0, xy2); /* #376 (the first half faces the other way) */
  HandDrop(c, m2, fw & FACE_TWO_SIDED, i3, i1, i2, xy3, xy1, xy2);
  c0 = (cw >> 17) & 0x7FC;
  c1 = (cw >> 8) & 0x7FC;
  c3 = (w2 >> 9) & 0x7FC;
  if ((s32)m < 0) {
    if ((s32)m2 > 0)
      EmitQuad(c, next, i0, i1, i2, i3, c0, c1, c3, cw, textured, 0);
    else
      EmitTriangle(c, next, i0, i1, i2, (COLOUR(c, c0) << 8) >> 8, COLOUR(c, c1),
                   COLOUR(c, (cw << 1) & 0x7FC), cw, textured, 0, 0);
  } else if ((s32)m2 > 0) {
    AT32(p + 0x8) = xy3;
    EmitTriangle(c, next, i3, i1, i2, (COLOUR(c, c3) << 8) >> 8, COLOUR(c, c1),
                 COLOUR(c, (cw << 1) & 0x7FC), cw, textured, 1, 0);
  }
  return next;
}

/* A sprite (a quad with bit 2): a screen-facing textured square (POLY_FT4)
 * at its first vertex, cw's bits 10-18 wide and 1-9 high in model units;
 * 5 words. RTPS with the matrix's last row cleared and the vertex's depth as
 * TRZ leaves the projection's scale in MAC0 (DQA H/SZ), and GPF scales the
 * size by it. The asm leaves the GTE that way, and adds the face's hidden
 * bit to the depth where the depth bias would go. */
HAND_INLINE const u32 *DrawSprite(FaceCtx *c, const u32 *f, int wide) {
  const u32 fw = f[0], cw = f[1];
  const u32 i0 = (fw >> 20) & 0x7FC;
  const u32 *next = f + 5;
  const u32 p = c->prim;
  u32 xy = WORD_AT(c->xy, i0), z, col, d, bucket, scale, w, h, x, y, xr, yb;
  if (c->clip) {
    if (CLIP_OUT(xy))
      return next;
    xy = CLIP_XY(xy);
  }
  z = VERT_DEPTH(c, i0, wide);
  CTC2(0x100u, 27); /* DQA */
  CTC2(0u, 28);     /* DQB */
  CTC2(0u, 3);      /* R31R32 */
  CTC2(0u, 4);      /* R33 */
  CTC2(z, 7);       /* TRZ */
  {
    /* the projection's scale (MAC0) at that depth: V0's x and y don't
     * reach it, but it is the vertex the asm left there (the vertex cache
     * sees it); GPF scales the size by it (IR3 the RTPS's, unread) */
    const NgteProj P = ngte_proj_get();
    const int named = c->hand && c->hand->named; /* #376: its projection isn't recorded either */
    const NgteRtp o = named ? ngte_rtps(&P, ngte_vx(c->sync->v0xy), ngte_vy(c->sync->v0xy), ngte_vz(c->sync->v0z))
                            : ngte_rtps_w(&P, c->sync->v0xy, c->sync->v0z);
    NgteCol g;
    if (named)
      c->hand->made++;
    c->nspr++; /* (#243: a projection the vertex cache counts) */
    col = COLOUR(c, (cw >> 17) & 0x7FC);
    d = (z << 2) + (fw & FACE_HIDDEN) - c->bias;
    if ((s32)d <= 0)
      return next;
    bucket = ((u32)((s32)d >> c->zshift) << 3) + c->buckets;
    scale = (u32)o.mac0;
    g = ngte_gpf0((s16)((cw >> 10) & 0x1FF), (s16)((cw >> 1) & 0x1FF), o.ir3, (s16)(scale >> 12), 0);
    w = (u32)g.mac1 >> 11;
    h = (u32)g.mac2 >> 11;
  }
  col = ((col << 8) >> 8) + 0x2C000000u + ((cw & 1) << 25);
  x = xy & 0xFFFF;
  y = xy >> 16;
  xr = x + (w >> 1);
  yb = y + (h >> 1);
  AT32(p + 0x4) = col;
  AT32(p + 0xC) = f[2];
  AT32(p + 0x14) = f[3];
  AT32(p + 0x1C) = f[4];
  AT32(p + 0x24) = f[4] >> 16;
  AT16(p + 0x8) = (u16)(xr - w);
  AT16(p + 0xA) = (u16)(yb - h);
  AT16(p + 0x10) = (u16)xr;
  AT16(p + 0x12) = (u16)(yb - h);
  AT16(p + 0x18) = (u16)(xr - w);
  AT16(p + 0x1A) = (u16)yb;
  AT16(p + 0x20) = (u16)xr;
  AT16(p + 0x22) = (u16)yb;
  /* #243: for the vertex cache, as ParticlesDraw's screen-facing quads
   * (#209, #231): each corner is the centre's exact place plus its offset
   * from it, at the centre's depth (VCD_OFFSET; a sprite's corner gives way
   * to every other renderer's). The quad names its centre by the
   * projection that made it (VCD_SELF: the record's projection of its first
   * vertex, nvert - 1 - i0 / 4 vertices and nspr sprites back) and its
   * corners as its own (VCD_OWN), under all four corners' keys mixed. */
  if (c->hand && c->hand->named) {
    /* #376: the corners are named by the centre's entry; one of its own where
     * the vertex's is the capped place of a near model's corner */
    const MobyHand *const m = c->hand;
    const u32 j = i0 >> 2;
    u32 at = m->first + j;
    if (j < m->n && (m->near_[j / 32] >> (j % 32) & 1))
      at = psx_vc_hand_centre(m->set, m->cam[j], xy);
    HandNames(c, i0, i0, i0, i0, at);
  } else if (__builtin_expect(g_psyxRtpDeriveHook != 0, 0)) {
    const u32 k0 = (u16)(xr - w) | (u32)(u16)(yb - h) << 16, k1 = (u16)xr | (u32)(u16)(yb - h) << 16;
    const u32 k2 = (u16)(xr - w) | (u32)(u16)yb << 16, k3 = (u16)xr | (u32)(u16)yb << 16;
    const u32 an = VCD_QUAD_ANCHOR(k0, k1, k2, k3);
    const s32 cxs = (s16)x, cys = (s16)y;
    PSX_VC_DERIVE(VCD(VCD_ALIAS, VCD_MOBY_SPRITE) | VCD_SELF, xy, xy, an,
                  (int)(c->nvert - 1u - (i0 >> 2) + c->nspr), 0);
#define SPRITE_HO(k)                                                                               \
  PSX_VC_DERIVE(VCD(VCD_OFFSET, VCD_MOBY_SPRITE) | VCD_OWN, (k), xy, an,                          \
                (s32)(s16)(k) - cxs, (s32)(s16)((k) >> 16) - cys)
    SPRITE_HO(k0);
    SPRITE_HO(k1);
    SPRITE_HO(k2);
    SPRITE_HO(k3);
#undef SPRITE_HO
    HandNames(c, i0, i0, i0, i0, HAND_EACH); /* #376: (a moby without room) */
  }
  AT32(p) = 0x09000000u;
  Link(c, bucket, 0x28, ND_K_FT4);
  return next;
}

/* Link the buckets used, highest first, into the world OT's slots (8 bytes:
 * last primitive, first), span bytes of buckets per slot, going down from
 * the moby's own slot; each slot's chain gets them after what it has. The
 * buckets are left empty. */
static void LinkBuckets(const FaceCtx *c, u32 zone, u32 rbk) {
  const u32 sh = ((rbk >> 8) + (rbk & 0xFF)) & 31; /* scale + depth scale */
  const u32 span = 0x100u >> sh;
  const u32 stop = c->lowest - 8;
  const u32 ot = *(u32 *)g_WorldOT;
  u32 slot = (zone << 3) + (0x20u << sh) - 8;
  u32 below = PSX_ADDR(D_8006FCF4) + 0x800 - c->highest, bucket = c->highest, at;
  below = (s32)below >= 0 ? below << sh : 0;
  slot -= (below >> 8) << 3;
  if ((s32)slot < 0)
    slot = 0;
  at = slot + ot;
  for (;;) {
    const u32 ot_slot = MIPS_KUSEG(at);
    u32 tail = AT32(ot_slot), low = bucket - span;
    if ((s32)(stop - low) > 0)
      low = stop;
    if (!tail) {
      /* an empty slot starts with the first non-empty bucket */
      for (;;) {
        u32 head;
        if (bucket == low)
          goto slot_done;
        head = AT32(bucket + 4);
        bucket -= 8;
        if (head) {
          tail = AT32(bucket + 8);
          AT32(ot_slot + 4) = head;
          AT32(bucket + 0xC) = 0;
          AT32(bucket + 8) = 0;
          break;
        }
      }
    }
    while (bucket != low) {
      u32 head = AT32(bucket + 4), last, t;
      bucket -= 8;
      if (!head)
        continue;
      last = AT32(bucket + 8);
      t = MIPS_KUSEG(tail);
      AT16(t) = (u16)head;
      AT8(t + 2) = (u8)(head >> 16);
      tail = last;
      AT32(bucket + 8) = 0;
      AT32(bucket + 0xC) = 0;
    }
  slot_done:
    AT32(ot_slot) = tail;
    if (low == stop)
      break;
    if (at != ot)
      at -= 8;
  }
}

/* The presenter build (stage 7d, D123; render_ctx_names.h). The game's draw
 * writes a frame's replacement faces into the model's face list and puts
 * the old ones back after (RestoreFaces): a write to data the game shares.
 * The presenter copies the list (its first word is its length) and makes
 * the replacements in the copy, which PickFaces then draws; the save list
 * in its work area is written as the game's is. A list too long for the
 * copy is drawn without them, and counted.
 * Stage 7f (D126): while the presenter draws on its own core beside the
 * game's draw (g_faces_copy, present.c), the game's build replaces in a
 * copy too, so no draw writes a model's faces while the other reads them;
 * a list too long for its copy is then replaced in place, as before, and
 * counted (g_faces_in_place). */
static u32 s_faces[0x4000];
static int s_faces_on; /* s_faces holds this record's faces */
#if RENDER_PRES
extern unsigned g_pres_face_misses;
#define FACES_COPY 1
#define FACES_PRES 1
#else
extern int g_faces_copy;
extern unsigned g_faces_in_place;
#define FACES_COPY g_faces_copy
#define FACES_PRES 0
#endif
/* the check's counts (render_ctx.c): the game's draws' records with
 * replacements, the model whose faces are replaced in place now, and the
 * presenter's reads of that model's faces then */
extern unsigned g_faces_swaps, g_pres_face_overlaps;
extern volatile u32 g_pres_faces_busy;

/* Put back the faces the frame replaced. */
static void RestoreFaces(void) {
#if RENDER_PRES
  s_faces_on = 0; /* the model was never changed */
#else
  if (s_faces_on) { /* 7f: replaced in the copy; the model was never changed */
    s_faces_on = 0;
    return;
  }
  g_pres_faces_busy = 0; /* (the old faces go back below) */
  const u32 *save = (const u32 *)(D_8006FCF4 + TBL_FACE_SAVE);
  u32 e;
  while ((e = *save++) != 0) {
    u32 n = e & 0xFF;
    u32 *face = (u32 *)(uintptr_t)MEM_ADDR24(e >> 8);
    while (n--)
      *face++ = *save++;
  }
#endif
}

/* A record's set-up, shared by the regular and the specular draw loops. */
typedef struct {
  const MobyAnim *anim;
  const MobyFrame *frame;
  u32 flags;
  u32 progress; /* INTPL's IR0, 0 for one frame */
  u32 shift;    /* the delta stream's scale */
  u32 zone;     /* the OT zone (also in GBK) */
  u32 rbk;      /* depth scale | model scale << 8 (also in RBK) */
  u32 bbk;      /* depth less the depth scale's bias (also in BBK) */
  s32 detail;   /* also in ZSF4 */
  int clip;
} RecState;

/* The OT zone, the moby's position scaled by the model's scale (then, with
 * a scale override, by that), its matrix and the detail into the GTE.
 * 0: too far once scaled, not drawn. The GTE's back colour keeps the depth
 * scales and zone for later. */
static inline int RecordBegin(const MobyRecord *rec, RecState *s) {
  const u32 flags = rec->m_Flags;
  const s32 depth_offset = (s32)(flags << 8) >> 24;
  const u32 depth_scale = (flags >> 24) & 0x1F;
  u32 x, y, z, scale;
  s->flags = flags;
  s->anim = HPTR(const MobyAnim, rec->m_Anim);
  s->frame = HPTR(const MobyFrame, rec->m_Frame);
  s->progress = (flags & 0xFF00) >> 2;
  s->clip = (flags & REC_CLIP) != 0;
  scale = s->anim->m_Scale;
  s->shift = (s->anim->m_ShortEncodeShift + 1u) & 31;
  s->zone = (u32)((s32)rec->m_Pos[2] >> 5) - (u32)depth_offset;
  if ((s32)s->zone < 0)
    s->zone = 0;
  if ((s32)(s->zone - 0x110u) >= 0)
    s->zone += 0x20;
  x = (u32)((s32)(rec->m_Pos[0] << 2) >> (scale & 31));
  y = (u32)((s32)(rec->m_Pos[1] << 2) >> (scale & 31));
  z = (u32)((s32)(rec->m_Pos[2] << 2) >> (scale & 31));
  if (flags & 0xFF) {
    /* the scale override times the position (GPF, sf 0) */
    const NgteCol g = ngte_gpf0((s16)x, (s16)y, (s16)z, (s16)(flags & 0xFF), 0);
    z = (u32)(g.mac3 >> 5);
    y = (u32)(g.mac2 >> 5);
    x = (u32)(g.mac1 >> 5);
    if ((s32)(z - 0xF618u) > 0)
      return 0;
  }
  s->rbk = depth_scale + (scale << 8);
  s->bbk = z - (0x200u << depth_scale);
  CTC2(x, 5);
  CTC2(y, 6);
  CTC2(z, 7);
  CTC2(s->rbk, 13);
  CTC2(s->zone, 14);
  CTC2(s->bbk, 15);
  CTC2(rec->m_Matrix[0], 0);
  CTC2(rec->m_Matrix[1], 1);
  CTC2(rec->m_Matrix[2], 2);
  CTC2(rec->m_Matrix[3], 3);
  CTC2(rec->m_Matrix[4], 4);
  s->detail = (s32)rec->m_Matrix[4] >> 16;
  CTC2((u32)s->detail, 30);
  return 1;
}

/* The frame's face replacements (high detail only), saving the faces it
 * replaces to TBL_FACE_SAVE (RestoreFaces puts them back). */
static inline void ReplaceFaces(const RecState *s) {
  u32 *save = (u32 *)(D_8006FCF4 + TBL_FACE_SAVE);
  if (s->detail > 0 && s->frame->m_VertexColorOffset) {
    const u32 *swap = (const u32 *)s->frame + s->frame->m_VertexColorOffset;
    const u32 model_faces = s->anim->m_Faces;
    u32 w, bytes = 0;
#if RENDER_PRES
    if (g_pres_faces_busy == model_faces)
      g_pres_face_overlaps++;
#else
    g_faces_swaps++;
#endif
    if (FACES_COPY) {
      const u32 *list = HPTR(const u32, model_faces);
      bytes = 4u + list[0];
      s_faces_on = bytes <= sizeof s_faces;
      if (s_faces_on)
        memcpy(s_faces, list, bytes);
#if RENDER_PRES
      else
        g_pres_face_misses++;
#else
      else
        g_faces_in_place++;
#endif
    }
    do {
      u32 face_addr, k;
      u32 *face;
      w = *swap++;
      face_addr = (w & 0xFFFF) + model_faces;
      k = (w >> 24) & 0x7F;
      *save++ = (face_addr << 8) + k;
      if (s_faces_on || FACES_PRES) {
        face = s_faces + (w & 0xFFFF) / 4;
        if (!s_faces_on || (w & 0xFFFF) + k * 4 > bytes) {
          /* past the list: saved, not replaced (PickFaces draws the list
           * only, so the record's faces are the same) */
          const u32 *m = HPTR(const u32, face_addr);
          while (k--)
            *save++ = *m++, swap++;
          continue;
        }
      } else {
        face = HPTR(u32, face_addr);
        g_pres_faces_busy = model_faces;
      }
      while (k--) {
        *save++ = *face;
        *face++ = *swap++;
      }
    } while ((s32)w > 0);
  }
  *save = 0;
}

static inline VtxStream FrameStreams(const MobyFrame *f) {
  VtxStream v;
  v.word = (const u32 *)MEM_ANIM21(f->m_Data);
  v.half = (const s16 *)(v.word + f->m_ShortOffset);
  return v;
}

/* The faces and colours: high detail, fading into the low-detail colours
 * over its last 0x400 of distance; past it, low detail, fading into the fog
 * over 0x800 more where the level has it (g_SkipLowPolyWorld, in ZSF3).
 * Faded colours go to TBL_COLOURS. Sets c's colours and texture bias;
 * returns the faces. */
static inline const u32 *PickFaces(const RecState *s, FaceCtx *c) {
  const MobyAnim *anim = s->anim;
  u8 *const tbl = (u8 *)D_8006FCF4;
  const u32 *faces;
  c->tex_bias = 0;
  if (s->detail > 0) {
    faces = s_faces_on ? s_faces : HPTR(const u32, anim->m_Faces);
#if RENDER_PRES
    if (!s_faces_on && g_pres_faces_busy == anim->m_Faces)
      g_pres_face_overlaps++;
#endif
    if (s->detail - 0x400 >= 0) {
      c->colours = HPTR(const u8, anim->m_Colors);
    } else {
      const u32 k = 0u - ((u32)(s->detail - 0x400) << 2);
      const u32 *hp = HPTR(const u32, anim->m_Colors);
      const u32 *lp = HPTR(const u32, anim->m_LpColors);
      u32 *out = (u32 *)(tbl + TBL_COLOURS), i = 0, nc = anim->m_NumColors;
      {
        /* native; the far colour is left as the asm leaves it */
        c->tex_bias = (k >> 9) << 22;
        do {
          const u32 l = lp[i], rfc = (l << 4) & 0xFF0, gfc = (l >> 4) & 0xFF0, bfc = (l >> 12) & 0xFF0;
          if (i + 3 >= nc)
            ngte_dpcs_rec(c->sync, hp[i], k, rfc, gfc, bfc);
          out[i] = ngte_dpcs(hp[i], (s16)k, (s32)rfc, (s32)gfc, (s32)bfc).rgb2;
        } while (++i != nc);
        SetFarColour(lp[nc - 1]);
        c->colours = tbl + TBL_COLOURS;
        return faces;
      }
    }
  } else {
    s32 fog = s->detail + 0x800;
    faces = HPTR(const u32, anim->m_LpFaces);
    c->colours = HPTR(const u8, anim->m_LpColors);
    if ((s32)CFC2(29) > 0 && fog < 0) {
      const u32 *lp = HPTR(const u32, anim->m_LpColors);
      u32 *out = (u32 *)(tbl + TBL_COLOURS), i = 0, nc = anim->m_NumColors;
      fog = fog + 0x800 > 0 ? -fog : 0x7FF;
      c->tex_bias = (u32)fog << 1;
      {
        /* native; the far colour as the asm sets it */
        const u32 f = ((const u32 *)g_Cyclorama)[4];
        const u32 rfc = (f << 4) & 0xFF0, gfc = (f >> 4) & 0xFF0, bfc = (f >> 12) & 0xFF0;
        const int ir0 = (s16)c->tex_bias;
        do {
          if (i + 3 >= nc)
            ngte_dpcs_rec(c->sync, lp[i], c->tex_bias, rfc, gfc, bfc);
          out[i] = ngte_dpcs(lp[i], ir0, (s32)rfc, (s32)gfc, (s32)bfc).rgb2;
        } while (++i != nc);
        ngte_rgbc(c->sync, lp[nc]);
        SetFarColour(f);
        c->colours = tbl + TBL_COLOURS;
        return faces;
      }
    }
  }
  return faces;
}

/* The buckets: depth less bias, shifted by the depth scale; bucket 0 moved
 * up for a moby that starts behind the bias. */
static inline void FaceCtxBegin(FaceCtx *c, const RecState *s, u32 prim) {
  c->prim = prim;
  c->clip = s->clip;
  c->bias = s->bbk << 2;
  c->zshift = ((s->rbk & 0xFF) + 4) & 31;
  c->buckets = PSX_ADDR(D_8006FCF4 + TBL_BUCKETS);
  if ((s32)c->bias <= 0) {
    c->buckets += ((0u - c->bias) >> c->zshift) << 3;
    c->bias = 1;
  }
  c->lowest = c->buckets + 0x900;
  c->highest = c->buckets;
  c->nspr = 0;
  c->sat = 0; /* #310 (SatFaces) */
  c->seq = 0;
  c->hand = NULL; /* #376 (the draw's) */
}

/* #310: a record's names begin: ss for the transform while the vertex cache
 * records, else NULL; seq the record's address and draw (spec 1: SpecDraw's) */
static inline SatState *SatBegin(SatState *ss, const MobyRecord *rec, u32 spec) {
  ss->any = 0;
  if (__builtin_expect(g_psyxRtpDeriveHook == 0, 1))
    return NULL;
  memset(ss->bits, 0, sizeof ss->bits);
  ss->seq = ((u32)((uintptr_t)rec >> 3) & 0x7FFFu) | spec << 15;
  return ss;
}

/* #310: after the record's transform, if it named a vertex: the rest named
 * too, and every face drawn keeps its vertices */
static inline void SatFaces(FaceCtx *c, const SatState *ss, u32 n, int clip) {
  if (__builtin_expect(ss != NULL && ss->any, 0)) {
    SatNameRest(ss, (const u32 *)P32_DEC(P32_ENC(SCRATCH_BASE)), n, clip);
    c->sat = 1;
    c->seq = ss->seq;
  }
}

/* #376: a moby's entries in a draw handed over: hand, or NULL (none, or no
 * room for this one). Its faces' list as PickFaces picks it. */
static inline MobyHand *HandRecord(MobyHand *hand, const RecState *s, u32 n) {
  if (__builtin_expect(hand == NULL, 1))
    return NULL;
  HandMoby(hand, n, *HPTR(const u32, s->detail > 0 ? s->anim->m_Faces : s->anim->m_LpFaces));
  return hand->named ? hand : NULL;
}

/* Draw one moby; returns the primitive pointer after it. */
static u32 MobyDrawRecord(const MobyRecord *rec, u32 prim, MobyHand *hand) {
  RecState s;
  FaceCtx c;
  const u32 *faces, *end;
  u32 n, *depth;
  SatState ss, *sat; /* #310 */
  MobyHand *own; /* #376 */
  NgteSync sync;
  NgteProj P;

  if (!RecordBegin(rec, &s))
    return prim;
  P = ngte_proj_get();
  ngte_sync_init(&sync);
  c.sync = &sync;
  ReplaceFaces(&s);

  /* The vertices: screen positions (or clip words) to the scratchpad,
   * depths after them (or to TBL_BIG_DEPTHS for more than 0x80). */
  n = s.anim->m_VertCount[s.detail < 0];
  if (!n)
    goto restore;
  depth = n <= 0x80 ? (u32 *)P32_DEC((P32_ENC(SCRATCH_BASE) + SCRATCH_DEPTHS)) : (u32 *)(D_8006FCF4 + TBL_BIG_DEPTHS);
  own = HandRecord(hand, &s, n); /* #376 */
  sat = own ? NULL : SatBegin(&ss, rec, 0); /* #310 */
  if (s.progress) {
    if (!TransformBlendN(&sync, FrameStreams(s.frame), FrameStreams(HPTR(const MobyFrame, rec->m_NextFrame)),
                         n, s.progress, s.shift, (u32 *)P32_DEC(P32_ENC(SCRATCH_BASE)), depth, s.clip, sat, own))
      goto dropped;
  } else if (
      !TransformN(&P, &sync, FrameStreams(s.frame), n, s.shift, (u32 *)P32_DEC(P32_ENC(SCRATCH_BASE)), depth, s.clip, sat, own)
  ) {
    goto dropped;
  }

  faces = PickFaces(&s, &c);
  FaceCtxBegin(&c, &s, prim);
  SatFaces(&c, sat, n, s.clip); /* #310 */
  c.hand = hand; /* #376 */
  c.nvert = n;
  c.depth = (const u8 *)depth;
  c.xy = (const u8 *)P32_DEC((uintptr_t)P32_ENC(SCRATCH_BASE));
  end = (const u32 *)((const u8 *)(faces + 1) + faces[0]);
  for (faces++; faces != end;) {
    const u32 fw = faces[0];
    if (!(fw & FACE_QUAD))
      faces = DrawTriangle(&c, faces);
    else if (fw & FACE_SPRITE)
      faces = DrawSprite(&c, faces, 0);
    else
      faces = DrawQuad(&c, faces);
  }
  if ((s32)(c.highest - c.lowest) >= 0) {
    LinkBuckets(&c, s.zone, s.rbk);
    prim = c.prim;
  }
  goto restore;

dropped: /* off the screen whole */
  if (own)
    psx_vc_hand_unmodel(own->set, own->first);
restore:
  ngte_flush(&sync);
  RestoreFaces();
  return prim;
}

static u32 MobyDraw(u32 a0, u32 a1, u32 a2, u32 a3) {
  u32 prim = *(u32 *)D_800757B0;
  u32 rec = PSX_ADDR(D_8006FCF4 + TBL_RECORDS);
  MobyHand handed, *hand;
  (void)a0;
  (void)a1;
  (void)a2;
  (void)a3;
  nd_begin();
  hand = ((const MobyRecord *)P32_DEC((uintptr_t)rec))->m_Flags ? HandBegin(&handed) : NULL; /* #376 */
  CTC2(*(u32 *)g_SkipLowPolyWorld, 29); /* ZSF3 */
  for (;; rec += sizeof(MobyRecord)) {
    const MobyRecord *r = (const MobyRecord *)P32_DEC((uintptr_t)rec);
    if (PORT_LOD_RECORDS_FULL(rec, prim))
      break;
    if (!r->m_Flags)
      break;
    prim = MobyDrawRecord(r, prim, hand);
  }
  *(u32 *)D_800757B0 = prim;
  if (hand) /* #376 */
    psx_vc_hand_end(hand->set, g_nd.wp, hand->made);
  nd_end();
  return prim; /* v0 and v1 are dead at every caller (tools/oracle/ignore_ranges.txt) */
}

HAND_RENDERER(func_8001F798, MobyDraw)

/* ---- func_80022A2C: the lit mobys and the HUD's models ----
 *
 * Each moby in the list at D_8006FCF4+0x2400 (NULL-ended) is culled and
 * drawn in one go: a box test against the view, its rotation from its angles
 * (or, for a HUD model, a fixed matrix and its position as the screen
 * offset), its vertices transformed into the scratchpad, its vertex colours
 * lit from its normals (to D_8006FCF4+0x2A00), and its faces sorted into the
 * buckets and linked into the world OT's (or the HUD OT's) slot for its
 * depth, after a draw-mode primitive when it has semi-transparent faces. */

extern char g_Camera[];
extern char g_Models[];
extern char g_MobyShadows[]; /* word 2: the shadow list's next entry */
extern char g_HudOT[];
extern char D_8006CBF8[];    /* sines, 256 half words (cosines from +0x80) */
extern char D_800770C8[];    /* the light's colour, 3 words */
extern char D_8006E3D8[];    /* base colours by specular type */
extern char D_8006E44C[];    /* shiny faces' two colours by specular type */

#define gte_mvmva_rt_v0() m2c_gte_0x486012()  /* MVMVA sf 1, R x V0 */
#define gte_mvmva_rt_ir() m2c_gte_0x49E012()  /* MVMVA sf 1, R x IR */
#define gte_mvmva_lc_ir0() m2c_gte_0x45E012() /* MVMVA sf 0, LCM x IR */
#define gte_cc() m2c_gte_0x138041C()          /* CC, sf 1 */

enum {
  TBL_LIT = 0x2400,         /* the lit mobys to draw, NULL-ended */
  TBL_LIT_COLOURS = 0x2A00, /* their lit vertex colours */
};
/* The scratchpad from 0x3E0: the camera's position and matrix. */
#define SCRATCH_CAMERA 0x3E0u

/* A Moby's fields this uses (include/moby.h). */
enum {
  MOBY_POS = 0xC,       /* x, y, z words */
  MOBY_SHADOW_DIST = 0x1C,
  MOBY_CLASS = 0x36,
  MOBY_ANGLES = 0x44,   /* m_Rotation x, y, z bytes, m_DepthOffset */
  MOBY_SPECULAR = 0x4C, /* m_SpecularMetalColor[3], m_SpecularMetalType */
  MOBY_RADIUS = 0x50,   /* m_RenderRadius (bit 7: a HUD model) */
  MOBY_WAS_DRAWN = 0x51,
  MOBY_SCALE = 0x57,    /* m_ScaleOverride */
};

/* A lit model (g_Models[class]): vertex count (signed byte), face count,
 * a shadow byte, then its vertices (3 bytes each), colours (when unlit) and
 * faces; from 0x10, a normal (3 signed bytes) per vertex. */
typedef struct {
  s8 m_NumVerts;
  u8 m_NumFaces;
  s8 m_Shadow;
  u8 m_Pad;
  u32 m_Verts;   /* bit 31 clear: (never on the PS1) */
  u32 m_Colors;
  u32 m_Faces;   /* 8 bytes each */
} LitModel;

/* The GTE's rotation matrix, as the asm keeps it in five registers. */
typedef struct {
  u32 r11r12, r13r21, r22r23, r31r32, r33;
} Mat;

static inline void MatToGte(const Mat *m) {
  CTC2(m->r11r12, 0);
  CTC2(m->r13r21, 1);
  CTC2(m->r22r23, 2);
  CTC2(m->r31r32, 3);
  CTC2(m->r33, 4);
}

/* fast_render=3: the matrix as MVMVA reads it once MatToGte has set it,
 * and a vector rotated by it (MVMVA sf 1, no translation). */
static inline NgteMat MatNgte(const Mat *m) {
  NgteMat n;
  n.m11 = (s16)m->r11r12, n.m12 = (s16)(m->r11r12 >> 16), n.m13 = (s16)m->r13r21;
  n.m21 = (s16)(m->r13r21 >> 16), n.m22 = (s16)m->r22r23, n.m23 = (s16)(m->r22r23 >> 16);
  n.m31 = (s16)m->r31r32, n.m32 = (s16)(m->r31r32 >> 16), n.m33 = (s16)m->r33;
  return n;
}
static inline NgteVec MatRotate(const Mat *m, int vx, int vy, int vz) {
  const NgteMat n = MatNgte(m);
  return ngte_mvmva(&n, 0, 0, 0, vx, vy, vz);
}

/* The three turns below, the GTE's matrix M at each (each sets it). */
static inline void MatTurnZ(Mat *m, u32 a) {
  NgteVec u, v;
  s32 c, s;
  if (!a)
    return;
  c = (s16)AT16(D_8006CBF8 + 0x80 + a);
  s = (s16)AT16(D_8006CBF8 + a);
  u = MatRotate(m, c, 0, s);
  v = MatRotate(m, (s16)-s, 0, c);
  m->r11r12 = (m->r11r12 & 0xFFFF0000) + ((u32)u.ir1 & 0xFFFF);
  m->r31r32 = (m->r31r32 & 0xFFFF0000) + ((u32)u.ir3 & 0xFFFF);
  m->r13r21 = ((u32)v.ir1 & 0xFFFF) + ((u32)u.ir2 << 16);
  m->r22r23 = (m->r22r23 & 0xFFFF) + ((u32)v.ir2 << 16);
  m->r33 = (u32)v.ir3 & 0xFFFF;
  MatToGte(m);
}
static inline void MatTurnY(Mat *m, u32 a) {
  NgteVec u, v;
  s32 c, s;
  if (!a)
    return;
  c = (s16)AT16(D_8006CBF8 + 0x80 + a);
  s = (s16)AT16(D_8006CBF8 + a);
  u = MatRotate(m, 0, c, s);
  v = MatRotate(m, 0, (s16)-s, c);
  m->r11r12 = (m->r11r12 & 0xFFFF) + ((u32)u.ir1 << 16);
  m->r31r32 = (m->r31r32 & 0xFFFF) + ((u32)u.ir3 << 16);
  m->r13r21 = (m->r13r21 & 0xFFFF0000) + ((u32)v.ir1 & 0xFFFF);
  m->r22r23 = ((u32)v.ir2 << 16) + ((u32)u.ir2 & 0xFFFF);
  m->r33 = (u32)v.ir3 & 0xFFFF;
  MatToGte(m);
}
static inline void MatTurnX(Mat *m, u32 a) {
  NgteVec u, v;
  s32 c, s;
  if (!a)
    return;
  c = (s16)AT16(D_8006CBF8 + 0x80 + a);
  s = (s16)AT16(D_8006CBF8 + a);
  u = MatRotate(m, c, s, 0);
  v = MatRotate(m, (s16)-s, c, 0);
  m->r13r21 = (m->r13r21 & 0xFFFF) + ((u32)u.ir2 << 16);
  m->r11r12 = ((u32)v.ir1 << 16) + ((u32)u.ir1 & 0xFFFF);
  m->r31r32 = ((u32)v.ir3 << 16) + ((u32)u.ir3 & 0xFFFF);
  m->r22r23 = (m->r22r23 & 0xFFFF0000) + ((u32)v.ir2 & 0xFFFF);
  MatToGte(m);
}

/* A lit model's vertex: 3 bytes, z 8 bits, x 9 and y 9 overlapping it by one
 * (signed, z doubled). */
static inline u32 LitVZ(u32 w) { return (u32)((s32)(w << 24) >> 23); }
static inline u32 LitVXY(u32 w) {
  return (u32)((s32)(w << 16) >> 23) + ((u32)((s32)(w << 8) >> 23) << 16);
}

static inline u32 Load24(const u8 *p) {
  return p[0] | (u32)p[1] << 8 | (u32)p[2] << 16;
}

/* A colour component (x16) as a byte, saturating at 0x1000. */
static inline u32 Sat8(u32 v) {
  return (s32)(v - 0x1000) < 0 ? v >> 4 : 0xFF;
}

/* fast_render=3: Highlight and LightNormal below on values. CC's IR1-3
 * (the light) brighten; the normal (IR1-3 of its rotation) is lit from the
 * base colour, the back colour moved as the asm moves it. */
static inline u32 Highlight(u32 col, u32 base, u32 rbk, const NgteCol *l) {
  u32 k = base >> 28, d;
  if (!k)
    return col;
  d = (u32)l->ir1 - (k << 7) - rbk;
  if ((s32)d <= 0)
    return col;
  d <<= 1;
  {
    u32 r = (u32)l->ir1 + d, g = (u32)l->ir2 + d, b = (u32)l->ir3 + d;
    return Sat8(r) + (Sat8(g) << 8) + (Sat8(b) << 16);
  }
}
static inline NgteCol LightNormal(u32 base, const NgteVec *n, const NgteMat *lc) {
  const u32 rbk = (base << 4) & 0xFF0, gbk = (base >> 4) & 0xFF0, bbk = (base >> 12) & 0xFF0;
  const NgteCol g = ngte_gpf0(n->ir1, n->ir2, n->ir3, (s16)((base >> 23) & 0x1E), 0);
  CTC2(rbk, 13);
  CTC2(gbk, 14);
  CTC2(bbk, 15);
  return ngte_cc(lc, (s32)rbk, (s32)gbk, (s32)bbk, 0xFFFFFFu, g.ir1, g.ir2, g.ir3);
}
/* A face's normal (cw's three high bytes, signed, as IR1-3) by the
 * matrix */
static inline NgteVec FaceNormal(const NgteMat *rot, u32 cw) {
  return ngte_mvmva(rot, 0, 0, 0, (s32)(cw << 8) >> 24, (s32)(cw << 16) >> 24, (s32)cw >> 24);
}

/* #380: with handover=4 the lit mobys' corners go to the walk with their
 * records, as MobyHand's do: one range of the set a draw, each moby with its
 * own room, or recorded in the vertex cache's table and counted. */
typedef struct {
  VcHand *set;
  u32 first, n; /* the moby's entries: its vertices' */
  int named;    /* ... it has them */
  u32 made;     /* the draw's projections that went to entries */
} LitHand;

/* What the lit face loop works with. */
typedef struct {
  u32 prim;          /* t9 */
  u32 lowest;        /* s2 */
  u32 highest;       /* s3 */
  u32 zbias;         /* t8 */
  u32 flags;         /* s7: clip (bit 31), semi-transparent (1), shiny (2) */
  u32 spec;          /* lo: the moby's specular word */
  const u8 *colours; /* s4 */
  NgteMat rot, lc;   /* the moby's matrix and the light colour matrix */
  const LitHand *hand; /* #380: the draw's corners are handed to the walk (else NULL) */
} LitCtx;

/* #380: the names of the next record's corners (their vertices' byte offsets,
 * in the primitive's order), in the pool in front of it */
static inline void LitNames(const LitCtx *c, const u32 *i) {
  const LitHand *const h = c->hand;
  if (__builtin_expect(h == NULL, 1) || g_nd.wp >= g_nd.lim)
    return;
  if (!h->named || i[0] >> 2 >= h->n || i[1] >> 2 >= h->n || i[2] >> 2 >= h->n || i[3] >> 2 >= h->n)
    psx_vc_hand_unnamed(h->set, g_nd.wp);
  else
    psx_vc_hand_name(h->set, g_nd.wp, h->first + (i[0] >> 2), h->first + (i[1] >> 2), h->first + (i[2] >> 2),
                     h->first + (i[3] >> 2));
  g_nd.wp += VC_HAND_NAMES;
}

/* #380: a face dropped as facing away; m is the first half's NCLIP. A half
 * with no area follows HandDrop's rule, its corners in the order in which it
 * would face the camera: (0 1 2), a quad's other half (1 3 2). */
static inline void LitDrop(const LitCtx *c, const u32 *i, const u32 *xy, u32 m) {
  const LitHand *const h = c->hand;
  u32 a;
  if (__builtin_expect(h == NULL, 1) || !h->named)
    return;
  if (i[0] >> 2 >= h->n || i[1] >> 2 >= h->n || i[2] >> 2 >= h->n || i[3] >> 2 >= h->n)
    return;
  a = h->first;
  if (m == 0)
    psx_vc_hand_pin(h->set, a + (i[0] >> 2), a + (i[1] >> 2), a + (i[2] >> 2), xy[0], xy[1], xy[2], 0);
  if (i[2] != i[3] && ngte_nclip(xy[3], xy[1], xy[2]) == 0)
    psx_vc_hand_pin(h->set, a + (i[1] >> 2), a + (i[3] >> 2), a + (i[2] >> 2), xy[1], xy[3], xy[2], 0);
}

static inline __attribute__((always_inline)) void LitLinkTo(LitCtx *c, u32 bucket, u32 size) {
  u32 *b = (u32 *)P32_DEC((uintptr_t)bucket);
  u32 last = b[0];
  b[0] = c->prim;
  if (last) {
    u32 t = MIPS_KUSEG(last);
    AT16(t) = (u16)c->prim;
    AT8(t + 2) = (u8)(c->prim >> 16);
  } else {
    if ((s32)(c->lowest - bucket) > 0)
      c->lowest = bucket;
    b[1] = c->prim;
    if ((s32)(c->highest - bucket) < 0)
      c->highest = bucket;
  }
  c->prim += size;
}

static inline __attribute__((always_inline)) void LitLink(LitCtx *c, u32 bucket, u32 size,
                                                          int kind) {
  if (g_nd.on && nd_take(kind, *(u32 *)P32_DEC((uintptr_t)bucket), c->prim)) { /* as Link's */
    c->prim += size;
    return;
  }
  LitLinkTo(c, bucket, size);
}

/* LinkRec's (D86) */
static inline __attribute__((always_inline)) void LitLinkRec(LitCtx *c, u32 bucket, u32 size,
                                                             u32 *r) {
  if (nd_commit(r, *(u32 *)P32_DEC((uintptr_t)bucket), c->prim)) {
    c->prim += size;
    return;
  }
  LitLinkTo(c, bucket, size);
}

#define LIT_DEPTH(i) WORD_AT(SCRATCH_BASE + SCRATCH_DEPTHS, (i))
#define LIT_BUCKET(sum) (((u32)((s32)(sum) >> 5) << 3) + PSX_ADDR(D_8006FCF4 + TBL_BUCKETS))

/* A Gouraud face (bit 0 clear): a quad, or a triangle when its last two
 * vertices are the same. xy: the screen positions; NCLIP has (0 1 2) (in
 * the NGTE build, in SYNC, with M its result). */
static inline void LitGouraud(LitCtx *c, u32 cw, const u32 *i, const u32 *xy, NgteSync *sync, u32 m0) {
#define MFC2_MAC0_FIRST() m0
  const u32 p = c->prim;
  u32 col0, col1, col2, sum;
  u32 *r;
  if (i[2] == i[3]) {
    if ((s32)MFC2_MAC0_FIRST() <= 0) {
      LitDrop(c, i, xy, m0);
      return;
    }
    col0 = WORD_AT(c->colours, (cw >> 21) & 0x1FC);
    col1 = WORD_AT(c->colours, (cw >> 14) & 0x1FC);
    col2 = WORD_AT(c->colours, (cw >> 7) & 0x1FC);
    AT32(p + 0x8) = xy[0];
    AT32(p + 0x10) = xy[1];
    AT32(p + 0x18) = xy[2];
    sum = P32_ENC(LIT_DEPTH(i[0])) + P32_ENC(LIT_DEPTH(i[1])) + P32_ENC(LIT_DEPTH(i[2])) + P32_ENC(LIT_DEPTH(i[2])) - c->zbias;
    AT32(p + 0x4) = col0 + 0x30000000u;
    if ((s32)sum <= 0)
      return;
    LitNames(c, i); /* #380 */
    if ((r = nd_open(3)) != NULL) { /* D86: the record from the values */
      nd_mk_g3(r, col0 + 0x30000000u, xy[0], col1, xy[1], col2, xy[2]);
      LitLinkRec(c, LIT_BUCKET(sum) + ((cw & 3) << 3), 0x1C, r);
      return;
    }
    AT32(p + 0xC) = col1;
    AT32(p + 0x14) = col2;
    AT32(p) = 0x06000000u;
    LitLink(c, LIT_BUCKET(sum) + ((cw & 3) << 3), 0x1C, ND_K_G3);
  } else {
    u32 m = MFC2_MAC0_FIRST(), col3;
    ngte_sxy0(sync, xy[3]);
    if ((s32)m <= 0 && ngte_nclip_s(sync) >= 0) {
      LitDrop(c, i, xy, m);
      return;
    }
    col0 = WORD_AT(c->colours, (cw >> 21) & 0x1FC) + 0x38000000u;
    col1 = WORD_AT(c->colours, (cw >> 14) & 0x1FC);
    col2 = WORD_AT(c->colours, (cw >> 7) & 0x1FC);
    col3 = WORD_AT(c->colours, cw & 0x1FC);
    AT32(p + 0x8) = xy[0];
    AT32(p + 0x10) = xy[1];
    AT32(p + 0x18) = xy[2];
    AT32(p + 0x20) = xy[3];
    sum = P32_ENC(LIT_DEPTH(i[0])) + P32_ENC(LIT_DEPTH(i[1])) + P32_ENC(LIT_DEPTH(i[2])) + P32_ENC(LIT_DEPTH(i[3])) - c->zbias;
    if ((s32)sum <= 0)
      return;
    LitNames(c, i); /* #380 */
    if ((r = nd_open(4)) != NULL) {
      nd_mk_g4(r, col0, xy[0], col1, xy[1], col2, xy[2], col3, xy[3]);
      LitLinkRec(c, LIT_BUCKET(sum) + ((cw & 3) << 3), 0x24, r);
      return;
    }
    AT32(p + 0x4) = col0;
    AT32(p + 0xC) = col1;
    AT32(p + 0x14) = col2;
    AT32(p + 0x1C) = col3;
    AT32(p) = 0x08000000u;
    LitLink(c, LIT_BUCKET(sum) + ((cw & 3) << 3), 0x24, ND_K_G4);
  }
}
#undef MFC2_MAC0_FIRST

/* fast_render=3: LitBackFacing, LitFlat and LitShiny below on values; M is
 * the first half's NCLIP. */
static inline int LitBackFacing(const u32 *i, const u32 *xy) {
  if (i[2] == i[3])
    return 1;
  return ngte_nclip(xy[3], xy[1], xy[2]) >= 0;
}

static inline void LitFlat(LitCtx *c, u32 cw, const u32 *i, const u32 *xy, u32 m) {
  const u32 p = c->prim;
  const u32 type = (u32)((s32)c->spec >> 22);
  u32 base, sum, bucket, tag, code, size;
  NgteVec n;
  NgteCol l;
  if ((s32)m <= 0 && LitBackFacing(i, xy)) {
    LitDrop(c, i, xy, m);
    return;
  }
  base = AT32(PSX_ADDR(D_8006E3D8) + type);
  AT32(p + 0x8) = xy[0];
  AT32(p + 0xC) = xy[1];
  n = FaceNormal(&c->rot, cw);
  AT32(p + 0x10) = xy[2];
  AT32(p + 0x14) = xy[3];
  l = LightNormal(base, &n, &c->lc);
  sum = P32_ENC(LIT_DEPTH(i[0])) + P32_ENC(LIT_DEPTH(i[1])) + P32_ENC(LIT_DEPTH(i[2])) + P32_ENC(LIT_DEPTH(i[3])) - c->zbias;
  if ((s32)sum <= 0)
    return;
  bucket = LIT_BUCKET(sum);
  if (i[2] == i[3]) {
    tag = 0x04000000u;
    code = 0x20000000u;
    size = 0x14;
  } else {
    tag = 0x05000000u;
    code = 0x28000000u;
    size = 0x18;
  }
  if (!type) {
    code += 0x02000000u;
    c->flags |= 1;
  }
  AT32(p) = tag;
  AT32(p + 0x4) = Highlight(l.rgb2, base, (base << 4) & 0xFF0, &l) | code;
  LitNames(c, i); /* #380 */
  LitLink(c, bucket, size, size == 0x14 ? ND_K_F3 : ND_K_F4);
}

/* A shiny colour component: 0 below 0, 0xFF from 0xFFF. */
static inline u32 Clamp8(u32 v) {
  const u32 over = v - 0xFFF;
  if ((s32)v < 0)
    v = 0;
  v >>= 4;
  return (s32)over >= 0 ? 0xFF : v;
}

static inline void LitShiny(LitCtx *c, u32 cw, const u32 *i, const u32 *xy, u32 m) {
  const u32 p = c->prim;
  const u32 colours = PSX_ADDR(D_8006E44C) + (u32)((s32)c->spec >> 21);
  u32 opaque, c1, c2, sum, k, r, g, b, tag, code, size;
  NgteVec n;
  NgteCol f;
  if ((s32)(CFC2(7) - 0x800) < 0) {
    opaque = (m >> 31) << 25;
  } else {
    opaque = 0x02000000u;
    if ((s32)m <= 0) {
      if (LitBackFacing(i, xy)) {
        LitDrop(c, i, xy, m);
        return;
      }
      m = (u32)ngte_nclip(xy[3], xy[1], xy[2]);
    }
  }
  AT32(p + 0x8) = xy[0];
  AT32(p + 0xC) = xy[1];
  AT32(p + 0x10) = xy[2];
  AT32(p + 0x14) = xy[3];
  sum = P32_ENC(LIT_DEPTH(i[0])) + P32_ENC(LIT_DEPTH(i[1]));
  n = FaceNormal(&c->rot, cw);
  c1 = AT32(colours);
  c2 = AT32(colours + 4);
  sum -= c->zbias;
  /* the light on the normal: the light colour matrix's first row (sf 0) */
  k = (u32)ngte_mvmva0(&c->lc, n.ir1, n.ir2, n.ir3).mac1;
  c->flags |= 2;
  k = (u32)((s32)k >> 8);
  if ((s32)m < 0) {
    k = (u32)((s32)k >> 2);
    c1 >>= 1;
    sum += 0x200;
  }
  f = ngte_gpf0((s16)((c2 << 4) & 0xFF0), (s16)((c2 >> 4) & 0xFF0), (s16)((c2 >> 12) & 0xFF0), (s16)k, 0);
  r = ((c1 << 4) & 0xFF0) + (u32)(f.mac1 >> 12);
  g = ((c1 >> 4) & 0xFF0) + (u32)(f.mac2 >> 12);
  b = ((c1 >> 12) & 0xFF0) + (u32)(f.mac3 >> 12);
  k -= 0x5C0;
  if ((s32)k > 0) {
    k <<= 3;
    r += k;
    g += k;
    b += k;
  }
  r = Clamp8(r);
  g = Clamp8(g);
  b = Clamp8(b);
  if (i[2] == i[3]) {
    tag = 0x04000000u;
    code = 0x22000000u;
    size = 0x14;
  } else {
    tag = 0x05000000u;
    code = 0x2A000000u;
    size = 0x18;
  }
  AT32(p) = tag;
  AT32(p + 0x4) = code - opaque + r + (g << 8) + (b << 16);
  sum += P32_ENC(LIT_DEPTH(i[2])) + P32_ENC(LIT_DEPTH(i[3]));
  if ((s32)sum <= 0)
    return;
  LitNames(c, i); /* #380 */
  LitLink(c, LIT_BUCKET(sum), size, size == 0x14 ? ND_K_F3 : ND_K_F4);
}

/* abs, as the asm's `neg` when negative. */
static inline u32 Abs32(u32 v) {
  return (s32)v < 0 ? 0u - v : v;
}

/* Cull and draw one lit moby. 0: next moby; -1: the draw distance hook
 * ended the list. hand: the draw's corners are handed over (#380), or NULL */
static int LitMoby(u32 moby, u32 *shadow, LitHand *hand) {
  u8 *const m = HPTR(u8, moby);
  u32 *const scr = (u32 *)P32_DEC(P32_ENC(SCRATCH_BASE));
  const u32 half = AT16(m + MOBY_RADIUS); /* radius | was drawn << 8 */
  const LitModel *model;
  u32 x, y, z, zone, angles, clip, dqa, drawn, zbias, n, i, all_out = ~0u, verts, model_addr;
  const u8 *vp;
  const u32 *f, *f_end;
  LitHand *own = NULL; /* #380: hand, if this moby has its room */
  Mat r;
  LitCtx c;
  NgteSync sync;

  x = AT32(m + MOBY_POS);
  m[MOBY_WAS_DRAWN] = 0;
  if (g_lod_pass && (port_lod_moby_skip(half, moby) || port_lod_lit_full()))
    return (half & 0x100) ? 0 : -1;
  if (!(half & 0x80)) {
    /* In view: a box of the radius (wider when it was drawn last frame),
     * then the view frustum after the camera's matrix. */
    const u32 *cam = scr + SCRATCH_CAMERA / 4;
    u32 box = (u32)((s32)(half << 24) >> 16) + ((half & 0x100) << 1), so, shadow_dist;
    box = PORT_LOD_MOBY_BOX(box, moby);
    x = (u32)((s32)(x - cam[0]) >> 2);
    if ((s32)(x + box) <= 0 || (s32)(x - box) >= 0)
      return 0;
    y = (u32)((s32)(cam[1] - AT32(m + MOBY_POS + 4)) >> 2);
    if ((s32)(y + box) <= 0 || (s32)(y - box) >= 0)
      return 0;
    z = (u32)((s32)(cam[2] - AT32(m + MOBY_POS + 8)) >> 2);
    if ((s32)(z + box) <= 0 || (s32)(z - box) >= 0)
      return 0;
    r.r11r12 = cam[3];
    r.r13r21 = cam[4];
    r.r22r23 = cam[5];
    r.r31r32 = cam[6];
    r.r33 = cam[7];
    MatToGte(&r);
    {
      const NgteVec v = MatRotate(&r, (s16)y, (s16)z, (s16)x);
      z = (u32)v.mac3;
      y = (u32)v.mac2;
      x = (u32)v.mac1;
    }
    if ((s32)(z - box) >= 0 || (s32)(z + 0x80) <= 0)
      return 0;
    if ((s32)(((Abs32(x) - 0x66) << 2) - (z + 0x4D) - ((z + 0x4D) << 1)) >= 0)
      return 0;
    shadow_dist = AT32(m + MOBY_SHADOW_DIST);
    if (g_lod_pass)
      shadow_dist = 0;
    model_addr = AT32(g_Models + AT16(m + MOBY_CLASS) * 4);
    model = (const LitModel *)(uintptr_t)MEM_MODEL_PTR(model_addr);
    if ((s32)shadow_dist < 0) {
      AT32(*shadow) = moby; /* the shadow list: moby, shadow byte */
      if ((s32)(z - 0x1100) < 0) {
        *shadow += 8;
        AT32(*shadow - 4) = (u32)(s32)model->m_Shadow;
      }
    }
    {
      const u32 ay = Abs32(y) - 0x79;
      if ((s32)((z + 0x28) - ay - (ay << 1)) <= 0)
        return 0;
    }
    /* Clip unless it's well inside the view. */
    clip = 0x80000000u;
    angles = AT32(m + MOBY_ANGLES);
    {
      const u32 ax = Abs32(x) + 0x66, zx = z - 0x4D;
      so = m[MOBY_SCALE];
      if ((s32)((ax << 2) - zx - (zx << 1)) < 0) {
        const u32 ay = Abs32(y) + 0x79, zy = z - 0x28;
        if ((s32)(zy - ay - (ay << 1)) > 0)
          clip = 0;
      }
    }
    x <<= 1;
    y <<= 1;
    z <<= 1;
    zone = (u32)((s32)z >> 6);
    dqa = 0;
    if (so) {
      const NgteCol g = ngte_gpf0((s16)x, (s16)y, (s16)z, (s16)so, 0);
      z = (u32)(g.mac3 >> 5);
      y = (u32)(g.mac2 >> 5);
      x = (u32)(g.mac1 >> 5);
    }
  } else {
    /* A HUD model: at its screen position (x, y), z its depth; a fixed
     * matrix (the widescreen hooks narrow it and the offset, present.c). */
    u32 ofx = x << 16;
    const u32 ofy = AT32(m + MOBY_POS + 4) << 16;
    ofx = PORT_WS_HUD_OFX(ofx);
    CTC2(ofx, 24);
    CTC2(ofy, 25);
    x = 0;
    y = 0;
    z = (u32)((s32)AT32(m + MOBY_POS + 8) >> 1);
    zone = (u32)((s32)z >> 6);
    clip = 0;
    angles = AT32(m + MOBY_ANGLES);
    model_addr = AT32(g_Models + AT16(m + MOBY_CLASS) * 4);
    model = (const LitModel *)(uintptr_t)MEM_MODEL_PTR(model_addr);
    r.r11r12 = 0x1000;
    r.r13r21 = 0;
    r.r22r23 = 0xA00;
    r.r31r32 = 0;
    r.r33 = 0x1000;
    r.r11r12 = PORT_WS_HUD_R11(r.r11r12);
    MatToGte(&r);
    dqa = 1;
  }
  CTC2(dqa, 27); /* DQA: 1 for a HUD model */
  drawn = 1;
  PORT_LOD_MOBY_DRAWN(drawn, moby);
  m[MOBY_WAS_DRAWN] = (u8)drawn;
  zone -= (u32)((s32)angles >> 24); /* the depth offset */
  if ((s32)zone < 0)
    zone = 0;
  zbias = z - 0x100;
  zbias = (s32)zbias >= 0 ? zbias << 2 : 0;
  CTC2(x, 5);
  CTC2(y, 6);
  CTC2(z, 7);
  MatTurnZ(&r, (angles >> 15) & 0x1FE);
  MatTurnY(&r, (angles & 0xFF00) >> 7);
  MatTurnX(&r, (angles & 0xFF) << 1);

  /* The vertices, into the scratchpad: screen positions (or clip words),
   * depths from 0x200. */
  verts = model->m_Verts;
  vp = HPTR(const u8, verts);
  n = (u32)(s32)model->m_NumVerts;
  i = 0;
  {
    /* every vertex native */
    const NgteProj P = ngte_proj_get();
    u32 w = AT32(vp);
    if (__builtin_expect(hand != NULL, 0)) { /* #380 (a HUD model has a screen offset of its own) */
      hand->n = n;
      hand->named = n <= 0x80 && psx_vc_hand_model(hand->set, g_nd.wp, n, 0,
                                                   model->m_NumFaces * (VC_HAND_NAMES + 2 + ND_BODY(ND_K_G4)),
                                                   &hand->first);
      if (hand->named) {
        own = hand;
        own->made += n;
        psx_vc_hand_proj(own->set, P.ofx, P.ofy, P.h);
      } else {
        psx_vc_hand_full(hand->set);
      }
    }
    for (; i != n; i++) {
      const u32 vxy = LitVXY(w), vz = LitVZ(w);
      const NgteRtp t = own ? ngte_rtps(&P, ngte_vx(vxy), ngte_vy(vxy), ngte_vz(vz)) : ngte_rtps_w(&P, vxy, vz);
      if (own)
        psx_vc_hand_vert(own->set, own->first + i, t.m1, t.m2, t.m3, t.sz3, t.flag, t.sxy, NULL);
      vp += 3;
      w = Load24(vp);
      if (clip) {
        const u32 flags = ClipFlags(t.sxy);
        scr[SCRATCH_DEPTHS / 4 + i] = t.sz3;
        all_out &= flags;
        scr[i] = flags;
      } else {
        scr[i] = t.sxy;
        scr[SCRATCH_DEPTHS / 4 + i] = t.sz3;
      }
    }
  }
  if (clip && (s32)(all_out & 0xF) > 0) { /* every vertex off the same side */
    if (own)
      psx_vc_hand_unmodel(own->set, own->first);
    return 0;
  }

  /* The vertex colours: each normal turned by the matrix, lit (CC) from the
   * moby's base colour, never darker than it. */
  c.colours = HPTR(const u8, model->m_Colors);
  if (model_addr + 0x10 != MEM_SIMPLE_ADDR(verts)) {
    const u32 spec = AT32(m + MOBY_SPECULAR);
    const u32 base = AT32(PSX_ADDR(D_8006E3D8) + (u32)((s32)spec >> 22));
    const u32 floor = (base << 8) >> 8;
    const s8 *nrm = (const s8 *)model + 0x10;
    u32 *out = (u32 *)(D_8006FCF4 + TBL_LIT_COLOURS);
    const u32 count = (u32)(s32)model->m_NumVerts;
    i = 0;
    {
      const NgteMat rot = MatNgte(&r), lc = ngte_lcm_get();
      do {
        /* the normal (IR1-3 from bytes 1, 2, 0) by the matrix, lit */
        const NgteVec v = ngte_mvmva(&rot, 0, 0, 0, nrm[1], nrm[2], nrm[0]);
        const NgteCol l = LightNormal(base, &v, &lc);
        u32 col = l.rgb2;
        nrm += 3;
        if ((s32)(col - floor) < 0)
          col = floor;
        else
          col = Highlight(col, base, (base << 4) & 0xFF0, &l);
        out[i] = col;
      } while (++i != count);
    }
    c.colours = (const u8 *)(D_8006FCF4 + TBL_LIT_COLOURS);
  }

  /* The faces, into the buckets by depth (a sum, less the bias, over 32). */
  c.spec = AT32(m + MOBY_SPECULAR);
  f = HPTR(const u32, model->m_Faces);
  f_end = f + model->m_NumFaces * 2;
  CTC2(zone, 28); /* DQB keeps the zone */
  c.prim = *(u32 *)D_800757B0;
  c.lowest = PSX_ADDR(D_8006FCF4 + TBL_BUCKETS) + 0x900;
  c.highest = PSX_ADDR(D_8006FCF4 + TBL_BUCKETS);
  c.zbias = zbias;
  c.flags = clip;
  c.hand = hand; /* #380 */
  ngte_sync_init(&sync);
  c.rot = MatNgte(&r);
  c.lc = ngte_lcm_get();
  for (; f != f_end; f += 2) {
    const u32 fw = f[0], cw = f[1];
    u32 idx[4], xy[4];
    idx[0] = (fw >> 21) & 0x1FC;
    idx[1] = (fw >> 14) & 0x1FC;
    idx[2] = (fw >> 7) & 0x1FC;
    idx[3] = fw & 0x1FC;
    xy[0] = WORD_AT(scr, idx[0]);
    xy[1] = WORD_AT(scr, idx[1]);
    xy[2] = WORD_AT(scr, idx[2]);
    xy[3] = WORD_AT(scr, idx[3]);
    if (c.flags & 0x80000000u) {
      if ((s32)(xy[0] & xy[1] & xy[2] & xy[3] & 0xF) > 0)
        continue;
      xy[0] = CLIP_XY(xy[0]);
      xy[1] = CLIP_XY(xy[1]);
      xy[2] = CLIP_XY(xy[2]);
      xy[3] = CLIP_XY(xy[3]);
    }
    {
      u32 m0;
      ngte_sxy(&sync, xy[0], xy[1], xy[2]);
      m0 = (u32)ngte_nclip_s(&sync);
      if (!(fw & 1)) {
        LitGouraud(&c, cw, idx, xy, &sync, m0);
        continue;
      }
      if (!(fw & 2))
        LitFlat(&c, cw, idx, xy, m0);
      else
        LitShiny(&c, cw, idx, xy, m0);
      continue;
    }
  }
  ngte_flush(&sync);

  /* The screen offset back; the buckets, highest first, into one chain
   * for the OT slot of its zone (the HUD OT's first for a HUD model at
   * zone 0), after a draw-mode primitive (the blend mode for its
   * semi-transparent faces) when it has any. The offset is the release's
   * screen centre: PAL's asm restores 128 (PAL 0x8002899C), its 256-line
   * picture's (Initialize's SetGeomOffset; D147). */
  CTC2(0x1000000u, 24);
  CTC2(RV(0x780000u, 0x800000u, 0x780000u), 25);
  *(u32 *)D_800757B0 = c.prim;
  if ((s32)(c.highest - c.lowest) >= 0) {
    u32 b = c.highest, tail = AT32(b), head = AT32(b + 4), ot, slot, last, mode;
    AT32(b) = 0;
    AT32(b + 4) = 0;
    while (b != c.lowest) {
      const u32 h = AT32(b - 4);
      u32 t;
      b -= 8;
      if (!h)
        continue;
      t = MIPS_KUSEG(tail);
      AT16(t) = (u16)h;
      AT8(t + 2) = (u8)(h >> 16);
      tail = AT32(b);
      AT32(b) = 0;
      AT32(b + 4) = 0;
    }
    ot = *(u32 *)g_WorldOT;
    slot = CFC2(28); /* the zone */
    if (!slot && CFC2(27))
      ot = *(u32 *)g_HudOT;
    slot <<= 3;
    slot = MIPS_KUSEG(ot + slot);
    last = AT32(slot);
    mode = c.flags & 0xF;
    if (mode) {
      const u32 dr = c.prim;
      AT32(dr) = 0x02000000u;
      AT32(dr + 4) = 0xE1000000u | 0x600 | ((mode - 1) << 5);
      AT32(dr + 8) = 0;
      *(u32 *)D_800757B0 = dr + 0xC;
      AT32(slot) = dr;
      if (last) {
        const u32 t = MIPS_KUSEG(last);
        AT16(t) = (u16)dr;
        AT8(t + 2) = (u8)(dr >> 16);
      } else {
        AT32(slot + 4) = dr;
      }
      last = dr;
    }
    AT32(slot) = tail;
    if (last) {
      const u32 t = MIPS_KUSEG(last);
      AT16(t) = (u16)head;
      AT8(t + 2) = (u8)(head >> 16);
    } else {
      AT32(slot + 4) = head;
    }
  }
  return 0;
}

static u32 LitDraw(u32 a0, u32 a1, u32 a2, u32 a3) {
  u32 *const scr = (u32 *)P32_DEC(P32_ENC(SCRATCH_BASE));
  const u32 *cam = (const u32 *)g_Camera;
  const u32 *light = (const u32 *)D_800770C8;
  u32 list = PSX_ADDR(D_8006FCF4 + TBL_LIT);
  u32 shadow = ((u32 *)g_MobyShadows)[2], first;
  LitHand handed, *hand = NULL; /* #380 */
  (void)a0;
  (void)a1;
  (void)a2;
  (void)a3;
  nd_begin();
  scr[SCRATCH_CAMERA / 4 + 0] = cam[10]; /* position */
  scr[SCRATCH_CAMERA / 4 + 1] = cam[11];
  scr[SCRATCH_CAMERA / 4 + 2] = cam[12];
  scr[SCRATCH_CAMERA / 4 + 3] = cam[0]; /* matrix */
  scr[SCRATCH_CAMERA / 4 + 4] = cam[1];
  scr[SCRATCH_CAMERA / 4 + 5] = cam[2];
  scr[SCRATCH_CAMERA / 4 + 6] = cam[3];
  scr[SCRATCH_CAMERA / 4 + 7] = cam[4];
  /* the light colour matrix: the light's colour in each column */
  CTC2((light[1] << 16) + light[0], 16);
  CTC2((light[1] << 16) + light[0], 19);
  CTC2((light[0] << 16) + light[2], 17);
  CTC2((light[2] << 16) + light[1], 18);
  CTC2(light[2], 20);
  if (__builtin_expect(g_vc_handover >= 4, 0) && g_nd.on && g_nd.base && g_psyxRtpDeriveHook && AT32(list)) {
    handed.set = psx_vc_hand_begin(g_nd.base, (size_t)(g_nd.lim - g_nd.base) * sizeof(u32), g_nd.wp, 0, 0, 0, &first);
    if (handed.set) {
      g_nd.wp += VC_HAND_HEAD;
      handed.made = 0;
      hand = &handed;
    }
  }
  for (;;) {
    const u32 moby = AT32(list);
    list += 4;
    if (moby && LitMoby(moby, &shadow, hand) == 0)
      continue;
    if (PORT_LOD_MOBY_PASS2(1, 0)) {
      list = PSX_ADDR(D_8006FCF4 + TBL_LIT);
      continue;
    }
    break;
  }
  ((u32 *)g_MobyShadows)[2] = shadow;
  if (hand) /* #380 */
    psx_vc_hand_end(hand->set, g_nd.wp, hand->made);
  nd_end();
  return 0; /* v0 and v1 are dead at every caller (tools/oracle/ignore_ranges.txt) */
}

HAND_RENDERER(func_80022A2C, LitDraw)

/* ---- func_80020F34: the specular (shiny and metal) mobys ----
 *
 * The same records and set-up as func_8001F798 (from func_800208FC's cull,
 * which also copies the moby's specular word into m_Specular), but each
 * vertex keeps its camera-space position next to its depth (TBL_BIG_DEPTHS,
 * 8 bytes: depth, x, y, z), and the triangles flagged bit 2 are lit from
 * their normal (type 0: a highlight, func_80020F34's OP/SQR/CC block) or
 * environment-mapped (types 1 and 2, metal: each vertex's UV from its
 * direction, D_80022110/D_80022148/D_80022180 caching it in the entry). */

extern char D_80074B84[]; /* 1/sqrt by normalised mantissa (s16) */
extern char D_8006D908[]; /* atan by ratio x 64 (u8) */
extern char D_8006D808[]; /* the vertical angle by z/len (s8) */
extern char D_800756F0[]; /* the environment map's texture words (clut, tpage) */

#define gte_op0() m2c_gte_0x170000C()         /* OP, sf 0 */
#define gte_sqr0() m2c_gte_0xA00428()         /* SQR, sf 0 */
#define gte_mvmva_ll_ir0() m2c_gte_0x43E012() /* MVMVA sf 0, LLM x IR */

/* A specular vertex entry: depth (SZ3), then the camera-space position
 * (MAC1-3 after RTPS); x 0x4000 once a metal UV is cached in y/z. */
#define SPEC_CACHED 0x4000

/* fast_render=3: SpecTransform and SpecTransformBlend below on values,
 * each entry the depth and camera-space position (MAC1-3) of the
 * vertex's RTPS; the vertex after the last (V0) to SYNC, the far colour as
 * the asm leaves it. */
static inline void SpecEntry(u16 *ent, const NgteRtp *t) {
  ent[1] = (u16)t->mac1;
  ent[2] = (u16)t->mac2;
  ent[3] = (u16)t->mac3;
  ent[0] = (u16)t->sz3;
}

static inline int SpecTransform(NgteSync *sync, VtxStream cur, u32 n, u32 shift, u32 *xy, u16 *ent,
                                int clip, SatState *sat, MobyHand *hand) {
  const NgteProj P = ngte_proj_get();
  u32 all_out = ~0u, raw = *cur.word++, delta = raw & 1, i = 0;
  Vtx v;
  HandProj(hand, &P, n); /* #376 */
  VtxLoad(&v, raw);
  do {
    const NgteRtp t = Project(&P, v.x + (v.y << 16), v.z, hand, i);
    SatName(sat, &t, i); /* #310 */
    raw = StreamNext(&cur, delta);
    VtxNext(&v, raw, delta, shift);
    SpecEntry(ent, &t);
    ent += 4;
    delta = raw & 1;
    if (clip) {
      u32 flags = ClipFlags(t.sxy);
      all_out &= flags;
      xy[i] = flags;
    } else {
      xy[i] = t.sxy;
    }
  } while (++i != n);
  ngte_v0(sync, v.x + (v.y << 16), v.z);
  return !clip || (s32)(all_out & 0x1F) <= 0;
}

static inline int SpecTransformBlend(NgteSync *sync, VtxStream cur, VtxStream next, u32 n, u32 progress,
                                     u32 shift, u32 *xy, u16 *ent, int clip, SatState *sat,
                                     MobyHand *hand) {
  const NgteProj P = ngte_proj_get();
  const int ir0 = (s16)progress;
  u32 all_out = ~0u, i = 0;
  u32 raw = *cur.word++, delta = raw & 1;
  u32 nraw = *next.word++, ndelta = nraw & 1;
  u32 vz, vxy;
  Vtx v, nv;
  NgteCol b;
  HandProj(hand, &P, n); /* #376 */
  VtxLoad(&v, raw);
  VtxLoad(&nv, nraw);
  b = ngte_intpl((s16)v.z, (s16)v.x, (s16)v.y, ir0, (s32)nv.z, (s32)nv.x, (s32)nv.y, 0);
  vz = (u32)b.mac1;
  vxy = (u32)b.mac2 + ((u32)b.mac3 << 16);
  raw = StreamNext(&cur, delta);
  do {
    const NgteRtp t = Project(&P, vxy, vz, hand, i);
    SatName(sat, &t, i); /* #310 */
    nraw = StreamNext(&next, ndelta);
    VtxNext(&v, raw, delta, shift);
    delta = raw & 1;
    VtxNext(&nv, nraw, ndelta, shift);
    SpecEntry(ent, &t);
    b = ngte_intpl((s16)v.z, (s16)v.x, (s16)v.y, ir0, (s32)nv.z, (s32)nv.x, (s32)nv.y, 0);
    vz = (u32)b.mac1;
    vxy = (u32)b.mac2 + ((u32)b.mac3 << 16);
    raw = StreamNext(&cur, delta);
    ndelta = nraw & 1;
    ent += 4;
    if (clip) {
      u32 flags = ClipFlags(t.sxy);
      all_out &= flags;
      xy[i] = flags;
    } else {
      xy[i] = t.sxy;
    }
  } while (++i != n);
  CTC2(nv.z, 21);
  CTC2(nv.x, 22);
  CTC2(nv.y, 23);
  ngte_v0(sync, vxy, vz);
  return !clip || (s32)(all_out & 0x1F) <= 0;
}

/* MIPS div's quotient (division by zero as the R3000A gives it). */
static inline u32 DivLo(u32 a, u32 b) {
  u32 hi, lo;
  mips2c_div(a, b, &hi, &lo);
  return lo;
}

/* 1/sqrt(len2) (scaled), from LZCS/LZCR and the table D_80074B84; 0 for
 * 0 (LZCS still written). */
static inline u32 InvSqrt(u32 len2) {
  u32 lz, k, half, t, r;
  if (!len2)
    return 0;
  lz = ngte_lzcr(len2); /* LZCR as the register file leaves it */
  k = lz & ~1u;
  half = (u32)((s32)(0x1F - k) >> 1);
  k -= 0x18;
  t = (s32)k >= 0 ? len2 << (k & 31) : (u32)((s32)len2 >> ((0u - k) & 31));
  t = (t - 0x40) << 1;
  r = (u32)(s32)(s16)AT16(PSX_ADDR(D_80074B84) + t);
  return (r << (half & 31)) >> 12;
}

/* The angle of (a, b) in 256ths of a turn's quadrant-relative form, as the
 * asm builds it: a quadrant base and whether the table's angle (by the
 * smaller over the larger) is subtracted. */
static inline void Octant(u32 a, u32 b, u32 *neg, u32 *base) {
  if ((s32)a < 0) {
    a = 0u - a;
    if ((s32)b < 0) {
      b = 0u - b;
      if ((s32)(a - b) < 0) { *neg = 1; *base = 0xC0; } else { *neg = 0; *base = 0x80; }
    } else {
      if ((s32)(a - b) < 0) { *neg = 0; *base = 0x40; } else { *neg = 1; *base = 0x80; }
    }
  } else if ((s32)b < 0) {
    b = 0u - b;
    if ((s32)(a - b) < 0) { *neg = 0; *base = 0xC0; } else { *neg = 1; *base = 0x100; }
  } else {
    if ((s32)(a - b) < 0) { *neg = 1; *base = 0x40; } else { *neg = 0; *base = 0; }
  }
}

/* min(|a|,|b|) x 64 / max(|a|,|b|) (max at least 1). */
static inline u32 SlopeRatio(u32 a, u32 b) {
  u32 p = Abs32(a), q = Abs32(b);
  if ((s32)(p - q) > 0) {
    u32 t = p;
    p = q;
    q = t;
  }
  if (!q)
    q = 1;
  return DivLo(p << 6, q);
}

/* A metal vertex's UV (subroutine L_800222C0, returning through D_80022110,
 * D_80022148, D_80022180): its direction from the moby's centre turned by
 * the light matrix, the horizontal angle (with the moby's own turn in the
 * specular word's low 9 bits) and the vertical one; type 2 (spec negative)
 * maps them through a circle instead. */
static u32 MetalUV(u32 x, u32 y, u32 z, u32 spec) {
  const u32 tx = CFC2(5), ty = CFC2(6), tz = CFC2(7);
  u32 m1, m2, m3, ratio, len, q, neg, base, ang, v, u, e, sc, idx;
  x -= tx;
  y -= ty;
  z -= tz;
  {
    /* the direction by the light matrix (sf 0), and its length squared */
    const NgteMat llm = ngte_llm_get();
    const NgteVec d = ngte_mvmva0(&llm, (s16)x, (s16)y, (s16)z);
    const NgteVec q2 = ngte_sqr0((s16)x, (s16)y, (s16)z);
    m1 = (u32)d.mac1;
    m2 = (u32)d.mac2;
    m3 = (u32)d.mac3;
    ratio = SlopeRatio(m1, m2);
    len = (u32)q2.mac1 + (u32)q2.mac2 + (u32)q2.mac3;
  }
  /* the asm reads the ratio inside the 1/sqrt block only: for a zero
   * length the table index is TRX, left in its register */
  idx = len ? ratio : tx;
  len = InvSqrt(len);
  q = DivLo(m3, len);
  Octant(m1, m2, &neg, &base);
  ang = AT8(PSX_ADDR(D_8006D908) + idx);
  ang = neg ? base - ang : base + ang;
  v = (u32)((s32)q >> 5) + 0x80;
  {
    const u32 over = v - 0x100;
    if ((s32)v < 0)
      v = 0;
    if ((s32)over >= 0)
      v = 0xFF;
  }
  sc = (CFC2(13) >> 8) & 31;
  e = (u32)(s32)(s8)AT8(PSX_ADDR(D_8006D808) + v);
  u = (((CFC2(7) << sc) >> 6) + (spec & 0x1FF) + ang) & 0xFF;
  if ((s32)spec >= 0)
    return (e << 8) | (u >> 1);
  if ((s32)(e - 0x3F) > 0)
    e = 0x3F;
  u <<= 1;
  {
    /* GPF: the cosine and sine by e (IR3 the SQR's, unread) */
    const NgteCol g = ngte_gpf0((s16)AT16(PSX_ADDR(D_8006CBF8) + u + 0x80), (s16)AT16(PSX_ADDR(D_8006CBF8) + u),
                                0, (s16)e, 0);
    return ((((u32)(g.mac2 >> 12) + 0x40) << 8) | ((u32)(g.mac1 >> 12) + 0x40));
  }
}

/* A specular (type 0) triangle's colour: its normal (the cross product of
 * two edges, OP, through the rotation matrix's diagonal), its length (SQR),
 * the highlight's strength (spec bits 18-31 over the length) and the light
 * (D_800770C8 words 3-5 as the colour matrix) through CC on the specular
 * colour (spec's three 6-bit fields as the back colour). The asm leaves the
 * matrix's diagonal and the colour matrix that way. e0-e2: the vertices'
 * entries. */
static u32 SpecularLight(const u8 *e0, const u8 *e1, const u8 *e2, u32 spec) {
  const u32 *light = (const u32 *)D_800770C8;
  const u32 x0 = (u32)(s32)(s16)AT16(e0 + 2), w0 = AT32(e0 + 4);
  const u32 x1 = (u32)(s32)(s16)AT16(e1 + 2), w1 = AT32(e1 + 4);
  const u32 x2 = (u32)(s32)(s16)AT16(e2 + 2), w2 = AT32(e2 + 4);
  const u32 rbk = CFC2(13), gbk = CFC2(14);
  u32 nx, ny, nz, len, l1, l2, l3, rgb;
  {
    /* the two edges' cross product (OP: IR1-3 the first, the matrix's
     * diagonal the second, moved there as the asm moves it) */
    const u32 d1 = x2 - x0, d2 = (u32)((s32)((w2 << 16) - (w0 << 16)) >> 16);
    const u32 d3 = (u32)((s32)w2 >> 16) - (u32)((s32)w0 >> 16);
    NgteVec o, q2;
    NgteMat lc;
    NgteCol g, l;
    CTC2(d1, 0);
    CTC2(d2, 2);
    CTC2(d3, 4);
    o = ngte_op0(C2_R11, C2_R22, C2_R33, (s16)(x1 - x0), (s16)((s32)((w1 << 16) - (w0 << 16)) >> 16),
                 (s16)((u32)((s32)w1 >> 16) - (u32)((s32)w0 >> 16)));
    nx = (u32)(o.mac1 >> 4);
    ny = (u32)(o.mac3 >> 4);
    nz = (u32)(o.mac2 >> 4);
    q2 = ngte_sqr0((s16)nx, (s16)ny, (s16)nz);
    CTC2((spec >> 6) & 0xFF0, 13);
    CTC2(spec & 0xFF0, 14);
    CTC2((spec << 6) & 0xFF0, 15);
    len = InvSqrt((u32)q2.mac1 + (u32)q2.mac2 + (u32)q2.mac3);
    len = DivLo((spec >> 18) << 14, len);
    l1 = light[3] & 0xFFFF;
    l2 = light[4] & 0xFFFF;
    l3 = light[5] & 0xFFFF;
    CTC2((l2 << 16) + l1, 16);
    CTC2((l1 << 16) + l3, 17);
    CTC2((l3 << 16) + l2, 18);
    CTC2((l2 << 16) + l1, 19);
    CTC2(l3, 20);
    lc = ngte_lcm_get();
    /* the normal by the strength (GPF), >> 8, then CC on white from the
     * specular colour (the back colour) */
    g = ngte_gpf0((s16)nx, (s16)ny, (s16)nz, (s16)len, 0);
    l = ngte_cc(&lc, C2_RBK, C2_GBK, C2_BBK, 0xFFFFFFu, (s16)(u32)(g.mac1 >> 8), (s16)(u32)(g.mac2 >> 8),
                (s16)(u32)(g.mac3 >> 8));
    rgb = l.rgb2;
  }
  CTC2(rbk, 13);
  CTC2(gbk, 14);
  return rgb;
}

/* A metal triangle (types 1, 2): POLY_GT3 on the environment map
 * (D_800756F0's texture words), each vertex's UV from MetalUV, cached in its
 * entry; with spec bits 16-23 set, the colours shifted towards red by that.
 * Type 1 moves the u of the vertices below 0x40 up by 0x80 when the three
 * straddle the map's seam. */
static void MetalTriangle(FaceCtx *c, u32 i0, u32 i1, u32 i2, u32 col0, u32 col1, u32 col2,
                          u32 cw, u32 spec) {
  const u32 p = c->prim;
  const u32 bright = (spec >> 16) & 0xFF;
  u8 *const e[3] = {(u8 *)c->depth + i0 * 2, (u8 *)c->depth + i1 * 2, (u8 *)c->depth + i2 * 2};
  const u32 *tex = (const u32 *)D_800756F0;
  u32 k, sum, key, bucket, u0, u1, u2;
  if (bright) {
    static const u8 off[3] = {0x4, 0x10, 0x1C};
    const u32 col[3] = {col0, col1, col2};
    for (k = 0; k < 3; k++) { /* red up, saturating */
      u32 v = (col[k] & 0xFF) + bright;
      if ((s32)(v - 0x100) >= 0)
        v = 0xFF;
      AT8(p + off[k]) = (u8)v;
    }
    for (k = 0; k < 6; k++) { /* green, then blue, down, not below 0 */
      const u32 v = ((col[k % 3] >> (k < 3 ? 8 : 16)) & 0xFF) - bright;
      const u32 at = p + off[k % 3] + (k < 3 ? 1 : 2);
      AT8(at) = (u8)v;
      if ((s32)v < 0)
        AT8(at) = 0;
    }
    AT8(p + 0x7) = 0x34;
  } else {
    AT32(p + 0x10) = col1;
    AT32(p + 0x1C) = col2;
    AT32(p + 0x4) = col0 + 0x34000000u;
  }
  for (k = 0; k < 3; k++) {
    u32 uv;
    if ((s32)(s16)AT16(e[k] + 2) == SPEC_CACHED) {
      uv = AT32(e[k] + 4);
    } else {
      const u32 w = AT32(e[k] + 4);
      uv = MetalUV((u32)(s32)(s16)AT16(e[k] + 2), (u32)((s32)(w << 16) >> 16), (u32)((s32)w >> 16),
                   spec);
      AT16(e[k] + 2) = SPEC_CACHED;
      AT32(e[k] + 4) = uv;
    }
    CTC2(uv, 21 + k); /* RFC-BFC hold them */
  }
  {
    const u32 z0 = AT16(e[0]), z1 = AT16(e[1]), z2 = AT16(e[2]);
    sum = z0 + (z0 >> 1) - c->bias + z1 + (z1 >> 1) + z2;
  }
  if ((s32)sum < 0)
    return;
  key = (u32)((s32)sum >> c->zshift) + FACE_ZOFF(cw);
  if ((s32)key < 0)
    return;
  bucket = (key << 3) + c->buckets;
  u0 = CFC2(21);
  u1 = CFC2(22);
  u2 = CFC2(23);
  if ((s32)spec >= 0) {
    const u32 t0 = (u0 & 0xFF) - 0x40, t1 = (u1 & 0xFF) - 0x40, t2 = (u2 & 0xFF) - 0x40;
    if ((s32)(t0 | t1 | t2) < 0 && (s32)(t0 & t1 & t2) >= 0) {
      const u32 d01 = t0 - t1, d02 = t0 - t2, d12 = t1 - t2;
      if ((s32)(d01 - 0x40) >= 0 || (s32)(d01 + 0x40) <= 0 || (s32)(d02 - 0x40) >= 0 ||
          (s32)(d02 + 0x40) <= 0 || (s32)(d12 - 0x40) >= 0 || (s32)(d12 + 0x40) <= 0) {
        u0 += (t0 >> 31) << 7;
        u1 += (t1 >> 31) << 7;
        u2 += (t2 >> 31) << 7;
      }
    }
  }
  /* #310, #325: kept with the u/v the primitive gets below */
  SAT_KEEP(c, 3, i0, i1, i2, AT32(p + 0x8), AT32(p + 0x14), AT32(p + 0x20), u0 & 0xFFFFu,
           u1 & 0xFFFFu, u2 & 0xFFFFu);
  HandNames(c, i0, i1, i2, i0, HAND_EACH); /* #376 */
  AT32(p) = 0x09000000u;
  AT32(p + 0xC) = tex[0] + c->tex_bias;
  AT32(p + 0x18) = tex[1];
  AT16(p + 0xC) = (u16)u0;
  AT16(p + 0x18) = (u16)u1;
  AT16(p + 0x24) = (u16)u2;
  Link(c, bucket, 0x28, ND_K_GT3);
}

/* A triangle: as DrawTriangle, and with bit 2 lit (type 0) or metal. */
HAND_INLINE const u32 *SpecTriangle(FaceCtx *c, const u32 *f, u32 spec) {
  const u32 fw = f[0], cw = f[1], textured = fw & FACE_TEXTURED;
  const u32 i0 = (fw >> 20) & 0x7FC, i1 = (fw >> 11) & 0x7FC, i2 = (fw >> 2) & 0x7FC;
  const u32 *next = f + (textured ? 5 : 2);
  const u32 p = c->prim;
  u32 xy0 = WORD_AT(c->xy, i0), xy1 = WORD_AT(c->xy, i1), xy2 = WORD_AT(c->xy, i2), m;
  u32 col0, col1, col2;
  if (c->clip) {
    if (CLIP_OUT(xy0 & xy1 & xy2))
      return next;
    xy0 = CLIP_XY(xy0);
    xy1 = CLIP_XY(xy1);
    xy2 = CLIP_XY(xy2);
  }
  AT32(p + 0x8) = xy0;
  if (textured) {
    AT32(p + 0x14) = xy1;
    AT32(p + 0x20) = xy2;
  } else {
    AT32(p + 0x10) = xy1;
    AT32(p + 0x18) = xy2;
  }
  if (fw & FACE_HIDDEN)
    return next;
  m = (u32)ngte_nclip(xy0, xy1, xy2);
  HandDrop(c, m, fw & FACE_TWO_SIDED, i0, i1, i2, xy0, xy1, xy2); /* #376 */
  if (fw & FACE_TWO_SIDED ? m == 0 : (s32)m <= 0)
    return next;
  col0 = (COLOUR(c, (cw >> 17) & 0x7FC) << 8) >> 8;
  col1 = COLOUR(c, (cw >> 8) & 0x7FC);
  col2 = COLOUR(c, (cw << 1) & 0x7FC);
  if (fw & FACE_SPECULAR) {
    if ((s32)spec >> 24) {
      MetalTriangle(c, i0, i1, i2, col0, col1, col2, cw, spec);
      return next;
    }
    col0 = col1 = col2 = SpecularLight(c->depth + i0 * 2, c->depth + i1 * 2, c->depth + i2 * 2, spec);
  }
  EmitTriangle(c, next, i0, i1, i2, col0, col1, col2, cw, textured, 0, 1);
  return next;
}

/* A quad: as DrawQuad, but a two-sided one is drawn whole without the
 * second test. */
HAND_INLINE const u32 *SpecQuad(FaceCtx *c, const u32 *f) {
  const u32 fw = f[0], cw = f[1], w2 = f[2], textured = fw & FACE_TEXTURED;
  const u32 i0 = (fw >> 20) & 0x7FC, i1 = (fw >> 11) & 0x7FC, i2 = (fw >> 2) & 0x7FC;
  const u32 i3 = w2 & 0x7FC;
  const u32 *next = f + (textured ? 6 : 3);
  const u32 p = c->prim;
  const u32 c0 = (cw >> 17) & 0x7FC, c1 = (cw >> 8) & 0x7FC, c3 = (w2 >> 9) & 0x7FC;
  u32 xy0 = WORD_AT(c->xy, i0), xy1 = WORD_AT(c->xy, i1), xy2 = WORD_AT(c->xy, i2);
  u32 xy3 = WORD_AT(c->xy, i3), m, m2;
  if (c->clip) {
    if (CLIP_OUT(xy0 & xy1 & xy2 & xy3))
      return next;
    xy0 = CLIP_XY(xy0);
    xy1 = CLIP_XY(xy1);
    xy2 = CLIP_XY(xy2);
    xy3 = CLIP_XY(xy3);
  }
  if (fw & FACE_HIDDEN)
    return next;
  AT32(p + 0x8) = xy0;
  if (textured) {
    AT32(p + 0x14) = xy1;
    AT32(p + 0x20) = xy2;
    AT32(p + 0x2C) = xy3;
  } else {
    AT32(p + 0x10) = xy1;
    AT32(p + 0x18) = xy2;
    AT32(p + 0x20) = xy3;
  }
  if (fw & FACE_TWO_SIDED) {
    EmitQuad(c, next, i0, i1, i2, i3, c0, c1, c3, cw, textured, 1);
    return next;
  }
  m = (u32)ngte_nclip(xy0, xy1, xy2);
  m2 = (u32)ngte_nclip(xy3, xy1, xy2);
  HandDrop(c, m, 0, i1, i0, i2, xy1, xy0, xy2); /* #376 (the first half faces the other way) */
  HandDrop(c, m2, 0, i3, i1, i2, xy3, xy1, xy2);
  if ((s32)m < 0) {
    if ((s32)m2 > 0)
      EmitQuad(c, next, i0, i1, i2, i3, c0, c1, c3, cw, textured, 1);
    else
      EmitTriangle(c, next, i0, i1, i2, (COLOUR(c, c0) << 8) >> 8, COLOUR(c, c1),
                   COLOUR(c, (cw << 1) & 0x7FC), cw, textured, 0, 1);
  } else if ((s32)m2 > 0) {
    AT32(p + 0x8) = xy3;
    EmitTriangle(c, next, i3, i1, i2, (COLOUR(c, c3) << 8) >> 8, COLOUR(c, c1),
                 COLOUR(c, (cw << 1) & 0x7FC), cw, textured, 1, 1);
  }
  return next;
}

/* A metal moby's set-up (asm L_800226F8): the light matrix from
 * D_800770C8 words 6-10, and the specular word's low 9 bits turned by the
 * angle between the camera's heading (g_Camera word 0x14) and the moby's
 * direction (TRX, TRZ); type 2 and up get the top byte 0xFF (the sign
 * MetalUV reads). */
static u32 MetalBegin(u32 spec) {
  const u32 *light = (const u32 *)D_800770C8;
  const u32 tz = CFC2(7), tx = CFC2(5);
  u32 ratio, neg, base, ang;
  if ((spec >> 24) - 1 != 0)
    spec |= 0xFF000000u;
  CTC2(light[6], 8);
  CTC2(light[7], 9);
  CTC2(light[8], 10);
  CTC2(light[9], 11);
  CTC2(light[10], 12);
  ratio = SlopeRatio(tz, tx);
  Octant(tz, tx, &neg, &base);
  ang = AT8(PSX_ADDR(D_8006D908) + ratio);
  ang = neg ? base - ang : base + ang;
  return spec + ((((u32)((s32)((const u32 *)g_Camera)[0x14] >> 3)) - (ang << 1)) & 0x1FF);
}

/* Draw one specular moby; returns the primitive pointer after it. */
static u32 SpecDrawRecord(const MobyRecord *rec, u32 prim, MobyHand *hand) {
  u16 *const ent = (u16 *)(D_8006FCF4 + TBL_BIG_DEPTHS);
  RecState s;
  FaceCtx c;
  const u32 *faces, *end;
  u32 n, spec;
  SatState ss, *sat; /* #310 */
  MobyHand *own; /* #376 */
  NgteSync sync; /* the vertex left in V0, for a sprite */
  ngte_sync_init(&sync);
  c.sync = &sync;

  if (!RecordBegin(rec, &s))
    return prim;
  ReplaceFaces(&s);
  n = s.anim->m_VertCount[s.detail < 0];
  if (!n)
    goto restore;
  own = HandRecord(hand, &s, n); /* #376 */
  sat = own ? NULL : SatBegin(&ss, rec, 1); /* #310 */
  if (s.progress) {
    if (!SpecTransformBlend(&sync, FrameStreams(s.frame), FrameStreams(HPTR(const MobyFrame, rec->m_NextFrame)),
                            n, s.progress, s.shift, (u32 *)P32_DEC(P32_ENC(SCRATCH_BASE)), ent, s.clip, sat, own))
      goto dropped;
  } else if (!SpecTransform(&sync, FrameStreams(s.frame), n, s.shift, (u32 *)P32_DEC(P32_ENC(SCRATCH_BASE)), ent, s.clip, sat, own)) {
    goto dropped;
  }

  faces = PickFaces(&s, &c);
  spec = rec->m_Specular;
  if (spec >> 24)
    spec = MetalBegin(spec);
  FaceCtxBegin(&c, &s, prim);
  SatFaces(&c, sat, n, s.clip); /* #310 */
  c.hand = hand; /* #376 */
  c.nvert = n;
  c.depth = (const u8 *)ent;
  c.xy = (const u8 *)P32_DEC((uintptr_t)P32_ENC(SCRATCH_BASE));
  end = (const u32 *)((const u8 *)(faces + 1) + faces[0]);
  for (faces++; faces != end;) {
    const u32 fw = faces[0];
    if (!(fw & FACE_QUAD))
      faces = SpecTriangle(&c, faces, spec);
    else if (fw & FACE_SPRITE)
      faces = DrawSprite(&c, faces, 1);
    else
      faces = SpecQuad(&c, faces);
  }
  if ((s32)(c.highest - c.lowest) >= 0)
    LinkBuckets(&c, s.zone, s.rbk);
  prim = c.prim;
  goto restore;

dropped: /* off the screen whole */
  if (own)
    psx_vc_hand_unmodel(own->set, own->first);
restore:
  RestoreFaces();
  return prim;
}

static u32 SpecDraw(u32 a0, u32 a1, u32 a2, u32 a3) {
  u32 prim = *(u32 *)D_800757B0;
  u32 rec = PSX_ADDR(D_8006FCF4 + TBL_RECORDS);
  MobyHand handed, *hand;
  (void)a0;
  (void)a1;
  (void)a2;
  (void)a3;
  nd_begin();
  hand = ((const MobyRecord *)P32_DEC((uintptr_t)rec))->m_Flags ? HandBegin(&handed) : NULL; /* #376 */
  CTC2(*(u32 *)g_SkipLowPolyWorld, 29); /* ZSF3 */
  for (;; rec += sizeof(MobyRecord)) {
    const MobyRecord *r = (const MobyRecord *)P32_DEC((uintptr_t)rec);
    if (PORT_LOD_RECORDS_FULL(rec, prim))
      break;
    if (!r->m_Flags)
      break;
    prim = SpecDrawRecord(r, prim, hand);
  }
  *(u32 *)D_800757B0 = prim;
  if (hand) /* #376 */
    psx_vc_hand_end(hand->set, g_nd.wp, hand->made);
  nd_end();
  return prim; /* v0 and v1 are dead at every caller (tools/oracle/ignore_ranges.txt) */
}

HAND_RENDERER(func_80020F34, SpecDraw)
