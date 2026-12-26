/// view_pick — from a pixel to a ray, and to whatever gives that pixel its colour
#include "camera.h"
#include "context.h"
#include "editor.h"
#include "editor_frames.h"
#include "field_gpu.h"
#include "gizmo.h"
#include "pick.h"
#include "scene.h"
#include "sdf_sculpt.h"
#include "viewport_coordinates.h"
#include "world_shape.h"
#include <GLFW/glfw3.h>
#include <math.h>

/// Rays

// Unproject a screen pixel to a world-space ray.
void gizmo_pixel_ray(double sx, double sy, vec3 out_origin, vec3 out_dir) {
  float sw = (float)context.drawExtent.width;
  float sh = (float)context.drawExtent.height;
  float vx = 0.0f, vy = 0.0f;
  float vw = sw, vh = sh;
  if (obs_editor_frame_selected_viewport(&vx, &vy, &vw, &vh)) {
    sx -= vx;
    sy -= vy;
    sw = vw;
    sh = vh;
  }
  float ndcX = (2.0f * (float)sx / sw) - 1.0f;
  float ndcY = 1.0f - (2.0f * (float)sy / sh);

  mat4 inv_vp;
  mat4 vp;
  glm_mat4_mul(camera.projection_matrix, camera.view_matrix, vp);
  glm_mat4_inv(vp, inv_vp);

  // If using standard cglm projection (glm_perspective), the clip depth is [-1,
  // 1]. Unprojecting from 0.0 starts the ray halfway into the scene, missing
  // front objects!
  vec4 near4 = {ndcX, ndcY, -1.0f, 1.0f};
  vec4 far4 = {ndcX, ndcY, 1.0f, 1.0f};
  vec4 near_w, far_w;
  glm_mat4_mulv(inv_vp, near4, near_w);
  glm_mat4_mulv(inv_vp, far4, far_w);

  if (near_w[3] != 0.0f)
    glm_vec4_scale(near_w, 1.0f / near_w[3], near_w);
  if (far_w[3] != 0.0f)
    glm_vec4_scale(far_w, 1.0f / far_w[3], far_w);

  glm_vec3_copy((vec3){near_w[0], near_w[1], near_w[2]}, out_origin);
  vec3 dir;
  glm_vec3_sub((vec3){far_w[0], far_w[1], far_w[2]}, out_origin, dir);
  glm_vec3_normalize(dir);
  glm_vec3_copy(dir, out_dir);
}

/* GLFW reports logical window coordinates, which are not framebuffer
 * coordinates on HiDPI displays. Both SDF selection and drag share the same
 * real camera matrices; drag capture can continue beyond the window edges. */
bool gizmo_cursor_ray(double x, double y, bool captured, vec3 origin,
                             vec3 direction) {
  if (!context.window)
    return false;
  int ww = 0, wh = 0;
  glfwGetWindowSize(context.window, &ww, &wh);
  ObsViewportPixel p;
  if (!obs_viewport_cursor_pixel(x, y, ww, wh, context.drawExtent.width,
                                 context.drawExtent.height, captured, &p))
    return false;
  float vx = 0.0f, vy = 0.0f;
  float vw = (float)context.drawExtent.width;
  float vh = (float)context.drawExtent.height;
  if (obs_editor_frame_selected_viewport(&vx, &vy, &vw, &vh)) {
    const double bottom_y = obs_viewport_bottom_y_from_top(
        (float)p.y, (float)context.drawExtent.height);
    if (!captured &&
        (p.x < vx || p.x >= vx + vw || bottom_y < vy || bottom_y > vy + vh))
      return false;
  }
  gizmo_pixel_ray(p.x,
                obs_viewport_bottom_y_from_top(
                    (float)p.y, (float)context.drawExtent.height),
                origin, direction);
  return isfinite(origin[0]) && isfinite(origin[1]) && isfinite(origin[2]) &&
         isfinite(direction[0]) && isfinite(direction[1]) &&
         isfinite(direction[2]) && glm_vec3_norm(direction) > 1e-8f;
}
bool gizmo_screen_ray(double x, double y, vec3 origin, vec3 direction) {
  return gizmo_cursor_ray(x, y, false, origin, direction);
}

// Ray vs AABB intersection. Returns t (distance) or -1 on miss.
static float ray_aabb(vec3 ro, vec3 rd, vec3 bmin, vec3 bmax) {
  float tmin = -1e9f, tmax = 1e9f;
  for (int i = 0; i < 3; i++) {
    if (fabsf(rd[i]) < 1e-7f) {
      if (ro[i] < bmin[i] || ro[i] > bmax[i])
        return -1.0f;
    } else {
      float t1 = (bmin[i] - ro[i]) / rd[i];
      float t2 = (bmax[i] - ro[i]) / rd[i];
      if (t1 > t2) {
        float tmp = t1;
        t1 = t2;
        t2 = tmp;
      }
      tmin = t1 > tmin ? t1 : tmin;
      tmax = t2 < tmax ? t2 : tmax;
      if (tmin > tmax)
        return -1.0f;
    }
  }
  return tmin > 0.0f ? tmin : tmax;
}

