/* Spyro's renderer, func_80023AC4 (asm/renderers/r_pete.s, hand-written
 * asm in the original), written by hand from the asm as C (decisions D72,
 * the D33 method), and since D124 as readable C (render_hand.h). It
 * replaces the mips2c translation (render_hand.h HAND_RENDERER);
 * fast_render=0 runs the translation, which stays linked as
 * func_80023AC4_gen. Checked against the
 * translation by --fast-render-check and the oracle replay's shadow, which
 * run it beside every call, and against PCSX-Redux by the oracle replay
 * (docs/translation-log.md).
 *
 * Spyro is three parts, body, head and tail, each animated on its own
 * (g_Spyro's animation, frame and progress bytes) and each optionally
 * blended towards a second animation frame. The renderer
 *  1. sets up a record per part in the work area (the frame's vertex
 *     streams), and the head's and tail's joint offsets from the body frame;
 *  2. transforms Spyro's position by the camera and gives up if it's off
 *     screen or too far;
 *  3. builds each part's matrix: the camera's, turned by the body's
 *     rotation, then the head's or the tail's (the computed jumps through
 *     D_80024054, D_800240F8 and D_800241A8 are the returns from that
 *     rotation subroutine, RotateMatrix below), and gives the flame the
 *     head's;
 *  4. decodes and transforms every vertex (delta-coded streams, blended
 *     with INTPL when the part blends), keeping each one's screen position
 *     and depth;
 *  5. optionally works out each vertex's height above the floor
 *     (g_Spyro.m_FloorDistance non-zero: Spyro is partly under a surface),
 *     and the colours with the colour filter (Fairy Kiss);
 *  6. emits a textured Gouraud triangle or quad (POLY_GT3/GT4) per visible
 *     face into depth buckets, clipping the faces against the floor in the
 *     second case; and
 *  7. links the buckets into the world OT.
 *
 * The GTE commands are native maths on values (gte_native.h; D80 made the
 * vertices' RTPS and INTPL and the faces' NCLIP so, D124 the set-up, the
 * floor and the filter), with the control registers (the
 * matrices, the translations, the far colour, the back colour that holds
 * the depth parameters) moved as the asm moves them, and nothing else. */
#define RENDER_READABLE 1 /* render_hand.h: no GTE data registers, scratchpad or spill area (D124) */
#include "render_hand.h"
#include "psx_vcache.h" /* PSX_VC_DERIVE (#189) */

/* #375: the draw's corners handed to the walk (psx_vcache.h) */
#if RENDER_PRES
#define psx_vc_hand_begin pres_vc_hand_begin
#define psx_vc_hand_end pres_vc_hand_end
#define g_vc_handover g_pres_vc_handover
#endif
#define HAND_VERTS 0x100u /* a part record's end is 10 bits of byte offset */

extern char g_Spyro[];
extern char g_Models[];     /* the model table's address */
extern char g_Camera[];
extern char g_SpyroFlame[];
extern char D_8006CBF8[];   /* sine, 256 halfwords */
extern char D_8006CC78[];   /* cosine, 256 halfwords */
extern char D_8006D614[];   /* the byte-coded vertex deltas, 128 words */
extern char D_8006FCF4[];   /* the renderers' work area */
extern char D_800757B0[];   /* the primitive buffer's next free byte */
extern char g_WorldOT[];

/* g_Spyro (include/spyro.h) */
enum {
  SP_POS = 0x00,          /* m_Position x, y, z */
  SP_ROTATION = 0x0C,     /* body, head, tail rotations (x, y, z bytes, pad) */
  SP_ANIM = 0x18,         /* animation, next animation, per part */
  SP_FRAME = 0x1E,        /* frame, next frame, per part */
  SP_PROGRESS = 0x24,     /* blend towards the next frame, per part */
  SP_SORT_DEPTH = 0x27,   /* m_sortingDepth */
  SP_COLOUR_FILTER = 0x28,/* r, g, b, amount */
  SP_FLOOR_DIST = 0x30,   /* m_FloorDistance */
  SP_MATRIX = 0x34,       /* m_RotationMatrix */
};

/* An animation header (g_Models + 0x38, by animation). */
enum {
  AN_COLOUR_COUNT = 0x02, /* halfword */
  AN_PART_END = 0x08,     /* each part's vertex end (bytes 8, 9, 10) */
  AN_DEPTH_SHIFT = 0x0B,
  AN_DELTAS = 0x10,       /* the vertices' base words */
  AN_FACES = 0x14,        /* byte length, then the faces */
  AN_COLOURS = 0x18,
  AN_FRAMES = 0x24,       /* packed frame pointers and format flags */
};

/* The work area, D_8006FCF4 */
#define WORK ((u32)(uintptr_t)P32_ENC(D_8006FCF4))
enum {
  W_BUCKETS = 0x000,  /* depth buckets: last primitive, first (8 bytes) */
  W_BUCKETS_END = 0x900,
  W_VERTS = 0x900,    /* per vertex: SZ, VXY0 (then height), VZ0, unused */
  W_PARTS = 0x1900,   /* part records, PartRec */
  W_JOINTS = 0x19CC,  /* each part's joint offset (the body's is 0) */
  W_COLOURS = 0x1D00, /* the colours with the colour filter */
};

/* A part record (0x44 bytes; three, then a zero word). */
enum {
  PR_INFO = 0,        /* end << 16 (vertices * 4 above bit 14) | b fmt 0x2000
                         | a fmt 0x1000 | blend << 8; bit 31: own matrix */
  PR_TR = 1,          /* 3 words */
  PR_MATRIX = 4,      /* 5 words, as the GTE's R11R12..R33 */
  PR_A = 9,           /* the frame: base words, byte stream, halfword stream */
  PR_B = 13,          /* the frame blended to */
  PR_WORDS = 17,
};

/* GTE commands (gte_inline.h), as the asm's opcodes. */
#define gte_mvmva_ir() m2c_gte_0x49E012()   /* MVMVA sf R * IR, no TR */
#define gte_mvmva_v0() m2c_gte_0x486012()   /* MVMVA sf R * V0, no TR */
#define gte_mvmva_v0_tr() m2c_gte_0x480012() /* MVMVA sf R * V0 + TR */
#define gte_intpl() m2c_gte_0x980011()

#define TAG_GT3 0x09000000u
#define TAG_GT4 0x0C000000u

/* The asm's field extracts: sra after sll. */
#define SRA(x, n) ((u32)((s32)(u32)(x) >> (n)))
#define FIELD(x, l, r) SRA((u32)(x) << (l), (r))

static inline void SetMatrix(const u32 m[5]) {
  CTC2(m[0], 0);
  CTC2(m[1], 1);
  CTC2(m[2], 2);
  CTC2(m[3], 3);
  CTC2(m[4], 4);
}

/* fast_render=3: the matrix as MVMVA reads it once SetMatrix has set it,
 * and a vector rotated by it (MVMVA sf 1, no translation). */
static inline NgteVec Rotate(const u32 m[5], int vx, int vy, int vz) {
  NgteMat n;
  n.m11 = (s16)m[0], n.m12 = (s16)(m[0] >> 16), n.m13 = (s16)m[1];
  n.m21 = (s16)(m[1] >> 16), n.m22 = (s16)m[2], n.m23 = (s16)(m[2] >> 16);
  n.m31 = (s16)m[3], n.m32 = (s16)(m[3] >> 16), n.m33 = (s16)m[4];
  return ngte_mvmva(&n, 0, 0, 0, vx, vy, vz);
}

/* RotateMatrix below as values: the GTE's R is M at every call (each turn
 * sets it), so each turn rotates its two unit vectors by M. */
static void RotateMatrix(u32 m[5], u32 angles) {
  const u16 *sine = (const u16 *)D_8006CBF8, *cosine = (const u16 *)D_8006CC78;
  u32 i;
  s32 s, c;
  NgteVec a, b;

  i = (angles >> 16) & 0xFF;
  if (i) {
    c = (s16)cosine[i];
    s = (s16)sine[i];
    a = Rotate(m, c, 0, s);
    b = Rotate(m, (s16)-s, 0, c);
    m[0] = (m[0] & 0xFFFF0000u) + ((u32)a.ir1 & 0xFFFF);
    m[3] = (m[3] & 0xFFFF0000u) + ((u32)a.ir3 & 0xFFFF);
    m[1] = ((u32)b.ir1 & 0xFFFF) + ((u32)a.ir2 << 16);
    m[2] = (m[2] & 0xFFFF) + ((u32)b.ir2 << 16);
    m[4] = (u32)b.ir3 & 0xFFFF;
    SetMatrix(m);
  }
  i = (angles >> 8) & 0xFF;
  if (i) {
    c = (s16)cosine[i];
    s = (s16)sine[i];
    a = Rotate(m, 0, c, s);
    b = Rotate(m, 0, (s16)-s, c);
    m[0] = (m[0] & 0xFFFF) + ((u32)a.ir1 << 16);
    m[3] = (m[3] & 0xFFFF) + ((u32)a.ir3 << 16);
    m[1] = (m[1] & 0xFFFF0000u) + ((u32)b.ir1 & 0xFFFF);
    m[2] = ((u32)b.ir2 << 16) + ((u32)a.ir2 & 0xFFFF);
    m[4] = (u32)b.ir3 & 0xFFFF;
    SetMatrix(m);
  }
  i = angles & 0xFF;
  if (i) {
    c = (s16)cosine[i];
    s = (s16)sine[i];
    a = Rotate(m, c, s, 0);
    b = Rotate(m, (s16)-s, c, 0);
    m[1] = (m[1] & 0xFFFF) + ((u32)a.ir2 << 16);
    m[0] = ((u32)b.ir1 << 16) + ((u32)a.ir1 & 0xFFFF);
    m[3] = ((u32)b.ir3 << 16) + ((u32)a.ir3 & 0xFFFF);
    m[2] = (m[2] & 0xFFFF0000u) + ((u32)b.ir2 & 0xFFFF);
    SetMatrix(m);
  }
}

