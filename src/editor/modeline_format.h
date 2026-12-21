#ifndef OBSIDIAN_EDITOR_MODELINE_FORMAT_H
#define OBSIDIAN_EDITOR_MODELINE_FORMAT_H

#include <stdbool.h>
#include <stddef.h>

typedef enum {
  OBS_MODELINE_SPAN_FPS,
  OBS_MODELINE_SPAN_ERROR,
  OBS_MODELINE_SPAN_ACCENT,
  OBS_MODELINE_SPAN_COUNT,
  OBS_MODELINE_SPAN_SUCCESS,
  OBS_MODELINE_SPAN_WARNING
} ObsModelineSpanStyle;

typedef struct {
  size_t start;
  size_t end;
  ObsModelineSpanStyle style;
} ObsModelineSpan;

typedef struct {
  const char *name;
  const char *path;
  const char *asset_status;
  size_t mesh_count;
  size_t triangle_count;
  size_t instance_count;
  int selected_mesh;
  float fps;
  bool asset_failed;
  bool asset_loading;
} ObsModelineMetrics;

bool obs_modeline_format(const char *format, const ObsModelineMetrics *metrics,
                         char *output, size_t capacity, ObsModelineSpan *spans,
                         size_t span_capacity, size_t *span_count);

#endif
