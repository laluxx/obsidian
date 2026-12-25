/// text_shape — letters as triangles, for text that is part of the world
#include "text_shape.h"
#include "flat_fill.h"
#include "font_utf8.h"

#include <fontconfig/fontconfig.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_OUTLINE_H
#include <stdlib.h>
#include <string.h>

#define BENDS 6 /* straight pieces in a curve */

/// Font

static struct {
  FT_Library library;
  FT_Face face;
  char family[256];
  float capital; /* in font units */
} s_font;

static bool open_file(const char *path, int index) {
  FT_Face face;
  if (FT_New_Face(s_font.library, path, index, &face))
    return false;
  if (!FT_IS_SCALABLE(face) || !face->units_per_EM) {
    FT_Done_Face(face);
    return false;
  }
  if (s_font.face)
    FT_Done_Face(s_font.face);
  s_font.face = face;
  s_font.capital = 0.7f * (float)face->units_per_EM;
  if (!FT_Load_Char(face, 'H', FT_LOAD_NO_SCALE) &&
      face->glyph->metrics.horiBearingY > 0)
    s_font.capital = (float)face->glyph->metrics.horiBearingY;
  return true;
}

static bool open_font(const char *family) {
  if (!family || !*family)
    family = "sans-serif";
  if (s_font.face && strcmp(family, s_font.family) == 0)
    return true;
  if (!s_font.library && FT_Init_FreeType(&s_font.library))
    return false;
  bool ok = strchr(family, '/') && open_file(family, 0);
  if (!ok && FcInit()) {
    FcPattern *wanted = FcNameParse((const FcChar8 *)family);
    if (wanted) {
      FcPatternAddBool(wanted, FC_SCALABLE, FcTrue);
      FcConfigSubstitute(NULL, wanted, FcMatchPattern);
      FcDefaultSubstitute(wanted);
      FcResult result;
      FcPattern *match = FcFontMatch(NULL, wanted, &result);
      FcChar8 *path = NULL;
      int index = 0;
      if (match && FcPatternGetString(match, FC_FILE, 0, &path) == FcResultMatch) {
        (void)FcPatternGetInteger(match, FC_INDEX, 0, &index);
        ok = open_file((const char *)path, index);
      }
      if (match)
        FcPatternDestroy(match);
      FcPatternDestroy(wanted);
    }
  }
  if (ok)
    snprintf(s_font.family, sizeof(s_font.family), "%s", family);
  return ok || s_font.face; /* some font is better than none */
}

/// Outline

typedef struct {
  ObsFlatEdges lines;
  float at[2];
} Outline;

static void to(Outline *o, float x, float y) {
  obs_flat_line(&o->lines, o->at[0], o->at[1], x, y);
  o->at[0] = x;
  o->at[1] = y;
}

static int move_to(const FT_Vector *p, void *user) {
  Outline *o = user; /* FreeType closes every contour before the next */
  o->at[0] = (float)p->x;
  o->at[1] = (float)p->y;
  return 0;
}

static int line_to(const FT_Vector *p, void *user) {
  to(user, (float)p->x, (float)p->y);
  return 0;
}

static int cubic_to(const FT_Vector *b, const FT_Vector *c, const FT_Vector *d,
                    void *user) {
  Outline *o = user;
  const float ax = o->at[0], ay = o->at[1];
  for (int i = 1; i < BENDS; ++i) {
    const float t = (float)i / BENDS, u = 1.0f - t;
    const float k[4] = {u * u * u, 3 * u * u * t, 3 * u * t * t, t * t * t};
    /* Whole units, so that both halves of a letter bend at the same height. */
    to(o,
       roundf(k[0] * ax + k[1] * (float)b->x + k[2] * (float)c->x + k[3] * (float)d->x),
       roundf(k[0] * ay + k[1] * (float)b->y + k[2] * (float)c->y + k[3] * (float)d->y));
  }
  to(o, (float)d->x, (float)d->y);
  return 0;
}