bool gizmo_world_pixel(vec3 world, vec2 pixel) {
  float x = 0.0f, y = 0.0f, w = (float)context.drawExtent.width, h = (float)context.drawExtent.height;
  (void)obs_editor_frame_selected_viewport(&x, &y, &w, &h);
  mat4 vp;
  glm_mat4_mul(camera.projection_matrix, camera.view_matrix, vp);
  vec4 clip;
  glm_mat4_mulv(vp, (vec4){world[0], world[1], world[2], 1.0f}, clip);
  if (!(clip[3] > 1e-4f))
    return false;
  pixel[0] = x + (0.5f + 0.5f * clip[0] / clip[3]) * w;
  pixel[1] = y + (0.5f - 0.5f * clip[1] / clip[3]) * h;
  return true;
}

/// Picking

/* A framebuffer pixel and its depth, back in the world. */
static void pixel_to_world(double x, double y, float depth, vec3 out) {
  /* The scene fills its pane, not the window: the mode line is below it. */
  const float height = (float)context.drawExtent.height;
  float pane_x = 0.0f, pane_y = 0.0f;
  float pane_w = (float)context.drawExtent.width, pane_h = height;
  (void)obs_editor_frame_selected_viewport(&pane_x, &pane_y, &pane_w, &pane_h);
  const float top = height - pane_y - pane_h;
  mat4 vp, inverse;
  glm_mat4_mul(camera.projection_matrix, camera.view_matrix, vp);
  glm_mat4_inv(vp, inverse);
  vec4 clip = {2.0f * ((float)x + 0.5f - pane_x) / pane_w - 1.0f,
               2.0f * ((float)y + 0.5f - top) / pane_h - 1.0f, depth, 1.0f};
  vec4 world;
  glm_mat4_mulv(inverse, clip, world);
  for (int i = 0; i < 3; ++i)
    out[i] = world[i] / world[3];
}

static int gizmo_pick_mesh_internal(double mouse_x, double mouse_y,
                                    bool additive) {
  const GizmoTarget target = gizmo_hit_target(mouse_x, mouse_y);
  if (target.kind == GIZMO_TARGET_NONE) {
    if (!additive) {
      inspector_deselect();
      gizmo.active = false;
      gizmo.dragging = GIZMO_PART_NONE;
    }
    return -1;
  }
  gizmo.active = true;
  if (target.kind == GIZMO_TARGET_MESH) {
    if (additive)
      (void)hierarchy_select_additive_mesh(target.index);
    else
      inspector_select_mesh(target.index);
    return target.index;
  }
  if (additive)
    (void)hierarchy_select_additive_sdf(target.index);
  else
    editor_select_sdf(target.index);
  return -1;
}

int gizmo_pick_mesh(double mouse_x, double mouse_y) {
  return gizmo_pick_mesh_internal(mouse_x, mouse_y, false);
}

int gizmo_pick_mesh_additive(double mouse_x, double mouse_y) {
  return gizmo_pick_mesh_internal(mouse_x, mouse_y, true);
}

int gizmo_hit_mesh(double mouse_x, double mouse_y) {
  const GizmoTarget target = gizmo_hit_target(mouse_x, mouse_y);
  return target.kind == GIZMO_TARGET_MESH ? target.index : -1;
}

/* From two more points of it, and towards the eye. */
static void face(GizmoTarget *hit, vec3 right, vec3 down) {
  vec3 a, b;
  glm_vec3_sub(right, hit->point, a);
  glm_vec3_sub(down, hit->point, b);
  glm_vec3_normalize(a); /* so close to each other, their product is nearly 0 */
  glm_vec3_normalize(b);
  glm_vec3_crossn(b, a, hit->normal);
  vec3 way;
  glm_vec3_sub(hit->point, camera.position, way);
  if (glm_vec3_dot(hit->normal, way) > 0.0f)
    glm_vec3_negate(hit->normal);
}

