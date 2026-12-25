/// minibuffer — the command panel
#include "editor_internal.h"
#include "material_browser.h"
#include <ctype.h>

/// State

extern double vertico_last_key_time;

/// Implementation

static void render_text_with_highlights(Font *font, const char *inputText,
                                        float x, float y, const char *pattern,
                                        Color default_color) {
  if (!pattern || pattern[0] == '\0') {
    text(font, inputText, x, y, default_color);
    return;
  }

  char text_lower[256], pattern_lower[256];
  strncpy(text_lower, inputText, sizeof(text_lower) - 1);
  strncpy(pattern_lower, pattern, sizeof(pattern_lower) - 1);
  text_lower[sizeof(text_lower) - 1] = '\0';
  pattern_lower[sizeof(pattern_lower) - 1] = '\0';

  for (char *p = text_lower; *p; p++)
    *p = tolower(*p);
  for (char *p = pattern_lower; *p; p++)
    *p = tolower(*p);

  char *pattern_words[4];
  int word_count = 0;
  char *pattern_copy = strdup(pattern_lower);
  char *token = strtok(pattern_copy, " ");

  while (token && word_count < 4) {
    pattern_words[word_count++] = token;
    token = strtok(NULL, " ");
  }

  int highlight[256] = {0};

  for (int word_idx = 0; word_idx < word_count; word_idx++) {
    const char *word = pattern_words[word_idx];
    int word_len = strlen(word);
    const char *pos = text_lower;
    while ((pos = strstr(pos, word)) != NULL) {
      int offset = pos - text_lower;
      for (int i = 0; i < word_len; i++) {
        if (highlight[offset + i] == 0) {
          highlight[offset + i] = word_idx + 1;
        }
      }
      pos++;
    }
  }
  free(pattern_copy);

  Color match_colors_fg[4] = {
      CT.orderless_match_face_0_fg, CT.orderless_match_face_1_fg,
      CT.orderless_match_face_2_fg, CT.orderless_match_face_3_fg};
  Color match_colors_bg[4] = {
      CT.orderless_match_face_0_bg, CT.orderless_match_face_1_bg,
      CT.orderless_match_face_2_bg, CT.orderless_match_face_3_bg};

  float current_x = x;
  for (size_t i = 0; inputText[i] != '\0'; i++) {
    float char_width = character_width(font, inputText[i]);
    if (highlight[i] > 0) {
      int color_idx = highlight[i] - 1;
      float bg_height = font->ascent - font->descent + 4.0f;
      float bg_y = y - font->descent - 2.0f;
      exQuad2D((vec2){current_x, bg_y}, (vec2){char_width, bg_height},
               (vec4){2.0f, 2.0f, 2.0f, 2.0f}, 0.0f, match_colors_bg[color_idx],
               match_colors_bg[color_idx]);

      char single_char[2] = {inputText[i], '\0'};
      text(font, single_char, current_x, y, match_colors_fg[color_idx]);
    } else {
      char single_char[2] = {inputText[i], '\0'};
      text(font, single_char, current_x, y, default_color);
    }
    current_x += char_width;
  }
}

