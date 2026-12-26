/// properties — everything editable, by name
//
// One table feeds the interface, Monad and whatever comes next: a new setting
// takes one row here to be shown, searched, scripted and reset.
#include "look.h"
#include "properties.h"
#include "scene_buffers.h"
#include "camera.h"
#include "editor_internal.h"
#include "cue.h"
#include "gizmo.h"
#include "grass.h"
#include "fluid.h"
#include "water.h"
#include "physics.h"
#include "post.h"
#include "spatial.h"
#include "transform_parts.h"
#include "vulkan_setup.h"

extern bool editor_show_bones;

/// Selected mesh

static Mesh *chosen(void) {
  const int index = editor.inspector.selected_mesh_index;
  return scene && index >= 0 && index < (int)scene->meshes.count
             ? &scene->meshes.items[index]
             : NULL;
}

static bool mesh_read(const ObsProperty *p, float v[4]) {
  const Mesh *m = chosen();
  if (!m)
    return false;
  const char *at = (const char *)m + p->offset;
  switch (p->kind) {
  case OBS_PROPERTY_SWITCH: v[0] = *(const bool *)at; break;
  case OBS_PROPERTY_WHOLE:
  case OBS_PROPERTY_CHOICE: v[0] = (float)*(const int *)at; break;
  case OBS_PROPERTY_VECTOR:
  case OBS_PROPERTY_COLOR: memcpy(v, at, 3 * sizeof(float)); v[3] = 1.0f; break;
  default: v[0] = *(const float *)at;
  }
  return true;
}

static bool mesh_store(const ObsProperty *p, const float v[4]) {
  Mesh *m = chosen();
  if (!m)
    return false;
  char *at = (char *)m + p->offset;
  switch (p->kind) {
  case OBS_PROPERTY_SWITCH: *(bool *)at = v[0] != 0.0f; break;
  case OBS_PROPERTY_WHOLE:
  case OBS_PROPERTY_CHOICE: *(int *)at = (int)lroundf(v[0]); break;
  case OBS_PROPERTY_VECTOR:
  case OBS_PROPERTY_COLOR: memcpy(at, v, 3 * sizeof(float)); break;
  default: *(float *)at = v[0];
  }
  return true;
}

static bool mesh_write(const ObsProperty *p, const float v[4]) {
  if (!mesh_store(p, v))
    return false;
  markMeshesSSBODirty(&context);
  return true;
}

static bool visible_write(const ObsProperty *p, const float v[4]) {
  if (!mesh_write(p, v))
    return false;
  const int32_t node =
      scene_tree_find_mesh(&scene->tree, editor.inspector.selected_mesh_index);
  if (node >= 0)
    scene->tree.nodes[node].visible = v[0] != 0.0f;
  return true;
}

static bool body_write(const ObsProperty *p, const float v[4]) {
  return mesh_store(p, v) && physics_rebuild_mesh(chosen());
}

static bool alpha_read(const ObsProperty *p, float v[4]) {
  (void)p;
  const Mesh *m = chosen();
  if (m)
    v[0] = m->baseColorFactor[3];
  return m != NULL;
}
static bool alpha_write(const ObsProperty *p, const float v[4]) {
  (void)p;
  Mesh *m = chosen();
  if (!m)
    return false;
  m->baseColorFactor[3] = v[0];
  markMeshesSSBODirty(&context);
  return true;
}

/// Its place

enum { PLACE, TURN, SIZE };

static bool transform_read(const ObsProperty *p, float v[4]) {
  mat4 local;
  vec3 parts[3];
  if (!chosen() || !editor_mesh_transform(local))
    return false;
  obs_transform_split(local, parts[PLACE], parts[TURN], parts[SIZE]);
  glm_vec3_copy(parts[p->offset], v);
  return true;
}

static bool transform_write(const ObsProperty *p, const float v[4]) {
  mat4 local;
  vec3 parts[3];
  if (!chosen() || !editor_mesh_transform(local))
    return false;
  obs_transform_split(local, parts[PLACE], parts[TURN], parts[SIZE]);
  for (int i = 0; i < 3; ++i) {
    parts[p->offset][i] = v[i];
    /* Nothing comes back from a size of zero. */
    if (p->offset == SIZE && fabsf(v[i]) < 1e-4f)
      parts[SIZE][i] = copysignf(1e-4f, v[i]);
  }
  obs_transform_join(parts[PLACE], parts[TURN], parts[SIZE], local);
  return editor_mesh_transform_set(local);
}

/// Its body, which only exists with a collider

