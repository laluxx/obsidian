#define _POSIX_C_SOURCE 200809L
#include "game_shelf.h"

#include "context.h"
#include "easing.h"
#include "input.h"
#include "renderer.h"

#include <errno.h>
#include <fcntl.h>
#include <libgen.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#define OBS_GAME_SHELF_MAX_GAMES 64
#define OBS_GAME_SHELF_TITLE_CAP 128
#define OBS_GAME_SHELF_PATH_CAP 4096

typedef struct {
  char title[OBS_GAME_SHELF_TITLE_CAP];
  char executable[OBS_GAME_SHELF_PATH_CAP];
  int32_t cover_texture;
} ObsGameShelfEntry;

static ObsGameShelfEntry s_entries[OBS_GAME_SHELF_MAX_GAMES];
static size_t s_entry_count;
static Font *s_font;
static float s_position;
static float s_start_position;
static float s_target_position;
static float s_motion_time;
static float s_motion_duration;
static float s_clock;
static int s_motion_curve;
static char s_status[192];
static char s_manifest_path[OBS_GAME_SHELF_PATH_CAP];
static bool s_initialized;

static Color shelf_rgba(float r, float g, float b, float a) {
  return (Color){r, g, b, a};
}

static bool shelf_path(char *out, size_t capacity) {
  const char *override = getenv("OBSIDIAN_GAME_SHELF_MANIFEST");
  if (override && *override) {
    if (strlen(override) >= capacity)
      return false;
    memcpy(out, override, strlen(override) + 1);
    return true;
  }
  const char *data_home = getenv("XDG_DATA_HOME");
  const char *home = getenv("HOME");
  int length;
  if (data_home && data_home[0] == '/') {
    length = snprintf(out, capacity, "%s/obsidian/games.tsv", data_home);
  } else if (home && *home) {
    length =
        snprintf(out, capacity, "%s/.local/share/obsidian/games.tsv", home);
  } else {
    return false;
  }
  return length > 0 && (size_t)length < capacity;
}

static bool shelf_copy_field(char *out, size_t capacity, const char *begin,
                             size_t length) {
  while (length && (begin[length - 1] == '\n' || begin[length - 1] == '\r'))
    length--;
  if (!length || length >= capacity)
    return false;
  memcpy(out, begin, length);
  out[length] = '\0';
  return true;
}

static bool shelf_load_entry(char *line) {
  if (s_entry_count == OBS_GAME_SHELF_MAX_GAMES || !line[0] ||
      line[0] == '\n' || line[0] == '\r' || line[0] == '#')
    return true;
  char *first = strchr(line, '\t');
  if (!first)
    return false;
  char *second = strchr(first + 1, '\t');
  if (!second)
    return false;
  ObsGameShelfEntry entry = {.cover_texture = -1};
  if (!shelf_copy_field(entry.title, sizeof(entry.title), line,
                        (size_t)(first - line)))
    return false;
  char executable[OBS_GAME_SHELF_PATH_CAP];
  if (!shelf_copy_field(executable, sizeof(executable), first + 1,
                        (size_t)(second - first - 1)))
    return false;
  char resolved[OBS_GAME_SHELF_PATH_CAP];
  struct stat info;
  if (!realpath(executable, resolved) || stat(resolved, &info) != 0 ||
      !S_ISREG(info.st_mode) || access(resolved, X_OK) != 0)
    return false;
  memcpy(entry.executable, resolved, strlen(resolved) + 1);
  char *cover = second + 1;
  size_t cover_length = strcspn(cover, "\r\n");
  if (cover_length && !(cover_length == 1 && cover[0] == '-')) {
    if (shelf_copy_field(executable, sizeof(executable), cover, cover_length)) {
      if (realpath(executable, resolved) && stat(resolved, &info) == 0 &&
          S_ISREG(info.st_mode)) {
        entry.cover_texture = texture_pool_add(&context, resolved);
      }
    }
  }
  s_entries[s_entry_count++] = entry;
  return true;
}