/* A part's frame into a part record's three stream pointers (PR_A or PR_B):
 * the base words (the animation's, past the earlier parts' vertices), the
 * byte stream and the halfword stream (offsets in the frame's words 2 and
 * 3, part by part). Returns the frame's format flag for the part's first
 * vertex and the frame's address (the frame word holds it as a 21-bit
 * halfword index into RAM: mips2c's packed-pointer rebase). */
static u32 PartStreams(u32 *streams, u32 anim, u32 frame_no, int part, u32 *frame_out) {
  const u8 *hdr = HPTR(const u8, anim);
  u32 fw = ((const u32 *)(hdr + AN_FRAMES))[frame_no];
  u32 frame = MEM_ANIM_HALF_U32(fw);
  u32 data = frame + 0x18;
  u32 w2 = AT32(frame + 0x8);
  u32 deltas = *(const u32 *)(hdr + AN_DELTAS);
  switch (part) {
  case 0:
    streams[0] = deltas;
    streams[1] = (w2 >> 20) + data;
    streams[2] = data;
    break;
  case 1:
    streams[0] = deltas + ((u32)hdr[AN_PART_END] << 2);
    streams[1] = ((w2 >> 10) & 0x3FF) + data;
    streams[2] = (AT32(frame + 0xC) >> 16) + data;
    break;
  default:
    streams[0] = deltas + ((u32)hdr[AN_PART_END + 1] << 2);
    streams[1] = (w2 & 0x3FF) + data;
    streams[2] = (AT32(frame + 0xC) & 0xFFFF) + data;
    break;
  }
  *frame_out = frame;
  return (fw >> (21 + part)) & 1;
}

/* A frame's vertex stream (one of a part record's PR_A/PR_B). Each vertex
 * is its base word (11-bit z, 10-bit x, 11-bit y, packed) plus a delta: a
 * byte indexing D_8006D614 (bit 0: the next vertex is halfword-coded), or a
 * halfword of small deltas (bit 14: the next vertex's format), or, with
 * bit 15 set, a halfword pair holding the vertex itself. z, x, y
 * accumulate (the asm's a1, a2, a3 or t5, t6, t7). */
typedef struct {
  const u32 *base;
  const u8 *bytes;
  const u16 *halves;
  u32 fmt; /* non-zero: the next vertex is halfword-coded */
  u32 z, x, y;
} Stream;

static inline void StreamInit(Stream *st, const u32 *rec, int which, u32 fmt) {
  st->base = HPTR(const u32, rec[which]);
  st->bytes = HPTR(const u8, rec[which + 1]);
  st->halves = HPTR(const u16, rec[which + 2]);
  st->fmt = fmt;
  st->z = st->x = st->y = 0;
}

static inline void AddPacked(Stream *st, u32 w) {
  st->z += SRA(w, 21);
  st->x -= FIELD(w, 11, 21);
  st->y -= FIELD(w, 22, 21);
}

/* The A stream's decoding (asm 800244E0.., 80024580..; 800246BC..,
 * 800247D8..): the base word and the delta summed, then unpacked. */
static inline void DecodeA(Stream *st) {
  const u32 *base = st->base++; /* an absolute vertex doesn't read it */
  if (!st->fmt) {
    u32 b = *st->bytes++;
    st->fmt = b & 1;
    AddPacked(st, WORD_AT(D_8006D614, (b << 1) & 0x1FC) + *base);
  } else {
    u32 h = (u32)(s32)(s16)*st->halves++;
    st->fmt = h & 0x4000;
    if ((s32)h >= 0) {
      st->z += FIELD(h, 18, 25);
      st->x -= FIELD(h, 23, 25);
      st->y -= FIELD(h, 28, 25);
      AddPacked(st, *base);
    } else {
      u32 h2 = *st->halves++;
      st->z = FIELD(h, 18, 21);
      st->x = 0u - SRA((h2 << 12) | (h << 28), 21);
      st->y = 0u - FIELD(h2, 22, 21);
    }
  }
}

/* The B stream (asm 80024718.., 80024848.., 80024960..): the same, but the
 * halfword-coded vertices add the base word first. */
static inline void DecodeB(Stream *st) {
  u32 base = *st->base++;
  if (!st->fmt) {
    u32 b = *st->bytes++;
    AddPacked(st, WORD_AT(D_8006D614, (b << 1) & 0x1FC) + base);
    st->fmt = b & 1;
  } else {
    u32 h = (u32)(s32)(s16)st->halves[0];
    AddPacked(st, base);
    st->fmt = h & 0x4000;
    if ((s32)h >= 0) {
      st->halves += 1;
      st->z += FIELD(h, 18, 25);
      st->x -= FIELD(h, 23, 25);
      st->y -= FIELD(h, 28, 25);
    } else {
      u32 h2 = st->halves[1];
      st->halves += 2;
      st->z = FIELD(h, 18, 21);
      st->x = 0u - SRA((h2 << 12) | (h << 28), 21);
      st->y = 0u - FIELD(h2, 22, 21);
    }
  }
}

/* asm 80024404-80024A50: every part's vertices. Each step transforms the
 * vertex in V0 (decoded by the step before), decodes the next into V0 and
 * stores the transformed one: screen position to the scratchpad, SZ (and,
 * with FLOOR, the untransformed VXY0/VZ0) to the vertex records. The first
 * step of the first run transforms whatever V0 held; the run ends at FP ==
 * STOP, and the asm then runs again from the same slot to the end
 * (`mflo`, the end kept in LO), so the first slot is written twice. */
/* #242: while Spyro is clipped at the floor, each vertex's projection (the
 * last made) named for the vertex cache under its index (psx_vcache.h
 * VCD_PETE_V): an edge's end whose key names no single point is then still
 * found. Only a slot's last projection is named (each part's first run
 * writes its first slot again). */
static inline void NameVertex(u32 sxy, u32 fp) {
  PSX_VC_DERIVE(VCD(VCD_PERSP, VCD_PETE_CLIP) | VCD_SELF, sxy, sxy,
                VCD_PETE_V((fp - 4 - SCRATCH_BASE) >> 2), 0, 0);
}

/* #310: a vertex whose projection saturated (the GTE's FLAG: IR1 or IR2,
 * SZ3 or the divide, SX2 or SY2: Spyro close to the eye, crossing the
 * screen's edge, SX clamped at -1024) lands on a key his other clamped
 * vertices share, all near at one depth, so the vertex cache can't tell
 * from the screen which point a face's vertex is. While the cache records,
 * each such vertex's projection (a slot's last, as NameVertex's) is named
 * for it apart from #242's names (vcache.c VCD_NAMED, who VCD_WHO_N: past
 * psx_vcache.h's list) under SAT_V(this draw, its index), and each face
 * drawn whole (DrawFaces, ClipTriangle's wholly above the floor) keeps its
 * named vertices there, under its vertices' keys and u/v mixed (VCD_PIECE_V,
 * as the walk reads them) and the vertex's place in the primitive. A
 * clipped primitive's drawn vertices are #242's (ClipHand). Calls only:
 * nothing the game reads changes. */
#define VCD_NAMED VCD_WHO_N
#define NGTE_SAT ((1u << 24) | (1u << 23) | (1u << 18) | (1u << 17) | (1u << 14) | (1u << 13))
#define SAT_V(seq, j) (VCD_PETE_V(j) ^ ((seq) & 0x7Fu) << 9) /* (j < 0x200) */
/* this draw's names (on SpyroDraw's stack: no state outlives the call): the
 * vertices named by index, the names' seq (from the draw's first primitive's
 * address: a draw's names are its own in the frame), whether one was named */
typedef struct {
  u32 bits[0x200 / 32];
  u32 seq;
  int any;
} SatState;

