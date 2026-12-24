/// gltf_average — what a model is made of on the whole
#include "gltf_average.h"
#include "cgltf.h"
#include "stb_image.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SAMPLES 4096

static float linear(float c) {
  return c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f);
}

/* Mean of a few thousand texels; ones where there is nothing to read. */
static void average_texture(const cgltf_texture *texture, const char *path,
                            bool srgb, float mean[3]) {
  mean[0] = mean[1] = mean[2] = 1.0f;
  const cgltf_image *image = texture ? texture->image : NULL;
  if (!image)
    return;
  int w = 0, h = 0, n = 0;
  uint8_t *pixels = NULL;
  if (image->buffer_view) {
    const uint8_t *data = cgltf_buffer_view_data(image->buffer_view);
    if (data && image->buffer_view->size < (1u << 30))
      pixels = stbi_load_from_memory(data, (int)image->buffer_view->size, &w, &h, &n, 3);
  } else if (image->uri && strncmp(image->uri, "data:", 5)) {
    char file[1024], name[512];
    snprintf(name, sizeof(name), "%s", image->uri);
    cgltf_decode_uri(name);
    const char *slash = strrchr(path, '/');
    const int folder = slash ? (int)(slash - path) + 1 : 0;
    if (snprintf(file, sizeof(file), "%.*s%s", folder, path, name) < (int)sizeof(file))
      pixels = stbi_load(file, &w, &h, &n, 3);
  }
  if (!pixels)
    return;
  double sum[3] = {0};
  const size_t count = (size_t)w * (size_t)h;
  for (size_t i = 0; i < SAMPLES; ++i) {
    /* A stride coprime with any width walks over the whole picture. */
    const uint8_t *p = pixels + 3 * ((i * 2654435761u) % count);
    for (int c = 0; c < 3; ++c)
      sum[c] += srgb ? linear((float)p[c] / 255.0f) : (float)p[c] / 255.0f;
  }
  for (int c = 0; c < 3; ++c)
    mean[c] = (float)(sum[c] / SAMPLES);
  stbi_image_free(pixels);
}

bool obs_gltf_average(const char *path, ObsGltfAverage *average) {
  cgltf_options options = {0};
  cgltf_data *data = NULL;
  if (cgltf_parse_file(&options, path, &data) != cgltf_result_success)
    return false;
  *average = (ObsGltfAverage){.ior = 0.0f};
  float *share = calloc(data->materials_count + 1, sizeof(*share));
  bool ok = share && cgltf_load_buffers(&options, data, path) == cgltf_result_success;
  float total = 0.0f;
  for (cgltf_size m = 0; ok && m < data->meshes_count; ++m)
    for (cgltf_size p = 0; p < data->meshes[m].primitives_count; ++p) {
      const cgltf_primitive *prim = &data->meshes[m].primitives[p];
      if (prim->material && prim->indices) {
        share[cgltf_material_index(data, prim->material)] += (float)prim->indices->count;
        total += (float)prim->indices->count;
      }
    }
  ok = ok && total > 0.0f;
  for (cgltf_size i = 0; ok && i < data->materials_count; ++i) {
    const cgltf_material *m = &data->materials[i];
    const cgltf_pbr_metallic_roughness *pbr = &m->pbr_metallic_roughness;
    const float weight = share[i] / total;
    if (weight < 0.02f) { /* a screw does not decide how a car sounds */
      total -= share[i];
      continue;
    }
    float color[3], maps[3];
    average_texture(pbr->base_color_texture.texture, path, true, color);
    average_texture(pbr->metallic_roughness_texture.texture, path, false, maps);
    for (int c = 0; c < 3; ++c)
      average->color[c] += weight * color[c] * pbr->base_color_factor[c];
    average->roughness += weight * maps[1] * pbr->roughness_factor;
    average->metallic += weight * maps[2] * pbr->metallic_factor;
    if (m->has_transmission)
      average->transmission += weight * m->transmission.transmission_factor;
    average->ior += weight * (m->has_ior ? m->ior.ior : 1.5f);
  }
  free(share);
  cgltf_free(data);
  return ok;
}
