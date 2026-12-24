/* The particle renderers (asm/renderers/r_particles.s, hand-written asm in
 * the original), written by hand from the asm as C (docs/native-plan.md
 * stage 2, decisions D95): func_800573C8 draws the particles, func_80058BA8
 * the glows (func_800580F4) and the sparkles (func_800584C4), and
 * func_80058864 the dragon rescue's ring (gamestate 8). They replace the
 * mips2c translation (render_hand.h HAND_RENDERER); fast_render=0 runs the
 * translation, which stays linked as NAME_gen, and the host's
 * --fast-render-check runs it beside every call (docs/translation-log.md).
 * The unit's other entries (the slot allocators) are particle_slots_hand.c.
 * The method is D72's, as shadows_hand.c: the asm's control flow with its
 * registers as locals where they carry no other name, and what it leaves
 * in RAM exactly; since D124 as readable C (render_hand.h).
 *
 * Particles (g_Particles, 0x20 bytes each, ended by a type of -1; a type
 * byte below 0 skips one): by type, a point (LINE_F2 one pixel long, 0), a
 * streak (LINE_G2 between two positions, 1), a rotated or a screen-aligned
 * textured quad (POLY_FT4, 2, 3 and 6 on, from the texture tables
 * D_80076278), a 3D streak (LINE_G2, 4) and a quad turned in the world
 * (POLY_FT4, 5). Byte 3 says it was drawn. A full primitive buffer sets
 * D_800758B0 and ends the list.
 *
 * The GTE commands are native maths on C values (gte_native.h; D98, D124),
 * every path, with the control registers moved as the asm moves them; a
 * path that moves them reads them back for the next native command (the
 * asm's turned quads can leave the rotation swapped, which the next
 * particles see). A PSync holds the projection and the IR words the next
 * command reads; nothing goes to the scratchpad, the spill area or the
 * hand stack.
 *
 * With native_draw=1 too (decisions D82): every primitive is still built
 * where it was; the polygons go to the walk as native records where the
 * asm links them (Link); the lines (records hold polygons only) are linked
 * as they are. */
#define RENDER_READABLE 1 /* render_hand.h: no GTE data registers, scratchpad or spill area (D124) */
#include "render_hand.h"
#include "psx_vcache.h" /* PSX_VC_DERIVE (#189) */

/* #329, #348: with handover=3 the glows' and the ring's corners go to the
 * walk with their records (psx_vcache.h) */
#if RENDER_PRES
#define psx_vc_hand_begin pres_vc_hand_begin
#define psx_vc_hand_end pres_vc_hand_end
#define g_vc_handover g_pres_vc_handover
#endif

extern char g_Camera[];
extern char g_Particles[];     /* the particle list's pointer */
extern char g_Glows[];         /* 16 glows of 0x24 bytes */
extern char g_Sparkles[];      /* 8 sparkles of 0x18 bytes */
extern char g_DeltaTime[];
extern char D_8006CBF8[];      /* sine table (cosine at +0x80) */
extern char D_8006CC78[];      /* cosine table */
extern char D_80076248[];      /* the dragon rescue's ring */
extern char D_80076278[];      /* particle texture tables, by subtype */
extern char D_80075780[];      /* the primitive buffer's end */
extern char D_800757B0[];      /* the primitive buffer's next free byte */
extern char D_800758B0[];      /* set when the buffer filled up */
extern char g_WorldOT[];
extern char g_HudOT[];

#define RTPS() m2c_gte_0x180001()
#define RTPT() m2c_gte_0x280030()
#define GPF0() m2c_gte_0x190003D()   /* sf 0, lm 0 */
#define GPF0LM() m2c_gte_0x198003D() /* sf 1, lm 0 (the opcode's bit 19) */
#define MVMVA_RT_IR() m2c_gte_0x49E012()

#define S16(a) ((u32)(s32)*(const s16 *)P32_DEC((uintptr_t)(u32)(a)))
#define SRA(x, n) ((u32)((s32)(x) >> (n)))
/* a pointer the game keeps in RAM, as an address the code can use */
#define PTR(a) MIPS_KUSEG(a)

/* Into OT slot `slot` (tail +0, head +4): a polygon as a native record
 * when native_draw is on, else as it is. */
static inline void Link(u32 slot, u32 prim, int kind) {
  if (g_nd.on) {
    nd_append(kind, slot, prim);
    return;
  }
  (void)kind;
  nd_ot_append(slot, prim);
}

/* fast_render=2's record of the native commands (D98). RTPS and GPF write
 * MAC1-3, IR1-3's low halves and FLAG; RTPS also IR0's low half, MAC0, both
 * FIFOs and V0 (as moved); GPF the colour FIFO. So the register file is
 * what the code leaves once the last four RTPS (in order: four rewrite the
 * FIFOs) and the last three GPF (from their inputs) run again, the group
 * with the later last command last, and IR0-3's words, tracked here as
 * every move and command leaves them, are stored over what that left. The
 * pending RTPS all ran on the rotation and translation in the register
 * file: anything that changes those flushes first. */
typedef struct {
  NgteProj P;
  u32 code;                /* RGBC's code byte: the GPF colour pushes' */
  u32 irw[4];              /* IR0-3's words */
  u32 vxy[4], vz[4], nr;   /* the last four RTPS's V0, RTPS since the flush */
  u32 rd19;                /* SZ3 read since the flush (MFC2 19 zeroes its top half) */
  u32 g[3][4], gsf[3], ng; /* the last three GPF: IR0-3's words then, sf */
  u32 seq, last_r, last_g;
} PSync;

static inline void psync_init(PSync *s) {
  s->P = ngte_proj_get();
  /* fast_render=3: the control registers only. The code byte goes only into
   * the colour FIFO, and every GPF here has the IR words it reads moved
   * first (but IR3, whose result no one reads) */
  s->code = 0;
  s->irw[0] = s->irw[1] = s->irw[2] = s->irw[3] = 0;
  s->nr = s->ng = s->rd19 = 0;
  s->seq = s->last_r = s->last_g = 0;
}

#define PSYNC_LO(w, v) (((w) & 0xFFFF0000u) | ((u32)(v) & 0xFFFFu))

/* RTPS on V0 as moved (VXY0, VZ0); record: in the vertex cache */
static inline NgteRtp psync_rtps(PSync *s, u32 vxy, u32 vz, int record) {
  const NgteRtp o = record ? ngte_rtps_w(&s->P, vxy, vz) : ngte_rtps(&s->P, ngte_vx(vxy), ngte_vy(vxy), ngte_vz(vz));
  const u32 k = s->nr++ & 3;
  s->vxy[k] = vxy;
  s->vz[k] = vz;
  s->last_r = ++s->seq;
  s->irw[0] = PSYNC_LO(s->irw[0], o.ir0);
  s->irw[1] = PSYNC_LO(s->irw[1], o.ir1);
  s->irw[2] = PSYNC_LO(s->irw[2], o.ir2);
  s->irw[3] = PSYNC_LO(s->irw[3], o.ir3);
  return o;
}