static inline void SatName(SatState *ss, u32 sxy, u32 fp) {
  const u32 j = ((fp - 4 - SCRATCH_BASE) >> 2) & 0x1FF;
  ss->bits[j >> 5] |= 1u << (j & 31);
  ss->any = 1;
  PSX_VC_DERIVE(VCD(VCD_PERSP, VCD_NAMED) | VCD_SELF, sxy, sxy, SAT_V(ss->seq, j), 0, 0);
}

#define SAT_BIT(ss, j) (((ss)->bits[((j) >> 5) & 15] >> ((j) & 31)) & 1u)
/* a face drawn (n vertices by index j, screen words xy and texture words
 * uv, in the primitive's order): its named vertices kept */
static void SatKeep(const SatState *ss, u32 n, const u32 *j, const u32 *xy, const u32 *uv) {
  u32 an = 0, any = 0, k;
  for (k = 0; k < n; k++)
    any |= SAT_BIT(ss, j[k]);
  if (!any)
    return;
  for (k = 0; k < n; k++)
    an ^= VCD_PIECE_V(xy[k], uv[k], k);
  for (k = 0; k < n; k++)
    if (SAT_BIT(ss, j[k]))
      PSX_VC_DERIVE(VCD(VCD_PERSP, VCD_NAMED) | VCD_SELF | VCD_KEEP, xy[k], xy[k],
                    SAT_V(ss->seq, j[k]), 0, (int)VCD_CORNER(an, k));
}

/* PartVertices, native: the same steps and stores; V0 is a pair of locals,
 * starting from what the GTE held, and each part's last RTPS and INTPL go
 * back to the register file before the next part's matrix does. */
/* #375: with the draw handed over (hand), a slot's last projection is kept as
 * its vertex's entry and nothing is recorded; cam (NULL: not clipped) keeps
 * the camera-space points the clip points are cut from. */
typedef struct {
  VcHand *set;
  u32 first; /* its vertices' first entry */
  float (*cam)[3];
  u32 made; /* its projections */
} Handed;

static inline void HandVertex(Handed *hand, const NgteRtp *t, u32 fp) {
  const u32 j = (fp - 4 - P32_ENC(SCRATCH_BASE)) >> 2;
  psx_vc_hand_vert(hand->set, hand->first + j, t->m1, t->m2, t->m3, t->sz3, t->flag, t->sxy,
                   hand->cam ? hand->cam[j] : NULL);
}

/* the RTPS, recorded in the vertex cache unless the draw is handed over */
static inline NgteRtp Project(const NgteProj *P, u32 vxy, u32 vz, Handed *hand) {
  if (!hand)
    return ngte_rtps_w(P, vxy, vz);
  hand->made++;
  return ngte_rtps(P, ngte_vx(vxy), ngte_vy(vxy), ngte_vz(vz));
}

static void PartVertices(u32 floor, SatState *sat, Handed *hand) {
  u32 *rec = (u32 *)P32_DEC((P32_ENC(WORK) + W_PARTS));
  u32 info = rec[PR_INFO];
  u32 fp = P32_ENC(SCRATCH_BASE), sp = P32_ENC(WORK) + W_VERTS;
  /* fast_render=3: the asm's first step transforms whatever V0 held into
   * a slot the run then writes again (a part 0 of two vertices aside,
   * which Spyro's models don't have); here it is skipped (dead) */
  u32 cxy = 0, cz = 0, dead = 1;
  /* #242: name the projections (Spyro clipped, the cache recording) */
  const int name = !hand && floor && __builtin_expect(g_psyxRtpDeriveHook != 0, 0);
  /* #310: the saturated ones named into sat (NULL: the cache isn't recording) */
  NgteSync sync;
  ngte_sync_init(&sync);

  do {
    Stream a, b;
    u32 blend, last, stop;
    int again = 0, made; /* #242: the part's run again from its first slot; a projection made */
    NgteProj P;
    NgteRtp t;
    CTC2(rec[PR_TR], 5);
    CTC2(rec[PR_TR + 1], 6);
    CTC2(rec[PR_TR + 2], 7);
    if ((s32)info < 0)
      SetMatrix(rec + PR_MATRIX);
    P = ngte_proj_get();
    if (hand)
      psx_vc_hand_proj(hand->set, P.ofx, P.ofy, P.h);
    last = P32_ENC(SCRATCH_BASE) + ((info >> 14) & 0x3FF) - 4;
    stop = fp + 4;
    StreamInit(&a, rec, PR_A, info & 0x1000);
    blend = info & 0xFFF;
    if (!blend) {
      for (;;) {
        do {
          made = !(dead && last != stop);
          if (!made)
            t.sxy = t.sz3 = 0;
          else
          t = Project(&P, cxy, cz, hand);
          dead = 0;
          ngte_rtps_rec(&sync, cxy, cz, NGTE_RD_SZ3);
          DecodeA(&a);
          sp += 0x10;
          fp += 4;
          AT32(sp - 0x10) = t.sz3;
          if (floor) {
            AT32(sp - 0xC) = cxy;
            AT32(sp - 0x8) = (u32)(s32)(s16)cz; /* MFC2 VZ0 */
          }
          cxy = (a.y << 16) + a.x;
          cz = a.z;
          AT32(fp - 4) = t.sxy;
          if (hand && made && (again || last == stop))
            HandVertex(hand, &t, fp);
          if (name && made && (again || last == stop))
            NameVertex(t.sxy, fp);
          if (sat && made && (again || last == stop) && (t.flag & NGTE_SAT))
            SatName(sat, t.sxy, fp); /* #310 */
        } while (fp != stop);
        if (last == stop)
          break;
        stop = last;
        sp -= 0x10;
        fp -= 4;
        again = 1;
      }
    } else {
      const int ir0 = (s16)blend;
      const u32 code = 0; /* RGBC's: only the colour FIFO takes it */
      StreamInit(&b, rec, PR_B, info & 0x2000);
      for (;;) {
        do {
          NgteCol o;
          made = !(dead && last != stop);
          if (!made)
            t.sxy = t.sz3 = 0;
          else
          t = Project(&P, cxy, cz, hand);
          dead = 0;
          ngte_rtps_rec(&sync, cxy, cz, NGTE_RD_SZ3);
          DecodeA(&a);
          sp += 0x10;
          fp += 4;
          DecodeB(&b);
          ngte_intpl_rec(&sync, a.z, a.x, a.y, blend, b.z, b.x, b.y);
          o = ngte_intpl((s16)a.z, (s16)a.x, (s16)a.y, ir0, (s32)b.z, (s32)b.x, (s32)b.y, code);
          AT32(fp - 4) = t.sxy;
          AT32(sp - 0x10) = t.sz3;
          if (floor) {
            AT32(sp - 0xC) = cxy;
            AT32(sp - 0x8) = (u32)(s32)(s16)cz;
          }
          cz = (u32)o.mac1;
          cxy = (u32)o.mac2 + ((u32)o.mac3 << 16);
          if (hand && made && (again || last == stop))
            HandVertex(hand, &t, fp);
          if (name && made && (again || last == stop))
            NameVertex(t.sxy, fp);
          if (sat && made && (again || last == stop) && (t.flag & NGTE_SAT))
            SatName(sat, t.sxy, fp); /* #310 */
        } while (fp != stop);
        if (last == stop)
          break;
        stop = last;
        sp -= 0x10;
        fp -= 4;
        again = 1;
      }
    }
    /* asm 80024A14: the part's last vertex */
    t = Project(&P, cxy, cz, hand);
    ngte_rtps_rec(&sync, cxy, cz, NGTE_RD_SZ3);
    sp += 0x10;
    fp += 4;
    rec += PR_WORDS;
    info = rec[PR_INFO];
    AT32(fp - 4) = t.sxy;
    AT32(sp - 0x10) = t.sz3;
    if (floor) {
      AT32(sp - 0xC) = cxy;
      AT32(sp - 0x8) = (u32)(s32)(s16)cz;
    }
    if (hand)
      HandVertex(hand, &t, fp);
    if (name)
      NameVertex(t.sxy, fp);
    if (sat && (t.flag & NGTE_SAT))
      SatName(sat, t.sxy, fp); /* #310 */
    ngte_flush(&sync);
  } while (info != 0);
}

/* asm 80024A5C-80024B5C: each vertex's height above the floor, in place of
 * its VXY0: Spyro's z less the floor distance, less the vertex's y in
 * Spyro's own frame (m_RotationMatrix, translated by the part's joint).
 * The loop pipelines, loading the next vertex before storing, so V0 ends
 * holding the vertex after the last. */
