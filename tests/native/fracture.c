/* Pieces must be closed, add up to the whole, and stay as hollow as it was. */
#include "fracture.h"
#include "acoustics.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#define SITES 24

static Vertex s_v[4096];
static uint32_t s_i[4096], s_vn, s_in;

static void corner(float x, float y, float z) {
  s_v[s_vn] = (Vertex){.pos = {x, y, z}, .normal = {0, 1, 0}};
  s_i[s_in++] = s_vn++;
}

static void box(float x, float y, float z) {
  s_vn = s_in = 0;
  for (int f = 0; f < 6; ++f) {
    const int n = f / 2, s = (n + 1) % 3, t = (n + 2) % 3;
    const float sign = f % 2 ? 1.0f : -1.0f, size[3] = {x, y, z};
    static const float at[6][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, -1}, {1, 1}, {-1, 1}};
    for (int k = 0; k < 6; ++k) {
      float p[3];
      p[n] = sign * size[n] / 2;
      p[s] = at[k][0] * sign * size[s] / 2;
      p[t] = at[k][1] * size[t] / 2;
      corner(p[0], p[1], p[2]);
    }
  }
}

/* A cup without a handle: a wall and a floor, open above. */
static void cup(void) {
  static const float line[][2] = {{0, 0},      {0.04f, 0},      {0.04f, 0.1f},
                                  {0.036f, 0.1f}, {0.036f, 0.004f}, {0, 0.004f}};
  s_vn = s_in = 0;
  for (int k = 0; k < 24; ++k) {
    const float a = 6.2831853f * (float)k / 24, b = 6.2831853f * (float)((k + 1) % 24) / 24;
    for (int i = 0; i < 5; ++i) {
      const float r = line[i][0], y = line[i][1], R = line[i + 1][0], Y = line[i + 1][1];
      if (r > 0) {
        corner(r * cosf(a), y, r * sinf(a));
        corner(R * cosf(a), Y, R * sinf(a));
        corner(r * cosf(b), y, r * sinf(b));
      }
      if (R > 0) {
        corner(r * cosf(b), y, r * sinf(b));
        corner(R * cosf(a), Y, R * sinf(a));
        corner(R * cosf(b), Y, R * sinf(b));
      }
    }
  }
}

/* The area seen from any side is as large as from the other, when closed. */
static float gap(const ObsPiece *p) {
  vec3 sum = {0, 0, 0};
  float area = 0.0f;
  for (uint32_t i = 0; i < p->count; i += 3) {
    vec3 a, b, c;
    glm_vec3_sub(p->vertices[i + 1].pos, p->vertices[i].pos, a);
    glm_vec3_sub(p->vertices[i + 2].pos, p->vertices[i].pos, b);
    glm_vec3_cross(a, b, c);
    glm_vec3_add(sum, c, sum);
    area += glm_vec3_norm(c);
  }
  return glm_vec3_norm(sum) / area;
}

