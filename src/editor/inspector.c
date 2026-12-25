/// inspector — properties of the selection
#include "../monad/ui_api.h"
#include "editor_internal.h"
#include "gltf_transform_internal.h"
#include "physics.h"
#include "scene_buffers.h"
#include "sdf_property_bridge.h"
#include "sdf_sculpt.h"
#include "window.h"

/// State

static int s_color_picker_object_index = -1;
static bool s_color_picker_targets_sdf;
static Scene *s_color_picker_scene;
static uint64_t s_color_picker_scene_epoch;
static float s_color_picker_value[4];
AdjustPrimitiveState adjust_state = {0};
int g_selected_sdf_index = -1;
float ed_ui_drag_start_y = 0.0f;
float ed_ui_drag_start_val = 0.0f;
/* Renderer-side projection of Monad's persistent inspector mode. */
bool ed_inspector_show_skeleton_only = false;
bool ed_inspector_show_material_only = false;
bool ed_inspector_show_collider_only = false;
bool ed_bone_needs_scroll = false;
TreeViewState ed_bone_tree_state;
ObsScroll ed_inspector_scroll = {.t = 1.0f};
static float s_inspector_end;
float ed_rows_end; /* where native rows stopped */
static float s_inspector_height;
static float s_adjust_anim_t = 0.0f;
static bool s_adjust_anim_opened = false;
bool ed_adjust_visible = false;

/// Implementation

bool editor_set_inspector_mode(const char *subject) {
  ObsMonadInspectorMode mode;
  if (!obs_monad_live_editor_inspector_mode(subject, &mode))
    return false;
  ed_inspector_show_skeleton_only = mode == OBS_MONAD_INSPECTOR_MODE_SKELETON;
  ed_inspector_show_collider_only = mode == OBS_MONAD_INSPECTOR_MODE_COLLIDER;
  ed_inspector_show_material_only = mode == OBS_MONAD_INSPECTOR_MODE_MATERIAL;
  return true;
}

static void on_color_picked(float r, float g, float b, float a, void *user) {
  (void)user;
  if (scene != s_color_picker_scene || !scene)
    return;
  if (s_color_picker_targets_sdf) {
    if (scene->sdf_lifetime_epoch == s_color_picker_scene_epoch &&
        s_color_picker_object_index >= 0 &&
        s_color_picker_object_index < (int)scene->sdf_count) {
      SdfPrimitive *sdf = &scene->sdfs[s_color_picker_object_index];
      sdf->color[0] = r;
      sdf->color[1] = g;
      sdf->color[2] = b;
      sdf->color[3] = a;
      flushSdfSSBO();
    }
  } else if (s_color_picker_object_index >= 0 &&
             scene->mesh_revision == s_color_picker_scene_epoch &&
             s_color_picker_object_index < (int)scene->meshes.count) {
    Mesh *mesh = &scene->meshes.items[s_color_picker_object_index];
    mesh->baseColorFactor[0] = r;
    mesh->baseColorFactor[1] = g;
    mesh->baseColorFactor[2] = b;
    mesh->baseColorFactor[3] = a;
    markMeshesSSBODirty(&context);
  }
}