static float draw_vertico_variable_value(const VerticoCandidate *candidate,
                                         float x, float y) {
  const bool editing = vertico.variable_edit_mode &&
                       strcmp(vertico.variable_edit_name, candidate->text) == 0;
  const bool string_value = candidate->variable_kind == VERTICO_VARIABLE_STRING;
  const char *value =
      editing ? vertico.variable_edit.text : candidate->variable_value;
  const size_t length = strlen(value);
  float current_x = x;
  if (string_value) {
    text(editor.font, "\"", current_x, y, CT.success);
    current_x += measure_text_width(editor.font, "\"", 1.0f);
  }
  if (editing) {
    const size_t cursor = vertico.variable_edit.point <= length
                              ? vertico.variable_edit.point
                              : length;
    char before[VERTICO_INPUT_BUFFER_SIZE];
    memcpy(before, value, cursor);
    before[cursor] = '\0';
    text(editor.font, before, current_x, y, CT.success);
    current_x += measure_text_width(editor.font, before, 1.0f);
    exQuad2D((vec2){current_x, y - editor.font->descent},
             (vec2){2.0f, editor.font->ascent - editor.font->descent},
             (vec4){1.0f, 1.0f, 1.0f, 1.0f}, 0.0f, CT.accent, CT.accent);
    char after[VERTICO_INPUT_BUFFER_SIZE];
    memcpy(after, value + cursor, length - cursor);
    after[length - cursor] = '\0';
    current_x += 2.0f;
    text(editor.font, after, current_x, y, CT.success);
    current_x += measure_text_width(editor.font, after, 1.0f);
  } else {
    text(editor.font, value, current_x, y, CT.success);
    current_x += measure_text_width(editor.font, value, 1.0f);
  }
  if (string_value) {
    text(editor.font, "\"", current_x, y, CT.success);
    current_x += measure_text_width(editor.font, "\"", 1.0f);
  }
  return current_x - x;
}