static bool gravity_factor_read(const ObsProperty *p, float v[4]) {
  (void)p;
  return chosen() && physics_mesh_get_gravity_factor(chosen(), v);
}
static bool gravity_factor_write(const ObsProperty *p, const float v[4]) {
  (void)p;
  return chosen() && physics_mesh_set_gravity_factor(chosen(), v[0]);
}
static bool velocity_read(const ObsProperty *p, float v[4]) {
  return chosen() && physics_mesh_get_velocity(chosen(), p->offset, v);
}
static bool velocity_write(const ObsProperty *p, const float v[4]) {
  return chosen() && physics_mesh_set_velocity(chosen(), p->offset, v);
}
static bool sensor_read(const ObsProperty *p, float v[4]) {
  (void)p;
  bool on;
  if (!chosen() || !physics_mesh_is_sensor(chosen(), &on))
    return false;
  v[0] = on;
  return true;
}
static bool sensor_write(const ObsProperty *p, const float v[4]) {
  (void)p;
  return chosen() && physics_mesh_set_sensor(chosen(), v[0] != 0.0f);
}
static bool awake_read(const ObsProperty *p, float v[4]) {
  (void)p;
  bool on;
  if (!chosen() || !physics_mesh_is_active(chosen(), &on))
    return false;
  v[0] = on;
  return true;
}
static bool awake_write(const ObsProperty *p, const float v[4]) {
  (void)p;
  return chosen() && physics_mesh_set_active(chosen(), v[0] != 0.0f);
}
static bool quality_read(const ObsProperty *p, float v[4]) {
  (void)p;
  int quality;
  if (!chosen() || !physics_mesh_get_motion_quality(chosen(), &quality))
    return false;
  v[0] = (float)quality;
  return true;
}
static bool quality_write(const ObsProperty *p, const float v[4]) {
  (void)p;
  return chosen() && physics_mesh_set_motion_quality(chosen(), (int)v[0]);
}

/// Its morph targets

static bool morph_read(const ObsProperty *p, float v[4]) {
  const Mesh *m = chosen();
  if (!m || !m->morph_data || (int)p->offset >= m->morphCount)
    return false;
  v[0] = m->morph_data->weights[p->offset];
  return true;
}
static bool morph_write(const ObsProperty *p, const float v[4]) {
  Mesh *m = chosen();
  if (!m || !m->morph_data || (int)p->offset >= m->morphCount)
    return false;
  m->morph_data->weights[p->offset] = v[0];
  markMeshesSSBODirty(&context);
  return true;
}

/// Facts

static bool name_text(const ObsProperty *p, char *out, size_t size) {
  (void)p;
  const Mesh *m = chosen();
  return m && snprintf(out, size, "%s", m->name ? m->name : "Unnamed") >= 0;
}

/* 1234567 reads better as 1,234,567. */
static void grouped(char *out, size_t size, uint64_t n) {
  char plain[24];
  const int digits = snprintf(plain, sizeof(plain), "%llu", (unsigned long long)n);
  size_t used = 0;
  for (int i = 0; i < digits && used + 2 < size; ++i) {
    if (i && (digits - i) % 3 == 0)
      out[used++] = ',';
    out[used++] = plain[i];
  }
  out[used] = '\0';
}

static bool count_text(const ObsProperty *p, char *out, size_t size) {
  const Mesh *m = chosen();
  if (!m)
    return false;
  const int32_t n = *(const int32_t *)((const char *)m + p->offset);
  if (n < 0)
    snprintf(out, size, "None");
  else
    grouped(out, size, p->high > 0.0f ? (uint64_t)n / (uint64_t)p->high : (uint64_t)n);
  return true;
}

static bool memory_text(const ObsProperty *p, char *out, size_t size) {
  (void)p;
  const Mesh *m = chosen();
  if (!m)
    return false;
  const double bytes = (double)m->vertexCount * sizeof(Vertex) +
                       (double)m->indexCount * sizeof(uint32_t);
  if (bytes < 1024.0 * 1024.0)
    snprintf(out, size, "%.1f KiB", bytes / 1024.0);
  else
    snprintf(out, size, "%.2f MiB", bytes / (1024.0 * 1024.0));
  return true;
}

static bool size_text(const ObsProperty *p, char *out, size_t size) {
  (void)p;
  const Mesh *m = chosen();
  if (!m)
    return false;
  float s[3];
  for (int i = 0; i < 3; ++i)
    s[i] = (m->aabbMax[i] - m->aabbMin[i]) *
           glm_vec3_norm((vec3){m->model[i][0], m->model[i][1], m->model[i][2]});
  snprintf(out, size, "%.3g x %.3g x %.3g", (double)s[0], (double)s[1],
           (double)s[2]);
  return true;
}

enum { SCENE_MESHES, SCENE_TRIANGLES, SCENE_NODES, SCENE_MODELS };
static bool scene_text(const ObsProperty *p, char *out, size_t size) {
  if (!scene)
    return false;
  uint64_t n = 0;
  if (p->offset == SCENE_MESHES)
    n = scene->meshes.count;
  else if (p->offset == SCENE_NODES)
    n = (uint64_t)scene->tree.count;
  else if (p->offset == SCENE_MODELS)
    n = scene->gltf_instance_count;
  else
    for (size_t i = 0; i < scene->meshes.count; ++i)
      n += scene->meshes.items[i].indexCount / 3;
  grouped(out, size, n);
  return true;
}

/// The scene

static bool global_read(const ObsProperty *p, float v[4]) {
  switch (p->kind) {
  case OBS_PROPERTY_SWITCH: v[0] = *(const bool *)p->at; break;
  case OBS_PROPERTY_WHOLE:
  case OBS_PROPERTY_CHOICE: v[0] = (float)*(const int *)p->at; break;
  case OBS_PROPERTY_VECTOR:
  case OBS_PROPERTY_COLOR: memcpy(v, p->at, 3 * sizeof(float)); v[3] = 1.0f; break;
  default: v[0] = *(const float *)p->at;
  }
  return true;
}