bool inspector_draw_pbr_material(float cx, float *row, float col2_mat,
                                        float cw, float lh, vec4 color,
                                        vec3 emissive, float *em_str,
                                        float *metallic, float *roughness,
                                        float *transmission, float *ior,
                                        float *thickness, vec3 atten_color,
                                        float *atten_dist, float *dispersion) {
  bool mat_changed = false;
  bool sync_proxies = (!ed_color_picker.visible && ed_ui_active_id == NULL);

  if (color)
    mat_changed |= field_vec4_color(cx, *row, col2_mat, cw, "Color", color, -1);
  *row -= lh + 6.0f;

  if (emissive) {
    static vec4 s_proxy_emissive = {0};
    if (sync_proxies) {
      memcpy(s_proxy_emissive, emissive, 3 * sizeof(float));
      s_proxy_emissive[3] = 1.0f;
    }
    if (field_vec4_color(cx, *row, col2_mat, cw, "Emissive", s_proxy_emissive,
                         -1)) {
      memcpy(emissive, s_proxy_emissive, 3 * sizeof(float));
      mat_changed = true;
    }
    *row -= lh + 6.0f;
  }

  if (em_str) {
    mat_changed |= field_float(cx, *row, col2_mat, cw, "Emissive Strength",
                               em_str, 0.1f, true, 0.0f, 1e6f, -1);
    *row -= lh + 6.0f;
  }

  if (metallic) {
    mat_changed |= field_float(cx, *row, col2_mat, cw, "Metallic", metallic,
                               0.01f, true, 0.0f, 1.0f, -1);
    *row -= lh + 6.0f;
  }

  if (roughness) {
    mat_changed |= field_float(cx, *row, col2_mat, cw, "Roughness", roughness,
                               0.01f, true, 0.0f, 1.0f, -1);
    *row -= lh + 6.0f;
  }

  if (transmission) {
    mat_changed |= field_float(cx, *row, col2_mat, cw, "Transmission",
                               transmission, 0.01f, true, 0.0f, 1.0f, -1);
    *row -= lh + 6.0f;
  }

  if (ior) {
    mat_changed |= field_float(cx, *row, col2_mat, cw, "IOR", ior, 0.01f, true,
                               1.0f, 3.0f, -1);
    *row -= lh + 6.0f;
  }

  if (thickness) {
    mat_changed |= field_float(cx, *row, col2_mat, cw, "Thickness", thickness,
                               0.01f, true, 0.0f, 100.0f, -1);
    *row -= lh + 6.0f;
  }

  if (atten_color) {
    static vec4 s_proxy_atten = {0};
    if (sync_proxies) {
      memcpy(s_proxy_atten, atten_color, 3 * sizeof(float));
      s_proxy_atten[3] = 1.0f;
    }
    if (field_vec4_color(cx, *row, col2_mat, cw, "Atten. Color", s_proxy_atten,
                         -1)) {
      memcpy(atten_color, s_proxy_atten, 3 * sizeof(float));
      mat_changed = true;
    }
    *row -= lh + 6.0f;
  }

  if (atten_dist) {
    mat_changed |= field_float(cx, *row, col2_mat, cw, "Atten. Distance",
                               atten_dist, 0.1f, true, 0.0f, 1e6f, -1);
    *row -= lh + 6.0f;
  }

  if (dispersion) {
    mat_changed |= field_float(cx, *row, col2_mat, cw, "Dispersion", dispersion,
                               0.01f, true, 0.0f, 1.0f, -1);
    *row -= lh + 6.0f;
  }

  *row -= 6.0f;
  return mat_changed;
}