void render_vertico_panel(Panel *panel, float px, float py, float pw,
                                 float ph) {
  if (!editor.font)
    return;
  float cx, cy, cw, ch;
  content_area(panel, px, py, pw, ph, &cx, &cy, &cw, &ch);

  panel->title =
      ""; // Re-point to an empty string literal to suppress the chrome title

  float text_lh = editor.font->ascent - editor.font->descent + LH_EXTRA;
  float row_h = vertico.material_preview_mode
                    ? obs_material_browser_row_height()
                    : text_lh;

  float tab_y = vertico.top ? py : py + ph - TITLE_H;
  float tab_h = TITLE_H;

  // Render the dynamic prompt inside the title bar (without the match count)
  char header[128];
  if (vertico.is_active) {
    snprintf(header, sizeof(header), "%s:", vertico.category);
  } else {
    snprintf(header, sizeof(header), "Console:");
  }

  float header_w = measure_text_width(editor.font, header, 1.0f);

  // Match the FileSystem titlebar text baseline
  float text_y = tab_y + tab_h * 0.5f;
  text(editor.font, header, px + PAD, text_y, CT.prompt);

  // Calculate Match Counter Badge
  char counter_str[32] = "0/0";
  if (vertico.is_active && vertico.filtered_count > 0) {
    snprintf(counter_str, sizeof(counter_str), "%zu/%zu",
             (size_t)(vertico.selected_index + 1), vertico.filtered_count);
  }
  float counter_text_w = measure_text_width(editor.font, counter_str, 1.0f);
  float mc_w = counter_text_w + 16.0f;

  // Position input box immediately after the prompt, leaving room for the badge
  float input_h = editor.font->ascent - editor.font->descent + 8.0f;
  float input_y = tab_y + (tab_h - input_h) * 0.5f;
  float box_x = px + PAD + header_w + 8.0f;
  float box_w = pw - (box_x - px) - PAD - mc_w - 8.0f;

  render_emacs_input_box(box_x, input_y, box_w, input_h, vertico.input.text,
                         vertico.input.point, vertico_last_key_time);

  // Draw the Match Counter Badge
  float mc_h = tab_h - 8.0f;
  float mc_x = box_x + box_w + 8.0f;
  float mc_y = tab_y + 4.0f;
  exQuad2D((vec2){mc_x, mc_y}, (vec2){mc_w, mc_h},
           (vec4){6.0f, 6.0f, 6.0f, 6.0f}, 0.0f, CT.accent, CT.accent);
  text(editor.font, counter_str, mc_x + 8.0f, mc_y + mc_h * 0.5f - 2.0f, CT.bg);

  // Candidates list - render downwards starting from the top of the content
  // area
  int visible_count = vertico.count;
  if (vertico.filtered_count < (size_t)vertico.count)
    visible_count = (int)vertico.filtered_count;
  const float row_top = cy + ch;
  vertico.row_start_y = row_top;
  vertico.row_bottom = row_top - row_h * (float)visible_count;
  vertico.row_x = cx - 4.0f;
  vertico.row_width = cw + 8.0f;
  vertico.row_height = row_h;
  vertico.preview_width = vertico.material_preview_mode ? 112.0f : 0.0f;

  for (int i = 0; i < visible_count; i++) {
    int idx = vertico.scroll_offset + i;
    if (idx >= (int)vertico.filtered_count)
      break;

    bool is_selected = ((int)idx == (int)vertico.selected_index);
    float row_y = row_top - row_h * ((float)i + 0.5f);
    if (is_selected) {
      exQuad2D((vec2){cx - 4.0f, row_top - row_h * (float)(i + 1)},
               (vec2){cw + 8.0f, row_h}, (vec4){4.0f, 4.0f, 4.0f, 4.0f}, 0.0f,
               CT.vertico_current, CT.vertico_current);
    }

    VerticoCandidate *candidate = &vertico.filtered[idx];
    if (vertico.material_preview_mode &&
        obs_material_browser_contains(candidate->data)) {
      obs_material_browser_render(candidate->data,
                                  cx + vertico.preview_width * 0.5f, row_y,
                                  row_h - 8.0f);
      float label_x = cx + vertico.preview_width;
      const float label_width = fmaxf(cw - vertico.preview_width, 0.0f);
      float annotation_width =
          candidate->annotation[0] != '\0'
              ? measure_text_width(editor.font, candidate->annotation, 1.0f)
              : 0.0f;
      renderer2D_set_clip_rect(label_x, row_top - row_h * (float)(i + 1),
                               label_width, row_h);
      render_text_with_highlights(editor.font, candidate->text, label_x,
                                  row_y + 9.0f, vertico.input.text,
                                  is_selected ? CT.text : CT.text_dim);
      renderer2D_clear_clip_rect();
      if (annotation_width > 0.0f && annotation_width <= label_width) {
        renderer2D_set_clip_rect(label_x + label_width - annotation_width,
                                 row_top - row_h * (float)(i + 1),
                                 annotation_width, row_h);
        if (candidate->annotation[0] != '\0')
          text(editor.font, candidate->annotation,
               label_x + label_width - annotation_width, row_y - 12.0f,
               CT.comment);
        renderer2D_clear_clip_rect();
      }
    } else {
      render_text_with_highlights(editor.font, candidate->text, cx, row_y,
                                  vertico.input.text,
                                  is_selected ? CT.text : CT.text_dim);
      if (candidate->variable_kind != VERTICO_VARIABLE_NONE) {
        const bool editing =
            vertico.variable_edit_mode &&
            strcmp(vertico.variable_edit_name, candidate->text) == 0;
        const char *value =
            editing ? vertico.variable_edit.text : candidate->variable_value;
        const float value_width =
            measure_text_width(editor.font, value, 1.0f) +
            (candidate->variable_kind == VERTICO_VARIABLE_STRING
                 ? measure_text_width(editor.font, "\"\"", 1.0f)
                 : 0.0f) +
            (editing ? 2.0f : 0.0f);
        const float value_x = cx + cw - value_width;
        const float name_width =
            measure_text_width(editor.font, candidate->text, 1.0f);
        const float type_width =
            measure_text_width(editor.font, candidate->annotation, 1.0f);
        const float type_x = cx + name_width + 12.0f;
        if (candidate->annotation[0] != '\0' &&
            type_x + type_width + 8.0f < value_x)
          text(editor.font, candidate->annotation, type_x, row_y, CT.comment);
        renderer2D_set_clip_rect(value_x, row_y - row_h * 0.5f, value_width,
                                 row_h);
        (void)draw_vertico_variable_value(candidate, value_x, row_y);
        renderer2D_clear_clip_rect();
      } else if (candidate->annotation[0] != '\0') {
        float ann_w =
            measure_text_width(editor.font, candidate->annotation, 1.0f);
        text(editor.font, candidate->annotation, cx + cw - ann_w, row_y,
             CT.comment);
      }
    }
  }
}
