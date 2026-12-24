/// autofocus — what the automatic lens looks at, and when it changes its mind
#include "autofocus.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

#define BLUR 0.0085f /* a wide museum lens */
#define DT (1.0f / 60.0f)
static float s_seen[OBS_FOCUS_POINTS];

/* A subject of some radius, off centre by `aside`, in front of a wall. */
static void look_at(float subject, float radius, float aside, float behind) {
  for (uint32_t i = 0; i < OBS_FOCUS_POINTS; ++i) {
    float at[2];
    obs_focus_point(i, at);
    s_seen[i] = hypotf(at[0] - aside, at[1]) <= radius ? subject : behind;
  }
}

static void run(ObsAutofocus *lens, float seconds, float motion) {
  for (float t = 0; t < seconds; t += DT) {
    obs_autofocus_update(lens, s_seen, motion, BLUR, DT);
    assert(isfinite(lens->dioptres) && lens->dioptres >= 0.0f);
    assert(lens->opening > 0.0f && lens->opening <= 1.0f);
  }
}
static float metres(const ObsAutofocus *lens) { return 1.0f / lens->dioptres; }
static float blur_at(const ObsAutofocus *lens, float distance) {
  return BLUR * lens->opening * fabsf(1.0f / distance - lens->dioptres);
}

int main(void) {
  ObsAutofocus lens = OBS_AUTOFOCUS_DEFAULT;
  look_at(1.2f, 0.08f, 0.0f, 9.0f);
  run(&lens, 1.5f, 0.0f);
  assert(fabsf(metres(&lens) - 1.2f) < 0.05f && lens.opening > 0.9f);
  assert(blur_at(&lens, 9.0f) > 0.004f); /* its room is soft */

  /* The middle point slips past the edge: the subject keeps the focus. */
  look_at(1.2f, 0.06f, 0.03f, 9.0f);
  s_seen[0] = 9.0f;
  run(&lens, 1.0f, 0.0f);
  assert(fabsf(metres(&lens) - 1.2f) < 0.05f);

  /* A blade of grass in the way is ignored. */
  look_at(6.0f, 1.0f, 0.0f, 6.0f);
  run(&lens, 1.5f, 0.0f);
  s_seen[0] = s_seen[3] = 0.4f;
  run(&lens, 1.0f, 0.0f);
  assert(fabsf(metres(&lens) - 6.0f) < 0.5f);

  /* Something passing for two frames does not pull the lens. */
  look_at(1.0f, 1.0f, 0.0f, 1.0f);
  run(&lens, 2.0f * DT, 0.0f);
  assert(metres(&lens) > 5.0f);

  /* A view is sharp from near to far; so is the sky alone. */
  look_at(14.0f, 1.0f, 0.0f, 14.0f);
  run(&lens, 2.0f, 0.0f);
  assert(blur_at(&lens, 60.0f) < 0.0005f && blur_at(&lens, 3.0f) < 0.0006f);
  look_at(INFINITY, 1.0f, 0.0f, INFINITY);
  run(&lens, 2.0f, 0.0f);
  assert(blur_at(&lens, 5.0f) < 0.0005f);

  /* A deep subject is sharp throughout: a floor running away. */
  for (uint32_t i = 0; i < OBS_FOCUS_POINTS; ++i) {
    float at[2];
    obs_focus_point(i, at);
    s_seen[i] = 1.4f / (1.0f + 6.0f * at[1]);
  }
  run(&lens, 2.0f, 0.0f);
  assert(blur_at(&lens, s_seen[0]) < 0.0015f);

  /* While the lens hunts, and while the picture moves, it is closed down. */
  look_at(0.6f, 1.0f, 0.0f, 0.6f);
  float worst = 0.0f;
  for (int i = 0; i < 90; ++i) {
    obs_autofocus_update(&lens, s_seen, 0.0f, BLUR, DT);
    if (i > 7) /* the picture cut; the lens gets an eighth of a second */
      worst = fmaxf(worst, blur_at(&lens, 0.6f));
  }
  printf("  subject 10 m -> 0.6 m: at worst %.2f px of blur at 1080p\n",
         (double)worst * 1080.0);
  assert(worst < 0.004f);
  const float still = lens.opening;
  run(&lens, 0.5f, 1.0f);
  assert(lens.opening < 0.35f * still);
  obs_autofocus_update(&lens, NULL, 0.0f, BLUR, DT);
  assert(fabsf(metres(&lens) - 0.6f) < 0.03f);
  puts("autofocus: PASS");
  return 0;
}