static void render_image_inspector_content(float cx, float cy, float cw,
                                           float ch) {
  ImageViewerState *iv = &ed_image_viewer;
  Texture2D *tex = texture_pool_get(iv->tex_idx);
  if (!tex)
    return;

  float lh = editor.font->ascent - editor.font->descent + FIELD_EXTRA;
  float space_w = font_width(editor.font);

  // Align dynamically to the longest label!
  float col2 = cx + strlen("Formatted Mem") * space_w + space_w * 2.0f;
  float row = cy + ch - PAD;

  static bool s_sec_file_info = true;
  static bool s_sec_dimensions = true;
  static bool s_sec_texture_data = true;

  // ── File Info ──────────────────────────────────────────────────────────
  if (begin_section("File Info", &s_sec_file_info, cx, &row, cw, lh)) {
    field_text(cx, row, col2, cw, "Name", iv->filename, -1);
    row -= lh + 6.0f;

    const char *ext = strrchr(iv->filename, '.');
    field_text(cx, row, col2, cw, "Type", ext ? ext : "Unknown", -1);
    row -= lh + 6.0f;

    char size_str[64];
    if (iv->file_size < 1024)
      snprintf(size_str, sizeof(size_str), "%zu Bytes", iv->file_size);
    else if (iv->file_size < 1024 * 1024)
      snprintf(size_str, sizeof(size_str), "%.2f KB", iv->file_size / 1024.0f);
    else
      snprintf(size_str, sizeof(size_str), "%.2f MB",
               iv->file_size / (1024.0f * 1024.0f));
    field_text(cx, row, col2, cw, "Size on Disk", size_str, -1);
    row -= lh + 6.0f;
    row -= 6.0f;
  }

  // ── Dimensions ─────────────────────────────────────────────────────────
  if (begin_section("Dimensions", &s_sec_dimensions, cx, &row, cw, lh)) {
    char buf[64];
    snprintf(buf, sizeof(buf), "%d px", tex->width);
    field_text(cx, row, col2, cw, "Width", buf, -1);
    row -= lh + 6.0f;

    snprintf(buf, sizeof(buf), "%d px", tex->height);
    field_text(cx, row, col2, cw, "Height", buf, -1);
    row -= lh + 6.0f;

    float aspect = (float)tex->width / (float)tex->height;
    snprintf(buf, sizeof(buf), "%.3f", aspect);
    field_text(cx, row, col2, cw, "Aspect Ratio", buf, -1);
    row -= lh + 6.0f;
    row -= 6.0f;
  }

  // ── Texture Data ───────────────────────────────────────────────────────
  if (begin_section("Texture Data", &s_sec_texture_data, cx, &row, cw, lh)) {
    char buf[64];
    char size_str[64];
    // Exact mathematical VRAM usage for an uncompressed RGBA8 texture
    size_t mem_size = (size_t)tex->width * (size_t)tex->height * 4;
    snprintf(buf, sizeof(buf), "%zu Bytes", mem_size);
    field_text(cx, row, col2, cw, "Memory Size", buf, -1);
    row -= lh + 6.0f;

    if (mem_size < 1024)
      snprintf(size_str, sizeof(size_str), "%zu B", mem_size);
    else if (mem_size < 1024 * 1024)
      snprintf(size_str, sizeof(size_str), "%.2f KB", mem_size / 1024.0f);
    else
      snprintf(size_str, sizeof(size_str), "%.2f MB",
               mem_size / (1024.0f * 1024.0f));

    field_text(cx, row, col2, cw, "Formatted Mem", size_str, -1);
    row -= lh + 6.0f;

    field_text(cx, row, col2, cw, "Internal Format", "RGBA8 Unorm", -1);
    row -= lh + 6.0f;
    field_text(cx, row, col2, cw, "Color Space", "sRGB", -1);
    row -= lh + 6.0f;
    field_text(cx, row, col2, cw, "Bit Depth", "8-bit", -1);
    row -= lh + 6.0f;
    field_text(cx, row, col2, cw, "Has Alpha", "Yes", -1);
    row -= lh + 6.0f;
    field_text(cx, row, col2, cw, "Alpha Mode", "Straight", -1);
    row -= lh + 6.0f;
    row -= 6.0f;
  }
  ed_rows_end = row;
}

static void bone_on_select(int index, const TreeViewItem *item) {
  ed_bone_tree_state.selected_index = index;
  editor_selected_bone = item->user_data;
  (void)editor_set_inspector_mode("skeleton");
  scene_tree_expand_to_mesh(editor.inspector.selected_mesh_index);
}

static void bone_on_toggle_expand(int index, const TreeViewItem *item) {
  (void)index;
  OmdlNode *node = (OmdlNode *)item->user_data;
  if (!node)
    return;
  bool target_expanded = false;
  if (obs_monad_live_editor_hierarchy_expansion(node->expanded,
                                                &target_expanded))
    node->expanded = target_expanded;
}


/// Moving the selection
//
// A whole model moves as one; one mesh of a model moves its node; anything
// else moves by itself. Matrices are relative to the parent.

bool editor_mesh_transform(mat4 out) {
  const int index = editor.inspector.selected_mesh_index;
  if (!scene || index < 0 || index >= (int)scene->meshes.count)
    return false;
  GLTFInstance *instance = find_gltf_instance_for_mesh(index);
  if (instance && editor_gltf_group_is_selected(instance))
    glm_mat4_copy(instance->instance_transform, out);
  else
    glm_mat4_copy(scene->meshes.items[index].local_transform, out);
  return true;
}