static void FloorHeights(const u8 *hdr, u32 floor) {
  const u8 *spyro = (const u8 *)g_Spyro;
  const u32 level = AT32(spyro + SP_POS + 8) - floor;
  u32 g = P32_ENC(WORK) + W_VERTS;
  int part;

  SetMatrix((const u32 *)(spyro + SP_MATRIX));
  {
    /* fast_render=3: each part's joint by Spyro's matrix is the
     * translation; each vertex (VXY0, VZ0 from its record) by the matrix
     * plus it gives its y */
    const NgteMat m = ngte_rot_get();
    for (part = 0; part < 3; part++) {
      const u32 end = P32_ENC(WORK) + W_VERTS + ((u32)hdr[AN_PART_END + part] << 4);
      const u32 *joint = (const u32 *)P32_DEC((P32_ENC(WORK) + W_JOINTS + part * 12));
      const NgteVec j = ngte_mvmva(&m, 0, 0, 0, (s16)(0u - joint[1]), (s16)(0u - joint[2]), (s16)joint[0]);
      CTC2((u32)j.mac1, 5);
      CTC2((u32)j.mac2, 6);
      CTC2((u32)j.mac3, 7);
      g += 0x10;
      for (;;) {
        const u32 vxy = AT32(g - 0xC), vz = AT32(g - 0x8);
        const NgteVec v = ngte_mvmva(&m, j.mac1, j.mac2, j.mac3, ngte_vx(vxy), ngte_vy(vxy), ngte_vz(vz));
        int more;
        AT32(g - 0xC) = level - (u32)v.mac2;
        more = g != end;
        g += 0x10;
        if (!more)
          break;
      }
      g -= 0x10;
    }
  }
}

#define FILTER_CODE 0u /* D124: measured below */
/* asm 80024B7C-80024C2C: the colours blended towards the colour filter
 * (Fairy Kiss) into W_COLOURS, by INTPL; pipelined like the vertices, so
 * IR1-3 end holding the colour after the last. */
static u32 FilterColours(const u8 *hdr, u32 colours, u32 filter) {
  const u32 *c = HPTR(const u32, colours);
  const u32 *end;
  u32 out = P32_ENC(WORK) + W_COLOURS;
  u32 w;

  CTC2((filter << 4) & 0xFF0, 21);
  CTC2((filter >> 4) & 0xFF0, 22);
  CTC2((filter >> 12) & 0xFF0, 23);
  end = c + *(const u16 *)(hdr + AN_COLOUR_COUNT);
  do {
    /* INTPL of the colour's channels << 4 toward the far colour by the
     * filter's amount; the code byte is RGBC_CODE's (FILTER_CODE below) */
    w = *c++;
    AT32(out) = ngte_intpl((s16)((w << 4) & 0xFF0), (s16)((w >> 4) & 0xFF0), (s16)((w >> 12) & 0xFF0),
                           (s16)((filter >> 24) << 4), (int)((filter << 4) & 0xFF0),
                           (int)((filter >> 4) & 0xFF0), (int)((filter >> 12) & 0xFF0), FILTER_CODE)
                    .rgb2;
    out += 4;
  } while (c != end);
  return P32_ENC(WORK) + W_COLOURS;
}

/* The face loops' state: the primitive buffer, the colours, the depth
 * buckets in use (lowest, highest) and the depth parameters (the asm's
 * s6, s7, from the GTE's BBK and RBK). */
typedef struct {
  u32 prim;
  const u8 *colours;
  u32 lo, hi;
  u32 bias, shift;
  const SatState *sat; /* #310: this draw's names, if it named a vertex (else NULL) */
  const Handed *hand;  /* #375: the draw's corners are handed to the walk (else NULL) */
} Faces;

/* #375: the names of the next record's corners (vertices by index), in the
 * pool in front of it. The draw's room was made sure of at its begin. */
static inline void HandNames(const Faces *f, u32 a, u32 b, u32 c, u32 d) {
  const u32 n = f->hand->first;
  psx_vc_hand_name(f->hand->set, g_nd.wp, n + a, n + b, n + c, n + d);
  g_nd.wp += VC_HAND_NAMES;
}

/* #375: a triangle dropped with no area (n, its NCLIP): its corners by index */
static inline void HandDrop(const Faces *f, s32 n, u32 a, u32 b, u32 c, u32 xa, u32 xb, u32 xc) {
  if (n == 0 && __builtin_expect(f->hand != NULL, 0))
    psx_vc_hand_pin(f->hand->set, f->hand->first + a, f->hand->first + b, f->hand->first + c, xa, xb, xc, 0);
}

/* A face's depth bucket from its summed SZ (with the face's bias, its
 * colour word's top 4 bits), or 0 if it's behind. */
static inline u32 Bucket(const Faces *f, u32 sum, u32 w1) {
  sum += (u32)(SRA(w1, 28) << 2) << (f->shift & 31);
  if ((s32)sum <= 0)
    return 0;
  return ((sum >> (f->shift & 31)) << 3) + P32_ENC(WORK) + W_BUCKETS;
}

/* A new primitive at the end of its bucket's chain: the first in a bucket
 * also widens the range of buckets in use. TAIL is the bucket's last word,
 * read before the primitive was written (as the asm does). */
static inline __attribute__((always_inline)) void LinkPrim(Faces *f, u32 bucket, u32 tail,
                                                           u32 size, int kind) {
  /* native_draw=1 (decisions D82, native_draw.h): the primitive as the
   * vertices PsyCross would make of it, into the marker at the bucket's
   * tail or as a marker linked in its place */
  if (g_nd.on && nd_take(kind, tail, f->prim)) {
    f->prim += size;
    return;
  }
  AT32(bucket) = f->prim;
  if (tail) {
    u32 t = MIPS_KUSEG(tail);
    AT16(t) = (u16)f->prim;
    AT8(t + 2) = (u8)(f->prim >> 16);
  } else {
    if ((s32)(f->lo - bucket) > 0)
      f->lo = bucket;
    AT32(bucket + 4) = f->prim;
    if ((s32)(f->hi - bucket) < 0)
      f->hi = bucket;
  }
  f->prim += size;
}

/* LinkPrim for a record built from values (D86, nd_open's r): the
 * primitive's stores after the face's last check are skipped. */
static inline __attribute__((always_inline)) void LinkRec(Faces *f, u32 bucket, u32 tail,
                                                          u32 size, u32 *r) {
  if (nd_commit(r, tail, f->prim)) {
    f->prim += size;
    return;
  }
  AT32(bucket) = f->prim;
  if (tail) {
    u32 t = MIPS_KUSEG(tail);
    AT16(t) = (u16)f->prim;
    AT8(t + 2) = (u8)(f->prim >> 16);
  } else {
    if ((s32)(f->lo - bucket) > 0)
      f->lo = bucket;
    AT32(bucket + 4) = f->prim;
    if ((s32)(f->hi - bucket) < 0)
      f->hi = bucket;
  }
  f->prim += size;
}

/* SZ of a vertex: the vertex records by byte offset index*4 (path A). */
#define SZ_A(i4) ((u32)AT16(WORK + W_VERTS + ((i4) << 2)))

/* asm 80024F3C-80025044: a POLY_GT3, vertices I0 I1 I2 (byte offsets of
 * index * 4), colours C0 C1 (offsets into the colour table) and the face's
 * C2. FACE is past the face; its last three words are the texture words.
 * FROM_QUAD: the quad's other half, whose first vertex is the quad's
 * fourth, takes its texture coordinates from the third word's top half. */
static void EmitGT3(Faces *f, u32 face, u32 w1, u32 i0, u32 i1, u32 i2, u32 c0, u32 c1,
                    int from_quad) {
  const u32 prim = f->prim;
  u32 col0, col1, col2, z0, z1, uv2, bucket, tail;
  col0 = WORD_AT(f->colours, c0);
  col1 = WORD_AT(f->colours, c1);
  col2 = WORD_AT(f->colours, (w1 << 1) & 0x7FC);
  col0 = (col0 & 0xFFFFFF) + 0x34000000u;
  z0 = P32_ENC(SZ_A(i0));
  z1 = P32_ENC(SZ_A(i1));
  bucket = Bucket(f, z0 + (z0 >> 1) - f->bias + z1 + (z1 >> 1) + P32_ENC(SZ_A(i2)), w1);
  if (!bucket)
    return;
  tail = AT32(bucket);
  uv2 = AT32(face - 4);
  if (__builtin_expect(f->sat != NULL, 0)) { /* #310 */
    const u32 j[3] = {i0 >> 2, i1 >> 2, i2 >> 2};
    const u32 xy[3] = {AT32(prim + 0x8), AT32(prim + 0x14), AT32(prim + 0x20)};
    const u32 uv[3] = {from_quad ? uv2 >> 16 : AT32(face - 0xC), AT32(face - 0x8), uv2};
    SatKeep(f->sat, 3, j, xy, uv);
  }
  if (f->hand)
    HandNames(f, i0 >> 2, i1 >> 2, i2 >> 2, 0);
  {
    u32 *r = nd_open(3);
    if (r) { /* D86: the record from the values; the xy the face loop stored */
      u32 uv0 = AT32(face - 0xC);
      if (from_quad)
        uv0 = (uv0 & 0xFFFF0000u) | (uv2 >> 16);
      nd_mk_gt3(r, col0 + ((w1 & 1) << 25), AT32(prim + 0x8), uv0, col1, AT32(prim + 0x14),
                AT32(face - 0x8), col2, AT32(prim + 0x20), uv2);
      LinkRec(f, bucket, tail, 0x28, r);
      return;
    }
  }
  AT32(prim + 0x10) = col1;
  AT32(prim + 0x1C) = col2;
  AT32(prim + 0x4) = col0 + ((w1 & 1) << 25);
  AT32(prim + 0xC) = AT32(face - 0xC);
  if (from_quad)
    AT16(prim + 0xC) = (u16)(uv2 >> 16);
  AT32(prim) = TAG_GT3;
  AT32(prim + 0x18) = AT32(face - 0x8);
  AT32(prim + 0x24) = uv2;
  LinkPrim(f, bucket, tail, 0x28, ND_K_GT3);
}