static bool global_write(const ObsProperty *p, const float v[4]) {
  switch (p->kind) {
  case OBS_PROPERTY_SWITCH: *(bool *)p->at = v[0] != 0.0f; break;
  case OBS_PROPERTY_WHOLE:
  case OBS_PROPERTY_CHOICE: *(int *)p->at = (int)lroundf(v[0]); break;
  case OBS_PROPERTY_VECTOR:
  case OBS_PROPERTY_COLOR: memcpy(p->at, v, 3 * sizeof(float)); break;
  default: *(float *)p->at = v[0];
  }
  return true;
}

/* The light travels away from the sun; people think of where the sun is. */
static bool sun_angle(const ObsProperty *p, float v[4]) {
  vec3 d;
  glm_vec3_normalize_to(CTX_LIGHTING(&context)->sun.direction, d);
  if (p->offset == 0) {
    v[0] = glm_deg(asinf(glm_clamp(-d[1], -1.0f, 1.0f)));
  } else {
    v[0] = glm_deg(atan2f(-d[2], -d[0]));
    if (v[0] < 0.0f)
      v[0] += 360.0f;
  }
  return true;
}
static bool sun_angle_write(const ObsProperty *p, const float v[4]) {
  float angle[2];
  for (size_t i = 0; i < 2; ++i) {
    float now[4];
    (void)sun_angle(&(ObsProperty){.offset = i}, now);
    angle[i] = now[0];
  }
  angle[p->offset] = v[0];
  const float h = glm_rad(angle[0]), c = glm_rad(angle[1]);
  glm_vec3_copy((vec3){-cosf(h) * cosf(c), -sinf(h), -cosf(h) * sinf(c)},
                CTX_LIGHTING(&context)->sun.direction);
  return true;
}

/* These live in raw context storage, so their address is not a constant. */
enum { SUN_COLOR, SUN_STRENGTH, DAYLIGHT, AMBIENT };
static bool light_read(const ObsProperty *p, float v[4]) {
  const LightingData *l = CTX_LIGHTING(&context);
  switch (p->offset) {
  case SUN_COLOR: glm_vec3_copy((float *)l->sun.color, v); v[3] = 1.0f; break;
  case SUN_STRENGTH: v[0] = l->sun.color[3]; break;
  case AMBIENT: v[0] = l->ambientIntensity; break;
  default: v[0] = 1.0f - (l->skyShade[0] + l->skyShade[1] + l->skyShade[2]) / 3.0f;
  }
  return true;
}
static bool light_write(const ObsProperty *p, const float v[4]) {
  LightingData *l = CTX_LIGHTING(&context);
  switch (p->offset) {
  case SUN_COLOR: memcpy(l->sun.color, v, 3 * sizeof(float)); break;
  case SUN_STRENGTH: l->sun.color[3] = v[0]; break;
  case AMBIENT: l->ambientIntensity = v[0]; break;
  default: l->skyShade[0] = l->skyShade[1] = l->skyShade[2] = 1.0f - v[0];
  }
  return true;
}

static bool aperture_read(const ObsProperty *p, float v[4]) {
  (void)p;
  v[0] = dofSettings.aperture * 1000.0f;
  return true;
}
static bool aperture_write(const ObsProperty *p, const float v[4]) {
  (void)p;
  dofSettings.aperture = v[0] / 1000.0f;
  return true;
}

/* The water nearest to the camera: a pool's, or the sea's. */
static bool water_read(const ObsProperty *p, float v[4]) {
  const ObsWaterLook *look = obs_water_look_near(camera.position);
  if (!look)
    return false;
  memcpy(v, (const char *)look + p->offset,
         p->kind == OBS_PROPERTY_COLOR ? 3 * sizeof(float) : sizeof(float));
  if (p->kind == OBS_PROPERTY_COLOR)
    v[3] = 1.0f;
  return true;
}
static bool water_write(const ObsProperty *p, const float v[4]) {
  ObsWaterLook *look = obs_water_look_near(camera.position);
  if (look)
    memcpy((char *)look + p->offset, v,
           p->kind == OBS_PROPERTY_COLOR ? 3 * sizeof(float) : sizeof(float));
  return look != NULL;
}
/* Of the tank one stands at. */
static ObsFluidTank *tank_here(void) {
  ObsFluidTank *t = obs_fluid_tank_near(camera.position);
  return t && glm_vec3_distance(t->at, camera.position) < 14.0f ? t : NULL;
}
static size_t fluid_bytes(const ObsProperty *p) {
  return p->kind == OBS_PROPERTY_NUMBER ? sizeof(float) : 3 * sizeof(float);
}
static bool fluid_read(const ObsProperty *p, float v[4]) {
  const ObsFluidTank *t = tank_here();
  if (t)
    memcpy(v, (const char *)t + p->offset, fluid_bytes(p));
  if (p->kind == OBS_PROPERTY_COLOR)
    v[3] = 1.0f;
  return t != NULL;
}
static bool fluid_write(const ObsProperty *p, const float v[4]) {
  ObsFluidTank *t = tank_here();
  if (t)
    memcpy((char *)t + p->offset, v, fluid_bytes(p));
  return t != NULL;
}
static bool sea_read(const ObsProperty *p, float v[4]) {
  const ObsSea *sea = obs_water_sea();
  if (sea) {
    v[0] = *(const float *)((const char *)sea + p->offset);
    if (v[0] == 0.0f && p->offset == offsetof(ObsSea, height))
      v[0] = 1.0f;
    if (v[0] == 0.0f && p->offset == offsetof(ObsSea, choppiness))
      v[0] = 1.1f;
  }
  return sea != NULL;
}
static bool sea_write(const ObsProperty *p, const float v[4]) {
  if (!obs_water_sea())
    return false;
  ObsSea sea = *obs_water_sea();
  *(float *)((char *)&sea + p->offset) = v[0];
  obs_water_set_sea(&sea);
  return true;
}