static void shelf_load_manifest(void) {
  if (!shelf_path(s_manifest_path, sizeof(s_manifest_path))) {
    snprintf(s_status, sizeof(s_status),
             "Could not resolve the game shelf path");
    return;
  }
  FILE *file = fopen(s_manifest_path, "r");
  if (!file) {
    snprintf(s_status, sizeof(s_status), "Add Linux games to games.tsv");
    return;
  }
  char *line = NULL;
  size_t capacity = 0;
  ssize_t length;
  while ((length = getline(&line, &capacity, file)) >= 0) {
    if ((size_t)length >= OBS_GAME_SHELF_PATH_CAP * 2)
      continue;
    if (!shelf_load_entry(line))
      fprintf(stderr, "Obsidian shelf: skipped invalid manifest row\n");
  }
  free(line);
  fclose(file);
  if (!s_entry_count)
    snprintf(s_status, sizeof(s_status), "No runnable Linux games found");
  else
    snprintf(s_status, sizeof(s_status), "Ready to play");
}

bool obs_game_shelf_requested(void) {
  const char *value = getenv("OBSIDIAN_GAME_SHELF");
  return value && strcmp(value, "1") == 0;
}

bool obs_game_shelf_init(Font *font) {
  if (!font || s_initialized)
    return false;
  s_font = font;
  s_position = 0.0f;
  s_start_position = 0.0f;
  s_target_position = 0.0f;
  s_motion_time = 0.0f;
  s_motion_duration = 0.0f;
  s_motion_curve = 0;
  s_clock = 0.0f;
  shelf_load_manifest();
  s_initialized = true;
  return true;
}

static size_t shelf_selected(void) {
  if (!s_entry_count)
    return 0;
  long selected = lroundf(s_target_position);
  if (selected < 0)
    selected = 0;
  if ((size_t)selected >= s_entry_count)
    selected = (long)s_entry_count - 1;
  return (size_t)selected;
}

static void shelf_set_target(float target) {
  float progress = s_motion_duration > 0.0f
                       ? fminf(s_motion_time / s_motion_duration, 1.0f)
                       : 1.0f;
  const EaseType curve = s_motion_curve == 0   ? EASE_BACK_OUT
                         : s_motion_curve == 1 ? EASE_CUBIC_OUT
                                               : EASE_QUART_IN_OUT;
  float eased = ease_dispatch(curve, progress);
  s_start_position =
      s_start_position + (s_target_position - s_start_position) * eased;
  s_position = s_start_position;
  s_target_position = target;
  s_motion_time = 0.0f;
  s_motion_duration = 0.46f;
  s_motion_curve = (s_motion_curve + 1) % 3;
}

static bool shelf_spawn(const char *path) {
  int pipe_fd[2];
  if (pipe(pipe_fd) != 0)
    return false;
  if (fcntl(pipe_fd[1], F_SETFD, FD_CLOEXEC) != 0) {
    close(pipe_fd[0]);
    close(pipe_fd[1]);
    return false;
  }
  pid_t child = fork();
  if (child < 0) {
    close(pipe_fd[0]);
    close(pipe_fd[1]);
    return false;
  }
  if (child == 0) {
    close(pipe_fd[0]);
    pid_t detached = fork();
    if (detached < 0) {
      int error = errno;
      (void)write(pipe_fd[1], &error, sizeof(error));
      _exit(126);
    }
    if (detached > 0)
      _exit(0);
    setsid();
    char executable_dir[OBS_GAME_SHELF_PATH_CAP];
    snprintf(executable_dir, sizeof(executable_dir), "%s", path);
    (void)chdir(dirname(executable_dir));
    execl(path, path, (char *)NULL);
    int error = errno;
    (void)write(pipe_fd[1], &error, sizeof(error));
    _exit(errno == ENOENT ? 127 : 126);
  }
  close(pipe_fd[1]);
  int status = 0;
  while (waitpid(child, &status, 0) < 0 && errno == EINTR) {
  }
  int launch_error = 0;
  ssize_t received;
  do {
    received = read(pipe_fd[0], &launch_error, sizeof(launch_error));
  } while (received < 0 && errno == EINTR);
  close(pipe_fd[0]);
  return received == 0;
}