/* GPF on IR0-3 as they are (sf 0, 0x190003D, or sf 1, 0x198003D) */
static inline NgteCol psync_gpf(PSync *s, int sf) {
  const int ir0 = (s16)s->irw[0], ir1 = (s16)s->irw[1], ir2 = (s16)s->irw[2], ir3 = (s16)s->irw[3];
  const NgteCol o = sf ? ngte_gpf1(ir1, ir2, ir3, ir0, s->code) : ngte_gpf0(ir1, ir2, ir3, ir0, s->code);
  const u32 k = s->ng++ % 3;
  memcpy(s->g[k], s->irw, sizeof s->irw);
  s->gsf[k] = (u32)sf;
  s->last_g = ++s->seq;
  s->irw[1] = PSYNC_LO(s->irw[1], o.ir1);
  s->irw[2] = PSYNC_LO(s->irw[2], o.ir2);
  s->irw[3] = PSYNC_LO(s->irw[3], o.ir3);
  return o;
}

static void psync_flush(PSync *s) { (void)s; }

/* The four-way screen test of a quad's corners (the asm's three chains of
 * tests on x, y): some corner below the top, some above the bottom (y
 * 1..255), some right of the left edge, some left of the right (x 1..511) */
static inline int QuadOnScreen(u32 a, u32 b, u32 c, u32 d) {
  const u32 y1 = 0x10000u, y2 = 0x1000000u, x2 = 0x2000000u;
  if (!((s32)(a - y1) > 0 || (s32)(b - y1) > 0 || (s32)(c - y1) > 0 || (s32)(d - y1) > 0))
    return 0;
  if (!((s32)(a - y2) < 0 || (s32)(b - y2) < 0 || (s32)(c - y2) < 0 || (s32)(d - y2) < 0))
    return 0;
  if (!((s32)(a << 16) > 0 || (s32)(b << 16) > 0 || (s32)(c << 16) > 0 || (s32)(d << 16) > 0))
    return 0;
  if (!((s32)((a << 16) - x2) < 0 || (s32)((b << 16) - x2) < 0 || (s32)((c << 16) - x2) < 0 ||
        (s32)((d << 16) - x2) < 0))
    return 0;
  return 1;
}

/* A point's screen test after RTPS (sz the depth, sxy the screen word):
 * depth in (lo, hi), y 1..255 (as above), x 1..511 */
static inline int PointOnScreen(u32 sz, u32 sxy, u32 lo, u32 hi) {
  if ((s32)(sz - lo) <= 0 && lo)
    return 0;
  if ((s32)(sz - hi) >= 0)
    return 0;
  if ((s32)(sxy - 0x10000u) <= 0 || (s32)(sxy - 0x1000000u) >= 0)
    return 0;
  if ((s32)(sxy << 16) <= 0 || (s32)((sxy << 16) - 0x2000000u) >= 0)
    return 0;
  return 1;
}

/* A POLY_FT4's texture words from a texture entry's two (uv0 and its CLUT,
 * uv3 and its tpage): uv1 takes uv3's tpage with uv0's v, uv2 uv0's u
 * with uv3's v */
static inline void QuadUVs(u32 prim, u32 w0, u32 w1) {
  AT32(prim + 0xC) = w0;
  AT32(prim + 0x24) = w1;
  AT32(prim + 0x1C) = (w0 & 0xFFu) | (w1 & 0xFF00u);
  AT32(prim + 0x14) = (w1 ^ (w1 & 0xFF00u)) | (w0 & 0xFF00u);
}

/* Types 2 and 5's turned quad, from MAC1-2 (its half-size turned) on: the
 * four corners round the particle's position (TR, set by the caller), the
 * rotation swapped for a fixed one while RTPT and RTPS run. tex: the
 * subtype's texture table; depth: the bucket before the texture's bias.
 * The asm leaves the swapped rotation in place when the bias puts the quad
 * behind the OT (the next particles see it): so does this. Returns the
 * primitive buffer's next free byte. */
/* fast_render=3: the same from the GPF's MAC1-2 as values. */
static u32 TurnedQuad(u32 prim, u32 p, u32 tex, u32 depth, u32 ot, s32 mac1, s32 mac2) {
  const u32 a2 = SRA((u32)mac1, 10), a3 = SRA((u32)mac2, 10);
  const u32 q0 = ((0u - a2) & 0xFFFFu) + ((0u - a3) << 16);
  const u32 q1 = (a3 & 0xFFFFu) + ((0u - a2) << 16);
  const u32 q2 = ((0u - a3) & 0xFFFFu) + (a2 << 16);
  const u32 v0 = (a2 & 0xFFFFu) + (a3 << 16);
  const u32 r0 = CFC2(0), r1 = CFC2(1), r2 = CFC2(2), r3 = CFC2(3), r4 = CFC2(4);
  u32 v1, t3, t4;
  NgteProj Q;
  NgteRtpt t;
  CTC2(0u, 1);
  CTC2(0u, 3);
  CTC2(0x1000u, 0);
  CTC2(0x1000u, 4);
  CTC2(0xA00u, 2);
  Q = ngte_proj_get();
  t = ngte_rtpt_w(&Q, q0, 0u, q1, 0u, q2, 0u);
  t3 = AT16(p - 0x10); /* the texture: bias << 8 | frame */
  v1 = AT32(p - 0x14); /* the colour */
  t4 = t3 >> 8;
  depth -= t4;
  if ((s32)depth < 0)
    return prim;
  tex += (t3 & 0xFFu) << 3;
  t3 = AT32(tex + 0x4);
  t4 = AT32(tex + 0x8);
  AT32(prim + 0x8) = t.sxy[0];
  AT32(prim + 0x10) = t.sxy[1];
  AT32(prim + 0x18) = t.sxy[2];
  AT32(prim + 0x4) = v1;
  AT32(prim + 0x0) = 0x9000000u; /* POLY_FT4 */
  QuadUVs(prim, t3, t4);
  AT32(prim + 0x20) = ngte_rtps_w(&Q, v0, 0u).sxy;
  CTC2(r0, 0);
  CTC2(r1, 1);
  CTC2(r2, 2);
  CTC2(r3, 3);
  CTC2(r4, 4);
  CTC2(0u, 5);
  CTC2(0u, 6);
  CTC2(0u, 7);
  Link((depth << 3) + ot, prim, ND_K_FT4);
  return prim + 0x28;
}

/* ===================================================================== */
/* func_800573C8: the particles                                           */
/* ===================================================================== */

