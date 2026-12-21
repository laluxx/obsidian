#include "modeline_format.h"

#include <stdio.h>
#include <string.h>

static void append(char *output, size_t capacity, size_t *length,
                   const char *text) {
  if (!text || *length >= capacity - 1)
    return;
  const size_t available = capacity - *length - 1;
  size_t count = strlen(text);
  if (count > available)
    count = available;
  memcpy(output + *length, text, count);
  *length += count;
  output[*length] = '\0';
}

bool obs_modeline_format(const char *format, const ObsModelineMetrics *metrics,
                         char *output, size_t capacity, ObsModelineSpan *spans,
                         size_t span_capacity, size_t *span_count) {
  if (!format || !metrics || !output || capacity == 0 || !span_count ||
      (span_capacity && !spans))
    return false;
  *span_count = 0;
  output[0] = '\0';
  size_t length = 0;
  for (size_t i = 0; format[i] && length + 1 < capacity;) {
    if (format[i] != '%') {
      const char ch[] = {format[i++], '\0'};
      append(output, capacity, &length, ch);
      continue;
    }
    ++i;
    if (!format[i])
      break;
    bool leading_dash = false;
    if (format[i] == '-') {
      leading_dash = true;
      ++i;
    }
    unsigned width = 0;
    while (format[i] >= '0' && format[i] <= '9') {
      const unsigned digit = (unsigned)(format[i++] - '0');
      width = width >= 65 ? 65 : width * 10 + digit;
      if (width > 64)
        width = 65;
    }
    if (leading_dash) {
      const unsigned count = width ? width : 10;
      for (unsigned j = 0; j < count && length + 1 < capacity; ++j)
        append(output, capacity, &length, "-");
      continue;
    }
    char value[128] = "";
    ObsModelineSpanStyle style = OBS_MODELINE_SPAN_FPS;
    bool has_style = false;
    const bool fps =
        format[i] == 'f' && format[i + 1] == 'p' && format[i + 2] == 's';
    if (fps) {
      snprintf(value, sizeof(value), "%.0f", metrics->fps);
      has_style = true;
      i += 3;
    } else {
      switch (format[i]) {
      case '%':
        snprintf(value, sizeof(value), "%%");
        break;
      case 'b':
        snprintf(value, sizeof(value), "%s",
                 metrics->name ? metrics->name : "");
        style = OBS_MODELINE_SPAN_ACCENT;
        has_style = true;
        break;
      case 'f': {
        const char *path = metrics->path ? metrics->path : "";
        const char *base = strrchr(path, '/');
        snprintf(value, sizeof(value), "%s",
                 base
                     ? base + 1
                     : (path[0] ? path : (metrics->name ? metrics->name : "")));
        break;
      }
      case 'm':
        snprintf(value, sizeof(value), "%zu", metrics->mesh_count);
        style = OBS_MODELINE_SPAN_COUNT;
        has_style = true;
        break;
      case 't':
        snprintf(value, sizeof(value), "%zu", metrics->triangle_count);
        style = OBS_MODELINE_SPAN_COUNT;
        has_style = true;
        break;
      case 'i':
        snprintf(value, sizeof(value), "%zu", metrics->instance_count);
        style = OBS_MODELINE_SPAN_COUNT;
        has_style = true;
        break;
      case 'p': {
        const char *path = metrics->path ? metrics->path : "";
        const char *base = strrchr(path, '/');
        snprintf(value, sizeof(value), "%s",
                 base ? base + 1 : (path[0] ? path : "unsaved"));
        break;
      }
      case 's':
        snprintf(value, sizeof(value), "%s",
                 metrics->asset_status ? metrics->asset_status : "");
        if (metrics->asset_failed) {
          style = OBS_MODELINE_SPAN_ERROR;
          has_style = true;
        } else if (metrics->asset_loading) {
          style = OBS_MODELINE_SPAN_WARNING;
          has_style = true;
        } else {
          style = OBS_MODELINE_SPAN_SUCCESS;
          has_style = true;
        }
        break;
      case 'v':
        if (metrics->selected_mesh < 0) {
          snprintf(value, sizeof(value), "-");
        } else {
          snprintf(value, sizeof(value), "%d", metrics->selected_mesh);
          style = OBS_MODELINE_SPAN_COUNT;
          has_style = true;
        }
        break;
      case '-': {
        const unsigned count = width ? (width > 64 ? 64 : width) : 10;
        for (unsigned j = 0; j < count && length + 1 < capacity; ++j)
          append(output, capacity, &length, "-");
        ++i;
        continue;
      }
      default:
        append(output, capacity, &length, "%");
        value[0] = format[i];
        value[1] = '\0';
        break;
      }
      ++i;
    }
    const size_t start = length;
    append(output, capacity, &length, value);
    if (has_style && length > start && *span_count < span_capacity)
      spans[(*span_count)++] = (ObsModelineSpan){start, length, style};
  }
  return true;
}