void obs_game_shelf_update(float delta_time) {
  if (!s_initialized)
    return;
  float dt = isfinite(delta_time) && delta_time > 0.0f ? fminf(delta_time, 0.1f)
                                                       : 0.0f;
  s_clock += dt;
  if (s_motion_duration > 0.0f) {
    s_motion_time = fminf(s_motion_time + dt, s_motion_duration);
    float t = s_motion_time / s_motion_duration;
    const EaseType curve = s_motion_curve == 0   ? EASE_BACK_OUT
                           : s_motion_curve == 1 ? EASE_CUBIC_OUT
                                                 : EASE_QUART_IN_OUT;
    s_position = s_start_position + (s_target_position - s_start_position) *
                                        ease_dispatch(curve, t);
    if (t >= 1.0f)
      s_motion_duration = 0.0f;
  }
  if (isKeyPressed(KEY_LEFT) && s_entry_count) {
    shelf_set_target(fmaxf(0.0f, roundf(s_target_position) - 1.0f));
    snprintf(s_status, sizeof(s_status), "Turn the wheel to browse");
  }
  if (isKeyPressed(KEY_RIGHT) && s_entry_count) {
    shelf_set_target(
        fminf((float)s_entry_count - 1.0f, roundf(s_target_position) + 1.0f));
    snprintf(s_status, sizeof(s_status), "Turn the wheel to browse");
  }
  if ((isKeyPressed(KEY_ENTER) || isKeyPressed(KEY_KP_ENTER)) &&
      s_entry_count) {
    const ObsGameShelfEntry *entry = &s_entries[shelf_selected()];
    if (shelf_spawn(entry->executable))
      snprintf(s_status, sizeof(s_status), "Launching %.120s", entry->title);
    else
      snprintf(s_status, sizeof(s_status), "Could not launch %.120s",
               entry->title);
  }
  if (isKeyPressed(KEY_ESCAPE))
    glfwSetWindowShouldClose(context.window, GLFW_TRUE);
}

static void shelf_quad(float x, float y, float width, float height, float angle,
                       Color color) {
  float cx = x + width * 0.5f;
  float cy = y + height * 0.5f;
  float c = cosf(angle);
  float s = sinf(angle);
  vec2 p0 = {cx + (-width * 0.5f) * c - (-height * 0.5f) * s,
             cy + (-width * 0.5f) * s + (-height * 0.5f) * c};
  vec2 p1 = {cx + (width * 0.5f) * c - (-height * 0.5f) * s,
             cy + (width * 0.5f) * s + (-height * 0.5f) * c};
  vec2 p2 = {cx + (width * 0.5f) * c - (height * 0.5f) * s,
             cy + (width * 0.5f) * s + (height * 0.5f) * c};
  vec2 p3 = {cx + (-width * 0.5f) * c - (height * 0.5f) * s,
             cy + (-width * 0.5f) * s + (height * 0.5f) * c};
  triangle_col(p0, color, p1, color, p2, color);
  triangle_col(p0, color, p2, color, p3, color);
}

static Color shelf_color(size_t index, float alpha) {
  static const Color colors[] = {
      {0.95f, 0.31f, 0.25f, 1.0f}, {0.16f, 0.72f, 0.63f, 1.0f},
      {0.98f, 0.67f, 0.19f, 1.0f}, {0.43f, 0.43f, 0.91f, 1.0f},
      {0.87f, 0.35f, 0.66f, 1.0f}, {0.29f, 0.65f, 0.91f, 1.0f}};
  Color color = colors[index % (sizeof(colors) / sizeof(colors[0]))];
  color.a = alpha;
  return color;
}

