/// pick — what a pixel shows is what a press there takes
#include "camera.h"
#include "context.h"
#include "gizmo.h"
#include "obj.h"
#include "pick.h"
#include "renderer.h"
#include "scene.h"
#include "vulkan_setup.h"
#include "window.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define SIDE 512u

static int s_failed;

/// Scene

static int last(void) { return (int)scene->meshes.count - 1; }

static int box(vec3 at, vec3 size) {
  cube((vec3){0, 0, 0}, 1.0f, (Color){1, 1, 1, 1});
  Mesh *m = &scene->meshes.items[last()];
  glm_translate_make(m->local_transform, at);
  glm_scale(m->local_transform, size);
  glm_mat4_copy(m->local_transform, m->model);
  return last();
}

static int ball(vec3 at, float radius) {
  uv_sphere((vec3){0, 0, 0}, radius, 32, 48, (Color){1, 1, 1, 1});
  Mesh *m = &scene->meshes.items[last()];
  glm_translate_make(m->local_transform, at);
  glm_mat4_copy(m->local_transform, m->model);
  return last();
}

static void show(void) {
  markMeshesSSBODirty(&context);
  flushSdfSSBO();
  /* Every frame slot has to have heard of it. */
  for (int i = 0; i < 4; ++i)
    if (!obs_headless_render_frame(NULL, NULL))
      exit(EXIT_FAILURE);
}

/// Checks

static void expect(const char *what, vec3 at, ObsPickKind kind, int index) {
  vec4 clip;
  mat4 vp;
  glm_mat4_mul(camera.projection_matrix, camera.view_matrix, vp);
  glm_mat4_mulv(vp, (vec4){at[0], at[1], at[2], 1.0f}, clip);
  const float x = (clip[0] / clip[3] * 0.5f + 0.5f) * SIDE;
  const float y = (clip[1] / clip[3] * 0.5f + 0.5f) * SIDE;
  ObsPick got;
  const bool ok = obs_pick_at(&context, (uint32_t)x, (uint32_t)y, &got);
  const GizmoTarget target = gizmo_hit_target(x, y);
  const bool agrees =
      target.kind == (kind == OBS_PICK_MESH  ? GIZMO_TARGET_MESH
                      : kind == OBS_PICK_SDF ? GIZMO_TARGET_SDF
                                             : GIZMO_TARGET_NONE) &&
      target.index == index;
  const bool near = kind == OBS_PICK_NOTHING ||
                    fabsf(target.point[0] - at[0]) + fabsf(target.point[1] - at[1]) < 0.12f;
  const bool pass = ok && got.kind == kind && got.index == index && agrees && near;
  printf("%s %-38s wanted %d:%d got %d:%d at %.2f %.2f %.2f\n",
         pass ? "ok  " : "FAIL", what, kind, index, got.kind, got.index,
         target.point[0], target.point[1], target.point[2]);
  s_failed += !pass;
}

/* Whether the picture is another without it. */
static bool shows(int index) {
  static unsigned char seen[2][SIDE * SIDE * 4];
  for (int i = 0; i < 2; ++i) {
    scene->meshes.items[index].visible = i == 0;
    show();
    if (!obs_headless_render_raw("build/tests/pick.rgba", NULL, NULL))
      return false;
    FILE *f = fopen("build/tests/pick.rgba", "rb");
    const size_t got = f ? fread(seen[i], 1, sizeof(seen[i]), f) : 0;
    if (f)
      fclose(f);
    if (got != sizeof(seen[i]))
      return false;
  }
  scene->meshes.items[index].visible = true;
  show();
  return memcmp(seen[0], seen[1], sizeof(seen[0])) != 0;
}

