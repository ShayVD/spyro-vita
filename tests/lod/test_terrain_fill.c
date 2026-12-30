/* The fill rule's marks (src/game/terrain_fill.h, #354) on their own:
 *
 *   test_terrain_fill synth [-m MUTANT]
 *     sectors the test packs itself, and malformed ones.
 *   test_terrain_fill levels WAD.WAD
 *     every level of the user's disc: the marks hold what they must, and are
 *     the same on every target (their hash). Exit 77 without the file.
 *
 * test_terrain_fill_env.c runs the game's renderer with them. */
#define TERRAIN_FILL_BUILD 1
#define TERRAIN_FILL_TEST 1
#include "terrain_fill.h"
#include "../terrain/wad.h"

int g_tf_mutant;
static int s_checks, s_fail;
#define CHECK(ok, ...)                                                         \
  do {                                                                         \
    s_checks++;                                                                \
    if (!(ok) && s_fail++ < 20) {                                              \
      printf("terrain fill FAIL: ");                                           \
      printf(__VA_ARGS__);                                                     \
      printf("\n");                                                            \
    }                                                                          \
  } while (0)

enum { BASE = 0x80123450u };
static const uint8_t *s_mem;
static uint32_t s_size, s_words[4096], s_len, s_table[8], s_sectors;

static const uint32_t *words(uint32_t a, uint32_t n) {
  const uint32_t at = a - BASE;
  return at <= s_size && n * 4 <= s_size - at ? (const uint32_t *)(const void *)(s_mem + at) : NULL;
}

static TfWork s_work;
static TerrainFill s_fill;
static const TerrainFill *build(const uint32_t *table, uint32_t n) {
  memset(&s_fill, 0, sizeof s_fill);
  while (s_fill.n < n)
    tf_step(&s_fill, &s_work, words, table, n);
  return &s_fill;
}

/* ---- synth ---- */

enum { NO_LP = 0x2000, NO_HP = 0x4000 };
typedef struct {
  int v[4][3]; /* corners 0 1 3 2 round the edge, as the LP's quads */
  int n;
} Quad;

/* A flat square: axis 2 lies on the ground, axis 0 and 1 are walls. */
static Quad quad(int axis, int at, int u, int v, int size_u, int size_v) {
  Quad q;
  int k;
  q.n = 4;
  for (k = 0; k < 4; k++) {
    q.v[k][axis] = at;
    q.v[k][(axis + 1) % 3] = u + (k & 1 ? size_u : 0);
    q.v[k][(axis + 2) % 3] = v + (k & 2 ? size_v : 0);
  }
  return q;
}

/* A sector at (ox, 2000, 1000) with one LP face and one HP face (n 0: none) */
static void sector(int ox, uint32_t kind, Quad lp, Quad hp) {
  const int nlv = lp.n ? 4 : 0, nhv = hp.n ? 4 : 0, nl = lp.n != 0, nh = hp.n != 0, lw = nlv + nl + nl * 2;
  int k;
  s_table[s_sectors++] = BASE + s_len * 4;
#define PUT(x) (s_words[s_len++] = (uint32_t)(x))
  PUT((uint32_t)(ox + 500) << 16 | 2500);
  PUT(1250u << 16 | kind | 900u);
  PUT((uint32_t)ox << 16 | 2000);
  PUT(1000u << 16);
  PUT(nlv | nl << 8 | nl << 16);
  PUT(nhv | nh << 8 | nh << 16 | (uint32_t)lw << 24);
  PUT(0xFFFFFFFFu);
  for (k = 0; k < nlv; k++)
    PUT((uint32_t)lp.v[k][0] << 21 | (uint32_t)lp.v[k][1] << 10 | (uint32_t)lp.v[k][2]);
  if (nl)
    PUT(0x30808080), PUT(0u << 26 | 1u << 20 | 2u << 14 | (lp.n == 4 ? 3u : 2u) << 8), PUT(0);
  for (k = 0; k < nhv; k++)
    PUT((uint32_t)hp.v[k][0] << 21 | (uint32_t)hp.v[k][1] << 10 | (uint32_t)hp.v[k][2]);
  if (nh) { /* its corners go 0 1 3 2 */
    PUT(0x808080), PUT(0x404040);
    PUT(0u << 24 | 1u << 16 | (hp.n == 4 ? 3u : 2u) << 8 | 2u), PUT(0), PUT(0xFF), PUT(0);
  }
}