static bool air_read(const ObsProperty *p, float v[4]) {
  const ObsAir air = obs_spatial_air();
  v[0] = p->offset ? air.humidity * 100.0f : air.temperature;
  return true;
}
static bool air_write(const ObsProperty *p, const float v[4]) {
  ObsAir air = obs_spatial_air();
  if (p->offset)
    air.humidity = v[0] / 100.0f;
  else
    air.temperature = v[0];
  obs_spatial_set_air(&air);
  return true;
}

static bool camera_write(const ObsProperty *p, const float v[4]) {
  if (p->at == camera.look_at)
    camera_set_look_at(&camera, (vec3){v[0], v[1], v[2]});
  else
    (void)global_write(p, v);
  camera_update(&camera);
  (void)obs_scene_buffer_capture_camera(obs_scene_buffer_current());
  return true;
}

static bool gravity_read(const ObsProperty *p, float v[4]) {
  (void)p;
  return physics_get_gravity(v);
}
static bool gravity_write(const ObsProperty *p, const float v[4]) {
  (void)p;
  return physics_set_gravity(v);
}

/// Table

#define NUMBER OBS_PROPERTY_NUMBER
#define WHOLE OBS_PROPERTY_WHOLE
#define SWITCH OBS_PROPERTY_SWITCH
#define CHOICE OBS_PROPERTY_CHOICE
#define COLOR OBS_PROPERTY_COLOR
#define VECTOR OBS_PROPERTY_VECTOR
#define TEXT OBS_PROPERTY_TEXT

#define MESH(id, label, kind, field, low, high, speed, ...)                    \
  {"mesh." id, label, kind, low, high, speed, .read = mesh_read,               \
   .write = mesh_write, .offset = offsetof(Mesh, field), __VA_ARGS__}
#define BODY(id, label, kind, field, low, high, speed, ...)                    \
  {"mesh." id, label, kind, low, high, speed, .read = mesh_read,               \
   .write = body_write, .offset = offsetof(Mesh, field), __VA_ARGS__}
#define FACT(id, label, field, per)                                            \
  {"mesh." id, label, TEXT, .high = per, .text = count_text,                   \
   .offset = offsetof(Mesh, field)}
#define GLOBAL(id, label, kind, place, low, high, speed, ...)                  \
  {id, label, kind, low, high, speed, .read = global_read,                     \
   .write = global_write, .at = place, __VA_ARGS__}
#define VIA(id, label, kind, get, set, which, low, high, speed, ...)           \
  {id, label, kind, low, high, speed, .read = get, .write = set,               \
   .offset = which, __VA_ARGS__}

