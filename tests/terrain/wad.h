/* The levels' terrain, read from the user's disc (disc/files/WAD.WAD) as the
 * tests run. WAD.WAD starts with 256 (offset, size) pairs: 9 for the other
 * screens, then two a level, its overlay and its data; the data's own header
 * has a pair for each part, the third being the textures and the sectors
 * (loaders.c LoadLevelData). */
#ifndef TERRAIN_TEST_WAD_H
#define TERRAIN_TEST_WAD_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { WAD_LEVELS = 35 };

static inline uint32_t le32(const uint8_t *p) {
  return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* The level's number, as the game counts them (10 Artisans ... 64) */
static inline int wad_level_id(int i) { return (i / 6 + 1) * 10 + i % 6; }

typedef struct {
  uint8_t *data; /* the texture and sector parts (the caller frees it) */
  uint32_t size;
  uint32_t tiles, textures; /* their number; the 16-byte records' offset */
  uint32_t count, table;    /* the sectors' number; their table's offset */
  uint32_t base;            /* what the table's words count from */
} WadLevel;

static inline int wad_read(FILE *f, uint32_t at, void *to, uint32_t n) {
  return fseek(f, (long)at, SEEK_SET) == 0 && fread(to, 1, n, f) == n;
}

/* 1, or 0 when the file is not what it should be */
static inline int wad_level(FILE *f, int i, WadLevel *l) {
  uint8_t dir[16], head[32], *d;
  uint32_t at, size, env;
  if (!wad_read(f, (uint32_t)(9 + i * 2) * 8, dir, 16))
    return 0;
  at = le32(dir + 8);
  if (!wad_read(f, at, head, 32))
    return 0;
  at += le32(head + 8);
  size = le32(head + 12);
  if (size < 16 || size > 0x200000 || !(d = malloc(size)))
    return 0;
  env = 0;
  if (wad_read(f, at, d, size))
    env = le32(d);
  if (!env || env > size - 8 || le32(d + env) > size - env) {
    free(d);
    return 0;
  }
  l->data = d;
  l->size = env + le32(d + env);
  l->tiles = le32(d + 4);
  l->textures = 8;
  l->base = env + 4;
  l->count = le32(d + env + 4);
  l->table = env + 8;
  return 1;
}

/* The table's words made addresses, the data being at address at (the
 * loader's PATCH_POINTER_RELATIVE_TO_COMPONENT) */
static inline void wad_patch(uint8_t *d, const WadLevel *l, uint32_t at) {
  uint32_t i, k;
  for (i = 0; i < l->count; i++) {
    uint8_t *const p = d + l->table + i * 4;
    const uint32_t v = le32(p) + l->base + at;
    for (k = 0; k < 4; k++)
      p[k] = (uint8_t)(v >> (8 * k));
  }
}

#endif
