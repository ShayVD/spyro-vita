#ifndef SPYRO_VITA_READBACK_H
#define SPYRO_VITA_READBACK_H

#include <stdint.h>

/* Test for a blank GPU copy in the same colour space VRAM will receive.
 * Alpha and the low three bits of each channel disappear in RGB555. */
static inline uint16_t vita_readback_pixel(const uint8_t *rgba) {
  return (uint16_t)((rgba[0] >> 3) | ((rgba[1] >> 3) << 5) | ((rgba[2] >> 3) << 10));
}

#endif