static const ObsProperty s_table[] = {
    {"mesh.name", "Name", TEXT, .text = name_text},
    VIA("mesh.position", "Position", VECTOR, transform_read, transform_write, PLACE, 0, 0, 0.05f),
    VIA("mesh.rotation", "Rotation", VECTOR, transform_read, transform_write, TURN, 0, 0, 0.5f),
    VIA("mesh.scale", "Scale", VECTOR, transform_read, transform_write, SIZE, 0, 0, 0.02f),

    MESH("color", "Colour", COLOR, baseColorFactor, 0, 1, 0),
    VIA("mesh.opacity", "Opacity", NUMBER, alpha_read, alpha_write, 0, 0, 1, 0.005f),
    MESH("metallic", "Metallic", NUMBER, metallicFactor, 0, 1, 0.005f),
    MESH("roughness", "Roughness", NUMBER, roughnessFactor, 0, 1, 0.005f),
    MESH("lacquer", "Lacquer", NUMBER, clearcoat, 0, 1, 0.005f),
    MESH("brushed", "Brushed", NUMBER, anisotropy, 0, 1, 0.005f),
    MESH("translucent", "Light through it", NUMBER, translucency, 0, 1, 0.005f),
    MESH("glow", "Glow", COLOR, emissiveFactor, 0, 1, 0),
    MESH("glow-strength", "Glow strength", NUMBER, emissiveStrength, 0, 1e6f, 0.1f),
    MESH("transmission", "See-through", NUMBER, transmissionFactor, 0, 1, 0.005f),
    MESH("ior", "Bends light (IOR)", NUMBER, ior, 1, 3, 0.005f),
    MESH("thickness", "Thickness", NUMBER, thicknessFactor, 0, 100, 0.01f),
    MESH("tint", "Tint inside", COLOR, attenuationColor, 0, 1, 0),
    MESH("tint-distance", "Tint distance", NUMBER, attenuationDistance, 0.001f, 1e5f, 0.05f),
    MESH("dispersion", "Rainbow edges", NUMBER, dispersion, 0, 5, 0.01f),
    MESH("crevices", "Crevice map", NUMBER, aoStrength, 0, 1, 0.005f),

    {"mesh.visible", "Visible", SWITCH, .read = mesh_read, .write = visible_write,
     .offset = offsetof(Mesh, visible)},
    MESH("unlit", "Ignores light", SWITCH, is_unlit, 0, 0, 0),
    MESH("wireframe", "Wireframe", SWITCH, wireframe, 0, 0, 0),
    MESH("shading", "Shading", CHOICE, matcap_mode, 0, 2, 0, .choices = "Real|Studio|Normals"),
    MESH("alpha-mode", "Edges", CHOICE, alpha_mode, 0, 2, 0, .choices = "Solid|Cut|Blend"),
    MESH("alpha-cutoff", "Cut below", NUMBER, alpha_cutoff, 0, 1, 0.005f),

    BODY("collider", "Shape", CHOICE, collider_type, 0, 6, 0,
         .choices = "None|Box|Ball|Pill|Drum|Hull|Exact"),
    BODY("mass", "Mass (kg)", NUMBER, mass, 0, 1e5f, 0.5f),
    BODY("friction", "Friction", NUMBER, friction, 0, 1, 0.005f),
    BODY("bounce", "Bounce", NUMBER, restitution, 0, 1, 0.005f),
    MESH("toughness", "Breaks at (J)", NUMBER, toughness, 0, 1e6f, 1.0f),
    VIA("mesh.gravity", "Feels gravity", NUMBER, gravity_factor_read, gravity_factor_write, 0, -10, 10, 0.01f),
    VIA("mesh.velocity", "Velocity", VECTOR, velocity_read, velocity_write, 0, 0, 0, 0.05f),
    VIA("mesh.spin", "Spin", VECTOR, velocity_read, velocity_write, 1, 0, 0, 0.05f),
    VIA("mesh.sensor", "Only senses", SWITCH, sensor_read, sensor_write, 0, 0, 0, 0),
    VIA("mesh.awake", "Awake", SWITCH, awake_read, awake_write, 0, 0, 0, 0),
    VIA("mesh.motion", "Motion", CHOICE, quality_read, quality_write, 0, 0, 1, 0, .choices = "Steps|Continuous"),

    VIA("mesh.morph-1", "Shape 1", NUMBER, morph_read, morph_write, 0, 0, 1, 0.005f),
    VIA("mesh.morph-2", "Shape 2", NUMBER, morph_read, morph_write, 1, 0, 1, 0.005f),
    VIA("mesh.morph-3", "Shape 3", NUMBER, morph_read, morph_write, 2, 0, 1, 0.005f),
    VIA("mesh.morph-4", "Shape 4", NUMBER, morph_read, morph_write, 3, 0, 1, 0.005f),
    VIA("mesh.morph-5", "Shape 5", NUMBER, morph_read, morph_write, 4, 0, 1, 0.005f),
    VIA("mesh.morph-6", "Shape 6", NUMBER, morph_read, morph_write, 5, 0, 1, 0.005f),
    VIA("mesh.morph-7", "Shape 7", NUMBER, morph_read, morph_write, 6, 0, 1, 0.005f),
    VIA("mesh.morph-8", "Shape 8", NUMBER, morph_read, morph_write, 7, 0, 1, 0.005f),

    FACT("triangles", "Triangles", indexCount, 3),
    FACT("vertices", "Vertices", vertexCount, 0),
    FACT("meshlets", "Meshlets", meshletCount, 0),
    FACT("joints", "Joints", jointCount, 0),
    FACT("morphs", "Morph targets", morphCount, 0),
    FACT("material-index", "Material slot", materialIndex, 0),
    {"mesh.memory", "Geometry memory", TEXT, .text = memory_text},
    {"mesh.size", "Size (m)", TEXT, .text = size_text},

    VIA("sun.height", "Height", NUMBER, sun_angle, sun_angle_write, 0, 1, 89, 0.2f),
    VIA("sun.compass", "Compass", NUMBER, sun_angle, sun_angle_write, 1, 0, 360, 0.5f),
    VIA("sun.color", "Colour", COLOR, light_read, light_write, SUN_COLOR, 0, 1, 0),
    VIA("sun.strength", "Strength", NUMBER, light_read, light_write, SUN_STRENGTH, 0, 20, 0.02f),
    GLOBAL("sun.size", "Apparent size", NUMBER, &shadowSettings.sun_angle_deg, 0.05f, 8, 0.01f),

    GLOBAL("sky.visible", "Visible", SWITCH, &skyboxEnabled, 0, 0, 0),
    GLOBAL("sky.lights", "Gives light", SWITCH, &iblLightingEnabled, 0, 0, 0),
    VIA("sky.daylight", "Daylight", NUMBER, light_read, light_write, DAYLIGHT, 0, 1, 0.003f),
    VIA("sky.ambient", "Even light", NUMBER, light_read, light_write, AMBIENT, 0, 2, 0.005f),

    GLOBAL("shadow.cast", "Cast", SWITCH, &shadowsEnabled, 0, 0, 0),
    GLOBAL("shadow.edges", "Edges", CHOICE, &shadowSettings.quality, 0, 1, 0, .choices = "Even|Contact"),
    GLOBAL("shadow.reach", "Reach (m)", NUMBER, &shadowSettings.max_distance, 5, 1000, 0.5f),
    GLOBAL("shadow.darkness", "Darkness", NUMBER, &shadowSettings.strength, 0, 1, 0.005f),
    GLOBAL("shadow.near-detail", "Detail up close", NUMBER, &shadowSettings.split_lambda, 0, 1, 0.005f),
    GLOBAL("shadow.corners", "Corners", NUMBER, &postSettings.occlusion, 0, 1, 0.005f),

    GLOBAL("picture.film", "Film", CHOICE, &postSettings.curve, 0, 1, 0, .choices = "ACES|AgX"),
    GLOBAL("picture.exposure", "Exposure", NUMBER, &postSettings.exposure, 0.05f, 8, 0.01f),
    GLOBAL("picture.adapts", "Adapts like an eye", SWITCH, &postSettings.auto_exposure, 0, 0, 0),
    GLOBAL("picture.saturation", "Saturation", NUMBER, &postSettings.saturation, 0, 2, 0.005f),
    GLOBAL("picture.bloom", "Bloom", NUMBER, &postSettings.bloom, 0, 0.5f, 0.001f),
    GLOBAL("picture.vignette", "Vignette", NUMBER, &postSettings.vignette, 0, 1, 0.005f),
    GLOBAL("picture.paint", "Brush strokes", NUMBER, &postSettings.paint, 0, 1, 0.005f),
    GLOBAL("picture.toning", "Toning", NUMBER, &postSettings.toning, 0, 1, 0.005f),
    GLOBAL("picture.shadows", "Tone of shadows", COLOR, postSettings.dark, 0, 1, 0),
    GLOBAL("picture.lights", "Tone of lights", COLOR, postSettings.bright, 0, 1, 0),
    GLOBAL("picture.grain", "Grain", NUMBER, &postSettings.grain, 0, 0.1f, 0.0005f),

    GLOBAL("look.exposure", "Brighter (stops)", NUMBER, &obsLook.exposure, -4, 4, 0.01f),
    GLOBAL("look.contrast", "Contrast", NUMBER, &obsLook.contrast, -1, 1, 0.005f),
    GLOBAL("look.saturation", "Colour", NUMBER, &obsLook.saturation, -1, 1, 0.005f),
    GLOBAL("look.lift", "Grey blacks", NUMBER, &obsLook.lift, 0, 0.5f, 0.002f),
    GLOBAL("look.warmth", "Warmth", NUMBER, &obsLook.warmth, -1, 1, 0.005f),
    GLOBAL("look.tint", "Magenta or green", NUMBER, &obsLook.tint, -1, 1, 0.005f),
    GLOBAL("look.mono", "Black and white", NUMBER, &obsLook.mono, 0, 1, 0.005f),
    GLOBAL("look.weights", "Weight of colours", VECTOR, obsLook.weights, -2, 2, 0.01f),
    GLOBAL("look.toning", "Toning", NUMBER, &obsLook.toning, 0, 1, 0.005f),
    GLOBAL("look.shadows", "Tone of shadows", COLOR, obsLook.dark, 0, 1, 0),
    GLOBAL("look.lights", "Tone of lights", COLOR, obsLook.bright, 0, 1, 0),
    GLOBAL("look.bloom", "Glow", NUMBER, &obsLook.bloom, 0, 0.5f, 0.002f),
    GLOBAL("look.vignette", "Dark corners", NUMBER, &obsLook.vignette, 0, 2, 0.01f),
    GLOBAL("look.grain", "Grain", NUMBER, &obsLook.grain, 0, 0.1f, 0.0005f),
    GLOBAL("look.paint", "Brush strokes", NUMBER, &obsLook.paint, 0, 1, 0.005f),
    GLOBAL("look.fringe", "Colours apart", NUMBER, &obsLook.fringe, 0, 2, 0.01f),
    GLOBAL("look.bulge", "Round glass", NUMBER, &obsLook.bulge, 0, 0.3f, 0.001f),
    GLOBAL("look.lines", "Drawn lines", NUMBER, &obsLook.lines, 0, 1, 0.005f),
    GLOBAL("look.ink", "Ink", COLOR, obsLook.ink, 0, 1, 0),
    GLOBAL("look.sheet", "Paper instead of colour", NUMBER, &obsLook.sheet, 0, 1, 0.005f),
    GLOBAL("look.paper", "Paper", COLOR, obsLook.paper, 0, 1, 0),
    GLOBAL("look.flat", "Few tones", NUMBER, &obsLook.flat, 0, 1, 0.005f),
    GLOBAL("look.dots", "Printed dots", NUMBER, &obsLook.dots, 0, 1, 0.005f),
    GLOBAL("look.hatch", "Pencil strokes", NUMBER, &obsLook.hatch, 0, 1, 0.005f),
    GLOBAL("look.scan", "Scan lines", NUMBER, &obsLook.scan, 0, 1, 0.005f),
    GLOBAL("look.pixel", "Large pixels", NUMBER, &obsLook.pixel, 0, 16, 0.05f),
    GLOBAL("look.tape", "Worn tape", NUMBER, &obsLook.tape, 0, 1, 0.005f),
    GLOBAL("look.flicker", "Flicker", NUMBER, &obsLook.flicker, 0, 1, 0.005f),
    GLOBAL("look.bars", "Black bars", NUMBER, &obsLook.bars, 0, 1, 0.005f),
    GLOBAL("look.ramp", "Colours of its own", NUMBER, &obsLook.ramp, 0, 1, 0.005f),
    GLOBAL("look.steps", "In steps", NUMBER, &obsLook.steps, 0, 1, 0.005f),
    GLOBAL("look.stop-1", "Black becomes", COLOR, obsLook.stops[0], 0, 1, 0),
    GLOBAL("look.stop-2", "Dark becomes", COLOR, obsLook.stops[1], 0, 1, 0),
    GLOBAL("look.stop-3", "Grey becomes", COLOR, obsLook.stops[2], 0, 1, 0),
    GLOBAL("look.stop-4", "Light becomes", COLOR, obsLook.stops[3], 0, 1, 0),
    GLOBAL("look.stop-5", "White becomes", COLOR, obsLook.stops[4], 0, 1, 0),

    {"camera.position", "Position", VECTOR, 0, 0, 0.05f, .read = global_read, .write = camera_write, .at = camera.position},
    {"camera.target", "Looks at", VECTOR, 0, 0, 0.05f, .read = global_read, .write = camera_write, .at = camera.look_at},
    {"camera.angle", "View angle", NUMBER, 1, 120, 0.2f, .read = global_read, .write = camera_write, .at = &camera.fov},
    {"camera.near", "Starts at (m)", NUMBER, 0.001f, 10, 0.001f, .read = global_read, .write = camera_write, .at = &camera.near_plane},
    {"camera.far", "Ends at (m)", NUMBER, 10, 1e5f, 5, .read = global_read, .write = camera_write, .at = &camera.far_plane},
    GLOBAL("camera.speed", "Flying speed", NUMBER, &camera.movement_speed, 0, 200, 0.05f),
    GLOBAL("camera.sensitivity", "Mouse speed", NUMBER, &camera.mouse_sensitivity, 0, 2, 0.001f),
    GLOBAL("camera.glide", "Glides to views", SWITCH, &smooth_camera_snap, 0, 0, 0),
    GLOBAL("lens.blur", "Depth of field", SWITCH, &dofSettings.enabled, 0, 0, 0),
    GLOBAL("lens.focus", "Focus (m)", NUMBER, &dofSettings.focus_distance, 0.1f, 100, 0.02f),
    VIA("lens.opening", "Opening (mm)", NUMBER, aperture_read, aperture_write, 0, 0, 80, 0.1f),
    GLOBAL("lens.max-blur", "Most blur", NUMBER, &dofSettings.max_blur, 0, 0.1f, 0.0002f),

    GLOBAL("air.shafts", "Sun shafts", NUMBER, &postSettings.shafts, 0, 4, 0.01f),
    GLOBAL("air.dust", "Dust", NUMBER, &postSettings.air_density, 0, 0.1f, 0.0002f),
    GLOBAL("air.haze", "Haze", COLOR, postSettings.haze, 0, 1, 0),
    GLOBAL("air.haze-density", "Haze density", NUMBER, &postSettings.haze_density, 0, 0.05f, 0.0001f),
    VIA("air.warmth", "Warmth (C)", NUMBER, air_read, air_write, 0, -30, 50, 0.1f),
    VIA("air.humidity", "Humidity (%)", NUMBER, air_read, air_write, 1, 0, 100, 0.25f),
    VIA("world.gravity", "Gravity", VECTOR, gravity_read, gravity_write, 0, 0, 0, 0.05f),
    GLOBAL("world.grass", "Grass", SWITCH, &grassEnabled, 0, 0, 0),
#define WATER(id, label, kind, field, high, speed)                             \
  VIA("water." id, label, kind, water_read, water_write, offsetof(ObsWaterLook, field), 0, high, speed)
#define FLUID(id, label, kind, field, high, speed)                             \
  VIA("fluid." id, label, kind, fluid_read, fluid_write, offsetof(ObsFluidTank, field), 0, high, speed)
#define SEA(id, label, field, low, high, speed)                                \
  VIA("sea." id, label, NUMBER, sea_read, sea_write, offsetof(ObsSea, field), low, high, speed)
    GLOBAL("water.visible", "Water", SWITCH, &waterEnabled, 0, 0, 0),
    WATER("swallows", "Swallows (1/m)", COLOR, absorb, 1, 0),
    WATER("glow", "Glow of the depth", COLOR, scatter, 1, 0),
    WATER("murk", "Murk (1/m)", NUMBER, murk, 2, 0.005f),
    WATER("ripples", "Ripples", NUMBER, ripples, 1, 0.005f),
    WATER("roughness", "Roughness", NUMBER, roughness, 0.6f, 0.002f),
    WATER("foam", "Foam", NUMBER, foam, 3, 0.01f),
    WATER("rain", "Rain on it", NUMBER, rain, 1, 0.005f),
    FLUID("thickness", "Thickness (m2/s)", NUMBER, viscosity, 0.2f, 0.0005f),
    FLUID("density", "Weight (kg/m3)", NUMBER, density, 20000, 10),
    FLUID("fill", "Filled", NUMBER, fill, 0.45f, 0.002f),
    FLUID("pump", "Pump", NUMBER, pour, 1, 0.005f),
    FLUID("swallows", "Swallows (1/m)", VECTOR, absorb, 40, 0.05f),
    FLUID("glow", "Colour of its body", COLOR, scatter, 1, 0),
    FLUID("light", "Light behind it", COLOR, panel, 1, 0),
    SEA("wind", "Wind (m/s)", wind, 0.5f, 28, 0.05f),
    SEA("height", "Height of the waves", height, 0.05f, 3, 0.01f),
    SEA("choppiness", "Sharp crests", choppiness, 0.05f, 2, 0.01f),
    SEA("level", "Sea level", level, -8, 8, 0.02f),

    GLOBAL("editor.snap", "Snap to steps", SWITCH, &gizmo.snap, 0, 0, 0),
    GLOBAL("editor.ground", "Stand on the ground", SWITCH, &gizmo.ground, 0, 0, 0),
    GLOBAL("editor.gizmo-own-axes", "Along its own axes", SWITCH, &gizmo.own_axes, 0, 0, 0),
    GLOBAL("editor.gizmo-plain", "Plain handles", SWITCH, &gizmo.plain, 0, 0, 0),
    GLOBAL("editor.sounds", "Small sounds", SWITCH, &obsCueOn, 0, 0, 0),
    GLOBAL("editor.bones", "Show bones", SWITCH, &editor_show_bones, 0, 0, 0),
    GLOBAL("editor.bounds", "Show bounds", SWITCH, &editor.inspector.show_aabb, 0, 0, 0),
    GLOBAL("editor.bounds-lines", "Whole edges", SWITCH, &editor.inspector.aabb_full_lines, 0, 0, 0),
    GLOBAL("editor.bounds-match", "In its own colour", SWITCH, &editor.inspector.aabb_use_mesh_color, 0, 0, 0),
    GLOBAL("editor.bounds-color", "Colour", COLOR, editor.inspector.aabb_color, 0, 1, 0),
    GLOBAL("render.culling-frozen", "Freeze culling", SWITCH, &cullingFrozen, 0, 0, 0),

    {"scene.meshes", "Meshes", TEXT, .text = scene_text, .offset = SCENE_MESHES},
    {"scene.triangles", "Triangles", TEXT, .text = scene_text, .offset = SCENE_TRIANGLES},
    {"scene.models", "Models", TEXT, .text = scene_text, .offset = SCENE_MODELS},
    {"scene.nodes", "Nodes", TEXT, .text = scene_text, .offset = SCENE_NODES},
};
#define COUNT (sizeof(s_table) / sizeof(s_table[0]))

