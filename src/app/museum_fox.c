/// museum_fox — it steps off its plinth and comes along
#include "museum_fox.h"
#include "museum_kit.h"
#include "physics.h"

#include <math.h>
#include <string.h>

/// State

#define CRUMBS 64
#define APART 0.45f /* between two of them, metres */
#define SMALL 0.0105f

static struct {
  mat4 home;
  float at[3], heading, pace; /* radians, m/s */
  bool out, follows;
  ObsFoxGait gait;
  float trail[CRUMBS][3]; /* where the visitor was; the oldest is eaten first */
  int first, count;
  float seen[3]; /* the visitor, last time */
} fox;

void obs_fox_init(mat4 home) {
  memset(&fox, 0, sizeof(fox));
  glm_mat4_copy(home, fox.home);
}
bool obs_fox_out(void) { return fox.out; }
bool obs_fox_follows(void) { return fox.out && fox.follows; }
void obs_fox_at(float out[3]) {
  memcpy(out, fox.out ? fox.at : fox.home[3], 3 * sizeof(float));
}

void obs_fox_call(int come) {
  if (!come) {
    fox.out = fox.follows = false;
    return;
  }
  if (!fox.out) {
    glm_vec3_copy(fox.home[3], fox.at);
    fox.heading = atan2f(fox.home[2][0], fox.home[2][2]);
    fox.count = 0;
    fox.pace = 0.0f;
    fox.out = true;
  }
  fox.follows = !fox.follows;
}

/// Walking

static bool floor_below(const float at[3], float up, float *y) {
  float distance, hit[3];
  if (!physics_raycast((float[]){at[0], at[1] + up, at[2]}, (float[]){0, -1, 0}, up + 1.2f, &distance, hit) ||
      distance < 0.01f)
    return false;
  *y = hit[1];
  return true;
}

static void remember(const float feet[3]) {
  const float *last = fox.count ? fox.trail[(fox.first + fox.count - 1) % CRUMBS] : fox.at;
  if (hypotf(feet[0] - last[0], feet[2] - last[2]) < APART)
    return;
  if (fox.count == CRUMBS) {
    fox.first = (fox.first + 1) % CRUMBS;
    --fox.count;
  }
  memcpy(fox.trail[(fox.first + fox.count++) % CRUMBS], feet, sizeof(fox.trail[0]));
}

/* It has its own ways: whoever went somewhere at once finds it there. */
static void catch_up(const float feet[3]) {
  for (int i = 0; i < 8; ++i) {
    const float turn = 0.7854f * (float)(i * 3), r = 1.5f;
    const float at[3] = {feet[0] + r * cosf(turn), feet[1], feet[2] + r * sinf(turn)};
    const float way[3] = {cosf(turn), 0, sinf(turn)}, eye[3] = {feet[0], feet[1] + 0.35f, feet[2]};
    float y, clear, hit[3];
    if (physics_raycast(eye, way, r + 0.4f, &clear, hit) || !floor_below(at, 0.6f, &y) || fabsf(y - feet[1]) > 0.45f)
      continue;
    memcpy(fox.at, (float[]){at[0], y, at[2]}, sizeof(fox.at));
    fox.count = 0;
    return;
  }
}

bool obs_fox_update(const float feet[3], float dt, mat4 where, ObsFoxGait *gait) {
  if (!fox.out)
    return false;
  if (fox.follows && glm_vec3_distance((float *)feet, fox.seen) > 4.0f)
    catch_up(feet);
  memcpy(fox.seen, feet, sizeof(fox.seen));
  const float away = hypotf(feet[0] - fox.at[0], feet[2] - fox.at[2]);
  if (fox.follows)
    remember(feet);
  const float want = !fox.follows || away < 1.7f ? 0.0f
                     : away > 5.5f || (fox.pace > 2.0f && away > 3.0f) ? 4.4f
                     : fox.pace > 0.3f || away > 2.6f ? 1.25f : 0.0f;
  fox.pace = obs_ease(fox.pace, want, want > fox.pace ? 3.0f : 6.0f, dt);
  if (fox.pace > 0.05f && fox.count) {
    float left = fox.pace * dt;
    while (left > 0.0f && fox.count) {
      const float *to = fox.trail[fox.first];
      const float x = to[0] - fox.at[0], z = to[2] - fox.at[2], far = hypotf(x, z);
      if (far < 0.12f) {
        fox.first = (fox.first + 1) % CRUMBS;
        --fox.count;
        continue;
      }
      /* Round corners: it turns while it walks, it does not pivot. */
      const float off = remainderf(atan2f(x, z) - fox.heading, 6.2831853f);
      fox.heading += off * (1.0f - expf(-9.0f * dt));
      const float step = fminf(left, far);
      fox.at[0] += x / far * step;
      fox.at[2] += z / far * step;
      left -= step;
    }
  } else if (away < 6.0f) { /* it looks at whom it waits for */
    const float off = remainderf(atan2f(feet[0] - fox.at[0], feet[2] - fox.at[2]) - fox.heading, 6.2831853f);
    if (fabsf(off) > 0.5f)
      fox.heading += off * (1.0f - expf(-2.0f * dt));
  }
  float y;
  if (floor_below(fox.at, 0.55f, &y))
    fox.at[1] = obs_ease(fox.at[1], y, 14.0f, dt);
  fox.gait = fox.pace > 2.4f ? OBS_FOX_RUNS : fox.pace > 0.35f ? OBS_FOX_WALKS : OBS_FOX_LOOKS;
  *gait = fox.gait;
  glm_translate_make(where, fox.at);
  glm_rotate_y(where, fox.heading, where);
  glm_scale_uni(where, SMALL);
  return true;
}