static GizmoTarget hit_drawn(double mouse_x, double mouse_y) {
  GizmoTarget hit = {.index = -1, .distance = INFINITY};
  if (!scene || mouse_x < 0.0 || mouse_y < 0.0 ||
      mouse_x >= context.drawExtent.width ||
      mouse_y >= context.drawExtent.height)
    return hit;

  mouse_x = floor(mouse_x); /* what is seen there belongs to the whole pixel */
  mouse_y = floor(mouse_y);
  ObsPick seen;
  if (obs_pick_at(&context, (uint32_t)mouse_x, (uint32_t)mouse_y, &seen)) {
    if (seen.kind == OBS_PICK_NOTHING)
      return hit;
    hit.kind = seen.kind == OBS_PICK_MESH ? GIZMO_TARGET_MESH : GIZMO_TARGET_SDF;
    hit.index = seen.index;
    pixel_to_world(mouse_x, mouse_y, seen.depth, hit.point);
    hit.distance = glm_vec3_distance(camera.position, hit.point);
    if (seen.even) {
      vec3 right, down;
      pixel_to_world(mouse_x + 1.0, mouse_y, seen.depth + seen.slope[0], right);
      pixel_to_world(mouse_x, mouse_y + 1.0, seen.depth + seen.slope[1], down);
      face(&hit, right, down);
    }
    return hit;
  }

  vec3 origin, direction;
  gizmo_pixel_ray(mouse_x, mouse_y, origin, direction);
  for (int i = 0; i < (int)scene->meshes.count; ++i) {
    Mesh *mesh = &scene->meshes.items[i];
    if (!mesh->visible)
      continue;
    vec3 world_min = {INFINITY, INFINITY, INFINITY};
    vec3 world_max = {-INFINITY, -INFINITY, -INFINITY};
    for (int corner = 0; corner < 8; ++corner) {
      vec4 local = {(corner & 1) ? mesh->aabbMax[0] : mesh->aabbMin[0],
                    (corner & 2) ? mesh->aabbMax[1] : mesh->aabbMin[1],
                    (corner & 4) ? mesh->aabbMax[2] : mesh->aabbMin[2], 1.0f};
      vec4 world;
      glm_mat4_mulv(mesh->model, local, world);
      for (int axis = 0; axis < 3; ++axis) {
        world_min[axis] = fminf(world_min[axis], world[axis]);
        world_max[axis] = fmaxf(world_max[axis], world[axis]);
      }
    }
    const float distance = ray_aabb(origin, direction, world_min, world_max);
    if (distance > 0.0f && distance < hit.distance)
      hit = (GizmoTarget){.kind = GIZMO_TARGET_MESH, .index = i, .distance = distance};
  }

  const double ray_origin[3] = {origin[0], origin[1], origin[2]};
  const double ray_direction[3] = {direction[0], direction[1], direction[2]};
  ObsSculptRayHit sdf_hit;
  if (obs_sculpt_ray_cast_primitive(ray_origin, ray_direction, hit.distance,
                                    &sdf_hit))
    hit = (GizmoTarget){.kind = GIZMO_TARGET_SDF, .index = (int)sdf_hit.index,
                        .distance = (float)sdf_hit.distance};
  if (hit.kind != GIZMO_TARGET_NONE) {
    glm_vec3_scale(direction, hit.distance, hit.point);
    glm_vec3_add(origin, hit.point, hit.point);
  }
  return hit;
}

GizmoTarget gizmo_hit_target(double mouse_x, double mouse_y) {
  GizmoTarget hit = hit_drawn(mouse_x, mouse_y);
  if (!scene || !obs_field_gpu_shown() || mouse_x < 0.0 || mouse_y < 0.0 ||
      mouse_x >= context.drawExtent.width || mouse_y >= context.drawExtent.height)
    return hit;
  /* The world that melts is drawn from its field, so its field is asked. */
  const float most = fminf(hit.distance, 400.0f);
  vec3 at[3];
  float t = most;
  int shape = -1;
  bool all = true;
  for (int i = 0; i < 3; ++i) { /* here, a little to the right, a little below */
    vec3 near, far, way;
    const double x = mouse_x + (i == 1 ? 2.0 : 0.0), y = mouse_y + (i == 2 ? 2.0 : 0.0);
    pixel_to_world(x, y, 0.0f, near);
    pixel_to_world(x, y, 0.9f, far);
    glm_vec3_sub(far, near, way);
    glm_vec3_normalize(way);
    float along;
    const int under = obs_world_shape_under(near, way, i ? 400.0f : most, &along);
    if (i == 0) {
      if (along >= most - 1.0e-3f)
        return hit;
      shape = under;
      t = along;
    } else {
      all = all && fabsf(along - t) < 0.2f * t;
    }
    glm_vec3_copy(near, at[i]);
    glm_vec3_muladds(way, along, at[i]);
  }
  hit = (GizmoTarget){.kind = shape >= 0 ? GIZMO_TARGET_SDF : GIZMO_TARGET_NONE, .index = shape, .distance = t};
  glm_vec3_copy(at[0], hit.point);
  if (all)
    face(&hit, at[1], at[2]);
  return hit;
}