static void shelf_draw_fit(const char *value, float x, float y, Color color,
                           float max_width, float max_size, float min_size) {
  if (!value || !*value || !s_font || s_font->ascent <= 0)
    return;
  float size = max_size;
  float measured =
      measure_text_width(s_font, value, size / (float)s_font->ascent);
  if (measured > max_width && measured > 0.0f)
    size = fmaxf(size * max_width / measured, min_size);
  text_with_size(s_font, value, x, y, color, size);
}

static void shelf_draw_centered(const char *value, float center_x, float y,
                                Color color, float size) {
  if (!value || !s_font || s_font->ascent <= 0)
    return;
  float width = measure_text_width(s_font, value, size / (float)s_font->ascent);
  text_with_size(s_font, value, center_x - width * 0.5f, y, color, size);
}

static void shelf_draw_case(const ObsGameShelfEntry *entry, size_t index,
                            float center_x, float center_y, float scale,
                            float angle) {
  float width = 224.0f * scale;
  float height = 320.0f * scale;
  float x = center_x - width * 0.5f;
  float y = center_y - height * 0.5f;
  Color shadow = {0.015f, 0.018f, 0.035f, 0.42f};
  shelf_quad(x + 12.0f * scale, y - 12.0f * scale, width, height, angle,
             shadow);
  shelf_quad(x, y, width, height, angle, shelf_rgba(0.94f, 0.93f, 0.88f, 1.0f));
  Color accent = shelf_color(index, 1.0f);
  shelf_quad(x + 5.0f * scale, y + 5.0f * scale, width - 10.0f * scale,
             height - 10.0f * scale, angle, accent);
  if (entry->cover_texture >= 0 && fabsf(angle) < 0.001f) {
    Texture2D *texture = texture_pool_get(entry->cover_texture);
    if (texture &&
        atomic_load_explicit(&texture->status, memory_order_acquire) ==
            TEXTURE_STATUS_READY) {
      texture2D((vec2){x + 8.0f * scale, y + 8.0f * scale},
                (vec2){width - 16.0f * scale, height - 16.0f * scale}, texture,
                WHITE);
    }
  } else {
    Color dark = {0.08f, 0.055f, 0.13f, 0.88f};
    exQuad2D((vec2){x + 10.0f * scale, y + 10.0f * scale},
             (vec2){width - 20.0f * scale, height - 20.0f * scale},
             (vec4){7.0f, 7.0f, 7.0f, 7.0f}, 0.0f, dark, dark);
    shelf_quad(x + width * 0.18f, y + height * 0.42f, width * 0.64f,
               height * 0.28f, angle * 0.35f,
               shelf_rgba(1.0f, 0.84f, 0.34f, 0.93f));
    shelf_quad(x + width * 0.28f, y + height * 0.47f, width * 0.44f,
               height * 0.19f, -angle * 0.25f,
               shelf_rgba(0.96f, 0.40f, 0.29f, 0.98f));
  }
  if (scale > 0.95f) {
    shelf_draw_fit(entry->title, x + 12.0f * scale, y + 24.0f * scale,
                   shelf_rgba(1.0f, 0.97f, 0.91f, 1.0f), width - 24.0f * scale,
                   22.0f * scale, 11.0f);
  }
}