static const Quad k_none;
static int marked(void) { /* sector 0's face */
  const TerrainFill *t;
  int k;
  s_mem = (const uint8_t *)s_words, s_size = s_len * 4;
  t = build(s_table, s_sectors);
  k = tf_sector(t, 0) && tf_face(t, 0, 0);
  s_len = s_sectors = 0;
  return k;
}
static int alone(Quad lp, Quad hp) {
  sector(3000, 0, lp, hp);
  return marked();
}

/* tf_row against tf_face: sectors of every length at every place in a byte,
 * the bits after each one set */
static void rows(void) {
  static TerrainFill t;
  uint32_t seed = 368, s, k, row[8];
  int bad = 0, past = 0;
  memset(&t, 0, sizeof t);
  for (k = 0; k < sizeof t.keep; k++)
    seed = seed * 1103515245u + 12345u, t.keep[k] = (uint8_t)(seed >> 16 | seed >> 24);
  memset(t.any, 0xFF, sizeof t.any);
  for (s = 0; s < 60; s++)
    t.first[s + 1] = (uint16_t)(t.first[s] + (s < 4 ? 255 - s * 31 : s * 37 % 131)), t.n++;
  for (s = 0; s < t.n; s++) {
    const uint32_t n = (uint32_t)(t.first[s + 1] - t.first[s]);
    tf_row(&t, s, 255, row);
    for (k = 0; k < 256; k++)
      if (k < n)
        bad += (int)(row[k >> 5] >> (k & 31) & 1) != tf_face(&t, s, k);
      else
        past += (int)(row[k >> 5] >> (k & 31) & 1);
    tf_row(&t, s, n / 2, row); /* the sector says it has fewer */
    for (k = n / 2; k < 256; k++)
      past += (int)(row[k >> 5] >> (k & 31) & 1);
  }
  CHECK(t.first[t.n] > 4000, "row: the test has too few faces");
  CHECK(!bad, "row: %d marks other than tf_face's", bad);
  CHECK(!past, "row: %d marks past a sector's faces", past);
}

static void synth(void) {
  const Quad g = quad(2, 300, 200, 200, 400, 400);
  int a, k;
  for (a = 0; a < 3; a++) { /* the ground and two walls */
    const Quad q = quad(a, 300, 200, 200, 400, 400);
    CHECK(!alone(q, q), "axis %d: a face with the same one over it is marked", a);
    CHECK(alone(q, k_none), "axis %d: a face with nothing over it isn't", a);
    CHECK(!alone(q, quad(a, 300 + TF_GAP, 200, 200, 400, 400)), "axis %d: marked at the gap", a);
    CHECK(alone(q, quad(a, 300 + 42, 200, 200, 400, 400)), "axis %d: not marked past the gap", a);
    CHECK(alone(q, quad((a + 1) % 3, 300, 200, 200, 400, 400)), "axis %d: a face across it covers it", a);
  }
  /* a tenth of a large face's size is more than the gap */
  CHECK(!alone(quad(2, 300, 100, 100, 1000, 1000), quad(2, 390, 100, 100, 1000, 1000)), "gap: not a tenth of the size");
  CHECK(alone(quad(2, 300, 100, 100, 1000, 1000), quad(2, 405, 100, 100, 1000, 1000)), "gap: past a tenth of the size");
  { /* a slope that starts on it and climbs away */
    Quad up = g;
    up.v[1][2] = up.v[3][2] = 1000;
    CHECK(alone(g, up), "gap: a slope far over it covers it");
  }
  /* how much of it is covered */
  CHECK(!alone(g, quad(2, 300, 200, 200, 400, 360)), "share: marked with a tenth open");
  CHECK(alone(g, quad(2, 300, 200, 200, 400, 200)), "share: not marked with half open");
  CHECK(alone(g, quad(2, 300, 800, 800, 400, 400)), "share: covered by a face beside it");
  /* triangles, on either side */
  for (k = 0; k < 2; k++) {
    Quad lp = g, hp = g;
    if (k) lp.n = 3; else hp.n = 3;
    CHECK(alone(lp, hp) == !k, "triangle: %s", k ? "marked under a quad" : "a quad half under one isn't marked");
  }
  /* another sector's HP: 1,000 units along x, its corners that much lower */
  sector(3000, 0, quad(2, 300, 1200, 200, 400, 400), k_none);
  sector(4000, 0, k_none, g);
  CHECK(!marked(), "sectors: another sector's face doesn't count");
  sector(3000, 0, quad(2, 300, 1200, 200, 400, 400), k_none);
  sector(4000, NO_HP, k_none, g);
  CHECK(marked(), "sectors: a face the game never draws counts");
  sector(3000, NO_HP, g, g);
  CHECK(marked(), "sectors: a sector whose HP is never drawn isn't marked");
  sector(3000, NO_LP, g, k_none);
  CHECK(!marked(), "sectors: an LP face the game never draws is marked");
  /* malformed: nothing marked, nothing read outside */
  for (k = 0; k < 4; k++) {
    sector(3000, 0, g, g);
    if (k == 0) s_words[4] |= 0xFF; /* more vertices than the LP's words */
    if (k == 1) s_words[5] |= 0xFF << 16; /* faces past the end */
    if (k == 2) s_table[0] += 0x10000;
    if (k == 3) s_table[0] -= 0x10000;
    CHECK(!marked(), "malformed %d", k);
  }
  sector(3000, 0, g, g);
  s_words[s_len - 4] |= 200u << 24; /* an HP corner the sector doesn't have */
  CHECK(marked(), "malformed: a face with a missing corner covers");
  rows();
  printf("terrain fill synth: %d checks, %d failed\n", s_checks, s_fail);
}