int main(void) {
  obs_set_editor_enabled(false);
  if (!obs_headless_init(SIDE, SIDE, true))
    return EXIT_FAILURE;
  camera.position[0] = camera.position[1] = 0.0f;
  camera.position[2] = 12.0f;
  camera_set_look_at(&camera, (vec3){0, 0, 0});
  camera_update(&camera);

  /* A wall with a big room around it: a box one is inside of, or that is
   * merely smaller, must not win over what is in front. */
  const int wall = box((vec3){0, 0, -3}, (vec3){14, 10, 0.2f});
  const int large = box((vec3){-3, 2, 0}, (vec3){2, 2, 2});
  const int small = box((vec3){-3, 2, -1.8f}, (vec3){0.3f, 0.3f, 0.3f});
  const int round = ball((vec3){0, 2, 0}, 1.0f);
  const int pane = box((vec3){3, 2, 1}, (vec3){2, 2, 0.05f});
  const int behind = box((vec3){3, 2, 0}, (vec3){0.5f, 0.5f, 0.5f});
  const int blended = box((vec3){-3, -2, 1}, (vec3){2, 2, 0.05f});
  const int clear = box((vec3){0, -2, 1}, (vec3){1.6f, 1.6f, 0.05f});
  const int hidden = box((vec3){3, -2, 3}, (vec3){1, 1, 1});
  const int wires = box((vec3){3, -2, 1}, (vec3){2, 2, 2});
  scene->meshes.items[pane].transmissionFactor = 1.0f;
  scene->meshes.items[blended].alpha_mode = 2;
  scene->meshes.items[blended].baseColorFactor[3] = 0.3f;
  scene->meshes.items[clear].alpha_mode = 2;
  scene->meshes.items[clear].baseColorFactor[3] = 0.0f;
  scene->meshes.items[hidden].visible = false;
  scene->meshes.items[wires].wireframe = true;
  show();
  expect("a wall", (vec3){1.5f, 3.6f, -2.9f}, OBS_PICK_MESH, wall);
  expect("a box before a smaller one", (vec3){-3, 2, 1}, OBS_PICK_MESH, large);
  expect("a ball", (vec3){0, 2, 1}, OBS_PICK_MESH, round);
  expect("past the corner of a ball's bounds", (vec3){1.15f, 3.62f, -2.9f},
         OBS_PICK_MESH, wall);
  expect("glass before a box", (vec3){3, 2, 1.02f}, OBS_PICK_MESH, pane);
  expect("a blended pane", (vec3){-3, -2, 1.02f}, OBS_PICK_MESH, blended);
  expect("through what cannot be seen", (vec3){0, -2, -2.9f}, OBS_PICK_MESH, wall);
  expect("the edge of a wire box", (vec3){2.0f, -2, 2}, OBS_PICK_MESH, wires);
  expect("between wires, past a hidden box", (vec3){5.39f, -3.35f, -2.9f},
         OBS_PICK_MESH, wall);
  (void)small;
  (void)behind;

  /* Raw shader shapes, one of them turned so that its bounds mislead. */
  const int32_t blob = obs_sdf_add_checked(scene, "Ball", 0, (vec3){-1.5f, 0, 2},
                                           (vec4){0.6f, 0.6f, 0.6f, 0},
                                           (vec4){1, 0, 0, 1});
  const int32_t turned = obs_sdf_add_checked(scene, "Bar", 1, (vec3){1.5f, 0, 2},
                                             (vec4){1.0f, 0.12f, 0.12f, 0},
                                             (vec4){0, 1, 0, 1});
  mat4 place;
  glm_translate_make(place, (vec3){1.5f, 0, 2});
  glm_rotate_z(place, GLM_PI_4f, place);
  glm_mat4_inv(place, scene->sdfs[turned].inverseTransform);
  show();
  expect("a blob", (vec3){-1.5f, 0, 2.6f}, OBS_PICK_SDF, blob);
  expect("the end of a turned blob", (vec3){2.05f, 0.55f, 2.12f}, OBS_PICK_SDF,
         turned);
  expect("beside a turned blob", (vec3){2.98f, -0.745f, -2.9f}, OBS_PICK_MESH, wall);

  /* A model from a file without indices, as one dropped into the editor. */
  ObsObjAsync *load = obs_obj_async_create();
  int32_t dropped = -1;
  ObsObjAsyncStatus status = OBS_OBJ_ASYNC_PENDING;
  if (obs_obj_async_request(load, scene, "tests/fixtures/async_triangle.obj",
                            (vec4){1, 0, 0, 1}))
    for (int i = 0; i < 1000 && status == OBS_OBJ_ASYNC_PENDING; ++i) {
      nanosleep(&(struct timespec){.tv_nsec = 1000000}, NULL);
      status = obs_obj_async_poll(load, &dropped);
    }
  obs_obj_async_destroy(load);
  if (status == OBS_OBJ_ASYNC_PUBLISHED) {
    Mesh *m = &scene->meshes.items[dropped];
    glm_translate_make(m->model, (vec3){0, 0, 4});
    m->is_unlit = true; /* there is no lamp here */
    const bool drawn = shows(dropped);
    printf("%s a dropped model is drawn\n", drawn ? "ok  " : "FAIL");
    s_failed += !drawn;
    m = &scene->meshes.items[dropped];
    vec3 middle;
    glm_vec3_center(m->aabbMin, m->aabbMax, middle);
    expect("a dropped model", (vec3){middle[0], middle[1] - 0.05f, 4}, OBS_PICK_MESH, dropped);
  } else {
    printf("FAIL the model did not load\n");
    ++s_failed;
  }

  /* Made since the last picture: the card has not heard of it yet. */
  const int fresh = box((vec3){0, 3.3f, 2}, (vec3){0.8f, 0.4f, 0.8f});
  expect("something no picture has shown yet", (vec3){0, 3.3f, 2.4f}, OBS_PICK_MESH, fresh);

  struct timespec from, to;
  clock_gettime(CLOCK_MONOTONIC, &from);
  ObsPick got;
  for (int i = 0; i < 50; ++i)
    (void)obs_pick_at(&context, SIDE / 2, SIDE / 2, &got);
  clock_gettime(CLOCK_MONOTONIC, &to);
  printf("one pick takes %.2f ms\n",
         ((double)(to.tv_sec - from.tv_sec) * 1e3 +
          (double)(to.tv_nsec - from.tv_nsec) / 1e6) / 50);
  printf("%s\n", s_failed ? "FAIL" : "PASS");
  cleanup(&context);
  return s_failed ? EXIT_FAILURE : EXIT_SUCCESS;
}