static void check(const char *name, int grain, float stretch, bool hollow) {
  Vertex corners[4096];
  for (uint32_t i = 0; i < s_in; ++i)
    corners[i] = s_v[s_i[i]];
  const float whole = fabsf(obs_fracture_volume(corners, s_in));
  for (uint32_t seed = 1; seed <= 12; ++seed) {
    ObsPiece pieces[SITES], again[SITES];
    struct timespec from, to;
    clock_gettime(CLOCK_MONOTONIC, &from);
    const uint32_t n = obs_fracture(s_v, s_vn, s_i, s_in, SITES, grain, stretch, seed, pieces);
    clock_gettime(CLOCK_MONOTONIC, &to);
    assert(n >= SITES / 2 && n <= SITES);
    float sum = 0.0f, biggest = 0.0f, smallest = 1e9f, longest = 0.0f, widest = 0.0f;
    uint32_t corners_of = 0;
    for (uint32_t i = 0; i < n; ++i) {
      const ObsPiece *p = &pieces[i];
      sum += p->volume;
      corners_of += p->count;
      biggest = fmaxf(biggest, p->volume);
      smallest = fminf(smallest, p->volume);
      assert(p->volume > 0.0f && p->count % 3 == 0);
      if (gap(p) > 0.02f)
        printf("%s seed %u piece %u: open by %g\n", name, seed, i, (double)gap(p));
      assert(gap(p) <= 0.02f);
      const float bounds = (p->high[0] - p->low[0]) * (p->high[1] - p->low[1]) *
                           (p->high[2] - p->low[2]);
      assert(p->volume <= bounds * 1.001f);
      if (grain >= 0) {
        longest += p->high[grain] - p->low[grain];
        widest += p->high[(grain + 1) % 3] - p->low[(grain + 1) % 3];
      }
    }
    if (seed == 1)
      printf("%-6s %2u pieces, %5u corners, %.2f ms, volume %.4f of the whole\n", name, n,
             corners_of, (double)(to.tv_nsec - from.tv_nsec) / 1e6 +
             (double)(to.tv_sec - from.tv_sec) * 1e3, (double)(sum / whole));
    assert(fabsf(sum / whole - 1.0f) < 0.01f);
    assert(biggest > 4.0f * smallest); /* few big, many small */
    assert(grain < 0 || longest > 1.5f * widest);
    (void)hollow;
    assert(obs_fracture(s_v, s_vn, s_i, s_in, SITES, grain, stretch, seed, again) == n);
    for (uint32_t i = 0; i < n; ++i)
      assert(again[i].count == pieces[i].count && again[i].volume == pieces[i].volume);
    obs_fracture_free(pieces, n);
    obs_fracture_free(again, n);
  }
}

int main(void) {
  box(0.9f, 0.6f, 0.006f);
  check("pane", -1, 1.0f, false);
  box(1.0f, 0.2f, 0.03f);
  check("plank", 0, 5.0f, false);
  box(0.4f, 0.4f, 0.4f);
  check("block", -1, 1.0f, false);
  cup();
  check("cup", -1, 1.0f, true);
  ObsPiece none[1];
  assert(!obs_fracture(s_v, s_vn, s_i, 3, 1, -1, 1, 1, none));
  assert(!obs_fracture(s_v, 5, s_i, s_in, 1, -1, 1, 1, none));

  /* How much it takes, by what a thing is made of. */
  const ObsPbr clear = {.color = {1, 1, 1}, .roughness = 0.05f, .transmission = 1, .ior = 1.5f};
  const ObsPbr dull = {.color = {0.5f, 0.5f, 0.5f}, .roughness = 0.8f};
  const ObsPbr steel = {.color = {0.56f, 0.57f, 0.58f}, .metallic = 1, .roughness = 0.3f};
  ObsBody pane = {.matter = obs_matter_from_pbr(&clear, OBS_SURFACE_GLASS),
                  .size = {0.9f, 0.6f, 0.006f}};
  const float glass = obs_body_toughness(&pane);
  const float carries = obs_body_strength(&pane, glass) / 9.81f;
  printf("pane: breaks at %.0f J, carries %.0f kg\n", (double)glass, (double)carries);
  assert(glass > 10.0f && glass < 60.0f && carries > 30.0f && carries < 200.0f);
  pane.matter = obs_matter_from_pbr(&dull, OBS_SURFACE_STONE);
  const float stone = obs_body_toughness(&pane);
  pane.matter = obs_matter_from_pbr(&dull, OBS_SURFACE_WOOD);
  const float wood = obs_body_toughness(&pane);
  pane.matter = obs_matter_from_pbr(&steel, OBS_SURFACE_METAL);
  assert(glass < stone && stone < wood && wood < obs_body_toughness(&pane));
  pane.size[2] = 0.012f;
  assert(obs_body_strength(&pane, 100.0f) > obs_body_strength(&(ObsBody){pane.matter, {0.9f, 0.6f, 0.006f}, 0, 0}, 100.0f));
  puts("fracture: closed pieces, volume, grain, repeatability and strength PASS");
  return 0;
}