bool editor_mesh_transform_set(mat4 edited_local) {
  mat4 original_transform;
  if (!editor_mesh_transform(original_transform))
    return false;
  const int index = editor.inspector.selected_mesh_index;
  Mesh *m = &scene->meshes.items[index];
  GLTFInstance *instance = find_gltf_instance_for_mesh(index);
  const bool whole_gltf = instance && editor_gltf_group_is_selected(instance);
  if (whole_gltf) {
    mat4 inverse_old, delta;
    glm_mat4_inv(original_transform, inverse_old);
    glm_mat4_mul(edited_local, inverse_old, delta);
    glm_mat4_copy(edited_local, instance->instance_transform);
    for (size_t i = 0; i < instance->mesh_count; ++i) {
      Mesh *member =
          &scene->meshes.items[instance->mesh_start_index + i];
      glm_mat4_mul(delta, member->model, member->model);
      physics_set_transform(member);
    }
  } else if (instance) {
    const int32_t node_idx =
        editor_gltf_mesh_node(instance, index);
    mat4 parent_world;
    if (editor_gltf_parent_world(instance, node_idx,
                                 parent_world)) {
      editor_gltf_store_node_local(instance, node_idx, m,
                                   edited_local);
      glm_mat4_mul(parent_world, edited_local, m->model);
      editor_gltf_store_node_world(instance, node_idx,
                                   m->model);
      for (size_t i = 0; i < instance->mesh_count; ++i) {
        Mesh *member =
            &scene->meshes
                 .items[instance->mesh_start_index + i];
        if (editor_gltf_mesh_node(
                instance,
                (int)(instance->mesh_start_index + i)) ==
            node_idx) {
          physics_set_transform(member);
        }
      }
    }
  } else {
    glm_mat4_copy(edited_local, m->local_transform);
    glm_mat4_copy(edited_local, m->model);
    physics_set_transform(m);
  }
  markMeshesSSBODirty(&context);
  return true;
}

/// Rows Monad asks for by name

