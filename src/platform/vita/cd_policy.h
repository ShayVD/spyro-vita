#ifndef SPYRO_VITA_CD_POLICY_H
#define SPYRO_VITA_CD_POLICY_H

/* Called only after the native reader starts. Keep virtual-clock image
 * replays independent of worker scheduling unless explicitly requested. */
static inline int vita_cd_async(int setting, int realtime, int image, int digital) {
  if (setting >= 0)
    return setting != 0;
  return digital || (realtime && image);
}

#endif