/* ---- the disc's levels ---- */

/* The marks of all levels as one FNV-1a: linux32, macOS and the Vita must
 * mark the same faces. It moves when the rule does; the counts below tell
 * whether that was wanted. */
#define ALL_MARKS 0xB5D50F46D2B39A21ull

static int levels(const char *path) {
  FILE *f = fopen(path, "rb");
  unsigned long long h = 14695981039346656037ull;
  unsigned faces = 0, marks = 0, most = 0, no_hp = 0, no_hp_marked = 0;
  int i;
  if (!f) {
    printf("terrain fill: no %s, skipped\n", path);
    return 77;
  }
  for (i = 0; i < WAD_LEVELS; i++) {
    const int id = wad_level_id(i);
    WadLevel l;
    const TerrainFill *t;
    const uint32_t *table;
    unsigned k, s, n = 0;
    if (!wad_level(f, i, &l)) {
      CHECK(0, "level %d not read", id);
      continue;
    }
    s_mem = l.data, s_size = l.size;
    wad_patch(l.data, &l, BASE);
    table = (const uint32_t *)(const void *)(l.data + l.table);
    t = build(table, l.count);
    for (s = 0; s < l.count; s++) {
      const uint32_t kind = words(table[s], 2)[1];
      for (k = 0; k < (unsigned)(t->first[s + 1] - t->first[s]); k++) {
        const int m = tf_sector(t, s) && tf_face(t, s, k);
        n += (unsigned)m;
        h = (h ^ (unsigned)m) * 1099511628211ull;
        if (kind & NO_HP)
          no_hp++, no_hp_marked += (unsigned)m;
      }
    }
    k = t->first[l.count];
    printf("level %d: %u LP faces, %u marked\n", id, k, n);
    CHECK(n * 2 <= k, "level %d: over half of the LP marked", id);
    faces += k, marks += n;
    if (k > most)
      most = k;
    free(l.data);
  }
  fclose(f);
  printf("%u LP faces (%u in one level at most), %u marked; %u of the %u in sectors with no HP; hash %016llX\n", faces,
         most, marks, no_hp_marked, no_hp, h);
  CHECK(most <= TF_FACES, "a level has more faces than there is room for");
  CHECK(no_hp && no_hp_marked * 100 >= no_hp * 95, "faces in sectors with no HP not marked");
  CHECK(h == ALL_MARKS, "other marks than before (hash)");
  return 0;
}

int main(int argc, char **argv) {
  int r = 0;
  if (argc < 2)
    return 2;
  if (argc > 3 && !strcmp(argv[2], "-m"))
    g_tf_mutant = atoi(argv[3]);
  if (!strcmp(argv[1], "levels") && argc > 2)
    r = levels(argv[2]);
  else
    synth();
  printf("terrain fill: %s\n", s_fail ? "FAILED" : "ok");
  return s_fail ? 1 : r;
}