static u32 ParticlesDraw(u32 a0_, u32 a1_, u32 a2_, u32 a3_) {
  const u32 scr = P32_ENC(SCRATCH_BASE), cam = ADDR_ND(g_Camera);
  const u32 sin_tab = ADDR_ND(D_8006CBF8), tex_tab = ADDR_ND(D_80076278);
  u32 cx, cy, cz, lim, p, prim, ot, gp, i;
  PSync ps;
  int rf; /* the register file holds everything (a register-file path ran) */
#define PS_NATIVE()                                                            \
  do {                                                                         \
    if (rf)                                                                    \
      psync_init(&ps), rf = 0;                                                 \
  } while (0)
#define PS_REGFILE()                                                           \
  do {                                                                         \
    if (!rf)                                                                   \
      psync_flush(&ps), rf = 1;                                                \
  } while (0)
  (void)a0_, (void)a1_, (void)a2_, (void)a3_;
  (void)scr, (void)i;
  nd_begin();
  CTC2(AT32(cam + 0x0), 0);
  CTC2(AT32(cam + 0x4), 1);
  CTC2(AT32(cam + 0x8), 2);
  CTC2(AT32(cam + 0xC), 3);
  CTC2(AT32(cam + 0x10), 4);
  CTC2(0u, 5);
  CTC2(0u, 6);
  CTC2(0u, 7);
  cx = SRA(AT32(cam + 0x28), 2);
  cy = SRA(AT32(cam + 0x2C), 2);
  cz = SRA(AT32(cam + 0x30), 2);
  CTC2(0u, 28);    /* DQB */
  CTC2(0x100u, 27); /* DQA */
  psync_init(&ps);
  rf = 0;
  lim = AT32(ADDR_ND(D_80075780)) - 0x400u;
  p = PTR(AT32(ADDR_ND(g_Particles)));
  prim = AT32(ADDR_ND(D_800757B0));
  ot = MIPS_KUSEG(AT32(ADDR_ND(g_WorldOT)));
  gp = S16(p);
  for (;;) {
    const u32 type = SRA(gp, 8);
    u32 at, v0, v1, a0, a1, a2, a3, t0;
    if ((s32)gp < 0) {
      gp = S16(p + 0x20);
      p += 0x20;
      if (type + 1u != 0)
        continue; /* a skipped one */
      break;      /* the end */
    }
    if ((s32)(lim - prim) <= 0) {
      PS_REGFILE();
      if (type == 4) {
        /* type 4 moves its position into the translation and clears V0
         * before it looks for room */
        const u32 w0 = AT32(p + 0x4), w1 = AT32(p + 0x8);
        CTC2(SRA(w0 << 16, 16), 5);
        CTC2(SRA(w0, 16), 6);
        CTC2(SRA(w1 << 16, 16), 7);
      }
      AT32(ADDR_ND(D_800758B0)) = 1;
      break;
    }
    switch (type) {
    case 0: { /* a point: LINE_F2 one pixel long */
      u32 depth_bias, sz, sxy;
      PS_NATIVE();
      at = AT32(p + 0x4);
      a0 = AT32(p + 0x8);
      v0 = (cy - (at >> 16)) + ((cz - (a0 & 0xFFFFu)) << 16);
      {
        const NgteRtp o = psync_rtps(&ps, v0, (at & 0xFFFFu) - cx, 1);
        sz = o.sz3;
        sxy = o.sxy;
        ps.rd19 = 1;
      }
      depth_bias = (a0 >> 16) & 0xFFu;
      gp = S16(p + 0x20);
      AT32(prim + 0x4) = AT32(p + 0xC); /* colour */
      AT8(p + 0x3) = 0;
      p += 0x20;
      if (sz == 0 || !PointOnScreen(sz, sxy, 0, 0x2000u))
        continue;
      AT8(p - 0x1D) = 1;
      AT32(prim + 0x8) = sxy;
      AT32(prim + 0xC) = sxy + 1u;
      AT32(prim + 0x0) = 0x3000000u;
      v1 = (sz >> 5) - depth_bias;
      if ((s32)(v1 - 2u) <= 0)
        continue;
      nd_ot_append((v1 << 3) + ot, prim);
      prim += 0x10;
      continue;
    }
    case 1: { /* a streak: LINE_G2 between two positions */
      u32 sz, sxy, sxy2, w;
      PS_NATIVE();
      at = AT32(p + 0x4);
      a0 = AT32(p + 0x8);
      v0 = (cy - (at >> 16)) + ((cz - (a0 & 0xFFFFu)) << 16);
      {
        const NgteRtp o = psync_rtps(&ps, v0, (at & 0xFFFFu) - cx, 1);
        sz = o.sz3;
        sxy = o.sxy;
        ps.rd19 = 1;
      }
      at = (a0 >> 16) - cx;
      w = AT32(p + 0xC);
      gp = S16(p + 0x20);
      p += 0x20;
      v0 = (cy - (w & 0xFFFFu)) + ((cz - (w >> 16)) << 16);
      AT8(p - 0x1D) = 0;
      sxy2 = psync_rtps(&ps, v0, at, 1).sxy;
      a0 = AT32(p - 0x10);
      if (sz == 0 || !PointOnScreen(sz, sxy, 0, 0x2000u))
        continue;
      a1 = AT32(p - 0xC);
      AT32(prim + 0x8) = sxy;
      AT32(prim + 0x10) = sxy2;
      AT32(prim + 0x4) = a0;
      AT32(prim + 0xC) = a1;
      v0 = (sz >> 5) - (a1 >> 24);
      if ((s32)(v0 - 2u) <= 0)
        continue;
      AT32(prim + 0x0) = 0x4000000u;
      AT8(p - 0x1D) = 1;
      nd_ot_append((v0 << 3) + ot, prim);
      prim += 0x14;
      continue;
    }
    case 2: { /* a quad turned by its angle, at its position */
      u32 tex, sz, sxy, sn, cs;
      NgteRtp c; /* the centre's RTPS: MAC1-3 the view position, IR3 */
      PS_NATIVE();
      at = AT32(p + 0x4);
      a0 = AT32(p + 0x8);
      v0 = (cy - (at >> 16)) + ((cz - (a0 & 0xFFFFu)) << 16);
      AT8(p + 0x3) = 0;
      {
        const NgteRtp o = psync_rtps(&ps, v0, (at & 0xFFFFu) - cx, 1);
        sz = o.sz3;
        sxy = o.sxy;
        ps.rd19 = 1;
        c = o;
      }
      at = (gp & 0xFFu) << 2;
      tex = PTR(AT32(at + tex_tab));
      v0 = (a0 >> 16) & 0xFFu;
      a0 = ((a0 >> 23) + 0x40u) & 0x1FEu;
      gp = S16(p + 0x20);
      p += 0x20;
      sn = S16(a0 + sin_tab);
      if ((s32)(sz - 0x80u) < 0 || (s32)(sz - 0x2000u) >= 0)
        continue;
      if ((s32)(sxy - 0x10000u) <= 0 || (s32)(sxy - 0x1000000u) >= 0)
        continue;
      cs = S16(a0 + sin_tab + 0x80);
      if ((s32)(sxy << 16) <= 0 || (s32)((sxy << 16) - 0x2000000u) >= 0)
        continue;
      PS_REGFILE(); /* the turn moves the rotation */
      {
        /* GPF: the half-size (IR0) times the sine and cosine, IR3 the
         * RTPS's (its result unread); the view position, << 2, the
         * translation */
        const NgteCol g = ngte_gpf0((s16)sn, (s16)cs, c.ir3, (s16)v0, 0);
        AT8(p - 0x1D) = 1;
        CTC2((u32)c.mac1 << 2, 5);
        CTC2((u32)c.mac2 << 2, 6);
        CTC2((u32)c.mac3 << 2, 7);
        prim = TurnedQuad(prim, p, tex, sz >> 5, ot, g.mac1, g.mac2);
      }
      continue;
    }
    case 3: { /* a quad facing the screen, sized by its depth */
      u32 tex, sz, sxy, t, x0, x1, half_u, half_v;
      u32 mac0;
      PS_NATIVE();
      at = AT32(p + 0x4);
      a0 = AT32(p + 0x8);
      v0 = (cy - (at >> 16)) + ((cz - (a0 & 0xFFFFu)) << 16);
      AT8(p + 0x3) = 0;
      {
        const NgteRtp o = psync_rtps(&ps, v0, (at & 0xFFFFu) - cx, 1);
        sz = o.sz3;
        sxy = o.sxy;
        mac0 = (u32)o.mac0;
        ps.rd19 = 1;
      }
      at = gp & 0xFFu;
      tex = PTR(AT32((at << 2) + tex_tab));
      ps.irw[1] = (a0 >> 16) & 0xFFu;
      ps.irw[2] = a0 >> 24;
      gp = S16(p + 0x20);
      p += 0x20;
      if ((s32)(sz - 0x80u) < 0 || (s32)(sz - 0x2000u) >= 0)
        continue;
      if ((s32)(sxy - 0x10000u) <= 0 || (s32)(sxy - 0x1000000u) >= 0)
        continue;
      t = AT16(p - 0x10); /* the texture: bias << 8 | frame */
      if ((s32)(sxy << 16) <= 0 || (s32)((sxy << 16) - 0x2000000u) >= 0)
        continue;
      AT8(p - 0x1D) = 1;
      ps.irw[0] = mac0 >> 12;
      v1 = (sz >> 5) - (t >> 8);
      if ((s32)v1 < 0)
        continue;
      {
        const NgteCol g = psync_gpf(&ps, 0);
        a2 = (u32)g.mac1 >> 12;
        a3 = (u32)g.mac2 >> 12;
      }
      tex += (t & 0xFFu) << 3;
      x0 = AT32(tex + 0x4);
      x1 = AT32(tex + 0x8);
      half_u = a2 >> 1;
      half_v = (a3 >> 1) << 16;
      a3 <<= 16;
      v0 = sxy + half_u + half_v;
      AT32(prim + 0x4) = AT32(p - 0x14);
      AT32(prim + 0x20) = v0;
      AT32(prim + 0x18) = v0 - a2;
      AT32(prim + 0x10) = v0 - a3;
      AT32(prim + 0x8) = v0 - a3 - a2;
      /* #209: each corner is the centre's exact place plus its offset from
       * the centre, at the centre's depth, for the vertex cache. The
       * offsets come from the corner words as the GPU reads them (x the
       * low half, y the high half, each signed), so a corner whose x
       * borrowed from its y is placed at the y drawn.
       * #231: two quads side by side (a ram's stars) share a corner's
       * pixel, each at its own place, so the hand-over leaves that key with
       * none. So the quad also names its points by the projection that made
       * them (as the glows, D218), under its first corner's key (the walk's
       * anchor): the centre (VCD_SELF, the last projection), and each corner
       * its offset from it (VCD_OWN).
       * #243: under all four corners' keys mixed (VCD_QUAD_ANCHOR): two
       * quads of different sizes with one first corner's key had named
       * both under one anchor, and neither was kept. */
      PSX_VC_DERIVE(VCD(VCD_ALIAS, VCD_PARTICLES) | VCD_SELF, sxy, sxy,
                    VCD_QUAD_ANCHOR(v0 - a3 - a2, v0 - a3, v0 - a2, v0), 0, 0);
#define PART_HO(c)                                                                                 \
  PSX_VC_DERIVE(VCD(VCD_OFFSET, VCD_PARTICLES) | VCD_OWN, (c), sxy,                               \
                VCD_QUAD_ANCHOR(v0 - a3 - a2, v0 - a3, v0 - a2, v0),                              \
                (s32)(s16)(c) - (s32)(s16)sxy, ((s32)(c) >> 16) - ((s32)sxy >> 16))
      PART_HO(v0);
      PART_HO(v0 - a2);
      PART_HO(v0 - a3);
      PART_HO(v0 - a3 - a2);
#undef PART_HO
      QuadUVs(prim, x0, x1);
      AT32(prim + 0x0) = 0x9000000u; /* POLY_FT4 */
      Link((v1 << 3) + ot, prim, ND_K_FT4);
      prim += 0x28;
      continue;
    }
    case 4: { /* a 3D streak: LINE_G2 from the position along its vector */
      u32 sz, sxy, sxy2, w;
      PS_REGFILE(); /* it moves the translation */
      at = AT32(p + 0x4);
      a0 = AT32(p + 0x8);
      {
        /* the two ends as translations, each projected from the origin */
        NgteProj Q;
        NgteRtp e;
        CTC2(SRA(at << 16, 16), 5);
        CTC2(SRA(at, 16), 6);
        CTC2(SRA(a0 << 16, 16), 7);
        Q = ngte_proj_get();
        e = ngte_rtps_w(&Q, 0u, 0u);
        sz = e.sz3;
        sxy = e.sxy;
        w = AT32(p + 0xC);
        gp = S16(p + 0x20);
        p += 0x20;
        AT8(p - 0x1D) = 0;
        CTC2(SRA(a0, 16), 5);
        CTC2(SRA(w << 16, 16), 6);
        CTC2(SRA(w, 16), 7);
        Q = ngte_proj_get();
        sxy2 = ngte_rtps_w(&Q, 0u, 0u).sxy;
      }
      a0 = AT32(p - 0x10);
      a1 = AT32(p - 0xC);
      CTC2(0u, 5);
      CTC2(0u, 6);
      CTC2(0u, 7);
      if (!PointOnScreen(sz, sxy, 0x40u, 0x800u))
        continue;
      AT8(p - 0x1D) = 1;
      AT32(prim + 0x8) = sxy;
      AT32(prim + 0x10) = sxy2;
      AT32(prim + 0x4) = a0;
      AT32(prim + 0xC) = a1;
      v0 = (sz >> 5) - (a1 >> 24);
      if ((s32)v0 < 0)
        v0 = 0;
      AT32(prim + 0x0) = 0x4000000u;
      nd_ot_append((v0 << 3) + ot, prim);
      prim += 0x14;
      continue;
    }
    case 5: { /* a quad turned in the world (its own matrix) */
      u32 tex, sn, cs, s_v0, s_v1, s_a0;
      PS_REGFILE();
      a1 = AT32(p + 0x4);
      a2 = AT32(p + 0x8);
      tex = PTR(AT32(((gp & 0xFFu) << 2) + tex_tab));
      v0 = (a2 >> 16) & 0xFFu;
      a0 = ((a2 >> 23) + 0x40u) & 0x1FEu;
      gp = S16(p + 0x20);
      p += 0x20;
      sn = S16(a0 + sin_tab);
      cs = S16(a0 + sin_tab + 0x80);
      {
        /* GPF as case 2's (IR3 whatever it holds: its result unread) */
        const NgteCol g = ngte_gpf0((s16)sn, (s16)cs, 0, (s16)v0, 0);
        s_v0 = SRA(a1 << 16, 14);
        s_v1 = SRA(a1, 14);
        s_a0 = SRA(a2 << 16, 14);
        CTC2(s_v0, 5);
        CTC2(s_v1, 6);
        CTC2(s_a0, 7);
        prim = TurnedQuad(prim, p, tex, s_a0 >> 7, ot, g.mac1, g.mac2);
      }
      continue;
    }
    default: { /* 6 on: a quad turned by its angle, its size from the texture */
      u32 tex, sn, cs, t, w0, x0, x1, x3, z0, z1, z2, z3, depth;
      PS_REGFILE();
      at = AT32(p + 0x4);
      a0 = AT32(p + 0x8);
      v0 = at >> 16;
      at = (at & 0xFFFFu) - cx;
      AT8(p + 0x3) = 0;
      v1 = a0 & 0xFFFFu;
      sn = S16(((a0 >> 23) & 0x1FEu) + sin_tab);
      cs = S16(((a0 >> 23) & 0x1FEu) + sin_tab + 0x80);
      a0 = (a0 >> 16) & 0xFFu;
      v0 = cy - v0;
      v1 = (cz - v1) << 16;
      {
        const NgteCol g = ngte_gpf0((s16)sn, (s16)cs, 0, (s16)a0, 0);
        tex = PTR(AT32(((gp & 0xFFu) << 2) + tex_tab));
        a1 = SRA((u32)g.mac1, 12);
        a0 = SRA((u32)g.mac2, 12);
      }
      gp = S16(p + 0x20);
      p += 0x20;
      a3 = at - a0;
      t0 = v0 + a1 + v1;
      {
        /* the rotation as the control registers hold it now */
        const NgteProj Q = ngte_proj_get();
        const NgteRtpt q = ngte_rtpt_w(&Q, v0 - a1 + v1, at + a0, v0 + a0 + v1, at + a1, v0 - a0 + v1, at - a1);
        u32 s0, s1, s2;
        t = AT16(p - 0x10);
        w0 = AT32(p - 0x14); /* the colour */
        {
          const u32 e = ((t & 0xFFu) << 3) + tex;
          x0 = AT32(e + 0x4);
          x1 = AT32(e + 0x8);
        }
        s0 = q.sxy[0], s1 = q.sxy[1], s2 = q.sxy[2];
        z0 = q.sz[0], z1 = q.sz[1], z2 = q.sz[2];
        {
          const NgteRtp r = ngte_rtps_w(&Q, t0, a3);
          x3 = r.sxy;
          z3 = r.sz3;
        }
        AT32(prim + 0x4) = w0;
        AT32(prim + 0x0) = 0x9000000u; /* POLY_FT4 */
        QuadUVs(prim, x0, x1);
        depth = z0 + z1 + z2 + z3;
        if ((s32)(depth - 0x200u) < 0 || (s32)(depth - 0x8000u) >= 0)
          continue;
        depth = (depth >> 7) - (t >> 8);
        if ((s32)depth < 0)
          continue;
        AT32(prim + 0x8) = s0;
        AT32(prim + 0x10) = s1;
        AT32(prim + 0x18) = s2;
        AT32(prim + 0x20) = x3;
        if (!QuadOnScreen(s0, s1, s2, x3))
          continue;
        AT8(p - 0x1D) = 1;
        Link((depth << 3) + ot, prim, ND_K_FT4);
        prim += 0x28;
      }
      continue;
    }
    }
  }
  AT32(ADDR_ND(D_800757B0)) = prim;
  if (!rf)
    psync_flush(&ps);
#undef PS_NATIVE
#undef PS_REGFILE
  nd_end();
  return 0;
}

