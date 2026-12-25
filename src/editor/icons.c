/// icons — every picture of the interface, from one small texture
#include "icons.h"
#include "context.h"
#include "nanosvg.h"
#include "nanosvgrast.h"
#include "renderer.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/// Atlas

#define ATLAS 512
#define GAP 2 /* keeps neighbours out of the filter */
#define SMALL (int)OBS_ICON_SIZE
#define LARGE (int)OBS_ICON_LARGE
#define SMALL_PER_ROW (ATLAS / (SMALL + GAP))
#define LARGE_PER_ROW (ATLAS / (LARGE + GAP))
#define SMALL_ROWS ((OBS_ICON_COUNT + SMALL_PER_ROW - 1) / SMALL_PER_ROW)
#define LARGE_TOP (SMALL_ROWS * (SMALL + GAP))
static_assert(LARGE_TOP + (OBS_ICON_COUNT + LARGE_PER_ROW - 1) / LARGE_PER_ROW *
                              (LARGE + GAP) <= ATLAS,
              "the icons outgrew their texture");

static const char *const s_names[OBS_ICON_COUNT] = {
#define X(id, name) [OBS_ICON_##id] = name,
    OBS_ICONS(X)
#undef X
};
static int32_t s_texture = -1;

static void cell(ObsIcon icon, bool large, int *x, int *y) {
  const int per_row = large ? LARGE_PER_ROW : SMALL_PER_ROW;
  const int step = (large ? LARGE : SMALL) + GAP;
  *x = (int)icon % per_row * step;
  *y = (int)icon / per_row * step + (large ? LARGE_TOP : 0);
}

bool obs_icons_init(void) {
  uint8_t *pixels = calloc(ATLAS * ATLAS, 4);
  NSVGrasterizer *raster = nsvgCreateRasterizer();
  bool ok = pixels && raster;
  for (int i = OBS_ICON_NONE + 1; ok && i < OBS_ICON_COUNT; ++i) {
    char path[96];
    snprintf(path, sizeof(path), "assets/editor-icons/%s.svg", s_names[i]);
    NSVGimage *image = nsvgParseFromFile(path, "px", 96.0f);
    if (!image) {
      fprintf(stderr, "Obsidian: cannot read the icon %s\n", path);
      continue;
    }
    for (int large = 0; large < 2; ++large) {
      const int size = large ? LARGE : SMALL;
      int x, y;
      cell((ObsIcon)i, large, &x, &y);
      nsvgRasterize(raster, image, 0.0f, 0.0f, (float)size / image->width,
                    pixels + (y * ATLAS + x) * 4, size, size, ATLAS * 4);
    }
    nsvgDelete(image);
  }
  /* White everywhere, so filtering a soft edge cannot darken it. */
  for (size_t i = 0; ok && i < ATLAS * ATLAS; ++i)
    memset(pixels + i * 4, 255, 3);
  if (ok)
    s_texture = texture_pool_add_tile(&context, pixels, ATLAS, false);
  nsvgDeleteRasterizer(raster);
  free(pixels);
  return ok && s_texture >= 0;
}

/// Drawing

void obs_icon_draw(ObsIcon icon, float x, float y, float size, Color tint) {
  Texture2D *atlas = texture_pool_get(s_texture);
  if (icon <= OBS_ICON_NONE || icon >= OBS_ICON_COUNT || !atlas ||
      !atlas->loaded || tint.a <= 0.0f || !renderer2D_reserve(6))
    return;
  const bool large = size > OBS_ICON_SIZE * 1.4f;
  const float cells = large ? OBS_ICON_LARGE : OBS_ICON_SIZE;
  int cell_x, cell_y;
  cell(icon, large, &cell_x, &cell_y);
  if (size == cells) { /* on whole pixels the lines stay sharp */
    x = roundf(x);
    y = roundf(y);
  }
  const float u0 = (float)cell_x / ATLAS, u1 = ((float)cell_x + cells) / ATLAS;
  const float v0 = (float)cell_y / ATLAS, v1 = ((float)cell_y + cells) / ATLAS;
  const float corners[6][4] = {
      {x, y, u0, v1},        {x + size, y, u1, v1}, {x + size, y + size, u1, v0},
      {x, y, u0, v1},        {x + size, y + size, u1, v0}, {x, y + size, u0, v0}};
  Vertex2D *out = &vertices2D[vertexCount2D];
  for (int i = 0; i < 6; ++i) {
    out[i] = (Vertex2D){{corners[i][0], corners[i][1]}, tint,
                        {corners[i][2], corners[i][3]},
                        (int32_t)atlas->bindlessSlot};
    memcpy(out[i].clipRect, renderer2D_clip_rect, sizeof(out[i].clipRect));
  }
  vertexCount2D += 6;
}

void obs_icon_center(ObsIcon icon, float x, float y, float width, float height,
                     Color tint) {
  obs_icon_draw(icon, x + (width - OBS_ICON_SIZE) * 0.5f,
                y + (height - OBS_ICON_SIZE) * 0.5f, OBS_ICON_SIZE, tint);
}

/// Files

ObsIcon obs_icon_named(const char *name) {
  for (int i = 0; name && i < OBS_ICON_COUNT; ++i)
    if (s_names[i] && strcmp(s_names[i], name) == 0)
      return (ObsIcon)i;
  return OBS_ICON_NONE;
}

ObsIcon obs_icon_for_file(const char *name) {
  static const struct {
    const char *extensions;
    ObsIcon icon;
  } kinds[] = {
      {".glb.gltf.obj.fbx.omdl.stl.ply.", OBS_ICON_FILE_MODEL},
      {".scn.", OBS_ICON_SCENE},
      {".png.jpg.jpeg.tga.bmp.webp.svg.dds.ktx.ktx2.gif.psd.",
       OBS_ICON_FILE_IMAGE},
      {".hdr.exr.", OBS_ICON_WORLD},
      {".wav.ogg.mp3.flac.opus.sf2.", OBS_ICON_FILE_AUDIO},
      {".ttf.otf.woff.woff2.", OBS_ICON_FILE_FONT},
      {".mon.mo.c.h.cpp.hpp.js.mjs.py.sh.lua.glsl.vert.frag.comp.mesh.task.json."
       "toml.yaml.yml.xml.css.html.",
       OBS_ICON_FILE_CODE},
      {".txt.", OBS_ICON_FILE_TXT},
      {".md.org.pdf.license.", OBS_ICON_FILE_TEXT},
  };
  const char *dot = strrchr(name, '.');
  char key[16];
  if (!dot || strlen(dot) > sizeof(key) - 2)
    return OBS_ICON_FILE;
  snprintf(key, sizeof(key), "%s.", dot);
  for (size_t i = 0; i < sizeof(kinds) / sizeof(kinds[0]); ++i)
    if (strcasestr(kinds[i].extensions, key))
      return kinds[i].icon;
  return OBS_ICON_FILE;
}