static float skeleton_rows(float cx, float row, float cw) {
  InspectorState *s = &editor.inspector;
  if (s->selected_mesh_index < 0 ||
      s->selected_mesh_index >= (int)scene->meshes.count)
    return row;
  Mesh *m = &scene->meshes.items[s->selected_mesh_index];
  if (m->jointCount <= 0 && m->morphCount <= 0)
    return row;
  const float lh = editor.font->ascent - editor.font->descent + FIELD_EXTRA;
  const float col2 = cx + 90.0f;
  const float col2_anim = cx + 11.0f * font_width(editor.font);
  static bool s_sec_animation = true;
  if (begin_section("Skeleton", &s_sec_animation, cx, &row, cw, lh)) {

    field_toggle(cx, row, col2_anim, cw, "Show Bones", &editor_show_bones,
                 -1);
    row -=
        lh -
        2.0f; // Pull the bones tree significantly closer to the toggle line

    if (m->jointCount > 0) {
      GLTFInstance *inst =
          find_gltf_instance_for_mesh(s->selected_mesh_index);

      if (inst && inst->gltf_data && m->node) {
        OmdlSceneGraph *osg = (OmdlSceneGraph *)inst->gltf_data;
        uint32_t node_idx = (uint32_t)(uintptr_t)m->node;
        int32_t skin_idx = osg->nodes[node_idx].skin_idx;

        if (skin_idx >= 0) {
          OmdlSkin *skin = &osg->skins[skin_idx];
          static bool is_joint[4096];
          memset(is_joint, 0, sizeof(is_joint));
          for (uint32_t j = 0; j < skin->joints_count; j++) {
            uint32_t j_node = osg->skin_joints[skin->joints_offset + j];
            if (j_node < 4096)
              is_joint[j_node] = true;
          }

          static TreeViewItem bone_items[1024];
          int b_item_count = 0;

          typedef struct {
            int32_t idx;
            int32_t depth;
          } BStackEntry;
          static BStackEntry bstack[1024];
          int btop = 0;

          int32_t rev_roots[256];
          int rev_rcount = 0;
          for (uint32_t j = 0; j < skin->joints_count; j++) {
            uint32_t j_node = osg->skin_joints[skin->joints_offset + j];
            int32_t p = osg->nodes[j_node].parent;
            if (p < 0 || !is_joint[p]) {
              rev_roots[rev_rcount++] = j_node;
            }
          }

          for (int i = rev_rcount - 1; i >= 0; i--) {
            bstack[btop++] = (BStackEntry){rev_roots[i], 0};
          }

          while (btop > 0 && b_item_count < 1024) {
            BStackEntry e = bstack[--btop];
            int32_t curr_idx = e.idx;
            int32_t d = e.depth;
            OmdlNode *curr_node = &osg->nodes[curr_idx];

            TreeViewItem *tv = &bone_items[b_item_count++];
            tv->name = curr_node->name;
            tv->type = TREE_ITEM_FILE;
            tv->tag = 0;
            tv->depth = d;
            tv->expanded = curr_node->expanded;

            if (curr_node == editor_selected_bone) {
              ed_bone_tree_state.selected_index = b_item_count - 1;
            }

            tv->selected =
                (ed_bone_tree_state.selected_index == b_item_count - 1);
            tv->icon = OBS_ICON_BONE;
            tv->icon_tint = CT.bone;
            tv->has_visibility = false;
            tv->user_data = curr_node;

            int32_t rev_children[256];
            int rev_ccount = 0;
            for (uint32_t j = 0; j < skin->joints_count; j++) {
              uint32_t c_node = osg->skin_joints[skin->joints_offset + j];
              if (osg->nodes[c_node].parent == curr_idx) {
                rev_children[rev_ccount++] = c_node;
              }
            }

            if (rev_ccount > 0)
              tv->type = TREE_ITEM_GROUP;

            if (curr_node->expanded) {
              for (int i = rev_ccount - 1; i >= 0; i--) {
                if (btop < 1024) {
                  bstack[btop++] = (BStackEntry){rev_children[i], d + 1};
                }
              }
            }
          }

          float tree_h = 320.0f;
          row -= tree_h;

          ed_box(cx - 6.0f, row, cw + 12.0f, tree_h, ED_RADIUS, CT.bg_deepest);

          static const TreeViewCallbacks bone_cb = {
              .on_select = bone_on_select,
              .on_toggle_expand = bone_on_toggle_expand,
          };
          if (ed_bone_needs_scroll) {
            ed_bone_needs_scroll = false;
            if (ed_bone_tree_state.selected_index >= 0)
              tree_view_reveal(&ed_bone_tree_state,
                               ed_bone_tree_state.selected_index, tree_h);
          }
          tree_view_render(&ed_bone_tree_state, bone_items, b_item_count, cx,
                           row, cw, tree_h, NULL, &bone_cb);
          row -=
              24.0f; // Added extra vertical padding before Transform fields

          if (ed_bone_tree_state.selected_index >= 0 &&
              ed_bone_tree_state.selected_index < b_item_count) {
            OmdlNode *bnode =
                (OmdlNode *)bone_items[ed_bone_tree_state.selected_index]
                    .user_data;

            vec3 pos;
            glm_vec3_copy(bnode->translation, pos);
            vec3 scale;
            glm_vec3_copy(bnode->scale, scale);

            vec3 euler;
            mat4 rmat;
            glm_quat_mat4(bnode->rotation, rmat);
            glm_euler_angles(rmat, euler);
            vec3 rot_deg = {glm_deg(euler[0]), glm_deg(euler[1]),
                            glm_deg(euler[2])};

            bool b_changed = false;
            b_changed |= field_vec3(cx, row, col2, cw, "Position", pos, "m",
                                    0.05f, -1);
            row -= lh + 6.0f;
            b_changed |= field_vec3(cx, row, col2, cw, "Rotation", rot_deg,
                                    "°", 0.5f, -1);
            row -= lh + 6.0f;
            b_changed |=
                field_vec3(cx, row, col2, cw, "Scale", scale, "x", 0.02f, -1);
            row -= lh + 6.0f;

            if (b_changed) {
              // Calculate a delta matrix for the world offset
              mat4 new_local;
              glm_mat4_identity(new_local);
              glm_translate(new_local, pos);
              mat4 new_rmat;
              glm_mat4_identity(new_rmat);
              glm_rotate_z(new_rmat, glm_rad(rot_deg[2]), new_rmat);
              glm_rotate_y(new_rmat, glm_rad(rot_deg[1]), new_rmat);
              glm_rotate_x(new_rmat, glm_rad(rot_deg[0]), new_rmat);
              glm_mat4_mul(new_local, new_rmat, new_local);
              glm_scale(new_local, scale);

              mat4 old_local;
              glm_mat4_identity(old_local);
              glm_translate(old_local, bnode->translation);
              mat4 old_r;
              glm_quat_mat4(bnode->rotation, old_r);
              glm_mat4_mul(old_local, old_r, old_local);
              glm_scale(old_local, bnode->scale);

              int32_t bnode_idx = (int32_t)(bnode - osg->nodes);
              int32_t p_idx = bnode->parent;
              mat4 p_world;
              glm_mat4_identity(p_world);
              if (p_idx >= 0)
                glm_mat4_copy(osg->world_transforms[p_idx], p_world);

              mat4 old_world;
              glm_mat4_mul(p_world, old_local, old_world);
              mat4 new_world;
              glm_mat4_mul(p_world, new_local, new_world);

              mat4 inv_old_world;
              glm_mat4_inv(old_world, inv_old_world);
              mat4 world_delta;
              glm_mat4_mul(new_world, inv_old_world, world_delta);

              // Find this bone's override index (j)
              int local_j = -1;
              uint32_t mesh_node_idx = (uint32_t)(uintptr_t)m->node;
              int32_t skin_idx = osg->nodes[mesh_node_idx].skin_idx;
              if (skin_idx >= 0) {
                OmdlSkin *skin = &osg->skins[skin_idx];
                for (uint32_t j = 0; j < skin->joints_count; j++) {
                  if (osg->skin_joints[skin->joints_offset + j] ==
                      (uint32_t)bnode_idx) {
                    local_j = j;
                    break;
                  }
                }
              }

              if (local_j >= 0) {
                MeshBoneOverride *override =
                    mesh_bone_override_get(m, (uint32_t)local_j, true);
                if (override) {
                  if (!override->active) {
                    glm_mat4_identity(override->world_offset);
                    override->active = true;
                  }
                  glm_mat4_mul(world_delta, override->world_offset,
                               override->world_offset);
                }
              }

              // Also sync to local transform for un-animated bones so
              // inspector displays it right
              glm_vec3_copy(pos, bnode->translation);
              glm_vec3_copy(scale, bnode->scale);
              glm_mat4_quat(new_rmat, bnode->rotation);
            }
          }
          row -= 6.0f;
        }
      }
    }

    if (m->morphCount > 0) {
      text(editor.font, "Morph Targets", cx, row, CT.text);
      row -= lh + 6.0f;
      if (m->morph_data) {
        for (int i = 0; i < m->morphCount && i < 8; i++) {
          char wlbl[32];
          snprintf(wlbl, sizeof wlbl, "  Target %d", i);
          if (field_float(cx, row, col2_anim, cw, wlbl,
                          &m->morph_data->weights[i], 0.01f, true, 0.0f, 1.0f,
                          -1)) {
            markMeshesSSBODirty(&context);
          }
          row -= lh + 6.0f;
        }
      }
    }
  }
  return row;
}