/* ===================================================================== */
/* func_80058BA8: the glows (func_800580F4), then the sparkles            */
/* (func_800584C4)                                                        */
/* ===================================================================== */

/* #329, #348: a draw handed over: its set (NULL: recorded in the table) and
 * the projections that aren't recorded */
typedef struct {
  VcHand *set;
  u32 made;
} Hand;

static inline void HandBegin(Hand *h, u32 nverts, size_t words, u32 *first) {
  h->set = NULL;
  h->made = 0;
  if (__builtin_expect(g_vc_handover < 3, 1) || !g_nd.on || !g_nd.base || !g_psyxRtpDeriveHook)
    return;
  h->set = psx_vc_hand_begin(g_nd.base, (size_t)(g_nd.lim - g_nd.base) * sizeof(u32), g_nd.wp, nverts, 0, words, first);
  if (h->set)
    g_nd.wp += VC_HAND_HEAD;
}

/* The glows: for each of 16 with a vertex count, its centre projected
 * (scaled down by a power of two far away), a draw mode packet (additive,
 * tpage 0x220), then a fan of Gouraud triangles (G3: the glow's colour at
 * the centre, black at the rim) round it, each kept unless all three
 * corners are off one side of the screen, into the bucket of its depth. */
static void Glows(Hand *hand) {
  const u32 cam = ADDR_ND(g_Camera), ot = MIPS_KUSEG(AT32(ADDR_ND(g_WorldOT)));
  u32 cx, cy, cz, g, n, prim = AT32(ADDR_ND(D_800757B0)), hi = 0, lo = 0;
  PSync ps;
  CTC2(AT32(cam + 0x0), 0);
  CTC2(AT32(cam + 0x4), 1);
  CTC2(AT32(cam + 0x8), 2);
  CTC2(AT32(cam + 0xC), 3);
  CTC2(AT32(cam + 0x10), 4);
  CTC2(0u, 5);
  CTC2(0u, 6);
  CTC2(0u, 7);
  cx = AT32(cam + 0x28);
  cy = AT32(cam + 0x2C);
  cz = AT32(cam + 0x30);
  psync_init(&ps);
  if (hand->set)
    psx_vc_hand_proj(hand->set, ps.P.ofx, ps.P.ofy, ps.P.h);
  g = ADDR_ND(g_Glows);
  for (n = 16; (s32)n > 0; n--, g += 0x24) {
    u32 verts = AT32(g + 0x0), pos, dx, dy, dz, sum, shift = 0, centre, sz, slot, f0, vl, colour;
    u32 mx, my; /* MAC1, MAC2 of the rim's first GPF */
    u32 own = 0;
    int named = 0; /* it has its entry (else, handed over, it is recorded in the table) */
    s32 sx, sy;
    if (verts == 0)
      continue;
    pos = PTR(AT32(g + 0x8));
    dx = AT32(pos + 0x0) + AT32(g + 0x14) - cx;
    dy = cy - (AT32(pos + 0x4) + AT32(g + 0x18));
    dz = cz - (AT32(pos + 0x8) + AT32(g + 0x1C));
    sum = ((s32)dx >= 0 ? dx : 0u - dx) + ((s32)dy >= 0 ? dy : 0u - dy);
    sum += (s32)dz >= 0 ? dz : 0u - dz;
    if ((s32)sum > 0) {
      shift = sum >> 13;
      if ((s32)(shift - 4u) > 0)
        shift = 4;
      dx = SRA(dx, shift & 31);
      dy = SRA(dy, shift & 31);
      dz = SRA(dz, shift & 31);
    }
    if (hand->set) { /* a draw mode, and a G3 for each rim point but the first */
      named = psx_vc_hand_model(hand->set, g_nd.wp, 1, 0,
                                2 + ND_BODY(ND_K_E1) + (size_t)(verts & 0xFFFFu) * (VC_HAND_NAMES + 2 + ND_BODY(ND_K_G3)), &own);
      if (!named)
        psx_vc_hand_full(hand->set);
    }
    {
      const NgteRtp o = psync_rtps(&ps, (dy & 0xFFFFu) | (dz << 16), dx, !named);
      centre = o.sxy;
      sz = (u32)o.mac3;
      if (named) { /* one entry for all its corners: each is as far from its own pixel as the centre is from its */
        psx_vc_hand_point(hand->set, own, o.m1, o.m2, o.m3, o.sz3, o.flag, centre, 1);
        hand->made++;
      }
    }
    /* #216: the centre is this projection, whatever else shares its pixel:
     * the fan's own point, under the centre (its triangles' first vertex) */
    if (!named)
      PSX_VC_DERIVE(VCD(VCD_ALIAS, VCD_GLOWS) | VCD_SELF, centre, centre, centre, 0, 0);
    AT32(prim + 0x0) = 0x2000000u;
    AT32(prim + 0x4) = 0xE1000220u; /* draw mode: additive, tpage 0x220 */
    AT32(prim + 0x8) = 0u;
    sy = (s32)centre >> 16;
    sx = (s32)(centre << 16) >> 16;
    sz <<= shift & 31;
    MIPS_DIV(AT32(g + 0x10) << 12, sz); /* the glow's size at that depth */
    sz = (sz >> 7) + AT32(g + 0x20);
    if ((s32)sz <= 0) {
      if (named)
        psx_vc_hand_unmodel(hand->set, own);
      continue;
    }
    if ((s32)(sz - 0xFFu) > 0)
      sz += 0x40u;
    if ((s32)(sz - 0x7FFu) > 0)
      sz = 0x7FFu;
    slot = (sz << 3) + ot;
    /* the centre's clip flags: above, below, right, left */
    f0 = 0;
    if ((s32)((u32)sy - 1u) <= 0)
      f0 |= 1;
    if ((s32)((u32)sy - 0x100u) >= 0)
      f0 |= 2;
    if ((s32)((u32)sx - 0x200u) >= 0)
      f0 |= 4;
    if (sx <= 0)
      f0 |= 8;
    ps.irw[0] = lo;
    Link(slot, prim, ND_K_E1);
    prim += 0xC;
    vl = PTR(AT32(g + 0x4));
    ps.irw[1] = AT32(vl + 0x0);
    ps.irw[2] = AT32(vl + 0x4);
    vl += 8;
    verts--;
    {
      const NgteCol c0 = psync_gpf(&ps, 1);
      colour = ((AT32(g + 0xC) << 8) >> 8) | 0x32000000u; /* G3 */
      mx = (u32)c0.mac1;
      my = (u32)c0.mac2;
    }
    {
      u32 rx = mx + (u32)sx, ry = my + (u32)sy, f1 = 0, rim;
      if ((s32)(ry - 1u) <= 0)
        f1 |= 1;
      if ((s32)(ry - 0x100u) >= 0)
        f1 |= 2;
      if ((s32)(rx - 0x200u) >= 0)
        f1 |= 4;
      if ((s32)rx <= 0)
        f1 |= 8;
      rim = (rx & 0xFFFFu) | (ry << 16);
      /* #189: each rim is its centre's exact place plus this offset, at
       * the centre's depth, for the vertex cache; #216: and the centre's
       * own projection's place plus it, under the centre */
      if (!named)
        PSX_VC_DERIVE(VCD(VCD_OFFSET, VCD_GLOWS) | VCD_OWN, rim, centre, centre, (s32)mx, (s32)my);
      do {
        u32 nx, ny, f2, rim2;
        ps.irw[1] = AT32(vl + 0x0);
        ps.irw[2] = AT32(vl + 0x4);
        AT32(prim + 0x0) = 0x6000000u;
        {
          const NgteCol c = psync_gpf(&ps, 1);
          nx = (u32)c.mac1 + (u32)sx;
          ny = (u32)c.mac2 + (u32)sy;
        }
        AT32(prim + 0x8) = centre;
        AT32(prim + 0x4) = colour;
        AT32(prim + 0x10) = rim;
        AT32(prim + 0xC) = 0u;
        AT32(prim + 0x14) = 0u;
        f2 = 0;
        if ((s32)(ny - 1u) <= 0)
          f2 |= 1;
        if ((s32)(ny - 0x100u) >= 0)
          f2 |= 2;
        if ((s32)(nx - 0x200u) >= 0)
          f2 |= 4;
        if ((s32)nx <= 0)
          f2 |= 8;
        rim2 = (nx & 0xFFFFu) | (ny << 16);
        if (!named)
          PSX_VC_DERIVE(VCD(VCD_OFFSET, VCD_GLOWS) | VCD_OWN, rim2, centre, centre,
                        (s32)(nx - (u32)sx), (s32)(ny - (u32)sy));
        AT32(prim + 0x18) = rim2;
        if (!((s32)(f0 & f1 & f2) > 0)) {
          if (hand->set && g_nd.wp < g_nd.lim) {
            if (named)
              psx_vc_hand_name(hand->set, g_nd.wp, own, own, own, own);
            else
              psx_vc_hand_unnamed(hand->set, g_nd.wp);
            g_nd.wp += VC_HAND_NAMES;
          }
          Link(slot, prim, ND_K_G3);
          prim += 0x1C;
        }
        verts--;
        vl += 8;
        rim = rim2;
        f1 = f2;
      } while ((s32)verts > 0);
    }
  }
  (void)hi;
  psync_flush(&ps); /* before the sparkles move DQA and DQB */
  AT32(ADDR_ND(D_800757B0)) = prim;
}