/* asm 80024C70-80025044: the faces, when Spyro is clear of the floor.
 * A face is a word of vertex indices (bit 31: a quad, bit 0: two-sided), a
 * word of colour indices (top 4 bits: depth bias, bit 0: semi-transparent),
 * a quad's fourth vertex and colour, and three texture words. The
 * primitive's positions are written before the face is culled, as the asm
 * does (stray stores past the last primitive). */
static void DrawFaces(Faces *f, u32 face, u32 end) {
  const u32 *scr = (const u32 *)P32_DEC(P32_ENC(SCRATCH_BASE));
  NgteSync sync;
  ngte_sync_init(&sync);

  while (face != end) {
    const u32 w0 = AT32(face), w1 = AT32(face + 4);
    const u32 prim = f->prim;
    const u32 i0 = (w0 >> 20) & 0x7FC, i1 = (w0 >> 11) & 0x7FC, i2 = (w0 >> 2) & 0x7FC;
    const u32 c0 = (w1 >> 17) & 0x7FC, c1 = (w1 >> 8) & 0x7FC;
    u32 xy0 = WORD_AT(scr, i0), xy1 = WORD_AT(scr, i1), xy2 = WORD_AT(scr, i2);

    if ((s32)w0 >= 0) {
      /* asm 80024EA8: a triangle */
      s32 n;
      ngte_sxy(&sync, xy0, xy1, xy2);
      n = ngte_nclip_s(&sync);
      AT32(prim + 0x8) = xy0;
      AT32(prim + 0x14) = xy1;
      AT32(prim + 0x20) = xy2;
      face += 0x14;
      if (!(w0 & 1) && n <= 0) {
        HandDrop(f, n, i0 >> 2, i1 >> 2, i2 >> 2, xy0, xy1, xy2);
        continue;
      }
      EmitGT3(f, face, w1, i0, i1, i2, c0, c1, 0);
    } else {
      /* asm 80024C9C: a quad, drawn whole or as the half facing the camera */
      const u32 w2 = AT32(face + 8);
      const u32 i3 = w2 & 0x7FC, c3 = (w2 >> 9) & 0x7FC;
      const u32 xy3 = WORD_AT(scr, i3);
      u32 col0, sum, bucket, tail, uv2;
      s32 m012;
      ngte_sxy(&sync, xy0, xy1, xy2);
      m012 = ngte_nclip_s(&sync);
      AT32(prim + 0x8) = xy0;
      AT32(prim + 0x14) = xy1;
      AT32(prim + 0x20) = xy2;
      AT32(prim + 0x2C) = xy3;
      face += 0x18;
      if (!(w0 & 1)) {
        s32 n012 = m012, n312;
        ngte_sxy0(&sync, xy3);
        n312 = ngte_nclip_s(&sync);
        HandDrop(f, n012, i1 >> 2, i0 >> 2, i2 >> 2, xy1, xy0, xy2); /* (the first half faces the other way) */
        HandDrop(f, n312, i3 >> 2, i1 >> 2, i2 >> 2, xy3, xy1, xy2);
        if (n012 >= 0) {
          if (n312 <= 0)
            continue;
          AT32(prim + 0x8) = xy3;
          EmitGT3(f, face, w1, i3, i1, i2, c3, c1, 1);
          continue;
        }
        if (n312 <= 0) {
          EmitGT3(f, face, w1, i0, i1, i2, c0, c1, 0);
          continue;
        }
      }
      /* asm 80024D98: POLY_GT4 */
      col0 = WORD_AT(f->colours, c0);
      sum = P32_ENC(SZ_A(i0)) - f->bias + P32_ENC(SZ_A(i1)) + P32_ENC(SZ_A(i2));
      bucket = Bucket(f, sum + P32_ENC(SZ_A(i3)), w1);
      if (!bucket)
        continue;
      tail = AT32(bucket);
      uv2 = AT32(face - 4);
      if (__builtin_expect(f->sat != NULL, 0)) { /* #310 */
        const u32 j[4] = {i0 >> 2, i1 >> 2, i2 >> 2, i3 >> 2};
        const u32 xy[4] = {xy0, xy1, xy2, xy3};
        const u32 uv[4] = {AT32(face - 0xC), AT32(face - 0x8), uv2, uv2 >> 16};
        SatKeep(f->sat, 4, j, xy, uv);
      }
      if (f->hand)
        HandNames(f, i0 >> 2, i1 >> 2, i2 >> 2, i3 >> 2);
      {
        u32 *r = nd_open(4);
        if (r) {
          nd_mk_gt4(r, (col0 & 0xFFFFFF) + 0x3C000000u + ((w1 & 1) << 25), xy0, AT32(face - 0xC),
                    WORD_AT(f->colours, c1), xy1, AT32(face - 0x8),
                    WORD_AT(f->colours, (w1 << 1) & 0x7FC), xy2, uv2, WORD_AT(f->colours, c3),
                    xy3, uv2 >> 16);
          LinkRec(f, bucket, tail, 0x34, r);
          continue;
        }
      }
      AT32(prim + 0x10) = WORD_AT(f->colours, c1);
      AT32(prim + 0x1C) = WORD_AT(f->colours, (w1 << 1) & 0x7FC);
      AT32(prim + 0x28) = WORD_AT(f->colours, c3);
      AT32(prim + 0x4) = (col0 & 0xFFFFFF) + 0x3C000000u + ((w1 & 1) << 25);
      AT32(prim) = TAG_GT4;
      AT32(prim + 0xC) = AT32(face - 0xC);
      AT32(prim + 0x18) = AT32(face - 0x8);
      AT32(prim + 0x24) = uv2;
      AT32(prim + 0x30) = uv2 >> 16;
      LinkPrim(f, bucket, tail, 0x34, ND_K_GT4);
    }
  }
  ngte_flush(&sync);
}

/* #189, #242: a point of a clipped primitive for the vertex cache, by its
 * place in the points ClipTriangle appends (0..3): its screen word; a clip
 * point's edge's ends (their screen words and vertex indices) and fraction
 * (IR0), or a drawn vertex's index (clip 0) */
typedef struct {
  u32 xy, xyp, xyq, ja, jb, clip;
  int t;
} ClipPt;

/* asm 80025310..80025430 (and its two copies): the point where edge P-Q
 * crosses the floor (P's height HP, Q's HQ, opposite signs), its colour,
 * screen position and texture coordinates interpolated by INTPL at
 * HP / (HP - HQ), appended at OUT (colour, position, uv halfword). CP
 * (#242): the point for the vertex cache, handed over by ClipTriangle once
 * the primitive is whole. */
static u32 ClipEdge(u32 out, u32 hp, u32 hq, u32 cp, u32 cq, u32 xyp, u32 xyq, u32 uvp,
                    u32 uvq, ClipPt *pt) {
  u32 hi, lo, m1, m2, m3;
  mips2c_div(hp << 12, hp - hq, &hi, &lo);
  (void)hi;
  {
    /* three INTPL by IR0 = the fraction: the colour's channels, the screen
     * x and y, the texture u and v (only MAC1-2 read for the last two) */
    const int ir0 = (s16)lo;
    NgteCol o = ngte_intpl((s16)(cp & 0xFF), (s16)((cp >> 8) & 0xFF), (s16)((cp >> 16) & 0xFF), ir0,
                           (int)(cq & 0xFF), (int)((cq >> 8) & 0xFF), (int)((cq >> 16) & 0xFF), 0);
    m1 = (u32)o.mac1, m2 = (u32)o.mac2, m3 = (u32)o.mac3;
    AT32(out + 0x4) = (((m3 << 8) + m2) << 8) + m1;
    o = ngte_intpl((s16)SRA(xyp << 16, 16), (s16)SRA(xyp, 16), 0, ir0, (int)SRA(xyq << 16, 16),
                   (int)SRA(xyq, 16), 0, 0);
    {
      const u32 xy = ((u32)o.mac1 & 0xFFFF) + ((u32)o.mac2 << 16);
      AT32(out + 0x8) = xy;
      pt->xy = xy;
      pt->xyp = xyp;
      pt->xyq = xyq;
      pt->t = ir0;
      pt->clip = 1;
    }
    o = ngte_intpl((s16)(uvp & 0xFF), (s16)((uvp >> 8) & 0xFF), 0, ir0, (int)(uvq & 0xFF),
                   (int)((uvq >> 8) & 0xFF), 0, 0);
    AT16(out + 0xC) = (u16)((u32)o.mac1 + ((u32)o.mac2 << 8));
    /* the far colour as the asm leaves it */
    CTC2(uvq & 0xFF, 21);
    CTC2((uvq >> 8) & 0xFF, 22);
    CTC2((cq >> 16) & 0xFF, 23);
  }
  return out + 0xC;
}

