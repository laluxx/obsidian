/// sdf_panel — properties of a distance field
#include "editor_internal.h"
#include "sdf_property_bridge.h"
#include "sdf_sculpt.h"

/// State

ObsSdfPanelProxy ed_sdf_panel_proxy;

/// Implementation

static bool sdf_panel_is_dragging(void) {
  bool owns = ed_ui_active_id == &ed_sdf_panel_proxy.radius ||
              ed_ui_active_id == &ed_sdf_panel_proxy.smoothness ||
              ed_ui_active_id == &ed_sdf_panel_proxy.emissive_strength ||
              ed_ui_active_id == &ed_sdf_panel_proxy.metallic ||
              ed_ui_active_id == &ed_sdf_panel_proxy.roughness;
  for (unsigned i = 0; i < 3; ++i)
    owns |= ed_ui_active_id == &ed_sdf_panel_proxy.position[i] ||
            ed_ui_active_id == &ed_sdf_panel_proxy.box_extents[i];
  for (unsigned i = 0; i < 4; ++i) {
    owns |= ed_ui_active_id == &ed_sdf_panel_proxy.rgba[i];
    owns |= ed_ui_active_id == &ed_sdf_panel_proxy.emissive[i];
  }
  return owns;
}

static bool sdf_panel_picker_open(void) {
  return ed_color_picker.visible &&
         (ed_color_picker.target_color == ed_sdf_panel_proxy.rgba ||
          ed_color_picker.target_color == ed_sdf_panel_proxy.emissive);
}

static bool sdf_panel_sync_proxy(uint64_t ticket, const SdfPrimitive *prim,
                                 const float position[3]) {
  if (ed_sdf_panel_proxy.ticket != ticket) {
    if (obs_sdf_property_active() &&
        obs_sdf_property_cancel() != OBS_SDF_EDIT_OK) {
      message(MSG_ERROR, "Cannot switch SDF: inspector edit conflict");
      return false;
    }
    if (sdf_panel_picker_open())
      colorpicker_close(&ed_color_picker);
    if (sdf_panel_is_dragging())
      ed_ui_active_id = NULL;
    ed_sdf_panel_proxy.ticket = ticket;
  }
  if (!obs_sdf_property_active() && !sdf_panel_is_dragging() &&
      !sdf_panel_picker_open()) {
    for (unsigned i = 0; i < 3; ++i)
      ed_sdf_panel_proxy.position[i] = position[i];
    for (unsigned i = 0; i < 4; ++i)
      ed_sdf_panel_proxy.rgba[i] = prim->color[i];
    for (unsigned i = 0; i < 3; ++i)
      ed_sdf_panel_proxy.emissive[i] = prim->emissive[i];
    ed_sdf_panel_proxy.emissive[3] = 1.0f;
    ed_sdf_panel_proxy.metallic = prim->metallic;
    ed_sdf_panel_proxy.roughness = prim->roughness;
    ed_sdf_panel_proxy.radius = prim->size[0];
    for (unsigned i = 0; i < 3; ++i)
      ed_sdf_panel_proxy.box_extents[i] = prim->size[i];
    ed_sdf_panel_proxy.operation = prim->operation;
    ed_sdf_panel_proxy.smoothness = prim->smoothness;
    ed_sdf_panel_proxy.emissive_strength = prim->emissiveStrength;
  }
  return true;
}

bool editor_cancel_sdf_property_gesture(void) {
  if (!obs_sdf_property_active())
    return false;
  if (obs_sdf_property_cancel() != OBS_SDF_EDIT_OK) {
    message(MSG_ERROR, "SDF inspector rollback conflict");
    return true;
  }
  if (sdf_panel_picker_open())
    colorpicker_close(&ed_color_picker);
  if (sdf_panel_is_dragging())
    ed_ui_active_id = NULL;
  ed_sdf_panel_proxy.ticket = 0;
  return true;
}

