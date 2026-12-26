/// look — every look can be reached, comes and goes softly, and one's own are kept for good
#undef NDEBUG
#include "look.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static void settle(void) {
  for (int i = 0; i < 400; ++i)
    obs_look_step(1.0f / 60.0f);
}

int main(int argc, char **argv) {
  assert(argc > 1);
  const int count = obs_look_count();
  assert(count > 30 && count <= OBS_LOOK_MOST && count <= OBS_LOOK_COLUMNS * OBS_LOOK_ROWS);
  assert(!obs_look_info(-1) && !obs_look_info(count) && obs_look_of_key('?') < 0);
  for (int i = 0; i < count; ++i) {
    const ObsLookInfo *a = obs_look_info(i);
    assert(a->key && a->name && *a->name && a->note && a->group && a->film >= OBS_FILM_OWN && a->film < OBS_FILM_COUNT);
    assert(obs_look_of_key(a->key) == i); /* no key twice */
    assert(a->key != 'q' && a->key != 'p'); /* off, and the panel */
    for (size_t k = 0; k < OBS_LOOK_FLOATS; ++k)
      assert(isfinite(((const float *)&a->look)[k]));
  }

  ObsLook now;
  ObsFilm film[2];
  float part;
  assert(obs_look_current() == -1 && !obs_look_now(&now, film, &part));

  /* It comes without a jump. */
  const int noir = obs_look_of_key('n');
  obs_look_show(noir);
  obs_look_step(1.0f / 60.0f);
  assert(obs_look_now(&now, film, &part));
  const float early = now.contrast, want = obs_look_info(noir)->look.contrast;
  assert(fabsf(early) < 0.5f * fabsf(want));
  settle();
  assert(obs_look_now(&now, film, &part) && fabsf(now.contrast - want) < 1e-3f);

  /* The same key takes it off, and nothing is left. */
  obs_look_toggle(noir);
  settle();
  assert(obs_look_current() == -1 && !obs_look_now(&now, film, &part));
  obs_look_again();
  assert(obs_look_current() == noir);

  /* All of them and none, all the way around. */
  obs_look_show(-1);
  bool seen[OBS_LOOK_MOST] = {0};
  for (int i = 0; i < count + 1; ++i) {
    obs_look_step_by(1);
    if (obs_look_current() >= 0)
      seen[obs_look_current()] = true;
  }
  assert(obs_look_current() == -1 && seen[0] && seen[noir]);

  /* One's own */
  assert(!obs_look_own(0) && !obs_look_keep(OBS_LOOK_OWN) && !obs_look_keep(-1));
  obs_look_show(noir);
  settle();
  obsLook.grain = 0.625f;
  assert(obs_look_keep(1) && obs_look_own(1));
  char path[512];
  snprintf(path, sizeof(path), "%s/look-test-%d/looks", argv[1], (int)getpid());
  assert(obs_look_save(path));
  obsLook.grain = 0.0f;
  assert(obs_look_keep(1) && obs_look_load(path));
  int mine = -1;
  for (int i = 0; i < count; ++i)
    if (fabsf(obs_look_info(i)->look.grain - 0.625f) < 1e-6f)
      mine = i;
  assert(mine >= 0 && fabsf(obs_look_info(mine)->look.contrast - want) < 1e-4f);
  FILE *f = fopen(path, "w");
  assert(f && fputs("1 3 0 1 2 3\n", f) >= 0 && fclose(f) == 0);
  assert(!obs_look_load(path)); /* of another version: refused, not half read */
  assert(fabsf(obs_look_info(mine)->look.grain - 0.625f) < 1e-6f);
  (void)unlink(path);
  *strrchr(path, '/') = 0;
  (void)rmdir(path);
  puts("PASS: looks");
  return 0;
}