/* #189: each clip point is the 3D one the fraction of the way along its
 * edge, as its colour and texture coordinates are; the vertex cache draws it
 * there. #242: and it is kept as this primitive's own (psx_vcache.h
 * VCD_KEEP), under the primitive's anchor (each vertex's key, u/v and place,
 * as the walk reads them: VCD_PIECE_V) and the point's place in it (a GT4's
 * last two points are swapped into strip order), since two clip points of
 * different edges often fall on one pixel. Handed over in the order
 * ClipEdge made them, with nothing projected or handed over between. */
static void ClipHand(const Faces *f, u32 prim, u32 n, const ClipPt *pt) {
  if (f->hand) { /* #375: the clip points' entries cut here, in 3D, and all of them named */
    const Handed *const h = f->hand;
    u32 at[4] = {0, 0, 0, 0}, i;
    for (i = 0; i < n; i++)
      at[n == 4 && i >= 2 ? i ^ 1u : i] =
          pt[i].clip ? psx_vc_hand_cut(h->set, h->cam[pt[i].ja], h->cam[pt[i].jb], pt[i].t, pt[i].xy) - h->first
                     : pt[i].ja;
    HandNames(f, at[0], at[1], at[2], at[3]);
    return;
  }
  if (__builtin_expect(g_psyxRtpDeriveHook != 0, 0)) {
    u32 an = 0, i;
    for (i = 0; i < n; i++)
      an ^= VCD_PIECE_V(AT32(prim + 0x8 + 0xC * i), AT16(prim + 0xC + 0xC * i), i);
    for (i = 0; i < n; i++) {
      const u32 corner = VCD_CORNER(an, n == 4 && i >= 2 ? i ^ 1u : i);
      if (pt[i].clip)
        PSX_VC_DERIVE(VCD(VCD_PERSP, VCD_PETE_CLIP) | VCD_KEEP | VCD_PETE_ENDS(pt[i].ja, pt[i].jb),
                      pt[i].xy, pt[i].xyp, pt[i].xyq, pt[i].t, (int)corner);
      else /* a drawn vertex: kept at its own projection */
        PSX_VC_DERIVE(VCD(VCD_PERSP, VCD_PETE_CLIP) | VCD_SELF | VCD_KEEP, pt[i].xy, pt[i].xy,
                      VCD_PETE_V(pt[i].ja), 0, (int)corner);
    }
  }
}

/* asm 80025140-8002579C: one triangle when Spyro is partly under the floor.
 * V0 V1 V2: vertex record offsets (index * 16); C0 C1 C2: colour offsets;
 * UV0-2: texture words. FLAGS: bit 31, the quad's first half (it faces the
 * other way), bit 0, two-sided. A triangle wholly below the floor is
 * dropped, one wholly above is a POLY_GT3, and one crossing it is clipped
 * at the floor to a GT3 or GT4 (the points above, and where the edges
 * cross). */
static void ClipTriangle(Faces *f, u32 flags, u32 w1, u32 v0, u32 v1, u32 v2, u32 c0, u32 c1,
                         u32 c2, u32 uv0, u32 uv1, u32 uv2) {
  const u32 *scr = (const u32 *)P32_DEC(P32_ENC(SCRATCH_BASE));
  const u32 r0 = P32_ENC(WORK) + W_VERTS + v0, r1 = P32_ENC(WORK) + W_VERTS + v1, r2 = P32_ENC(WORK) + W_VERTS + v2;
  const u32 prim = f->prim;
  const u32 h0 = AT32(r0 + 4), h1 = AT32(r1 + 4), h2 = AT32(r2 + 4);
  u32 sum, z1, z2, xy0, xy1, xy2, col0, col1, col2, bucket, tail, out;
  ClipPt pt[4]; /* #242: the points appended, by place */
  u32 np = 0;

  if ((s32)(h0 & h1 & h2) < 0)
    return;
  sum = AT32(r0);
  z1 = AT32(r1);
  z2 = AT32(r2);
  xy0 = WORD_AT(scr, v0 >> 2);
  xy1 = WORD_AT(scr, v1 >> 2);
  xy2 = WORD_AT(scr, v2 >> 2);
  AT32(prim + 0x8) = xy0;
  AT32(prim + 0x14) = xy1;
  AT32(prim + 0x20) = xy2;
  sum += sum >> 1;
  sum += z1 >> 1;
  if (!(flags & 1)) {
    u32 n = (u32)ngte_nclip(xy0, xy1, xy2);
    if ((s32)flags < 0)
      n = 0u - n;
    if ((s32)n <= 0) {
      if ((s32)flags < 0)
        HandDrop(f, (s32)n, v1 >> 4, v0 >> 4, v2 >> 4, xy1, xy0, xy2);
      else
        HandDrop(f, (s32)n, v0 >> 4, v1 >> 4, v2 >> 4, xy0, xy1, xy2);
      return;
    }
  }
  col0 = WORD_AT(f->colours, c0);
  col1 = WORD_AT(f->colours, c1);
  col2 = WORD_AT(f->colours, c2);
  if ((s32)(h0 | h1 | h2) >= 0) {
    /* wholly above */
    bucket = Bucket(f, sum - f->bias + z1 + z2, w1);
    if (!bucket)
      return;
    tail = AT32(bucket);
    if (__builtin_expect(f->sat != NULL, 0)) { /* #310 */
      const u32 j[3] = {v0 >> 4, v1 >> 4, v2 >> 4};
      const u32 xy[3] = {xy0, xy1, xy2};
      const u32 uv[3] = {uv0, uv1, uv2};
      SatKeep(f->sat, 3, j, xy, uv);
    }
    if (f->hand)
      HandNames(f, v0 >> 4, v1 >> 4, v2 >> 4, 0);
    AT32(prim + 0x4) = ((col0 << 8) >> 8) + 0x34000000u;
    AT32(prim + 0x10) = col1;
    AT32(prim + 0x1C) = col2;
    AT32(prim + 0xC) = uv0;
    AT32(prim + 0x18) = uv1;
    AT32(prim + 0x24) = uv2;
    AT32(prim) = TAG_GT3;
    LinkPrim(f, bucket, tail, 0x28, ND_K_GT3);
    return;
  }

  /* asm 800252C0: crossing the floor */
  AT32(prim + 0xC) = uv0;
  AT32(prim + 0x18) = uv1;
  bucket = Bucket(f, sum - f->bias + z1 + z2, w1);
  if (!bucket)
    return;
  out = prim;
  if ((s32)h0 >= 0) {
    AT32(out + 0x4) = col0;
    AT32(out + 0x8) = xy0;
    AT16(out + 0xC) = (u16)uv0;
    out += 0xC;
    pt[np].xy = xy0;
    pt[np].ja = v0 >> 4;
    pt[np++].clip = 0;
  }
  if ((s32)(h0 ^ h1) < 0) {
    pt[np].ja = v0 >> 4;
    pt[np].jb = v1 >> 4;
    out = ClipEdge(out, h0, h1, col0, col1, xy0, xy1, uv0, uv1, &pt[np]);
    np++;
  }
  if ((s32)h1 >= 0) {
    AT32(out + 0x4) = col1;
    AT32(out + 0x8) = xy1;
    AT16(out + 0xC) = (u16)uv1;
    out += 0xC;
    pt[np].xy = xy1;
    pt[np].ja = v1 >> 4;
    pt[np++].clip = 0;
  }
  if ((s32)(h1 ^ h2) < 0) {
    pt[np].ja = v1 >> 4;
    pt[np].jb = v2 >> 4;
    out = ClipEdge(out, h1, h2, col1, col2, xy1, xy2, uv1, uv2, &pt[np]);
    np++;
  }
  if ((s32)h2 >= 0) {
    AT32(out + 0x4) = col2;
    AT32(out + 0x8) = xy2;
    AT16(out + 0xC) = (u16)uv2;
    out += 0xC;
    pt[np].xy = xy2;
    pt[np].ja = v2 >> 4;
    pt[np++].clip = 0;
  }
  if ((s32)(h2 ^ h0) < 0) {
    pt[np].ja = v2 >> 4;
    pt[np].jb = v0 >> 4;
    out = ClipEdge(out, h2, h0, col2, col0, xy2, xy0, uv2, uv0, &pt[np]);
    np++;
  }
  tail = AT32(bucket);
  if (out - prim - 0x30 != 0) {
    /* three points: POLY_GT3 */
    AT8(prim + 7) = 0x34;
    AT32(prim) = TAG_GT3;
    ClipHand(f, prim, 3, pt);
    LinkPrim(f, bucket, tail, 0x28, ND_K_GT3);
  } else {
    /* four: POLY_GT4, the last two points swapped into strip order */
    u32 a = AT32(prim + 0x1C), b = AT32(prim + 0x20), c = AT32(prim + 0x24);
    u32 d = AT32(prim + 0x28), e = AT32(prim + 0x2C), g = AT32(prim + 0x30);
    AT32(prim + 0x1C) = d;
    AT32(prim + 0x20) = e;
    AT32(prim + 0x24) = g;
    AT32(prim + 0x28) = a;
    AT32(prim + 0x2C) = b;
    AT32(prim + 0x30) = c;
    AT8(prim + 7) = 0x3C;
    AT32(prim) = TAG_GT4;
    ClipHand(f, prim, 4, pt);
    LinkPrim(f, bucket, tail, 0x34, ND_K_GT4);
  }
}