static int conic_to(const FT_Vector *b, const FT_Vector *c, void *user) {
  Outline *o = user;
  const float ax = o->at[0], ay = o->at[1];
  for (int i = 1; i < BENDS; ++i) {
    const float t = (float)i / BENDS, u = 1.0f - t;
    to(o, roundf(u * u * ax + 2 * u * t * (float)b->x + t * t * (float)c->x),
       roundf(u * u * ay + 2 * u * t * (float)b->y + t * t * (float)c->y));
  }
  to(o, (float)c->x, (float)c->y);
  return 0;
}

/// Triangles

typedef struct {
  ObsTextShape *shape;
  float x, y, scale;
} Pen;

static bool put(void *user, float x, float y) {
  const Pen *pen = user;
  ObsTextShape *s = pen->shape;
  if (s->count == s->room) {
    const size_t room = s->room ? s->room * 2 : 1536;
    vec2 *more = realloc(s->points, room * sizeof(*more));
    if (!more)
      return false;
    s->points = more;
    s->room = room;
  }
  s->points[s->count][0] = pen->x + x * pen->scale;
  s->points[s->count++][1] = pen->y + y * pen->scale;
  return true;
}

/// Public interface

static float kern(FT_UInt left, FT_UInt right) {
  FT_Vector by = {0};
  if (left && right && FT_HAS_KERNING(s_font.face))
    (void)FT_Get_Kerning(s_font.face, left, right, FT_KERNING_UNSCALED, &by);
  return (float)by.x;
}

bool obs_text_shape(const char *family, const char *utf8, ObsTextShape *s) {
  s->count = 0;
  if (!utf8 || !open_font(family))
    return false;
  const FT_Outline_Funcs funcs = {move_to, line_to, conic_to, cubic_to, 0, 0};
  const float scale = 1.0f / s_font.capital;
  const float line = 1.55f;
  Outline o = {0};
  bool ok = true;
  float y = 0.0f, widest = 0.0f, x = 0.0f;
  const unsigned char *at = (const unsigned char *)utf8;
  while (ok) {
    const size_t first = s->count;
    FT_UInt last = 0;
    bool more = false;
    x = 0.0f;
    while (ok && *at) {
      if (*at == '\n' || (*at == '\\' && at[1] == 'n')) {
        at += *at == '\n' ? 1 : 2;
        more = true;
        break;
      }
      const uint32_t letter = obs_font_utf8_next(&at);
      const FT_UInt glyph = FT_Get_Char_Index(s_font.face, letter);
      x += kern(last, glyph) * scale;
      last = glyph;
      if (FT_Load_Glyph(s_font.face, glyph, FT_LOAD_NO_SCALE))
        continue;
      FT_GlyphSlot slot = s_font.face->glyph;
      o.lines.count = 0;
      if (slot->format == FT_GLYPH_FORMAT_OUTLINE && slot->outline.n_points &&
          !FT_Outline_Decompose(&slot->outline, &funcs, &o))
        ok = !o.lines.failed &&
             obs_flat_fill(&o.lines, put, &(Pen){s, x, y, scale});
      x += (float)slot->metrics.horiAdvance * scale;
    }
    for (size_t i = first; i < s->count; ++i)
      s->points[i][0] -= x * 0.5f;
    widest = fmaxf(widest, x);
    if (!more)
      break;
    y -= line;
  }
  obs_flat_free(&o.lines);
  const float middle = (y + 1.0f) * 0.5f;
  for (size_t i = 0; i < s->count; ++i)
    s->points[i][1] -= middle;
  s->caret[0] = x * 0.5f;
  s->caret[1] = y - middle;
  s->low[0] = -(s->high[0] = widest * 0.5f);
  s->low[1] = y - middle;
  s->high[1] = 1.0f - middle;
  return ok;
}

void obs_text_shape_free(ObsTextShape *shape) {
  free(shape->points);
  *shape = (ObsTextShape){0};
}

void obs_text_shape_shutdown(void) {
  if (s_font.face)
    FT_Done_Face(s_font.face);
  if (s_font.library)
    FT_Done_FreeType(s_font.library);
  memset(&s_font, 0, sizeof(s_font));
}