float editor_native_rows(const char *name, float x, float row, float w) {
  if (strcmp(name, "skeleton") == 0)
    return skeleton_rows(x, row, w);
  if (strcmp(name, "blob") == 0) {
    ed_rows_end = row;
    render_sdf_inspector(x, row, w, PAD);
    return ed_rows_end;
  }
  if (strcmp(name, "image") == 0 && ed_image_viewer.visible) {
    ed_rows_end = row;
    render_image_inspector_content(x, row, w, PAD);
    return ed_rows_end;
  }
  return row;
}

static void render_inspector_content(float cx, float cy, float cw, float ch) {
  if (obs_sdf_property_active()) {
    const bool selected_sdf =
        g_selected_sdf_index >= 0 &&
        g_selected_sdf_index < (int)scene->sdf_count &&
        obs_sculpt_ticket_any_at((uint32_t)g_selected_sdf_index) ==
            ed_sdf_panel_proxy.ticket;
    if (!selected_sdf) {
      (void)editor_cancel_sdf_property_gesture();
      if (obs_sdf_property_active())
        return;
    }
  }
  /* A panel is a Monad procedure; it is asked again every frame. */
  const float left = obs_monad_ui_render_panel(cx, cy + ch - PAD - 8.0f, cw);
  s_inspector_end = left;
}