/* asm 80025048-8002579C: the faces, when Spyro is partly under the floor
 * (the vertex records hold each vertex's height). The same face words as
 * DrawFaces, indices pre-multiplied by 16; a quad is its two halves. */
static void DrawFacesClipped(Faces *f, u32 face, u32 end) {
  while (face != end) {
    const u32 w0 = AT32(face), w1 = AT32(face + 4);
    u32 uv0, uv1, uv2;
    if ((s32)w0 < 0) {
      uv0 = AT32(face + 0xC);
      uv1 = AT32(face + 0x10);
      uv2 = AT32(face + 0x14);
      face += 0x18;
    } else {
      uv0 = AT32(face + 0x8);
      uv1 = AT32(face + 0xC);
      uv2 = AT32(face + 0x10);
      face += 0x14;
    }
    ClipTriangle(f, w0, w1, (w0 >> 18) & 0xFF0, (w0 >> 9) & 0xFF0, w0 & 0xFF0,
                 (w1 >> 17) & 0x7FC, (w1 >> 8) & 0x7FC, (w1 << 1) & 0x7FC, uv0, uv1, uv2);
    if ((s32)w0 < 0) {
      /* asm 800250B8: the other half, the fourth vertex first */
      const u32 w2 = AT32(face - 0x10);
      ClipTriangle(f, (w0 << 1) >> 1, w1, (w2 << 2) & 0xFF0, (w0 >> 9) & 0xFF0, w0 & 0xFF0,
                   (w2 >> 9) & 0x7FC, (w1 >> 8) & 0x7FC, (w1 << 1) & 0x7FC,
                   ((uv0 >> 16) << 16) | (uv2 >> 16), uv1, uv2);
    }
  }
}

/* asm 800257A0-800258AC: the used buckets, highest first, into the world
 * OT: STEP buckets per OT slot from the slot for Spyro's depth (GBK) down,
 * each slot's chain appended to what's there; the buckets are cleared. */
static void LinkBuckets(const Faces *f) {
  const u32 shift = CFC2(13);
  const u32 ot = *(u32 *)g_WorldOT;
  const u32 last = f->lo - 8;
  s32 above;
  u32 slot, skip, step, at, a0;

  if ((s32)(f->hi - f->lo) < 0)
    return; /* nothing drawn */
  slot = (CFC2(14) << 3) + ((0x20u << (shift & 31)) - 8);
  above = (s32)(P32_ENC(WORK) + 0x800 - f->hi);
  skip = above >= 0 ? (u32)above << (shift & 31) : 0;
  slot -= (skip >> 8) << 3;
  if ((s32)slot < 0)
    slot = 0;
  step = 0x100u >> (shift & 31);
  at = slot + ot;
  a0 = f->hi;
  for (;;) {
    u32 tail = AT32(MIPS_KUSEG(at));
    u32 stop = a0 - step;
    if ((s32)(last - stop) > 0)
      stop = last;
    if (!tail) {
      /* an empty slot starts with the first non-empty bucket */
      while (a0 != stop) {
        u32 head = AT32(a0 + 4);
        a0 -= 8;
        if (head) {
          tail = AT32(a0 + 8);
          AT32(MIPS_KUSEG(at) + 4) = head;
          AT32(a0 + 0xC) = 0;
          AT32(a0 + 0x8) = 0;
          break;
        }
      }
    }
    while (a0 != stop) {
      u32 head = AT32(a0 + 4), t;
      a0 -= 8;
      if (!head)
        continue;
      t = MIPS_KUSEG(tail);
      tail = AT32(a0 + 8);
      AT16(t) = (u16)head;
      AT8(t + 2) = (u8)(head >> 16);
      AT32(a0 + 0x8) = 0;
      AT32(a0 + 0xC) = 0;
    }
    AT32(MIPS_KUSEG(at)) = tail;
    if (stop == last)
      break;
    if (at != ot)
      at -= 8;
  }
  *(u32 *)D_800757B0 = f->prim;
}