void obs_game_shelf_draw(void) {
  if (!s_initialized)
    return;
  float width = (float)context.drawExtent.width;
  float height = (float)context.drawExtent.height;
  if (width <= 0.0f || height <= 0.0f)
    return;
  for (int i = 0; i < 32; ++i) {
    float y = height * (float)i / 32.0f;
    float t = (float)i / 31.0f;
    Color bg = {0.045f + t * 0.045f, 0.055f + t * 0.025f, 0.14f + t * 0.13f,
                1.0f};
    quad2D((vec2){0.0f, y}, (vec2){width, height / 32.0f + 1.0f}, bg);
  }
  Color glow = {0.30f, 0.16f, 0.45f, 0.12f};
  exQuad2D((vec2){width * 0.17f, height * 0.19f},
           (vec2){width * 0.66f, height * 0.58f},
           (vec4){90.0f, 90.0f, 90.0f, 90.0f}, 0.0f, glow, glow);
  text_with_size(s_font, "GAME SHELF", width * 0.07f, height * 0.91f,
                 shelf_rgba(1.0f, 0.90f, 0.65f, 1.0f), 25.0f);
  text_with_size(s_font, "YOUR GAMES, READY TO PLAY", width * 0.07f,
                 height * 0.87f, shelf_rgba(0.77f, 0.82f, 0.96f, 0.88f), 15.0f);
  if (!s_entry_count) {
    Color panel = {0.09f, 0.10f, 0.19f, 0.92f};
    exQuad2D((vec2){width * 0.18f, height * 0.27f},
             (vec2){width * 0.64f, height * 0.37f},
             (vec4){20.0f, 20.0f, 20.0f, 20.0f}, 1.5f,
             shelf_rgba(0.42f, 0.46f, 0.68f, 0.75f), panel);
    float left = width * 0.22f;
    float content_width = width * 0.56f;
    shelf_draw_fit("Your shelf is waiting", left, height * 0.53f,
                   shelf_rgba(1.0f, 0.91f, 0.68f, 1.0f), content_width, 34.0f,
                   20.0f);
    shelf_draw_fit("Add Linux games to this local manifest:", left,
                   height * 0.46f, shelf_rgba(0.88f, 0.90f, 0.98f, 1.0f),
                   content_width, 19.0f, 12.0f);
    shelf_draw_fit(s_manifest_path, left, height * 0.41f,
                   shelf_rgba(0.63f, 0.86f, 0.88f, 1.0f), content_width, 15.0f,
                   10.0f);
    shelf_draw_fit("title<TAB>/absolute/game<TAB>/cover.png", left,
                   height * 0.35f, shelf_rgba(0.72f, 0.75f, 0.87f, 1.0f),
                   content_width, 15.0f, 10.0f);
  } else {
    float center_x = width * 0.5f;
    float center_y = height * 0.54f + sinf(s_clock * 1.8f) * 4.0f;
    for (size_t i = 0; i < s_entry_count; ++i) {
      float offset = (float)i - s_position;
      if (fabsf(offset) > 3.2f)
        continue;
      float distance = fabsf(offset);
      float scale = 1.0f - fminf(distance, 2.7f) * 0.105f;
      float x = center_x + offset * fminf(width * 0.195f, 238.0f);
      float y = center_y - distance * 12.0f;
      float angle = -offset * 0.12f;
      shelf_draw_case(&s_entries[i], i, x, y, scale, angle);
    }
    Color shelf = {0.18f, 0.10f, 0.15f, 0.98f};
    exQuad2D((vec2){width * 0.09f, height * 0.13f},
             (vec2){width * 0.82f, 30.0f}, (vec4){9.0f, 9.0f, 9.0f, 9.0f}, 0.0f,
             shelf, shelf);
    shelf_quad(width * 0.12f, height * 0.12f, width * 0.76f, 9.0f, 0.0f,
               shelf_rgba(0.93f, 0.63f, 0.34f, 0.9f));
    const ObsGameShelfEntry *selected = &s_entries[shelf_selected()];
    shelf_draw_centered(selected->title, width * 0.5f, height * 0.26f,
                        shelf_rgba(1.0f, 0.93f, 0.75f, 1.0f), 28.0f);
    shelf_draw_centered(s_status, width * 0.5f, height * 0.22f,
                        shelf_rgba(0.76f, 0.82f, 0.95f, 0.9f), 16.0f);
    shelf_draw_fit("←  →  BROWSE        ENTER  PLAY        ESC  QUIT",
                   width * 0.12f, height * 0.065f,
                   shelf_rgba(0.84f, 0.86f, 0.94f, 0.86f), width * 0.76f, 15.0f,
                   10.0f);
  }
}