void render_right_panel(Panel *panel, float px, float py, float pw,
                               float ph) {
  if (!editor.font)
    return;
  float cx, cy, cw, ch;
  content_area(panel, px, py, pw, ph, &cx, &cy, &cw, &ch);

  // split_y represents the exact pixel boundary between the two views
  float split_y = cy + ch * (1.0f - editor.inspector_fs_split);

  // Splitter Interaction (Mapped directly to the FileSystem titlebar)
  bool split_hovered = (ed_ui_mx >= cx - PAD && ed_ui_mx <= cx + cw + PAD &&
                        ed_ui_my >= split_y - TITLE_H && ed_ui_my <= split_y);

  if (split_hovered && ed_ui_mclicked && ed_ui_active_id == NULL) {
    double now = glfwGetTime();
    if (editor.fs_collapsed) {
      editor.fs_collapsed = false;
      editor.fs_split_start = editor.inspector_fs_split;
      editor.fs_split_target =
          editor.fs_split_saved > 0.0f ? editor.fs_split_saved : 0.5f;
      editor.fs_anim_t = 0.0f;
    } else if (now - editor.last_tab_click_time < 0.3) {
      editor.fs_collapsed = true;
      editor.fs_split_saved = editor.inspector_fs_split;
      editor.fs_split_start = editor.inspector_fs_split;
      editor.fs_split_target = 1.0f - (TITLE_H / ch);
      editor.fs_anim_t = 0.0f;
    } else {
      ed_ui_active_id = &editor.inspector_fs_split;
      ed_ui_drag_start_val = editor.inspector_fs_split;
      ed_ui_drag_start_y = (float)ed_ui_my;
    }
    editor.last_tab_click_time = now;
  }

  if (ed_ui_active_id == &editor.inspector_fs_split) {
    float delta = ((float)ed_ui_my - ed_ui_drag_start_y) / ch;
    float max_split = 1.0f - (TITLE_H / ch);
    editor.inspector_fs_split =
        clampf(ed_ui_drag_start_val - delta, 0.1f, max_split);
    editor.fs_split_target = editor.inspector_fs_split;
    editor.fs_anim_t = 1.0f;
    editor.fs_collapsed = false;
    split_y = cy + ch * (1.0f - editor.inspector_fs_split);
  }

  float insp_ch = (cy + ch) - split_y;
  if (insp_ch > 20.0f) {
    /* Rows scrolled out of view must not answer the pointer. */
    const bool inside = ui_hovered(px, split_y, pw, insp_ch);
    const double pointer_y = ed_ui_my;
    ed_scroll_begin(&ed_inspector_scroll, px, split_y, pw - 2.0f, insp_ch,
                    s_inspector_height, 24.0f);
    if (!inside)
      ed_ui_my = -100000.0;
    const float shift = ed_inspector_scroll.y;
    s_inspector_end = split_y + shift;
    render_inspector_content(cx, split_y + shift, cw - 4.0f, insp_ch);
    ed_ui_my = pointer_y;
    ed_scroll_end();
    /* As tall as it turned out; a little air follows the last row. */
    s_inspector_height = split_y + insp_ch + shift - s_inspector_end + PAD;
  }

  float fs_ch = split_y - cy;
  if (fs_ch > 20.0f) {
    render_filesystem_content(cx, cy, cw, fs_ch);
  }
}

void cb_open_color_picker(void) {
  float sh = (float)context.drawExtent.height;
  float raw_y = sh - ed_ui_my;
  const int mesh_index = editor.inspector.selected_mesh_index;
  if (mesh_index >= 0 && mesh_index < (int)scene->meshes.count) {
    Mesh *m = &scene->meshes.items[mesh_index];
    s_color_picker_targets_sdf = false;
    s_color_picker_object_index = mesh_index;
    s_color_picker_scene = scene;
    s_color_picker_scene_epoch = scene->mesh_revision;
    memcpy(s_color_picker_value, m->baseColorFactor,
           sizeof(s_color_picker_value));
    colorpicker_open(&ed_color_picker, ed_ui_mx, raw_y, s_color_picker_value,
                     s_color_picker_value, on_color_picked, NULL);
    return;
  }
  if (g_selected_sdf_index >= 0 &&
      g_selected_sdf_index < (int)scene->sdf_count) {
    s_color_picker_targets_sdf = true;
    s_color_picker_object_index = g_selected_sdf_index;
    s_color_picker_scene = scene;
    s_color_picker_scene_epoch = scene->sdf_lifetime_epoch;
    memcpy(s_color_picker_value, scene->sdfs[g_selected_sdf_index].color,
           sizeof(s_color_picker_value));
    colorpicker_open(&ed_color_picker, ed_ui_mx, raw_y, s_color_picker_value,
                     s_color_picker_value, on_color_picked, NULL);
    return;
  }
  message(MSG_WARNING, "Select a mesh or SDF primitive to pick its color.");
}