/* What the scene's own were at first sight, for putting them back. */
static struct {
  bool known;
  float value[4];
} s_first[COUNT];

/// Public interface

size_t obs_property_count(void) { return COUNT; }
const ObsProperty *obs_property_at(size_t index) {
  return index < COUNT ? &s_table[index] : NULL;
}

const ObsProperty *obs_property_find(const char *name) {
  for (size_t i = 0; name && i < COUNT; ++i)
    if (strcmp(s_table[i].name, name) == 0)
      return &s_table[i];
  return NULL;
}

static size_t parts_of(const ObsProperty *p) {
  return p->kind == COLOR || p->kind == VECTOR ? 3 : 1;
}
static bool of_mesh(const ObsProperty *p) {
  return strncmp(p->name, "mesh.", 5) == 0;
}

bool obs_property_read(const ObsProperty *p, float value[4]) {
  if (!p || !p->read || !p->read(p, value))
    return false;
  const size_t i = (size_t)(p - s_table);
  if (!of_mesh(p) && !s_first[i].known) {
    s_first[i].known = true;
    memcpy(s_first[i].value, value, parts_of(p) * sizeof(float));
  }
  return true;
}

bool obs_property_write(const ObsProperty *p, const float value[4]) {
  float now[4], next[4] = {0.0f, 0.0f, 0.0f, 1.0f};
  if (!p || !p->write || !obs_property_read(p, now))
    return false;
  for (size_t i = 0; i < parts_of(p); ++i) {
    if (!isfinite(value[i]))
      return false;
    next[i] = value[i];
    if (p->high > p->low && p->kind != COLOR)
      next[i] = clampf(value[i], p->low, p->high);
    else if (p->kind == COLOR)
      next[i] = fmaxf(value[i], 0.0f); /* light may be brighter than white */
  }
  return p->write(p, next);
}

