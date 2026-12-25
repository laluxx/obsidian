/// authored — a choice made while editing outlives the scripts that play
#include "authored.h"
#include "scene.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static int s_failed;

static void near(float got, float want, const char *what) {
  if (fabsf(got - want) > 1.0e-4f) {
    fprintf(stderr, "FAIL %s: %g, not %g\n", what, got, want);
    ++s_failed;
  }
}

int main(void) {
  Scene *s = calloc(1, sizeof(*s));
  scene_init(s);
  for (int i = 0; i < 3; ++i) {
    Mesh m = {.visible = true, .roughnessFactor = 0.5f, .emissiveStrength = 1.0f};
    glm_mat4_identity(m.model);
    glm_mat4_identity(m.local_transform);
    m.baseColorFactor[3] = 1.0f;
    meshes_add(&s->meshes, m);
  }
  Mesh *m = s->meshes.items;

  /* A button that lights up when it is looked at. */
  m[0].emissiveFactor[0] = 0.2f;
  if (!obs_authored_begin(s))
    return EXIT_FAILURE;
  m[0].emissiveFactor[0] = 0.8f; /* chosen */
  m[1].emissiveStrength = 0.25f;
  m[1].model[3][1] = 3.0f;
  m[2].visible = false;
  near((float)obs_authored_end(s), 3, "edited meshes");
  obs_authored_apply(s, NULL);
  near(m[0].emissiveFactor[0], 0.8f, "right after editing");

  for (int frame = 0; frame < 100; ++frame) {
    const float glow = frame % 2 ? 0.2f : 0.5f;
    m[0].emissiveFactor[0] = glow;
    m[1].emissiveStrength = 1.0f;
    m[1].model[3][1] = 0.5f * (float)frame;
    m[2].visible = true;
    obs_authored_apply(s, NULL);
    near(m[0].emissiveFactor[0], frame % 2 ? 0.8f : 1.1f, "glow over a script");
    near(m[1].emissiveStrength, 0.25f, "strength over a script");
    near(m[1].model[3][1], 3.0f + 0.5f * (float)frame, "place over a script");
    near(m[2].visible, false, "hidden over a script");
    obs_authored_apply(s, NULL); /* the script had nothing to say */
    near(m[0].emissiveFactor[0], frame % 2 ? 0.8f : 1.1f, "left alone");
  }

  /* Editing something else keeps the first choices. */
  m[0].emissiveFactor[0] = 0.2f;
  obs_authored_apply(s, NULL);
  (void)obs_authored_begin(s);
  m[0].roughnessFactor = 0.1f;
  (void)obs_authored_end(s);
  m[0].emissiveFactor[0] = 0.2f;
  m[0].roughnessFactor = 0.5f;
  obs_authored_apply(s, NULL);
  near(m[0].emissiveFactor[0], 0.8f, "the first choice");
  near(m[0].roughnessFactor, 0.1f, "the second choice");

  /* A lamp's light follows it. */
  float at[3] = {0, 1, 0}, power = 40.0f;
  obs_authored_follow(1, at, NULL, &power);
  near(at[1], 4.0f, "light moved along");
  near(power, 10.0f, "light dimmed along");

  /* Paint chosen while playing wins. */
  m[0].roughnessFactor = 0.9f;
  obs_authored_repaint(0);
  obs_authored_apply(s, NULL);
  near(m[0].roughnessFactor, 0.9f, "painted while playing");

  obs_authored_clear();
  m[0].emissiveFactor[0] = 0.2f;
  obs_authored_apply(s, NULL);
  near(m[0].emissiveFactor[0], 0.2f, "forgotten");
  puts(s_failed ? "authored: FAIL" : "authored: PASS");
  return s_failed != 0;
}
