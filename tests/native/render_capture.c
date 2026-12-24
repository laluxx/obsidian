/// render_capture — render one glTF scene from an explicit camera to raw RGBA
/// Developer/regression harness: production renderer, no window or editor.
#include "camera.h"
#include "context.h"
#include "gltf_loader.h"
#include "museum.h"
#include "physics.h"
#include "scene.h"
#include "spatial.h"
#include "vulkan_setup.h"
#include "window.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool parse_vec3(const char *text, vec3 out) {
  return sscanf(text, "%f,%f,%f", &out[0], &out[1], &out[2]) == 3;
}

static int compare_u64(const void *a, const void *b) {
  const uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
  return (x > y) - (x < y);
}

/* Museum mode: the visitor stands at --eye (feet) facing --target. */
static void draw_museum(void *data) {
  (void)data;
  obs_museum_draw();
}

int main(int argc, char **argv) {
  bool orbit = false, museum = false, walk = false, blur = true;
  bool press_all = false, click = false;
  float focus = 0.0f; /* wheel steps */
  const char *press[8];
  uint32_t press_count = 0;
  uint32_t samples_per_pixel = 1;
  const char *output = NULL, *ibl = NULL, *audio = NULL;
  const char *scenes[8];
  uint32_t scene_count = 0, width = 1280, height = 720, frames = 4;
  vec3 eye = {4, 3, 4}, target = {0, 0, 0};
  for (int i = 1; i < argc; ++i) {
    const char *arg = argv[i];
    if (!strcmp(arg, "--orbit")) {
      orbit = true;
      continue;
    }
    if (!strcmp(arg, "--museum") || !strcmp(arg, "--walk") ||
        !strcmp(arg, "--no-dof") || !strcmp(arg, "--press-all") ||
        !strcmp(arg, "--click")) {
      click |= !strcmp(arg, "--click");
      press_all |= !strcmp(arg, "--press-all");
      museum |= !strcmp(arg, "--museum");
      walk |= !strcmp(arg, "--walk");
      blur &= !!strcmp(arg, "--no-dof");
      continue;
    }
    if (!strcmp(arg, "--no-shadows")) {
      shadowsEnabled = false;
      continue;
    }
    if (i + 1 >= argc) {
      fprintf(stderr, "missing value for %s\n", arg);
      return EXIT_FAILURE;
    }
    const char *value = argv[++i];
    bool ok = true;
    if (!strcmp(arg, "--output"))
      output = value;
    else if (!strcmp(arg, "--scene") && scene_count < 8)
      scenes[scene_count++] = value;
    else if (!strcmp(arg, "--press") && press_count < 8)
      press[press_count++] = value;
    else if (!strcmp(arg, "--focus"))
      focus = strtof(value, NULL);
    else if (!strcmp(arg, "--audio"))
      audio = value;
    else if (!strcmp(arg, "--ibl"))
      ibl = value;
    else if (!strcmp(arg, "--eye"))
      ok = parse_vec3(value, eye);
    else if (!strcmp(arg, "--target"))
      ok = parse_vec3(value, target);
    else if (!strcmp(arg, "--size"))
      ok = sscanf(value, "%ux%u", &width, &height) == 2;
    else if (!strcmp(arg, "--msaa"))
      ok = sscanf(value, "%u", &samples_per_pixel) == 1;
    else if (!strcmp(arg, "--frames"))
      ok = sscanf(value, "%u", &frames) == 1 && frames > 0;
    else
      ok = false;
    if (!ok) {
      fprintf(stderr, "invalid argument %s %s\n", arg, value);
      return EXIT_FAILURE;
    }
  }
  if (!output || (!scene_count && !museum)) {
    fprintf(stderr,
            "usage: %s --scene GLTF [--scene GLTF] --output RAW "
            "[--eye x,y,z] [--target x,y,z] [--size WxH] [--frames N] "
            "[--ibl HDR] [--msaa N] [--orbit] [--no-shadows] "
            "[--museum [--walk] [--no-dof] [--press LABEL] [--press-all] [--click] [--focus STEPS] [--audio F32LE]]\n",
            argv[0]);
    return EXIT_FAILURE;
  }
  obs_set_editor_enabled(false);
  if (!obs_headless_init(width, height, true))
    return EXIT_FAILURE;
  if (ibl && !loadIBL(&context, ibl))
    return EXIT_FAILURE;
  for (uint32_t i = 0; i < scene_count; ++i)
    if (!load_gltf(scenes[i], scene))
      return EXIT_FAILURE;

  if (samples_per_pixel > 1 &&
      !obs_vk_set_antialiasing_request(&context, samples_per_pixel))
    return EXIT_FAILURE;
  init_free_type();
  if (museum) /* no sound through the speakers; the mix is pulled below */
    setenv("OBSIDIAN_AUDIO", "off", 1);
  if (museum && !obs_museum_init())
    return EXIT_FAILURE;

  glm_vec3_copy(eye, camera.position);
  vec3 look;
  glm_vec3_sub(target, eye, look);
  glm_vec3_normalize(look);
  camera.yaw = glm_deg(atan2f(look[2], look[0]));
  camera.pitch = glm_deg(asinf(look[1]));
  if (museum) {
    obs_museum_place(eye, camera.yaw,
                     glm_deg(atan2f(target[1] - eye[1] - 1.68f,
                                    hypotf(look[0], look[2]) *
                                        glm_vec3_distance(target, eye))));
  } else {
    camera_set_look_at(&camera, target);
    camera_update(&camera);
  }

  obs_frame_profile_enable(true);
  const bool timed = obs_gpu_frame_profile_enable();
  uint64_t(*samples)[OBS_GPU_PROFILE_STAGE_COUNT] =
      calloc(frames + 1, sizeof(*samples));
  uint32_t sample_count = 0;
  if (!samples)
    return EXIT_FAILURE;
  bool ok = true;
  FILE *sound = audio ? fopen(audio, "wb") : NULL;
  float mix[800 * 2], loudest = 0.0f;
  for (uint32_t frame = 0; ok && frame < frames; ++frame) {
    if (museum) {
      const ObsMuseumInput input = {.move = {0.0f, walk ? 1.0f : 0.0f},
                                    .toggle_focus = !blur && frame == 0,
                                    .click = click && frame == 40,
                                    .focus = frame == 40 ? focus : 0.0f};
      if (frame == 1)
        for (uint32_t p = 0; p < press_count; ++p) {
          bool found = false;
          for (int b = 0; b < obs_museum_button_count() && !found; ++b)
            if ((found = !strcmp(obs_museum_button_label(b), press[p])))
              obs_museum_press(b);
          if (!found) {
            fprintf(stderr, "no button is labelled %s\n", press[p]);
            return EXIT_FAILURE;
          }
        }
      if (press_all && frame && frame % 2 == 0 &&
          (int)(frame / 2) <= obs_museum_button_count())
        obs_museum_press((int)(frame / 2) - 1);
      animate_scene(scene, 0.0f);
      physics_step(1.0f / 60.0f);
      obs_museum_update(&input, 1.0f / 60.0f);
      memset(mix, 0, sizeof(mix));
      obs_spatial_render(mix, 800);
      for (int i = 0; i < 1600; ++i) {
        if (!isfinite(mix[i])) {
          fprintf(stderr, "sound is not finite at frame %u\n", frame);
          return EXIT_FAILURE;
        }
        loudest = fmaxf(loudest, fabsf(mix[i]));
      }
      if (sound)
        fwrite(mix, sizeof(mix), 1, sound);
    }
    if (orbit)
      camera_orbit_around_point(&camera, target, 0.01f, 0.0f);
    ObsHeadlessDrawCallback draw = museum ? draw_museum : NULL;
    ok = frame + 1 == frames ? obs_headless_render_raw(output, draw, NULL)
                             : obs_headless_render_frame(draw, NULL);
    ObsGpuFrameProfile sample = {0};
    while (timed && obs_gpu_frame_profile_take(&sample))
      if (sample_count <= frames)
        memcpy(samples[sample_count++], sample.stage_ns, sizeof(*samples));
  }
  uint64_t *column = calloc(sample_count + 1, sizeof(*column));
  for (int stage = 0; column && stage < OBS_GPU_PROFILE_STAGE_COUNT; ++stage) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < sample_count; ++i)
      if (samples[i][stage])
        column[n++] = samples[i][stage];
    if (!n || strncmp(obs_gpu_profile_stage_name(stage), "hzb.", 4) == 0)
      continue;
    qsort(column, n, sizeof(*column), compare_u64);
    printf("gpu %-24s median %8.1f us max %8.1f us (%u/%u frames)\n",
           obs_gpu_profile_stage_name(stage), column[n / 2] / 1000.0,
           column[n - 1] / 1000.0, n, sample_count);
  }
  if (sound)
    fclose(sound);
  if (museum)
    printf("sound peak %.3f\n", (double)loudest);
  if (museum)
    obs_museum_shutdown();
  free(column);
  free(samples);
  obs_gpu_frame_profile_destroy();
  cleanup(&context);
  return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}
