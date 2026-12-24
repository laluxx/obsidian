/// world_inspector — sun, air, lens and picture settings of the whole scene
#include "world_inspector.h"
#include "camera.h"
#include "post.h"
#include "spatial.h"
#include "vulkan_setup.h"
#include <math.h>

/// Sections

static void sun_rows(EditorFields *f) {
  DirectionalLight *sun = &CTX_LIGHTING(&context)->sun;
  /* Angles of the sun itself; the light travels the other way. */
  vec3 d;
  glm_vec3_normalize_to(sun->direction, d);
  float height = glm_deg(asinf(glm_clamp(-d[1], -1.0f, 1.0f)));
  float compass = glm_deg(atan2f(-d[2], -d[0]));
  if (compass < 0.0f)
    compass += 360.0f;
  bool turned = editor_field_number(f, "Height", &height, 0.2f, 1.0f, 89.0f);
  turned |= editor_field_number(f, "Compass", &compass, 0.5f, 0.0f, 360.0f);
  if (turned) {
    const float h = glm_rad(height), c = glm_rad(compass);
    glm_vec3_copy((vec3){-cosf(h) * cosf(c), -sinf(h), -cosf(h) * sinf(c)},
                  sun->direction);
  }
  editor_field_color(f, "Colour", sun->color);
  editor_field_number(f, "Strength", &sun->color[3], 0.02f, 0.0f, 20.0f);
  editor_field_number(f, "Sun size", &shadowSettings.sun_angle_deg, 0.01f, 0.05f,
                      8.0f);
}

static void sky_rows(EditorFields *f) {
  LightingData *light = CTX_LIGHTING(&context);
  float sky = 1.0f - (light->skyShade[0] + light->skyShade[1] + light->skyShade[2]) / 3.0f;
  editor_field_switch(f, "Visible", &skyboxEnabled);
  editor_field_switch(f, "Lights the scene", &iblLightingEnabled);
  if (editor_field_number(f, "Daylight", &sky, 0.003f, 0.0f, 1.0f))
    for (int a = 0; a < 3; ++a)
      light->skyShade[a] = 1.0f - sky;
}

static void shadow_rows(EditorFields *f) {
  static const char *const quality[] = {"Even", "Contact soft"};
  editor_field_switch(f, "Cast", &shadowsEnabled);
  editor_field_choice(f, "Edges", &shadowSettings.quality, quality, 2);
  editor_field_number(f, "Reach (m)", &shadowSettings.max_distance, 0.5f, 5.0f,
                      1000.0f);
  editor_field_number(f, "Darkness", &shadowSettings.strength, 0.005f, 0.0f, 1.0f);
  editor_field_number(f, "Corners", &postSettings.occlusion, 0.005f, 0.0f, 1.0f);
}

static void air_rows(EditorFields *f) {
  editor_field_number(f, "Sun shafts", &postSettings.shafts, 0.01f, 0.0f, 4.0f);
  editor_field_number(f, "Dust", &postSettings.air_density, 0.0002f, 0.0f, 0.1f);
  editor_field_color(f, "Haze", postSettings.haze);
  editor_field_number(f, "Haze density", &postSettings.haze_density, 0.0001f, 0.0f,
                      0.05f);
  /* Heard rather than seen: how fast, how far and how brightly sound goes. */
  ObsAir air = obs_spatial_air();
  float damp = air.humidity * 100.0f;
  const bool warmer = editor_field_number(f, "Warmth (C)", &air.temperature, 0.1f,
                                          -30.0f, 50.0f);
  if (editor_field_number(f, "Humidity (%)", &damp, 0.25f, 0.0f, 100.0f) || warmer) {
    air.humidity = damp / 100.0f;
    obs_spatial_set_air(&air);
  }
}

static void lens_rows(EditorFields *f) {
  float opening = dofSettings.aperture * 1000.0f; /* millimetres */
  editor_field_number(f, "View angle", &camera.fov, 0.2f, 10.0f, 120.0f);
  editor_field_switch(f, "Depth of field", &dofSettings.enabled);
  editor_field_number(f, "Focus (m)", &dofSettings.focus_distance, 0.02f, 0.1f,
                      100.0f);
  if (editor_field_number(f, "Opening (mm)", &opening, 0.1f, 0.0f, 80.0f))
    dofSettings.aperture = opening / 1000.0f;
}

static void picture_rows(EditorFields *f) {
  static const char *const curves[] = {"ACES", "AgX"};
  int curve = postSettings.curve;
  if (editor_field_choice(f, "Film", &curve, curves, 2))
    postSettings.curve = (ObsToneCurve)curve;
  editor_field_number(f, "Exposure", &postSettings.exposure, 0.01f, 0.05f, 8.0f);
  editor_field_switch(f, "Adapts like an eye", &postSettings.auto_exposure);
  editor_field_number(f, "Saturation", &postSettings.saturation, 0.005f, 0.0f, 2.0f);
  editor_field_number(f, "Bloom", &postSettings.bloom, 0.001f, 0.0f, 0.5f);
  editor_field_number(f, "Vignette", &postSettings.vignette, 0.005f, 0.0f, 1.0f);
  editor_field_number(f, "Grain", &postSettings.grain, 0.0005f, 0.0f, 0.1f);
}

/// Public interface

void editor_world_inspector(EditorFields *f) {
  static const struct { const char *name; void (*rows)(EditorFields *); } sections[] = {
      {"Sun", sun_rows},     {"Sky", sky_rows},   {"Shadows", shadow_rows},
      {"Picture", picture_rows}, {"Lens", lens_rows}, {"Air", air_rows}};
  static bool open[] = {true, true, true, true, true, true};
  for (int i = 0; i < 6; ++i) {
    if (editor_field_section(f, sections[i].name, &open[i])) {
      sections[i].rows(f);
      f->row -= 6.0f;
    }
  }
}