/* The sparkles: 8, each living `dt` vblanks shorter per call; a live one
 * on screen is a cross of two lines (LINE_F2) round its position, turned
 * by its spin and sized by its age, into the bucket of its depth. The
 * camera's rotation is kept in the light matrix while the cross's own
 * rotation is in use. */
static void Sparkles(u32 dt, Hand *hand) {
  const u32 cam = ADDR_ND(g_Camera), sin_tab = ADDR_ND(D_8006CBF8);
  const u32 ot = MIPS_KUSEG(AT32(ADDR_ND(g_WorldOT)));
  u32 prim = AT32(ADDR_ND(D_800757B0)), cx, cy, cz, s, end, hi = 0, lo = 0;
  PSync ps;
  int rf = 0; /* as ParticlesDraw's */
  /* they are lines, which the walk never looks up: with the draw handed over
   * nothing of theirs is recorded either (#329) */
  const int record = hand->set == NULL;
  {
    const u32 r0 = AT32(cam + 0x0), r1 = AT32(cam + 0x4), r2 = AT32(cam + 0x8);
    const u32 r3 = AT32(cam + 0xC), r4 = AT32(cam + 0x10);
    CTC2(r0, 0);
    CTC2(r1, 1);
    CTC2(r2, 2);
    CTC2(r3, 3);
    CTC2(r4, 4);
    CTC2(r0, 8);
    CTC2(r1, 9);
    CTC2(r2, 10);
    CTC2(r3, 11);
    CTC2(r4, 12);
  }
  CTC2(0u, 5);
  CTC2(0u, 6);
  CTC2(0u, 7);
  CTC2(0u, 28);
  CTC2(0x100u, 27);
  psync_init(&ps);
  cx = AT32(cam + 0x28);
  cy = AT32(cam + 0x2C);
  cz = AT32(cam + 0x30);
  s = ADDR_ND(g_Sparkles) - 0x18u;
  end = s + 0xC0u;
  for (;;) {
    u32 w, life, spin, len, age, ang, sz, sxy, col, size, x0, x1, x2, slot;
    u32 m1, m2, m3, scale;
    NgteRtp c; /* the sparkle's RTPS: MAC1-3 its view position, IR3 */
    if (s == end)
      break;
    s += 0x18;
    w = AT32(s + 0xC); /* life | full life << 8 | angle << 16 | spin << 24 */
    life = (w & 0xFFu) - dt;
    spin = SRA(w, 24);
    MIPS_MULT(spin, dt);
    if ((s32)life <= 0) {
      AT8(s + 0xC) = 0;
      continue;
    }
    AT8(s + 0xC) = (u8)life;
    len = (w >> 8) & 0xFFu;
    age = (len - life) << 8;
    if ((s32)(len - life) < 0)
      age = 0u - age;
    ang = (((w >> 16) & 0xFFu) + lo) & 0xFFu;
    AT8(s + 0xE) = (u8)ang;
    MIPS_DIV(age, len);
    {
      const u32 dx = SRA(AT32(s + 0x0) - cx, 2);
      const u32 dy = SRA(cy - AT32(s + 0x4), 2);
      const u32 dz = SRA(cz - AT32(s + 0x8), 2);
      if (rf)
        psync_init(&ps), rf = 0;
      {
        const NgteRtp o = psync_rtps(&ps, (dy & 0xFFFFu) | (dz << 16), dx, record);
        hand->made += !record;
        sz = o.sz3;
        sxy = o.sxy;
        ps.rd19 = 1;
        c = o;
      }
    }
    ang = (ang << 1) + sin_tab;
    size = AT32(s + 0x14);
    col = AT32(s + 0x10);
    if ((s32)((size & 0xFF00u) - sz) <= 0 || (s32)(sz - 0x80u) <= 0 ||
        (s32)(sxy - 0x10000u) <= 0 || (s32)(sxy - 0x1000000u) >= 0 || (s32)(sxy << 16) <= 0 ||
        (s32)((sxy << 16) - 0x2000000u) >= 0) {
      AT8(s + 0xC) = 0;
      continue;
    }
    /* the cross on the register file: it moves the rotation */
    if (!rf)
      psync_flush(&ps), rf = 1;
    col |= 0x40000000u; /* LINE_F2 */
    AT32(prim + 0x4) = col;
    AT32(prim + 0x14) = col;
    scale = 0x100u - lo;
    MIPS_MULT(scale, size & 0xFFu);
    {
      /* GPF: the size (IR0) times the cosine and sine, IR3 the RTPS's;
       * the view position, << 1, the translation; the cross's rotation a
       * scale; RTPT and RTPS on the arms as the control registers then
       * hold them */
      const u32 sn = S16(ang), cs = S16(ang + 0x80);
      const NgteCol g = ngte_gpf0((s16)cs, (s16)sn, c.ir3, (s16)lo, 0);
      u32 r, ax, ay;
      NgteProj Q;
      NgteRtpt t;
      m1 = (u32)c.mac1;
      m2 = (u32)c.mac2;
      m3 = (u32)c.mac3;
      r = (s32)(m3 - 0x1000u) < 0 ? 0x1000u : m3;
      CTC2(m1 << 1, 5);
      CTC2(m2 << 1, 6);
      CTC2(m3 << 1, 7);
      ax = SRA((u32)g.mac1, 19);
      ay = SRA((u32)g.mac2, 19);
      CTC2(0u, 1);
      CTC2(0u, 3);
      CTC2(r, 0);
      CTC2(r, 2);
      CTC2(r, 4);
      Q = ngte_proj_get();
      if (record) {
        t = ngte_rtpt_w(&Q, ((0u - ax) & 0xFFFFu) + ((0u - ay) << 16), 0u, (ay & 0xFFFFu) + ((0u - ax) << 16), 0u,
                        ((0u - ay) & 0xFFFFu) + (ax << 16), 0u);
        x0 = t.sxy[0];
        x1 = t.sxy[1];
        x2 = t.sxy[2];
        AT32(prim + 0xC) = ngte_rtps_w(&Q, (ay << 16) + (ax & 0xFFFFu), 0u).sxy;
      } else {
        const int cx_ = (s16)ax, cy_ = (s16)ay, nx_ = (s16)(0u - ax), ny_ = (s16)(0u - ay);
        x0 = ngte_rtps(&Q, nx_, ny_, 0).sxy;
        x1 = ngte_rtps(&Q, cy_, nx_, 0).sxy;
        x2 = ngte_rtps(&Q, ny_, cx_, 0).sxy;
        AT32(prim + 0xC) = ngte_rtps(&Q, cx_, cy_, 0).sxy;
        hand->made += 4;
      }
    }
    AT32(prim + 0x8) = x0;
    AT32(prim + 0x18) = x1;
    AT32(prim + 0x1C) = x2;
    {
      u32 d = (sz >> 5) - 6u;
      if ((s32)d < 0)
        d = 0;
      AT32(prim + 0x0) = 0x3000000u;
      if ((s32)(d - 0x100u) > 0)
        d += 0x46u;
      AT32(prim + 0x10) = MEM_TAG_LINK(MEM_TAG(0x83000000u), prim); /* the second line, then the first */
      slot = (d << 3) + ot;
    }
    {
      const u32 l0 = CFC2(8), l1 = CFC2(9), l2 = CFC2(10), l3 = CFC2(11), l4 = CFC2(12);
      CTC2(l0, 0);
      CTC2(l1, 1);
      CTC2(l2, 2);
      CTC2(l3, 3);
      CTC2(l4, 4);
    }
    CTC2(0u, 5);
    CTC2(0u, 6);
    CTC2(0u, 7);
    {
      const u32 tail = AT32(slot), second = prim + 0x10;
      AT32(slot) = prim;
      if (tail) {
        AT16(PTR(tail) + 0x0) = (u16)second;
        AT8(PTR(tail) + 0x2) = (u8)(second >> 16);
      } else {
        AT32(slot + 0x4) = second;
      }
    }
    prim += 0x20;
  }
  (void)hi;
  if (!rf)
    psync_flush(&ps);
  AT32(ADDR_ND(D_800757B0)) = prim;
}