static u32 SpyroDraw(u32 a0_, u32 a1_, u32 a2_, u32 a3_) {
  const u8 *spyro = (const u8 *)g_Spyro;
  const u32 *models = HPTR(const u32, MEM_MODEL_AT(*(u32 *)g_Models)) + 0x38 / 4;
  const u32 *cam = (const u32 *)g_Camera;
  u32 *const rec0 = (u32 *)P32_DEC((P32_ENC(WORK) + W_PARTS));
  u32 *rec = rec0;
  u32 shift_a = 0, shift_b = 0, body_hdr = 0, body_a = 0, body_b = 0, blend0 = 0;
  u32 head[3], tail[3];
  u32 x, y, z, sort, far, m[5], saved[5], angles, floor, filter, colours;
  const u8 *hdr;
  Faces f;
  SatState ss, *sat = NULL; /* #310 */
  Handed handed, *hand = NULL; /* #375 */
  float cam3[HAND_VERTS][3];
  int part;
  (void)a0_;
  (void)a1_;
  (void)a2_;
  (void)a3_;


  /* asm 80023B2C-80023E08: the part records */
  for (part = 0; part < 3; part++) {
    u32 anim = models[spyro[SP_ANIM + 2 * part]], frame, info;
    u32 blend = spyro[SP_PROGRESS + part];
    info = PartStreams(rec + PR_A, anim, spyro[SP_FRAME + 2 * part], part, &frame) << 12;
    info += blend << 8;
    info += (u32)HPTR(const u8, anim)[AN_PART_END + part] << 16;
    if (part == 0) {
      body_hdr = anim;
      body_a = frame;
      blend0 = blend;
      shift_a = HPTR(const u8, anim)[AN_DEPTH_SHIFT];
    }
    if (blend) {
      u32 anim_b = models[spyro[SP_ANIM + 2 * part + 1]];
      info += PartStreams(rec + PR_B, anim_b, spyro[SP_FRAME + 2 * part + 1], part, &frame) << 13;
      if (part == 0) {
        body_b = frame;
        shift_b = HPTR(const u8, anim_b)[AN_DEPTH_SHIFT];
      }
    }
    rec[PR_INFO] = info;
    if (part < 2)
      rec += PR_WORDS;
  }
  rec[PR_WORDS] = 0;

  /* asm 80023E0C: the head's and tail's joints, from the body's frame
   * (words 4 and 5), blended like its vertices */
  {
    u32 jh = AT32(body_a + 0x10), jt = AT32(body_a + 0x14);
    if (!blend0) {
      tail[2] = FIELD(jt, 22, 21);
      tail[1] = FIELD(jt, 11, 21);
      tail[0] = SRA(jt, 21);
      head[2] = FIELD(jh, 22, 21);
      head[1] = FIELD(jh, 11, 21);
      head[0] = SRA(jh, 21);
    } else {
      u32 bh = AT32(body_b + 0x10), bt = AT32(body_b + 0x14);
      /* INTPL of the joints toward the blended frame's (the far colour) */
      const int ir0 = (s16)(blend0 << 8);
      NgteCol o = ngte_intpl((s16)SRA(jh, 21), (s16)FIELD(jh, 11, 21), (s16)FIELD(jh, 22, 21), ir0,
                             (int)SRA(bh, 21), (int)FIELD(bh, 11, 21), (int)FIELD(bh, 22, 21), 0);
      head[0] = (u32)o.mac1, head[1] = (u32)o.mac2, head[2] = (u32)o.mac3;
      o = ngte_intpl((s16)SRA(jt, 21), (s16)FIELD(jt, 11, 21), (s16)FIELD(jt, 22, 21), ir0, (int)SRA(bt, 21),
                     (int)FIELD(bt, 11, 21), (int)FIELD(bt, 22, 21), 0);
      tail[0] = (u32)o.mac1, tail[1] = (u32)o.mac2, tail[2] = (u32)o.mac3;
      CTC2(SRA(bt, 21), 21);
      CTC2(FIELD(bt, 11, 21), 22);
      CTC2(FIELD(bt, 22, 21), 23);
    }
  }

  /* asm 80023EE0: Spyro's position by the camera; give up if he's behind,
   * too far or off the sides */
  x = AT32(spyro + SP_POS) - cam[10];
  y = cam[11] - AT32(spyro + SP_POS + 4);
  z = cam[12] - AT32(spyro + SP_POS + 8);
  SetMatrix(cam);
  CTC2(0, 5);
  CTC2(0, 6);
  CTC2(0, 7);
  {
    const NgteVec v = Rotate(cam, (s16)y, (s16)z, (s16)x);
    z = (u32)v.mac3;
    y = (u32)v.mac2;
    x = (u32)v.mac1;
  }
  if ((s32)(z - 0x4000) >= 0)
    return 0;
  far = z + 0x800;
  if ((s32)(far - x) <= 0 || (s32)(far + x) <= 0 || (s32)(far - y) <= 0 ||
      (s32)(far + y) <= 0)
    return 0;
  nd_begin(); /* past the two returns above */

  /* asm 80023F8C: the depth parameters, kept in the GTE's back colour:
   * RBK the larger depth shift, GBK Spyro's OT slot, BBK his depth less
   * a margin */
  sort = SRA(z, 7) - spyro[SP_SORT_DEPTH];
  if ((s32)sort < 0)
    sort = 0;
  if ((s32)(shift_b - shift_a) < 0)
    shift_b = shift_a;
  far = z - (0x200u << (shift_b & 31));
  if ((s32)far < 0)
    far = 0;
  CTC2(shift_b, 13);
  CTC2(sort, 14);
  CTC2(far, 15);

  {
    u32 *joints = (u32 *)P32_DEC((P32_ENC(WORK) + W_JOINTS));
    joints[0] = joints[1] = joints[2] = 0;
    joints[3] = head[0];
    joints[4] = head[1];
    joints[5] = head[2];
    joints[6] = tail[0];
    joints[7] = tail[1];
    joints[8] = tail[2];
  }
  CTC2(x, 5);
  CTC2(y, 6);
  CTC2(z, 7);
  rec0[PR_TR] = x;
  rec0[PR_TR + 1] = y;
  rec0[PR_TR + 2] = z;
  m[0] = CFC2(0);
  m[1] = CFC2(1);
  m[2] = CFC2(2);
  m[3] = CFC2(3);
  m[4] = CFC2(4);

  /* asm 80024030: the body's matrix (RotateMatrix returns to D_80024054) */
  RotateMatrix(m, AT32(spyro + SP_ROTATION));
  for (part = 0; part < 5; part++)
    rec0[PR_MATRIX + part] = m[part];
  /* the head's and tail's positions: their joints by the body's matrix */
  {
    const NgteProj P = ngte_proj_get();
    const NgteRtp h = ngte_rtps_w(&P, (0u - head[1]) + ((0u - head[2]) << 16), head[0]);
    const NgteRtp t = ngte_rtps_w(&P, (0u - tail[1]) + ((0u - tail[2]) << 16), tail[0]);
    rec0[PR_WORDS + PR_TR] = (u32)h.ir1;
    rec0[PR_WORDS + PR_TR + 1] = (u32)h.ir2;
    rec0[PR_WORDS + PR_TR + 2] = (u32)h.ir3;
    rec0[2 * PR_WORDS + PR_TR] = (u32)t.ir1;
    rec0[2 * PR_WORDS + PR_TR + 1] = (u32)t.ir2;
    rec0[2 * PR_WORDS + PR_TR + 2] = (u32)t.ir3;
  }
  for (part = 0; part < 5; part++)
    saved[part] = m[part];

  /* the head's matrix (D_800240F8), which the flame also uses */
  angles = AT32(spyro + SP_ROTATION + 4);
  if ((s32)angles > 0)
    RotateMatrix(m, angles);
  if (((const u8 *)g_SpyroFlame)[0x9A]) {
    u32 *fm = (u32 *)(g_SpyroFlame + 0xB8);
    for (part = 0; part < 5; part++)
      fm[part] = m[part];
  }
  if (angles) {
    for (part = 0; part < 5; part++) {
      rec0[PR_WORDS + PR_MATRIX + part] = m[part];
      m[part] = saved[part];
    }
    AT8((u32)(uintptr_t)P32_ENC((rec0 + PR_WORDS)) + 3) = 0x80;
    SetMatrix(saved);
    for (part = 0; part < 5; part++)
      rec0[2 * PR_WORDS + PR_MATRIX + part] = m[part];
    AT8((u32)(uintptr_t)P32_ENC((rec0 + 2 * PR_WORDS)) + 3) = 0x80;
  }
  /* the tail's (D_800241A8) */
  angles = AT32(spyro + SP_ROTATION + 8);
  if ((s32)angles > 0) {
    RotateMatrix(m, angles);
    for (part = 0; part < 5; part++)
      rec0[2 * PR_WORDS + PR_MATRIX + part] = m[part];
    AT8((u32)(uintptr_t)P32_ENC((rec0 + 2 * PR_WORDS)) + 3) = 0x80;
    SetMatrix(saved);
  }

  /* asm 80024404: the vertices */
  floor = AT32(spyro + SP_FLOOR_DIST);
  hdr = HPTR(const u8, body_hdr);
  if (g_vc_handover && g_nd.on && g_nd.base && g_psyxRtpDeriveHook) { /* #375 */
    /* the most the draw can need: a record per face, or, clipped, two (a
     * quad's halves) of a GT4 each, with two clip points each */
    const u32 faces = *HPTR(const u32, AT32(hdr + AN_FACES)) / 0x14;
    const u32 recs = floor ? 2 * faces : faces;
    u32 nverts = 0;
    for (part = 0; part < 3; part++) {
      const u32 end = (rec0[part * PR_WORDS + PR_INFO] >> 16) & 0xFF;
      nverts = end > nverts ? end : nverts;
    }
    handed.set = psx_vc_hand_begin(g_nd.base, (size_t)(g_nd.lim - g_nd.base) * sizeof(u32), g_nd.wp, nverts,
                                   floor ? 2 * recs : 0, recs * (ND_MAXW + VC_HAND_NAMES), &handed.first);
    if (handed.set) {
      handed.cam = floor ? cam3 : NULL;
      handed.made = 0;
      hand = &handed;
      g_nd.wp += VC_HAND_HEAD;
    }
  }
  if (!hand && __builtin_expect(g_psyxRtpDeriveHook != 0, 0)) { /* #310: name the saturated ones */
    const u32 p0 = *(u32 *)D_800757B0;
    memset(&ss, 0, sizeof ss);
    ss.seq = (p0 >> 3) ^ (p0 >> 10) ^ (p0 >> 17);
    sat = &ss;
  }
  PartVertices(floor, sat, hand);
  if (floor)
    FloorHeights(hdr, floor);

  /* asm 80024B60: the colours */
  filter = AT32(spyro + SP_COLOUR_FILTER);
  colours = AT32(hdr + AN_COLOURS);
  if (filter >> 24)
    colours = FilterColours(hdr, colours, filter);

  /* asm 80024C30: the faces */
  f.lo = P32_ENC(WORK) + W_BUCKETS_END;
  f.hi = P32_ENC(WORK) + W_BUCKETS;
  f.bias = CFC2(15) << 2;
  f.shift = CFC2(13) + 4;
  f.prim = *(u32 *)D_800757B0;
  f.colours = HPTR(const u8, colours);
  f.sat = sat && sat->any ? sat : NULL; /* #310 */
  f.hand = hand;
  {
    u32 faces = AT32(hdr + AN_FACES);
    const u8 *list = HPTR(const u8, faces);
    u32 start = (u32)(uintptr_t)P32_ENC(list) + 4;
    u32 end = start + *(const u32 *)list;
    if (!floor)
      DrawFaces(&f, start, end);
    else
      DrawFacesClipped(&f, start, end);
  }
  LinkBuckets(&f);
  if (hand)
    psx_vc_hand_end(hand->set, g_nd.wp, hand->made);
  nd_end();
  return 0; /* v0 is dead at every caller (tools/oracle/ignore_ranges.txt) */
}

HAND_RENDERER(func_80023AC4, SpyroDraw)