bool obs_property_text(const ObsProperty *p, char *out, size_t size) {
  if (!p || !size)
    return false;
  if (p->text)
    return p->text(p, out, size);
  float v[4];
  if (!obs_property_read(p, v))
    return false;
  if (p->kind == SWITCH) {
    snprintf(out, size, "%s", v[0] != 0.0f ? "On" : "Off");
  } else if (p->kind == CHOICE) {
    const char *at = p->choices;
    for (int i = (int)v[0]; i > 0 && at; --i)
      at = (at = strchr(at, '|')) ? at + 1 : NULL;
    snprintf(out, size, "%.*s", at ? (int)strcspn(at, "|") : 0, at ? at : "");
  } else if (parts_of(p) == 3) {
    snprintf(out, size, "%.4g %.4g %.4g", (double)v[0], (double)v[1], (double)v[2]);
  } else {
    snprintf(out, size, "%.4g", (double)v[0]);
  }
  return true;
}

bool obs_property_changed(const ObsProperty *p) {
  float v[4];
  if (!p || of_mesh(p) || !obs_property_read(p, v))
    return false;
  const float *first = s_first[p - s_table].value;
  for (size_t i = 0; i < parts_of(p); ++i)
    if (fabsf(v[i] - first[i]) > 1e-5f * fmaxf(1.0f, fabsf(first[i])))
      return true;
  return false;
}

void obs_property_reset(const ObsProperty *p) {
  if (p && !of_mesh(p) && s_first[p - s_table].known)
    (void)obs_property_write(p, s_first[p - s_table].value);
}