static u32 GlowsAndSparkles(u32 a0_, u32 a1_, u32 a2_, u32 a3_) {
  Hand hand; /* each glow's entry: its centre */
  u32 none;
  (void)a0_, (void)a1_, (void)a2_, (void)a3_;
  nd_begin();
  HandBegin(&hand, 0, 0, &none);
  Glows(&hand);
  Sparkles(AT32(ADDR_ND(g_DeltaTime)), &hand);
  if (hand.set)
    psx_vc_hand_end(hand.set, g_nd.wp, hand.made);
  nd_end();
  return 0;
}

/* ===================================================================== */
/* func_80058864: the dragon rescue's ring (gamestate 8)                  */
/* ===================================================================== */

/* Two rings of 8 points round the ring's centre (its own matrix and
 * position, D_80076248): an inner one at radius / 4096, an outer one at
 * radius / 1024, half a step turned; between them, and from the inner one
 * to the centre, flat semi-transparent triangles (F3, additive), into the
 * HUD OT behind a draw mode packet. */
/* The ring's projection of the point it leaves at scratch word i, its entry
 * too when the draw is handed over */
static inline u32 RingPoint(const Hand *hand, u32 first, const NgteProj *P, u32 vxy, u32 vz, u32 i) {
  NgteRtp t;
  if (!hand->set)
    return ngte_rtps_w(P, vxy, vz).sxy;
  t = ngte_rtps(P, ngte_vx(vxy), ngte_vy(vxy), ngte_vz(vz));
  psx_vc_hand_point(hand->set, first + i, t.m1, t.m2, t.m3, t.sz3, t.flag, t.sxy, 0);
  return t.sxy;
}