void cb_close_color_picker(void) { colorpicker_close(&ed_color_picker); }

ColorPickerState *editor_color_picker(void) { return &ed_color_picker; }

void adjust_panel_reset_anim(void) {
  s_adjust_anim_t = 0.0f;
  s_adjust_anim_opened = false;
  ed_adjust_visible = true;
}

void editor_adjust_panel_rect(float *x, float *y, float *w, float *h) {
  *w = 340.0f;
  *h = 250.0f;
  *x = editor_panel_visible_extent(PANEL_LEFT) + 16.0f;
  *y = 20.0f;
}

void render_adjust_panel(void) {
  if (!editor.font)
    return;

  // Detect fresh open: reset anim_t to 0 so it always slides up from below
  if (!s_adjust_anim_opened) {
    s_adjust_anim_t = 0.0f;
    s_adjust_anim_opened = true;
    ed_adjust_visible = true;
  }

  // Drive animation toward target: 1.0 when open, 0.0 when closing
  float target = adjust_state.active ? 1.0f : 0.0f;
  s_adjust_anim_t += (target - s_adjust_anim_t) * 6.0f * ed_ui_dt;
  if (fabsf(target - s_adjust_anim_t) < 0.0005f)
    s_adjust_anim_t = target;

  // Once fully closed, stop rendering
  if (!adjust_state.active && s_adjust_anim_t <= 0.0005f) {
    ed_adjust_visible = false;
    return;
  }

  float eased = ease_cubic_out(s_adjust_anim_t);

  float x, y, w, h;
  editor_adjust_panel_rect(&x, &y, &w, &h);
  y = lerpf(-(h + 10.0f), y, eased);

  ed_shadow(x, y, w, h, 8.0f);
  ed_frame(x, y, w, h, 8.0f, ed_line_color(), CT.bg);
  exQuad2D((vec2){x + 1.0f, y + h - TITLE_H}, (vec2){w - 2.0f, TITLE_H - 1.0f},
           (vec4){7.0f, 7.0f, 0.0f, 0.0f}, 0.0f, CT.bg_alt, CT.bg_alt);

  const char *title = "Adjust Primitive";
  if (adjust_state.type == ADJUST_PRIMITIVE_TORUS)
    title = "Add Torus";
  text(editor.font, title, x + PAD, ed_baseline(y + h - TITLE_H, TITLE_H), CT.text);

  float cx = x + PAD;
  float cw = w - PAD * 2.0f;
  float col2 = cx + 155.0f; // Pushed right to clear text labels perfectly!
  float lh = editor.font->ascent - editor.font->descent + FIELD_EXTRA;
  float row = y + h - TITLE_H - PAD - 6.0f;

  bool changed = false;

  if (adjust_state.type == ADJUST_PRIMITIVE_TORUS) {
    if (field_int(cx, row, col2, cw, "Major Segments",
                  &adjust_state.torus_major_segs, 3, 128, -1))
      changed = true;
    row -= lh + 6.0f;

    if (field_int(cx, row, col2, cw, "Minor Segments",
                  &adjust_state.torus_minor_segs, 3, 64, -1))
      changed = true;
    row -= lh + 6.0f;

    if (field_float(cx, row, col2, cw, "Major Radius",
                    &adjust_state.torus_major_rad, 0.01f, true, 0.01f, 100.0f,
                    -1))
      changed = true;
    row -= lh + 6.0f;

    if (field_float(cx, row, col2, cw, "Minor Radius",
                    &adjust_state.torus_minor_rad, 0.01f, true, 0.01f, 100.0f,
                    -1))
      changed = true;
    row -= lh + 10.0f;
  }

  if (field_vec3_expanded(cx, &row, col2, cw, "Position", adjust_state.position,
                          0.05f))
    changed = true;
  if (field_vec3_expanded(cx, &row, col2, cw, "Rotation", adjust_state.rotation,
                          0.5f))
    changed = true;

  if (changed) {
    extern void regenerate_active_primitive(void);
    regenerate_active_primitive();
  }
}

void inspector_show_collider(void) {
  (void)editor_set_inspector_mode("collider");
}

void inspector_show_material(void) {
  (void)editor_set_inspector_mode("material");
}