void render_sdf_inspector(float cx, float cy, float cw, float ch) {
  if (g_selected_sdf_index < 0 || g_selected_sdf_index >= (int)scene->sdf_count)
    return;
  SdfPrimitive *prim = &scene->sdfs[g_selected_sdf_index];
  /* The journal knows balls and boxes that stand alone. */
  const bool journal_sphere = !prim->world && prim->type == SDF_TYPE_SPHERE;
  const bool journal_box = !prim->world && prim->type == SDF_TYPE_BOX;
  const bool journal_geometry = journal_sphere || journal_box;
  if (journal_geometry) {
    mat4 __attribute__((aligned(32))) model;
    glm_mat4_inv(prim->inverseTransform, model);
    const float position[3] = {model[3][0], model[3][1], model[3][2]};
    if (!sdf_panel_sync_proxy(
            obs_sculpt_ticket_any_at((uint32_t)g_selected_sdf_index), prim,
            position))
      return;
  }
  uint32_t edit_mask = 0;
  ObsSdfEditValues edit = {0};
  for (unsigned i = 0; i < 4; ++i)
    edit.rgba[i] = prim->color[i];
  edit.metallic = prim->metallic;
  edit.roughness = prim->roughness;
  edit.radius = prim->size[0];
  edit.smoothness = prim->smoothness;
  edit.operation = prim->operation;
  for (unsigned i = 0; i < 3; ++i)
    edit.emissive[i] = prim->emissive[i];
  edit.emissive_strength = prim->emissiveStrength;

  float lh = editor.font->ascent - editor.font->descent + FIELD_EXTRA;
  float col2 = cx + 120.0f;
  float row = cy + ch - PAD;

  static bool s_sec_transform = true;
  static bool s_sec_material = true;

  if (!ed_inspector_show_material_only &&
      begin_section("SDF Transform", &s_sec_transform, cx, &row, cw, lh)) {
    mat4 __attribute__((aligned(32))) transform;
    glm_mat4_inv(prim->inverseTransform, transform);
    vec3 pos = {transform[3][0], transform[3][1], transform[3][2]};
    float *position_control =
        journal_geometry ? ed_sdf_panel_proxy.position : pos;

    bool position_changed = field_vec3(cx, row, col2, cw, "Position",
                                       position_control, "m", 0.05f, -1);
    row -= lh + 6.0f;
    bool shape_changed = false;
    bool box_extents_changed = false;
    if (prim->world && prim->type != SDF_TYPE_TERRAIN) {
      /* What each number of its size is, by kind. */
      static const struct { const char *name; float low, high; } PARTS[8][4] = {
          [SDF_TYPE_SPHERE] = {{"Radius", 0.01f, 500.0f}},
          [SDF_TYPE_BOX] = {{"Half width", 0.01f, 500.0f}, {"Half height", 0.01f, 500.0f}, {"Half depth", 0.01f, 500.0f}, {"Rounding", 0.0f, 50.0f}},
          [SDF_TYPE_CAPSULE] = {{"Radius", 0.01f, 500.0f}, {"Half length", 0.0f, 500.0f}},
          [SDF_TYPE_RING] = {{"Radius", 0.01f, 500.0f}, {"Thickness", 0.01f, 100.0f}},
          [SDF_TYPE_CYLINDER] = {{"Radius", 0.01f, 500.0f}, {"Half height", 0.01f, 500.0f}, {"Rounding", 0.0f, 50.0f}},
          [SDF_TYPE_LAND] = {{"Scale", 0.001f, 1.0f}, {"Height", 0.0f, 100.0f}, {"Lumps", 0.0f, 20.0f}},
          [SDF_TYPE_THINGS] = {{"Radius", 0.1f, 500.0f}, {"Spacing", 0.3f, 20.0f}, {"Size", 0.05f, 10.0f}, {"Balls", 0.0f, 1.0f}}};
      for (int i = 0; i < 4 && prim->type < 8 && PARTS[prim->type][i].name; ++i) {
        if (i)
          row -= lh + 6.0f;
        shape_changed |= field_float(cx, row, col2, cw, PARTS[prim->type][i].name, &prim->size[i], 0.02f, true,
                                     PARTS[prim->type][i].low, PARTS[prim->type][i].high, -1);
      }
      if (prim->type == SDF_TYPE_LAND) {
        row -= lh + 6.0f;
        shape_changed |= field_int(cx, row, col2, cw, "Octaves", &prim->octaves, 1, 12, -1);
      }
    } else if (prim->type == SDF_TYPE_SPHERE) {
      shape_changed |=
          field_float(cx, row, col2, cw, "Radius", &ed_sdf_panel_proxy.radius,
                      0.05f, true, 0.001f, 1000.0f, -1);
    } else if (prim->type == SDF_TYPE_BOX) {
      box_extents_changed =
          field_vec3(cx, row, col2, cw, "Extents",
                     ed_sdf_panel_proxy.box_extents, "m", 0.05f, -1);
    } else if (prim->type == SDF_TYPE_TERRAIN) {
      shape_changed |= field_float(cx, row, col2, cw, "Scale", &prim->size[0],
                                   0.01f, true, 0.001f, 100.0f, -1);
      row -= lh + 6.0f;
      shape_changed |=
          field_int(cx, row, col2, cw, "Octaves", &prim->octaves, 1, 16, -1);
      row -= lh + 6.0f;
      shape_changed |= field_float(cx, row, col2, cw, "Gain", &prim->size[1],
                                   0.01f, true, -2.0f, 2.0f, -1);
      row -= lh + 6.0f;
      shape_changed |=
          field_float(cx, row, col2, cw, "Lacunarity", &prim->size[2], 0.01f,
                      true, 0.1f, 10.0f, -1);
      row -= lh + 6.0f;
      shape_changed |= field_float(cx, row, col2, cw, "Range", &prim->size[3],
                                   0.1f, false, 0.0f, 0.0f, -1);
    }
    row -= lh + 6.0f;

    static const char *op_names[] = {"Union", "Smooth Union",
                                     "Smooth Subtract", "Stain"};
    shape_changed |= field_dropdown(
        cx, row, col2, cw, "Operation",
        journal_sphere ? &ed_sdf_panel_proxy.operation : &prim->operation,
        op_names, NULL, prim->world ? 4 : 3);
    row -= lh + 6.0f;

    const int operation =
        journal_sphere ? ed_sdf_panel_proxy.operation : prim->operation;
    if (operation != SDF_OP_UNION) {
      shape_changed |= field_float(
          cx, row, col2, cw, "Smoothness",
          journal_sphere ? &ed_sdf_panel_proxy.smoothness : &prim->smoothness,
          0.01f, true, 0.0f, 10.0f, -1);
      row -= lh + 6.0f;
    }
    row -= 6.0f;

    if (journal_geometry) {
      if (position_changed) {
        edit_mask |= OBS_SDF_EDIT_POSITION;
        for (unsigned i = 0; i < 3; ++i)
          edit.xyz[i] = position_control[i];
      }
      if (journal_sphere && shape_changed) {
        edit_mask |= OBS_SDF_EDIT_SHAPE;
        edit.radius = ed_sdf_panel_proxy.radius;
        edit.operation = ed_sdf_panel_proxy.operation;
        edit.smoothness = ed_sdf_panel_proxy.smoothness;
      }
      if (journal_box && box_extents_changed) {
        edit_mask |= OBS_SDF_EDIT_BOX;
        for (unsigned i = 0; i < 3; ++i)
          edit.box_extents[i] = ed_sdf_panel_proxy.box_extents[i];
      }
      if (journal_box && shape_changed)
        flushSdfSSBO();
    } else if (position_changed || shape_changed) {
      glm_vec3_copy(pos, transform[3]); /* it stays turned as it was */
      mat4 __attribute__((aligned(32))) inv_result;
      glm_mat4_inv(transform, inv_result);
      memcpy(prim->inverseTransform, &inv_result, sizeof(mat4));
      flushSdfSSBO();
    }
  }

  if (begin_section("Material", &s_sec_material, cx, &row, cw, lh)) {
    float space_w = font_width(editor.font);
    float col2_mat = cx + strlen("Emissive Strength") * space_w + space_w;
    float *preview_color =
        journal_sphere ? ed_sdf_panel_proxy.rgba : prim->color;
    float *preview_metallic =
        journal_sphere ? &ed_sdf_panel_proxy.metallic : &prim->metallic;
    float *preview_roughness =
        journal_sphere ? &ed_sdf_panel_proxy.roughness : &prim->roughness;
    if (journal_sphere) {
      (void)field_vec4_color(cx, row, col2_mat, cw, "Color", preview_color, -1);
      row -= lh + 6.0f;
      (void)field_vec4_color(cx, row, col2_mat, cw, "Emissive",
                             ed_sdf_panel_proxy.emissive, -1);
      row -= lh + 6.0f;
      (void)field_float(cx, row, col2_mat, cw, "Emissive Strength",
                        &ed_sdf_panel_proxy.emissive_strength, 0.1f, true, 0.0f,
                        1e6f, -1);
      row -= lh + 6.0f;
      (void)field_float(cx, row, col2_mat, cw, "Metallic", preview_metallic,
                        0.01f, true, 0.0f, 1.0f, -1);
      row -= lh + 6.0f;
      (void)field_float(cx, row, col2_mat, cw, "Roughness", preview_roughness,
                        0.01f, true, 0.0f, 1.0f, -1);
      row -= lh + 6.0f;
      for (unsigned i = 0; i < 4; ++i) {
        if (preview_color[i] != prim->color[i])
          edit_mask |= OBS_SDF_EDIT_MATERIAL;
        edit.rgba[i] = preview_color[i];
      }
      if (*preview_metallic != prim->metallic ||
          *preview_roughness != prim->roughness)
        edit_mask |= OBS_SDF_EDIT_MATERIAL;
      edit.metallic = *preview_metallic;
      edit.roughness = *preview_roughness;
      for (unsigned i = 0; i < 3; ++i) {
        if (ed_sdf_panel_proxy.emissive[i] != prim->emissive[i])
          edit_mask |= OBS_SDF_EDIT_EMISSION;
        edit.emissive[i] = ed_sdf_panel_proxy.emissive[i];
      }
      if (ed_sdf_panel_proxy.emissive_strength != prim->emissiveStrength)
        edit_mask |= OBS_SDF_EDIT_EMISSION;
      edit.emissive_strength = ed_sdf_panel_proxy.emissive_strength;
    } else if (inspector_draw_pbr_material(
                   cx, &row, col2_mat, cw, lh, preview_color, prim->emissive,
                   &prim->emissiveStrength, preview_metallic, preview_roughness,
                   NULL, NULL, NULL, NULL, NULL, NULL)) {
      flushSdfSSBO();
    }
  }
  ed_rows_end = row;
  if (journal_geometry) {
    const uint32_t index = (uint32_t)g_selected_sdf_index;
    const bool active_input =
        sdf_panel_is_dragging() || sdf_panel_picker_open();
    ObsSdfEditStatus st = OBS_SDF_EDIT_OK;
    if (edit_mask) {
      st = obs_sdf_inspector_validate_edit(edit_mask, &edit);
      /* Preflight before begin: invalid input must not change journal
       * selection or open a speculative group. */
      if (st == OBS_SDF_EDIT_OK && obs_sdf_property_active()) {
        st = obs_sdf_property_preview(index, edit_mask, &edit);
      } else if (st == OBS_SDF_EDIT_OK && active_input) {
        st = obs_sdf_property_begin(index);
        if (st == OBS_SDF_EDIT_OK)
          st = obs_sdf_property_preview(index, edit_mask, &edit);
        if (st != OBS_SDF_EDIT_OK && obs_sdf_property_active())
          (void)obs_sdf_property_cancel();
      } else if (st == OBS_SDF_EDIT_OK) {
        st = obs_sdf_property_apply(index, edit_mask, &edit);
      }
    }
    if (st == OBS_SDF_EDIT_OK && obs_sdf_property_active() && !active_input)
      st = obs_sdf_property_commit();
    if (st != OBS_SDF_EDIT_OK)
      message(MSG_WARNING,
              "SDF inspector edit refused (stale, invalid, conflict)");
  }
}
