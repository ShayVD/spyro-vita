/* The cutscene letterbox bars between two ticks (issue #335).
 *
 * The bars' height isn't set by the update but stepped by the draw itself
 * (gamestates/draw.c func_80018F30: g_DeltaTime lines a draw toward 22 while
 * g_ScreenBorderEnabled, else toward 0). The presenter draws the in-between
 * frame before the tick's own draw, from the height the last one left, so its
 * step gave the tick's height a vblank early: the bars moved at 30 Hz while
 * the picture behind them moved at 60. Here the presenter's copy starts from
 * the height whose step gives the one between the two ticks'.
 *
 * The method (the bar height itself blended between the ticks) is OpenPete's:
 * core/renderer/native_render.c, commit 865d192c, MIT (D306); no code copied. */
#ifndef PRESENT_BORDER_H
#define PRESENT_BORDER_H

/* func_80018F30's step: the height it draws, from h */
static inline int present_border_step(int h, int on, int dt) {
  if (on) {
    if (h <= 21)
      h += dt;
    if (h >= 23)
      h = 22;
  } else {
    if (h > 0)
      h -= dt;
    if (h < 0)
      h = 0;
  }
  return h;
}

/* The height to start from so that the step draws the one between prev (the
 * last tick's draw) and this tick's, wn / wd of the way back to prev. */
static inline int present_border_start(int prev, int on, int dt, int wn, int wd) {
  const int next = present_border_step(prev, on, dt);
  const int mid = next - (next - prev) * wn / wd;
  if (on)
    return mid - dt;
  return mid > 0 ? mid + dt : 0;
}

/* The height the presenter's draw starts from. h: its copy's, as the game
 * has it now. A frame with neither a blend nor a time of its own (the
 * attract demos' 16:9 real frame, --pres-check) keeps it: that draw steps it
 * as the tick's own does. timed: a frame by time (D148), its tick's own time
 * (wn 0) too: drawn after the logic draw, h is already stepped. A camera jump
 * or a new gamestate has no in-between frame at all (present.c). */
static inline int present_border_from(int h, int blend, int timed, int prev, int on, int dt, int wn, int wd) {
  return blend || timed ? present_border_start(prev, on, dt, wn, wd) : h;
}

#endif
