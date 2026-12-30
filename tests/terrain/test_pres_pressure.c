#include "../../src/platform/vita/pres_pressure.h"

int main(void) {
  PresPressure p = {0};
  for (int i = 0; i < 100; ++i)
    if (pres_pressure_step(&p, i % 4 == 3 ? 3999 : 9000))
      return 1;
  for (int i = 0; i < 240; ++i)
    if (pres_pressure_step(&p, 4000) != (i % 64 == 3))
      return 2;
  for (int i = 0; i < 300; ++i)
    if (pres_pressure_step(&p, 0))
      return 3;
  return 0;
}
