/// render_capture — render one glTF scene from an explicit camera to raw RGBA
/// Developer/regression harness: production renderer, no window or editor.
#include "field_gpu.h"
#include "../../src/monad/live_editor.h"
#include "../../src/monad/runtime.h"
#include "../../src/monad/ui_api.h"
#include "add_menu.h"
#include "baked.h"
#include "camera.h"
#include "context.h"
#include "easing.h"
#include "editor.h"
#include "editor_frames.h"
#include "gizmo.h"
#include "moved.h"
#include "fluid.h"
#include "shatter.h"
#include "wall_text.h"
#include "editor_internal.h"
#include "gltf_loader.h"
#include "keychords.h"
#include "museum.h"
#include "museum_lights.h"
#include "physics.h"
#include "post.h"
#include "scene.h"
#include "scene_buffers.h"
#include "spatial.h"
#include "theme.h"
#include "vertico.h"
#include "vulkan_setup.h"
#include "window.h"
#include <GLFW/glfw3.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static bool parse_vec3(const char *text, vec3 out) {
  return sscanf(text, "%f,%f,%f", &out[0], &out[1], &out[2]) == 3;
}

static int compare_double(const void *a, const void *b) {
  const double x = *(const double *)a, y = *(const double *)b;
  return (x > y) - (x < y);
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

/* Editing: the same editor the window shows, over whatever scene is loaded. */
static double s_editor_ms[4096];
static uint32_t s_editor_frames;

static void draw_edit(void *data) {
  editor_update();
  gizmo_render(editor.inspector.selected_mesh_index);
  struct timespec from, to;
  clock_gettime(CLOCK_MONOTONIC, &from);
  editor_render();
  clock_gettime(CLOCK_MONOTONIC, &to);
  if (s_editor_frames < 4096)
    s_editor_ms[s_editor_frames++] = (double)(to.tv_sec - from.tv_sec) * 1e3 +
                                     (double)(to.tv_nsec - from.tv_nsec) / 1e6;
  add_menu_render();
  wall_text_render();
  if (*(bool *)data)
    obs_museum_edit_update(1.0f / 60.0f);
}

static bool open_editor(bool boot) {
  /* No display needed: this platform is only here for its clock. */
  glfwInitHint(GLFW_PLATFORM, GLFW_PLATFORM_NULL);
  if (!glfwInit())
    return false;
  if (!obs_monad_engine_start())
    return false;
  initThemes();
  ease_init();
  keymap_init(&keymap);
  editor_init();
  gizmo_init();
  vertico_init();
  add_menu_init();
  physics_init();
  if (!editor.initialized || !obs_register_editor_commands())
    return false;
  if (boot)
    obs_monad_engine_boot_from_environment();
  else
    obs_defer_editor_boot();
  return true;
}

/* Presses a chord the way the keyboard would, by its binding. */
static bool press_chord(const char *chord) {
  KeyChordBinding *binding = keychord_find_binding(&keymap, chord);
  if (!binding)
    fprintf(stderr, "nothing is bound to %s\n", chord);
  else
    keychord_invoke_binding(binding);
  return binding != NULL;
}

int main(int argc, char **argv) {
  bool orbit = false, museum = false, walk = false, blur = true, tour = false, steel = false;
  float home_yaw = 0.0f, home_pitch = 0.0f;
  int places[10], place_count = 0;
  bool lights_off = false, press_all = false, click = false, edit = false;
  float focus = 0.0f; /* wheel steps */
  const char *press[8];
  uint32_t press_count = 0;
  float carry = 0.0f;
  const char *chords[8], *select = NULL;
  const char *file = NULL;
  bool let_go = false;
  double pointer[2]; /* clicks there once while editing */
  bool start_cube = false, boot = true;
  bool point = false, wheel = false;
  double turn[3]; /* a wheel step there, while editing */
  const char *commands[8], *form = NULL, *typed = NULL;
  double hold[2];
  bool holding = false, pulling = false;
  double pull[2] = {0};
  uint32_t chord_count = 0, command_count = 0;
  uint32_t samples_per_pixel = 0; /* as in the app: four in the museum, else one */
  const char *output = NULL, *ibl = NULL, *audio = NULL, *bake = NULL, *export_to = NULL;
  const char *scenes[8];
  uint32_t scene_count = 0, width = 1280, height = 720, frames = 4;
  vec3 eye = {4, 3, 4}, target = {0, 0, 0};
  for (int i = 1; i < argc; ++i) {
    const char *arg = argv[i];
    if (!strcmp(arg, "--orbit")) {
      orbit = true;
      continue;
    }
    if (!strcmp(arg, "--museum") || !strcmp(arg, "--walk") || !strcmp(arg, "--tour") ||
        !strcmp(arg, "--no-dof") || !strcmp(arg, "--clean") || !strcmp(arg, "--press-all") || !strcmp(arg, "--lights-off") ||
        !strcmp(arg, "--drop-steel") ||
        !strcmp(arg, "--click") || !strcmp(arg, "--edit")) {
      edit |= !strcmp(arg, "--edit");
      click |= !strcmp(arg, "--click");
      press_all |= !strcmp(arg, "--press-all");
      lights_off |= !strcmp(arg, "--lights-off");
      museum |= !strcmp(arg, "--museum");
      walk |= !strcmp(arg, "--walk");
      tour |= !strcmp(arg, "--tour");
      steel |= !strcmp(arg, "--drop-steel");
      blur &= !!strcmp(arg, "--no-dof");
      if (!strcmp(arg, "--clean"))
        obs_museum_hide_hints(true);
      continue;
    }
    if (!strcmp(arg, "--cube")) { /* what a new scene starts with */
      start_cube = true;
      continue;
    }
    if (!strcmp(arg, "--booting")) { /* as before the language has loaded */
      boot = false;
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
    else if (!strcmp(arg, "--place") && place_count < 10)
      places[place_count++] = atoi(value);
    else if (!strcmp(arg, "--chord") && chord_count < 8)
      chords[chord_count++] = value;
    else if (!strcmp(arg, "--command") && command_count < 8)
      commands[command_count++] = value;
    else if (!strcmp(arg, "--hold") && sscanf(value, "%lf,%lf", &hold[0], &hold[1]) == 2)
      holding = true;
    else if (!strcmp(arg, "--drag") && sscanf(value, "%lf,%lf", &pull[0], &pull[1]) == 2)
      pulling = true; /* pressed at --pointer and held that far away */
    else if (!strcmp(arg, "--type"))
      typed = value;
    else if (!strcmp(arg, "--carry"))
      carry = strtof(value, NULL) * (strchr(value, 'x') ? -1.0f : 1.0f); /* 40x: still in hand at the end */
    else if (!strcmp(arg, "--eval"))
      form = value;
    else if (!strcmp(arg, "--pointer") &&
             sscanf(value, "%lf,%lf", &pointer[0], &pointer[1]) == 2)
      point = true;
    else if (!strcmp(arg, "--wheel") &&
             sscanf(value, "%lf,%lf,%lf", &turn[0], &turn[1], &turn[2]) == 3)
      wheel = true;
    else if (!strcmp(arg, "--select"))
      select = value;
    else if (!strcmp(arg, "--load") || !strcmp(arg, "--drop")) {
      file = value; /* dragged out of the files panel to --pointer; --drop lets it go there */
      let_go = arg[2] == 'd';
    }
    else if (!strcmp(arg, "--focus"))
      focus = strtof(value, NULL);
    else if (!strcmp(arg, "--export"))
      export_to = value;
    else if (!strcmp(arg, "--bake"))
      bake = value;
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
  if (!output || (!scene_count && !museum && !start_cube)) {
    fprintf(stderr,
            "usage: %s --scene GLTF [--scene GLTF] --output RAW "
            "[--eye x,y,z] [--target x,y,z] [--size WxH] [--frames N] "
            "[--ibl HDR] [--msaa N] [--orbit] [--no-shadows] "
            "[--museum [--walk] [--tour] [--no-dof] [--clean] [--press LABEL] [--press-all] [--lights-off] [--drop-steel] [--click] [--edit [--cube] [--booting] [--chord KEYS] [--command NAME] [--eval FORM] [--hold X,Y] [--type TEXT [--carry DEGREES]] [--select MESH] [--load FILE | --drop FILE] [--pointer X,Y] [--wheel X,Y,STEPS]] [--focus STEPS] [--audio F32LE]] [--bake FILE] [--export FOLDER]\n",
            argv[0]);
    return EXIT_FAILURE;
  }
  if (bake)
    obs_bake_record();
  obs_set_editor_enabled(edit);
  if (!obs_headless_init(width, height, true))
    return EXIT_FAILURE;
  if (ibl && !loadIBL(&context, ibl))
    return EXIT_FAILURE;
  for (uint32_t i = 0; i < scene_count; ++i)
    if (!load_gltf(scenes[i], scene))
      return EXIT_FAILURE;

  if (start_cube)
    cube((vec3){0.0f, 0.0f, 0.0f}, 2.0f, (Color){1, 1, 1, 1});

  if (!samples_per_pixel)
    samples_per_pixel = museum ? 4 : 1;
  if (samples_per_pixel > 1 &&
      !obs_vk_set_antialiasing_request(&context, samples_per_pixel))
    return EXIT_FAILURE;
  init_free_type();
  if (edit && !open_editor(boot))
    return EXIT_FAILURE;
  if (museum) /* no sound through the speakers; the mix is pulled below */
    setenv("OBSIDIAN_AUDIO", "off", 1);
  if (museum && !obs_museum_init())
    return EXIT_FAILURE;
  if (export_to && !obs_museum_export(export_to)) {
    fprintf(stderr, "cannot export into %s\n", export_to);
    return EXIT_FAILURE;
  }

  glm_vec3_copy(eye, camera.position);
  vec3 look;
  glm_vec3_sub(target, eye, look);
  glm_vec3_normalize(look);
  camera.yaw = glm_deg(atan2f(look[2], look[0]));
  camera.pitch = glm_deg(asinf(look[1]));
  if (museum) {
    home_yaw = camera.yaw;
    home_pitch = glm_deg(atan2f(target[1] - eye[1] - 1.68f, hypotf(look[0], look[2]) * glm_vec3_distance(target, eye)));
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
  if (edit) {
    if (!obs_scene_buffers_init(scene, "Scene", NULL) ||
        !obs_editor_frames_init(context.primary))
      return EXIT_FAILURE;
    if (museum)
      obs_play_mode_enable(obs_museum_play);
  }
  for (uint32_t frame = 0; ok && frame < frames; ++frame) {
    /* A museum is played for the first half, then edited. */
    const bool editing = edit && (!museum || frame >= frames / 2);
    if (edit && frame == (museum ? frames / 2 : 0)) {
      obs_set_playing(false);
      for (size_t i = 0; select && i < scene->meshes.count; ++i)
        if (scene->meshes.items[i].name &&
            strstr(scene->meshes.items[i].name, select)) {
          inspector_select_mesh((int)i);
          break;
        }
      if (point) /* chords act where it is */
        editor_mouse_move(pointer[0], pointer[1]);
      if (editing)
        camera_update(&camera);
      for (uint32_t c = 0; c < chord_count; ++c)
        if (!press_chord(chords[c]))
          return EXIT_FAILURE;
      for (uint32_t c = 0; c < command_count; ++c)
        if (!obs_monad_ui_command(commands[c]))
          fprintf(stderr, "error: no command is named %s\n", commands[c]);
    }
    if (museum && !editing) {
      const ObsMuseumInput input = {.move = {0.0f, walk ? 1.0f : 0.0f},
                                    .toggle_focus = !blur && frame == 0,
                                    .click = click && frame == 40,
                                    .place = place_count && frame % 40 == 5 && (int)frame / 40 < place_count ? places[frame / 40] : 0,
                                    .focus = frame == 40 ? focus : 0.0f};
      if (place_count && frame % 40 == 5 && (int)frame / 40 < place_count && !places[frame / 40])
        obs_museum_place(eye, home_yaw, home_pitch); /* 0: back to where --eye said */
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
      /* Through every world and home, saying what each is like. */
      if (tour && frame % (frames / 4) == frames / 4 - 1) {
        static const float stops[4][3] = {{-695.0f, 0, 8}, {700.0f, 0.02f, 1}, {0.5f, 0, 6.5f}};
        const ObsPostSettings *p = &postSettings;
        const LightingData *l = CTX_LIGHTING(&context);
        float pull[3] = {0};
        (void)physics_get_gravity(pull);
        printf("tour %u: %d %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f | %.3f %.3f %.3f\n",
               frame / (frames / 4), p->curve, p->saturation, p->bloom, p->vignette, p->grain,
               p->occlusion, p->paint, p->toning, p->dark[2], p->bright[0], l->ambientIntensity,
               l->skyShade[3], shadowSettings.sun_angle_deg, pull[1]);
        if (frame + 1 < frames)
          obs_museum_place(stops[frame / (frames / 4)], 0.0f, 0.0f);
      }
      if (lights_off && frame == 2)
        for (int i = 0; i < obs_light_count(); ++i)
          obs_light_set(i, false);
      if (steel && frame == frames / 2) /* once everything is calm */
        for (int i = 0; i < OBS_FLUID_TANKS; ++i)
          obs_fluid_drop(i, 0.085f, 7850.0f);
      if (press_all && frame && frame % 2 == 0 &&
          (int)(frame / 2) <= obs_museum_button_count())
        obs_museum_press((int)(frame / 2) - 1);
      animate_scene(scene, 0.0f);
      physics_step(1.0f / 60.0f);
      obs_shatter_update();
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
    if (editing && holding) { /* a right click there, then the keyboard */
      editor_mouse_move(hold[0], hold[1]);
      if (frame == frames / 2 + 8)
        editor_mouse_button(GLFW_MOUSE_BUTTON_RIGHT, GLFW_PRESS, 0);
      if (frame == frames / 2 + 12)
        for (const char *c = typed; c && *c; ++c)
          editor_process_text_codepoint((uint32_t)*c);
    }
    if (editing && !holding && typed && frame == frames / 2 + 12)
      for (const char *c = typed; *c; ++c)
        editor_process_text_codepoint((uint32_t)*c);
    if (carry && editing) { /* RET, a look around with it, and with `carry` above 0 RET again */
      if (frame == frames / 2 + 16)
        vertico_select();
      if (frame > frames / 2 + 18 && frame <= frames / 2 + 38) {
        camera.yaw += fabsf(carry) / 20.0f;
        camera_update(&camera);
      }
      if (frame == frames / 2 + 42 && carry > 0.0f)
        printf("set down: %s\n", wall_text_key(GLFW_KEY_ENTER, GLFW_PRESS) && !wall_text_carried() ? "yes" : "no");
    }
    if (form && editing && frame == frames / 2 + 5) {
      struct timespec from, to;
      const char *why = NULL;
      clock_gettime(CLOCK_MONOTONIC, &from);
      const bool ok = obs_monad_live_editor_evaluate(form, "<capture>", &why);
      clock_gettime(CLOCK_MONOTONIC, &to);
      printf("evaluated in %.1f ms: %s\n",
             (double)(to.tv_sec - from.tv_sec) * 1e3 +
                 (double)(to.tv_nsec - from.tv_nsec) / 1e6,
             ok ? "yes" : why);
    }
    if (orbit)
      camera_orbit_around_point(&camera, target, 0.01f, 0.0f);
    if (edit)
      glfwSetTime((frame + 1) / 60.0);
    if (editing)
      camera_update(&camera);
    double pick[2];
    if (editing && select && frame == frames / 2 + 6 && sscanf(select, "@%lf,%lf", &pick[0], &pick[1]) == 2) {
      (void)gizmo_pick_mesh(pick[0], pick[1]); /* what is in the picture there */
      vec3 at;
      mat3 axes;
      vec2 middle = {-1.0f, -1.0f};
      if (editor_moved_look(at, axes))
        (void)gizmo_world_pixel(at, middle);
      printf("selected mesh %d, its middle at %.0f,%.0f\n", editor.inspector.selected_mesh_index, middle[0],
             (float)context.drawExtent.height - middle[1]);
    }
    if (editing && file && frame == frames / 2 + 6) {
      static FileItem item = {.type = FILE_ITEM_FILE};
      snprintf(item.full_path, sizeof(item.full_path), "%s", file);
      snprintf(item.name, sizeof(item.name), "%s", strrchr(file, '/') ? strrchr(file, '/') + 1 : file);
      ed_file_drag_item = &item;
      ed_file_drag_active = true;
      ed_ui_active_id = &ed_file_drag_active;
    }
    if (editing && file && let_go && frame + 20 == frames)
      editor_mouse_button(GLFW_MOUSE_BUTTON_LEFT, GLFW_RELEASE, 0);
    if (editing && point && pulling && frame > frames / 2 + 25) {
      const double t = fmin((frame - frames / 2 - 25) / 20.0, 1.0);
      gizmo_mouse_move(pointer[0] + t * pull[0], pointer[1] + t * pull[1]);
    } else if (editing && point && file) {
      editor_mouse_move(pointer[0], pointer[1]);
    } else if (editing && point) {
      gizmo_mouse_move(pointer[0], pointer[1]);
      editor_mouse_move(pointer[0], pointer[1]);
      if (frame == frames / 2 + 24 && !select)
        inspector_deselect();
      if (frame == frames / 2 + 25 || frame == frames / 2 + 26)
        editor_mouse_button(GLFW_MOUSE_BUTTON_LEFT, frame == frames / 2 + 25, 0);
      if (frame == frames / 2 + 25 && !editor_wants_mouse()) {
        gizmo_mouse_button(GLFW_MOUSE_BUTTON_LEFT, GLFW_PRESS, 0, pointer[0],
                           pointer[1]);
        if (!pulling)
          gizmo_mouse_button(GLFW_MOUSE_BUTTON_LEFT, GLFW_RELEASE, 0, pointer[0],
                             pointer[1]);
        printf("click selected mesh %d of %zu\n",
               editor.inspector.selected_mesh_index, scene->meshes.count);
      }
    }
    if (editing && wheel && frame + 30 == frames)
      printf("wheel taken by the interface: %s\n",
             editor_scroll(turn[0], turn[1], 0.0, turn[2]) ? "yes" : "no");
    ObsHeadlessDrawCallback draw =
        editing ? draw_edit : museum ? draw_museum : NULL;
    ok = frame + 1 == frames ? obs_headless_render_raw(output, draw, &museum)
                             : obs_headless_render_frame(draw, &museum);
    ObsGpuFrameProfile sample = {0};
    while (timed && !getenv("OBSIDIAN_GLASS") && obs_gpu_frame_profile_take(&sample)) /* the glass wants them */
      if (sample_count <= frames)
        memcpy(samples[sample_count++], sample.stage_ns, sizeof(*samples));
  }
  if (s_editor_frames) {
    qsort(s_editor_ms, s_editor_frames, sizeof(double), compare_double);
    printf("interface median %.3f ms of processor time\n",
           s_editor_ms[s_editor_frames / 2]);
  }
  ObsFieldGpuStats soft;
  obs_field_gpu_stats(&soft);
  if (soft.bricks)
    printf("field %u of %u bricks, %u not to be had, %.0f MB\n", soft.bricks, soft.room, soft.lost, (double)soft.bytes / 1e6);
  uint64_t *column = calloc(sample_count + 1, sizeof(*column));
  for (int stage = 0; column && stage < OBS_GPU_PROFILE_STAGE_COUNT; ++stage) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < sample_count; ++i)
      if (samples[i][stage])
        column[n++] = samples[i][stage];
    if (!n || strncmp(obs_gpu_profile_stage_name(stage), "hzb.", 4) == 0)
      continue;
    qsort(column, n, sizeof(*column), compare_u64);
    /* The quickest tenth is what it takes when nobody else has the GPU. */
    printf("gpu %-24s median %8.1f us max %8.1f us (%u/%u frames) alone %8.1f us\n",
           obs_gpu_profile_stage_name(stage), column[n / 2] / 1000.0,
           column[n - 1] / 1000.0, n, sample_count, column[n / 10] / 1000.0);
  }
  if (sound)
    fclose(sound);
  if (museum)
    printf("sound peak %.3f\n", (double)loudest);
  for (int i = 0; museum && i < OBS_FLUID_TANKS; ++i) {
    float ball[3] = {0}, unused;
    const bool there = obs_fluid_ball(i, ball, &unused);
    if (obs_fluid_tank(i))
      printf("tank %d: fill %.3f level %.3f speed %.3f ball %.3f thickness %g\n", i, (double)obs_fluid_tank(i)->fill,
             (double)obs_fluid_level(i), (double)obs_fluid_speed(i), there ? (double)ball[1] : -1.0,
             (double)obs_fluid_tank(i)->viscosity);
  }
  if (museum)
    obs_museum_shutdown();
  free(column);
  free(samples);
  obs_gpu_frame_profile_destroy();
  if (edit) {
    obs_monad_engine_stop();
    obs_editor_frames_shutdown();
    add_menu_cleanup();
    vertico_cleanup();
    editor_cleanup();
  }
  cleanup(&context);
  if (bake && ok && !obs_bake_write(bake)) {
    fprintf(stderr, "cannot write %s\n", bake);
    ok = false;
  }
  return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}