static u32 DragonRing(u32 a0_, u32 a1_, u32 a2_, u32 a3_) {
  const u32 cam = ADDR_ND(g_Camera), d = ADDR_ND(D_80076248), scr = P32_ENC(SCRATCH_BASE);
  const u32 cos_tab = ADDR_ND(D_8006CC78), sin_tab = ADDR_ND(D_8006CBF8);
  u32 centre, ang, o, radius, prim, hud, shade, in, out;
  /* native but for the last four points (render_hand.h's NgteSync) */
  NgteSync sync;
  NgteProj P;
  Hand hand; /* its entries: the centre, the inner ring's 8 (scratch words 1 to 8), the outer's (9 to 16) */
  u32 first = 0;
  (void)a0_, (void)a1_, (void)a2_, (void)a3_;
  nd_begin();
  HandBegin(&hand, 17, 2 + ND_BODY(ND_K_E1) + 16 * (VC_HAND_NAMES + 2 + ND_BODY(ND_K_F3)), &first);
  CTC2(AT32(cam + 0x0), 0);
  CTC2(AT32(cam + 0x4), 1);
  CTC2(AT32(cam + 0x8), 2);
  CTC2(AT32(cam + 0xC), 3);
  CTC2(AT32(cam + 0x10), 4);
  {
    /* the ring's centre in view space, the translation */
    const NgteProj P0 = ngte_proj_get();
    const NgteMat m = ngte_rot_of(&P0);
    const NgteVec u = ngte_mvmva(&m, 0, 0, 0, (s16)(AT32(cam + 0x2C) - AT32(d + 0x8)),
                                 (s16)(AT32(cam + 0x30) - AT32(d + 0xC)), (s16)(AT32(d + 0x4) - AT32(cam + 0x28)));
    CTC2((u32)u.mac1, 5);
    CTC2((u32)u.mac2, 6);
    CTC2((u32)u.mac3, 7);
  }
  CTC2(AT32(d + 0x10), 0);
  CTC2(AT32(d + 0x14), 1);
  CTC2(AT32(d + 0x18), 2);
  CTC2(AT32(d + 0x1C), 3);
  CTC2(AT32(d + 0x20), 4);
  P = ngte_proj_get();
  ngte_sync_init(&sync);
  ngte_rtps_rec(&sync, 0u, 0u, 0);
  if (hand.set)
    psx_vc_hand_proj(hand.set, P.ofx, P.ofy, P.h);
  centre = RingPoint(&hand, first, &P, 0u, 0u, 0);
  radius = AT32(d + 0x24);
  /* the inner ring: scratch +0x04..+0x20, the last again at +0x00 */
  o = scr;
  for (ang = 0x1C0u;;) {
    const u32 c = S16(cos_tab + ang), sv = S16(sin_tab + ang);
    const u32 vz = SRA(c * radius, 12), vxy = SRA(sv * radius, 12);
    ngte_rtps_rec(&sync, vxy, vz, 0);
    ang -= 0x40u;
    o += 4;
    AT32(o) = RingPoint(&hand, first, &P, vxy, vz, (o - scr) / 4);
    if ((s32)ang < 0)
      break;
  }
  AT32(o - 0x20) = AT32(o);
  /* the outer ring: scratch +0x24..+0x40 */
  o += 4;
  for (ang = 0x1E0u;;) {
    const u32 c = S16(cos_tab + ang), sv = S16(sin_tab + ang);
    const u32 vz = SRA(c * radius, 10), vxy = SRA(sv * radius, 10);
    ngte_rtps_rec(&sync, vxy, vz, 0);
    ang -= 0x40u;
    o += 4;
    AT32(o - 4) = RingPoint(&hand, first, &P, vxy, vz, (o - 4 - scr) / 4);
    if ((s32)ang < 0)
      break;
  }
  ngte_flush(&sync);
  prim = AT32(ADDR_ND(D_800757B0));
  hud = MIPS_KUSEG(AT32(ADDR_ND(g_HudOT)));
  AT32(prim + 0x8) = 0u;
  AT32(prim + 0x4) = 0xE1000620u; /* draw mode: additive, tpage 0x620 */
  AT32(prim + 0x0) = 0x2000000u;
  Link(hud, prim, ND_K_E1);
  prim += 0xC;
  shade = AT8(d + 0x2B);
  for (in = scr, out = scr + 0x24; out != scr + 0x44; in += 4, out += 4) {
    const u32 a = AT32(in + 0x0), b = AT32(in + 0x4), c = AT32(out + 0x0);
    AT32(prim + 0x8) = a;
    AT32(prim + 0xC) = b;
    AT32(prim + 0x10) = c;
    AT32(prim + 0x1C) = a;
    AT32(prim + 0x20) = b;
    AT32(prim + 0x24) = centre;
    AT8(prim + 0x4) = (u8)shade;
    AT8(prim + 0x5) = (u8)shade;
    AT8(prim + 0x6) = (u8)shade;
    AT8(prim + 0x18) = (u8)shade;
    AT8(prim + 0x19) = (u8)shade;
    AT8(prim + 0x1A) = (u8)shade;
    AT8(prim + 0x7) = 0x22u; /* F3, semi-transparent */
    AT8(prim + 0x1B) = 0x22u;
    AT32(prim + 0x0) = 0x4000000u;
    AT32(prim + 0x14) = 0x4000000u;
    if (hand.set) { /* (word 0 is word 8's point again) */
      const u32 i = (in - scr) / 4, ia = first + (i ? i : 8), ib = first + i + 1;
      psx_vc_hand_name(hand.set, g_nd.wp, ia, ib, first + 9 + i, first);
      g_nd.wp += VC_HAND_NAMES;
      Link(hud, prim, ND_K_F3);
      psx_vc_hand_name(hand.set, g_nd.wp, ia, ib, first, first);
      g_nd.wp += VC_HAND_NAMES;
      Link(hud, prim + 0x14, ND_K_F3);
    } else {
      Link(hud, prim, ND_K_F3);
      Link(hud, prim + 0x14, ND_K_F3);
    }
    prim += 0x28;
  }
  AT32(ADDR_ND(D_800757B0)) = prim;
  if (hand.set)
    psx_vc_hand_end(hand.set, g_nd.wp, 17);
  nd_end();
  return 0;
}

HAND_RENDERER(func_800573C8, ParticlesDraw)
HAND_RENDERER(func_80058BA8, GlowsAndSparkles)
HAND_RENDERER(func_80058864, DragonRing)
