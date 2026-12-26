/// physics --- physics subsystem

#include "physics.h"
#include "physics_internal.h"
#include "vulkan_setup.h"
#include "scene.h"
#include "context.h"
#include "joltc.h"
#include <string.h>
#include <stdio.h>
#include <math.h>
#include <stdatomic.h>

/// Implementation

static JPH_PhysicsSystem* physics_system = NULL;
static JPH_JobSystem* job_system = NULL;

static JPH_BroadPhaseLayerInterface* bp_interface = NULL;
static JPH_ObjectLayerPairFilter* obj_obj_filter = NULL;
static JPH_ObjectVsBroadPhaseLayerFilter* obj_bp_filter = NULL;
static bool jolt_initialized = false;
typedef struct PhysicsScriptBody {
    JPH_BodyID id;
    int64_t token;
    struct PhysicsScriptBody *next;
    bool live;
} PhysicsScriptBody;
static PhysicsScriptBody *script_bodies;
static uint64_t script_body_epoch = 1;
static int64_t next_script_body_token = 1;

static void advance_script_body_epoch(void) {
    if (++script_body_epoch == 0) ++script_body_epoch;
}

static const JPH_ObjectLayer OBJ_LAYER_NON_MOVING = 0;
static const JPH_ObjectLayer OBJ_LAYER_MOVING = 1;
static const JPH_BroadPhaseLayer BP_LAYER_NON_MOVING = 0;
static const JPH_BroadPhaseLayer BP_LAYER_MOVING = 1;

/// Contacts

#define IMPACTS 512u
#define RESTS 1024u
#define GENTLE 0.35f /* m/s; anything slower is lying, not falling */

/* Written by the jobs of a step, read when they are done. */
static struct {
    JPH_ContactListener *listener;
    PhysicsImpact impacts[IMPACTS];
    PhysicsRest rests[RESTS];
    atomic_uint impact_count, rest_count;
} contacts;

static float weight_of(JPH_Body *body) {
    if (!JPH_Body_IsDynamic(body)) return INFINITY;
    const float inverse = JPH_MotionProperties_GetInverseMassUnchecked(
        JPH_Body_GetMotionPropertiesUnchecked(body));
    return inverse > 0.0f ? 1.0f / inverse : INFINITY;
}

static void JPH_API_CALL on_contact(void *unused, const JPH_Body *first,
                                    const JPH_Body *second,
                                    const JPH_ContactManifold *manifold,
                                    JPH_ContactSettings *settings) {
    (void)unused, (void)settings;
    JPH_Body *body[2] = {(JPH_Body *)first, (JPH_Body *)second};
    if (JPH_Body_IsSensor(first) || JPH_Body_IsSensor(second)) return;
    JPH_Vec3 n, v[2];
    JPH_RVec3 at;
    JPH_ContactManifold_GetWorldSpaceNormal(manifold, &n);
    JPH_ContactManifold_GetWorldSpaceContactPointOn1(manifold, 0, &at);
    for (int i = 0; i < 2; ++i) JPH_Body_GetPointVelocity(body[i], &at, &v[i]);
    const float speed = (v[0].x - v[1].x) * n.x + (v[0].y - v[1].y) * n.y +
                        (v[0].z - v[1].z) * n.z;
    if (speed > GENTLE) {
        const unsigned i = atomic_fetch_add(&contacts.impact_count, 1u);
        if (i >= IMPACTS) return;
        PhysicsImpact *p = &contacts.impacts[i];
        *p = (PhysicsImpact){.at = {at.x, at.y, at.z}, .normal = {n.x, n.y, n.z},
                             .speed = speed};
        for (int k = 0; k < 2; ++k) {
            JPH_Vec3 whole;
            JPH_Body_GetLinearVelocity(body[k], &whole);
            p->body[k] = JPH_Body_GetID(body[k]);
            p->weighs[k] = weight_of(body[k]);
            memcpy(p->velocity[k], (float[]){whole.x, whole.y, whole.z},
                   sizeof(p->velocity[k]));
        }
        return;
    }
    if (fabsf(n.y) < 0.5f) return;
    const int upper = n.y > 0.0f; /* the second lies in the way of the normal */
    if (!JPH_Body_IsDynamic(body[upper])) return;
    const unsigned i = atomic_fetch_add(&contacts.rest_count, 1u);
    if (i >= RESTS) return;
    JPH_RVec3 centre;
    JPH_Body_GetCenterOfMassPosition(body[upper], &centre);
    contacts.rests[i] = (PhysicsRest){
        .upper = JPH_Body_GetID(body[upper]), .lower = JPH_Body_GetID(body[!upper]),
        .height = centre.y, .weighs = weight_of(body[upper])};
}

size_t physics_impacts(const PhysicsImpact **impacts) {
    if (impacts) *impacts = contacts.impacts;
    const unsigned n = atomic_load(&contacts.impact_count);
    return n < IMPACTS ? n : IMPACTS;
}

size_t physics_rests(const PhysicsRest **rests) {
    if (rests) *rests = contacts.rests;
    const unsigned n = atomic_load(&contacts.rest_count);
    return n < RESTS ? n : RESTS;
}

float physics_impact_energy(const PhysicsImpact *p) {
    const float together = 1.0f / (1.0f / p->weighs[0] + 1.0f / p->weighs[1]);
    return 0.5f * together * p->speed * p->speed;
}

/// Lifecycle

void physics_init(void) {
    if (physics_system || jolt_initialized) return;
    advance_script_body_epoch();
    if (!JPH_Init()) {
        fprintf(stderr, "[JOLT] Failed to initialize JoltPhysics.\n");
        return;
    }
    jolt_initialized = true;

    JobSystemThreadPoolConfig job_cfg = {
        .maxJobs = JPH_MAX_PHYSICS_JOBS,
        .maxBarriers = JPH_MAX_PHYSICS_BARRIERS,
        .numThreads = -1
    };
    job_system = JPH_JobSystemThreadPool_Create(&job_cfg);
    if (!job_system) {
        physics_cleanup();
        return;
    }

    // Setup BroadPhase Layer Interface Table
    bp_interface = JPH_BroadPhaseLayerInterfaceTable_Create(2, 2);
    if (!bp_interface) {
        physics_cleanup();
        return;
    }
    JPH_BroadPhaseLayerInterfaceTable_MapObjectToBroadPhaseLayer(bp_interface, OBJ_LAYER_NON_MOVING, BP_LAYER_NON_MOVING);
    JPH_BroadPhaseLayerInterfaceTable_MapObjectToBroadPhaseLayer(bp_interface, OBJ_LAYER_MOVING, BP_LAYER_MOVING);

    // Setup Object Layer Pair Filter Table
    obj_obj_filter = JPH_ObjectLayerPairFilterTable_Create(2);
    if (!obj_obj_filter) {
        physics_cleanup();
        return;
    }
    JPH_ObjectLayerPairFilterTable_EnableCollision(obj_obj_filter, OBJ_LAYER_MOVING, OBJ_LAYER_MOVING);
    JPH_ObjectLayerPairFilterTable_EnableCollision(obj_obj_filter, OBJ_LAYER_MOVING, OBJ_LAYER_NON_MOVING);
    JPH_ObjectLayerPairFilterTable_EnableCollision(obj_obj_filter, OBJ_LAYER_NON_MOVING, OBJ_LAYER_MOVING);
    JPH_ObjectLayerPairFilterTable_DisableCollision(obj_obj_filter, OBJ_LAYER_NON_MOVING, OBJ_LAYER_NON_MOVING);

    // Setup Object vs BroadPhase Layer Filter Table
    obj_bp_filter = JPH_ObjectVsBroadPhaseLayerFilterTable_Create(bp_interface, 2, obj_obj_filter, 2);
    if (!obj_bp_filter) {
        physics_cleanup();
        return;
    }

    // Initialize Physics System
    JPH_PhysicsSystemSettings sys_settings = {
        .maxBodies = 10240,
        .numBodyMutexes = 0,
        .maxBodyPairs = 65536,
        .maxContactConstraints = 10240,
        .broadPhaseLayerInterface = bp_interface,
        .objectLayerPairFilter = obj_obj_filter,
        .objectVsBroadPhaseLayerFilter = obj_bp_filter
    };
    physics_system = JPH_PhysicsSystem_Create(&sys_settings);
    if (!physics_system) {
        physics_cleanup();
        return;
    }

    static const JPH_ContactListener_Procs procs = {
        .OnContactAdded = on_contact, .OnContactPersisted = on_contact};
    JPH_ContactListener_SetProcs(&procs);
    contacts.listener = JPH_ContactListener_Create(NULL);
    JPH_PhysicsSystem_SetContactListener(physics_system, contacts.listener);

    fprintf(stdout, "\033[32m[JOLT] Physics Subsystem Initialized.\033[0m\n");
}

void physics_cleanup(void) {
    if (physics_system) {
        /* JoltC's PhysicsSystem wrapper owns and destroys the three filter
         * interfaces supplied in JPH_PhysicsSystemSettings. */
        JPH_PhysicsSystem_Destroy(physics_system);
        physics_system = NULL;
        obj_bp_filter = NULL;
        obj_obj_filter = NULL;
        bp_interface = NULL;
    } else {
        if (obj_bp_filter) {
            JPH_ObjectVsBroadPhaseLayerFilter_Destroy(obj_bp_filter);
            obj_bp_filter = NULL;
        }
        if (obj_obj_filter) {
            JPH_ObjectLayerPairFilter_Destroy(obj_obj_filter);
            obj_obj_filter = NULL;
        }
        if (bp_interface) {
            JPH_BroadPhaseLayerInterface_Destroy(bp_interface);
            bp_interface = NULL;
        }
    }
    if (contacts.listener) JPH_ContactListener_Destroy(contacts.listener);
    contacts.listener = NULL;
    atomic_store(&contacts.impact_count, 0);
    atomic_store(&contacts.rest_count, 0);
    if (job_system) {
        JPH_JobSystem_Destroy(job_system);
        job_system = NULL;
    }
    if (jolt_initialized) {
        JPH_Shutdown();
        jolt_initialized = false;
    }
    PhysicsScriptBody *body = script_bodies;
    while (body) {
        PhysicsScriptBody *next = body->next;
        free(body);
        body = next;
    }
    script_bodies = NULL;
    advance_script_body_epoch();
}

bool physics_is_initialized(void) {
    return physics_system != NULL;
}

/// Shapes for a mesh

/* Its triangles, scaled but not turned. Free both. */
static bool read_mesh(const Mesh *m, const vec3 scale, float (**points)[3], uint32_t **indices) {
    *points = NULL;
    *indices = NULL;
    if (m->megaBaseVertex == UINT32_MAX || m->megaBaseIndex == UINT32_MAX || !m->vertexCount ||
        m->indexCount < 3)
        return false;
    Vertex *v = malloc((size_t)m->vertexCount * sizeof(*v));
    *indices = malloc((size_t)m->indexCount * sizeof(**indices));
    *points = malloc((size_t)m->vertexCount * sizeof(**points));
    const bool ok = v && *indices && *points &&
                    megaBufferReadbackRange(&context, context.megaVertexBuffer,
                                            (VkDeviceSize)m->megaBaseVertex * sizeof(*v),
                                            (VkDeviceSize)m->vertexCount * sizeof(*v), v) &&
                    megaBufferReadbackRange(&context, context.megaIndexBuffer,
                                            (VkDeviceSize)m->megaBaseIndex * sizeof(**indices),
                                            (VkDeviceSize)m->indexCount * sizeof(**indices), *indices);
    for (uint32_t i = 0; ok && i < m->vertexCount; ++i)
        for (int a = 0; a < 3; ++a) (*points)[i][a] = v[i].pos[a] * scale[a];
    free(v);
    if (ok) return true;
    free(*points);
    free(*indices);
    *points = NULL;
    *indices = NULL;
    return false;
}

static JPH_Shape *simple_shape(ObsColliderKind kind, const ObsColliderForm *f) {
    /* Jolt rejects shapes thinner than their convex radius. */
    const float small = fminf(f->half[0], fminf(f->half[1], f->half[2]));
    JPH_Shape *shape = NULL;
    if (kind == OBS_COLLIDER_BOX) {
        const JPH_Vec3 half = {fmaxf(f->half[0], 0.01f), fmaxf(f->half[1], 0.01f), fmaxf(f->half[2], 0.01f)};
        JPH_BoxShapeSettings *box =
            JPH_BoxShapeSettings_Create(&half, fminf(JPH_DEFAULT_CONVEX_RADIUS, 0.5f * fmaxf(small, 0.01f)));
        shape = (JPH_Shape *)JPH_BoxShapeSettings_CreateShape(box);
        JPH_ShapeSettings_Destroy((JPH_ShapeSettings *)box);
    } else if (kind == OBS_COLLIDER_BALL || (kind == OBS_COLLIDER_PILL && f->reach < 1.0e-3f)) {
        shape = (JPH_Shape *)JPH_SphereShape_Create(fmaxf(f->radius, 0.01f));
    } else if (kind == OBS_COLLIDER_PILL) {
        shape = (JPH_Shape *)JPH_CapsuleShape_Create(f->reach, fmaxf(f->radius, 0.01f));
    } else {
        const float r = fmaxf(f->radius, 0.01f), h = fmaxf(f->reach, 0.01f);
        JPH_CylinderShapeSettings *drum =
            JPH_CylinderShapeSettings_Create(h, r, fminf(JPH_DEFAULT_CONVEX_RADIUS, 0.5f * fminf(r, h)));
        shape = (JPH_Shape *)JPH_CylinderShapeSettings_CreateShape(drum);
        JPH_ShapeSettings_Destroy((JPH_ShapeSettings *)drum);
    }
    const bool round = kind == OBS_COLLIDER_PILL || kind == OBS_COLLIDER_CYLINDER;
    const bool lies = round && f->axis != 1;
    const float away = fabsf(f->centre[0]) + fabsf(f->centre[1]) + fabsf(f->centre[2]);
    if (!shape || (!lies && away < 1.0e-4f)) return shape;
    /* Jolt's stand along y, about their middle. */
    const float q = 0.70710678f;
    const JPH_Vec3 at = {f->centre[0], f->centre[1], f->centre[2]};
    const JPH_Quat turn = !lies ? (JPH_Quat){0, 0, 0, 1} : f->axis ? (JPH_Quat){q, 0, 0, q} : (JPH_Quat){0, 0, -q, q};
    JPH_Shape *moved = (JPH_Shape *)JPH_RotatedTranslatedShape_Create(&at, &turn, shape);
    JPH_Shape_Destroy(shape);
    return moved;
}

static int by_place(const void *a, const void *b) {
    const float *p = a, *q = b;
    for (int i = 0; i < 3; ++i)
        if (p[i] != q[i]) return p[i] < q[i] ? -1 : 1;
    return 0;
}
/* Meshes repeat a corner once for every face; a hull wants it once, and none
 * closer to another than it could tell apart. */
static JPH_Shape *wrap(const float (*points)[3], uint32_t count) {
    float low = INFINITY, high = -INFINITY;
    for (uint32_t i = 0; i < count; ++i)
        for (int a = 0; a < 3; ++a) low = fminf(low, points[i][a]), high = fmaxf(high, points[i][a]);
    const float grain = 1.0e-4f * (high - low);
    float(*once)[3] = malloc((size_t)count * sizeof(*once));
    if (!once || !(grain > 0.0f)) return free(once), NULL;
    for (uint32_t i = 0; i < count; ++i)
        for (int a = 0; a < 3; ++a) once[i][a] = roundf(points[i][a] / grain) * grain;
    qsort(once, count, sizeof(*once), by_place);
    uint32_t kept = 0;
    for (uint32_t i = 0; i < count; ++i)
        if (!kept || by_place(once[kept - 1], once[i])) memmove(once[kept++], once[i], sizeof(*once));
    JPH_Shape *hull = physics_hull_create((const float(*)[3])once, kept);
    free(once);
    return hull;
}

static JPH_Shape *every_triangle(const float (*points)[3], uint32_t count, const uint32_t *indices,
                                 uint32_t index_count) {
    const uint32_t triangle_count = index_count / 3;
    JPH_IndexedTriangle *triangles = calloc(triangle_count, sizeof(*triangles));
    if (!triangles) return NULL;
    for (uint32_t i = 0; i < triangle_count; ++i) {
        triangles[i].i1 = indices[3 * i];
        triangles[i].i2 = indices[3 * i + 1];
        triangles[i].i3 = indices[3 * i + 2];
    }
    _Static_assert(sizeof(JPH_Vec3) == sizeof(float[3]), "packed vertices");
    JPH_MeshShapeSettings *settings =
        JPH_MeshShapeSettings_Create2((const JPH_Vec3 *)points, count, triangles, triangle_count);
    free(triangles);
    if (!settings) return NULL;
    JPH_Shape *shape = (JPH_Shape *)JPH_MeshShapeSettings_CreateShape(settings);
    JPH_ShapeSettings_Destroy((JPH_ShapeSettings *)settings);
    return shape;
}

bool physics_mesh_match(const Mesh *m, float match[OBS_COLLIDER_COUNT]) {
    memset(match, 0, OBS_COLLIDER_COUNT * sizeof(*match));
    if (!m) return false;
    vec3 scale;
    glm_decompose_scalev((vec4 *)m->model, scale);
    float(*points)[3];
    uint32_t *indices;
    if (!read_mesh(m, scale, &points, &indices)) return false;
    const bool ok = obs_collider_match((const float(*)[3])points, m->vertexCount, indices, m->indexCount, match);
    const float volume = match[OBS_COLLIDER_HULL];
    match[OBS_COLLIDER_HULL] = 0.0f;
    JPH_Shape *hull = ok ? wrap((const float(*)[3])points, m->vertexCount) : NULL;
    if (hull) {
        const float room = JPH_Shape_GetVolume(hull);
        match[OBS_COLLIDER_HULL] = room > 0.0f ? fminf(volume / room, 1.0f) : 0.0f;
        JPH_Shape_Destroy(hull);
    }
    free(points);
    free(indices);
    return ok;
}

uint32_t physics_mesh_wire(const Mesh *m, float (*segments)[2][3], uint32_t most) {
    JPH_BodyInterface *bi = physics_mesh_has_body(m) ? JPH_PhysicsSystem_GetBodyInterface(physics_system) : NULL;
    const JPH_Shape *shape = bi ? JPH_BodyInterface_GetShape(bi, m->physics_body_id) : NULL;
    if (!shape || JPH_Shape_GetSubType(shape) != JPH_ShapeSubType_ConvexHull) return 0;
    const JPH_ConvexHullShape *hull = (const JPH_ConvexHullShape *)shape;
    JPH_Vec3 middle; /* its points are told from there */
    JPH_Shape_GetCenterOfMass(shape, &middle);
    uint32_t written = 0;
    for (uint32_t f = 0; f < JPH_ConvexHullShape_GetNumFaces(hull); ++f) {
        uint32_t corner[64];
        const uint32_t n = JPH_ConvexHullShape_GetFaceVertices(hull, f, 64, corner);
        for (uint32_t i = 0; i < n && i < 64 && written < most; ++i) {
            const uint32_t next = corner[(i + 1) % (n < 64 ? n : 64)];
            if (corner[i] > next) continue; /* every edge borders two faces */
            JPH_Vec3 a, b;
            JPH_ConvexHullShape_GetPoint(hull, corner[i], &a);
            JPH_ConvexHullShape_GetPoint(hull, next, &b);
            memcpy(segments[written][0], &(JPH_Vec3){a.x + middle.x, a.y + middle.y, a.z + middle.z}, sizeof(vec3));
            memcpy(segments[written++][1], &(JPH_Vec3){b.x + middle.x, b.y + middle.y, b.z + middle.z}, sizeof(vec3));
        }
    }
    return written;
}

bool physics_rebuild_mesh(Mesh* m) {
    if (!physics_system || !m) return false;
    if (m->collider_type < 0 || m->collider_type >= OBS_COLLIDER_COUNT) return false;
    JPH_BodyInterface* bi = JPH_PhysicsSystem_GetBodyInterface(physics_system);

    physics_destroy_body(m);

    if (m->collider_type == OBS_COLLIDER_NONE) return true;
    vec3 scale;
    mat4 rotation;
    glm_decompose_rs(m->local_transform, rotation, scale);

    JPH_Shape* shape = NULL;
    if (m->collider_type <= OBS_COLLIDER_CYLINDER) {
        const ObsColliderForm form =
            obs_collider_form((ObsColliderKind)m->collider_type, m->aabbMin, m->aabbMax, scale);
        shape = simple_shape((ObsColliderKind)m->collider_type, &form);
    } else {
        float(*points)[3];
        uint32_t *indices;
        if (!read_mesh(m, scale, &points, &indices)) return false;
        /* What moves has to be convex. */
        shape = m->collider_type == OBS_COLLIDER_EXACT && m->mass <= 0.0f
                    ? every_triangle((const float(*)[3])points, m->vertexCount, indices, m->indexCount)
                    : wrap((const float(*)[3])points, m->vertexCount);
        free(points);
        free(indices);
    }

    if (!shape) return false;

    JPH_RVec3 jph_pos = {m->local_transform[3][0], m->local_transform[3][1], m->local_transform[3][2]};

    versor q;
    glm_mat4_quat(rotation, q);
    glm_quat_normalize(q);
    JPH_Quat jph_quat = {q[0], q[1], q[2], q[3]};

    JPH_BodyCreationSettings* body_settings = NULL;
    if (m->mass > 0.0f) {
        body_settings = JPH_BodyCreationSettings_Create3(shape, &jph_pos, &jph_quat, JPH_MotionType_Dynamic, OBJ_LAYER_MOVING);
        JPH_BodyCreationSettings_SetOverrideMassProperties(body_settings, JPH_OverrideMassProperties_CalculateInertia);

        JPH_MassProperties mass_props;
        JPH_BodyCreationSettings_GetMassPropertiesOverride(body_settings, &mass_props);
        mass_props.mass = m->mass;
        JPH_BodyCreationSettings_SetMassPropertiesOverride(body_settings, &mass_props);
    } else {
        body_settings = JPH_BodyCreationSettings_Create3(shape, &jph_pos, &jph_quat, JPH_MotionType_Static, OBJ_LAYER_NON_MOVING);
    }

    JPH_BodyCreationSettings_SetFriction(body_settings, m->friction);
    JPH_BodyCreationSettings_SetRestitution(body_settings, m->restitution);

    JPH_Body* body = JPH_BodyInterface_CreateBody(bi, body_settings);
    JPH_BodyCreationSettings_Destroy(body_settings);
    JPH_Shape_Destroy(shape);
    if (!body) return false;

    m->physics_body_id = JPH_Body_GetID(body);
    JPH_BodyInterface_AddBody(bi, m->physics_body_id, JPH_Activation_Activate);
    return m->physics_body_id != 0;
}

bool physics_mesh_set_collider(Mesh *m, ObsColliderKind kind) {
    if (!physics_system || !m) return false;
    const int before = m->collider_type;
    const float grip = m->friction;
    m->collider_type = (int)kind;
    if (kind && !before && grip == 0.0f) m->friction = 0.6f; /* untouched, not ice */
    if (physics_rebuild_mesh(m)) return true;
    m->collider_type = before;
    m->friction = grip;
    (void)physics_rebuild_mesh(m);
    return false;
}

void physics_step(float dt) {
    if (!physics_system || dt <= 0.0f) return;

    /* A loading hitch must not become one enormous tunnelling step. */
    dt = fminf(dt, 0.1f);
    const int substeps = (int)fmaxf(ceilf(dt * 60.0f - 1.0e-3f), 1.0f);
    atomic_store(&contacts.impact_count, 0);
    atomic_store(&contacts.rest_count, 0);
    JPH_PhysicsSystem_Update(physics_system, dt, substeps, job_system);

    JPH_BodyInterface* bi = JPH_PhysicsSystem_GetBodyInterface(physics_system);
    bool dirty = false;

    extern Scene *scene;
    extern bool gizmo_is_dragging_mesh(int mesh_index);
    extern bool editor_is_grabbing_mesh(int mesh_index);

    for (uint32_t i = 0; i < scene->meshes.count; i++) {
        Mesh* m = &scene->meshes.items[i];
        if (m->physics_body_id != 0 && m->mass > 0.0f && !gizmo_is_dragging_mesh((int)i) && !editor_is_grabbing_mesh((int)i)) {
            JPH_RVec3 jph_pos;
            JPH_Quat jph_rot;
            JPH_BodyInterface_GetPosition(bi, m->physics_body_id, &jph_pos);
            JPH_BodyInterface_GetRotation(bi, m->physics_body_id, &jph_rot);

            vec3 pos = {jph_pos.x, jph_pos.y, jph_pos.z};
            versor q = {jph_rot.x, jph_rot.y, jph_rot.z, jph_rot.w};

            glm_mat4_identity(m->local_transform);
            glm_translate(m->local_transform, pos);

            mat4 rot_mat;
            glm_quat_mat4(q, rot_mat);
            glm_mat4_mul(m->local_transform, rot_mat, m->local_transform);

            vec3 scale;
            glm_decompose_scalev(m->model, scale);
            glm_scale(m->local_transform, scale);

            glm_mat4_copy(m->local_transform, m->model);
            dirty = true;
        }
    }

    if (dirty) markMeshesSSBODirty(&context);
}

void physics_destroy_body(Mesh* m) {
    if (!physics_system || m->physics_body_id == 0) return;
    JPH_BodyInterface* bi = JPH_PhysicsSystem_GetBodyInterface(physics_system);
    if (JPH_BodyInterface_IsAdded(bi, m->physics_body_id))
        JPH_BodyInterface_RemoveBody(bi, m->physics_body_id);
    JPH_BodyInterface_DestroyBody(bi, m->physics_body_id);
    m->physics_body_id = 0;
}

void physics_set_transform(Mesh* m) {
    if (!physics_mesh_is_present(m)) return;

    JPH_BodyInterface* bi = JPH_PhysicsSystem_GetBodyInterface(physics_system);

    JPH_RVec3 jph_pos = {m->model[3][0], m->model[3][1], m->model[3][2]};

    mat4 rotation;
    vec3 scale;
    versor q;
    glm_decompose_rs(m->model, rotation, scale);
    glm_mat4_quat(rotation, q);
    glm_quat_normalize(q);
    JPH_Quat jph_rot = {q[0], q[1], q[2], q[3]};

    // Teleport the rigid body to the new position
    JPH_BodyInterface_SetPositionAndRotation(bi, m->physics_body_id, &jph_pos, &jph_rot, JPH_Activation_Activate);

    // Kill momentum so it doesn't fight us while dragging
    JPH_Vec3 zero = {0.0f, 0.0f, 0.0f};
    JPH_BodyInterface_SetLinearVelocity(bi, m->physics_body_id, &zero);
    JPH_BodyInterface_SetAngularVelocity(bi, m->physics_body_id, &zero);
}

bool physics_mesh_has_body(const Mesh *mesh) {
    return physics_system && mesh && mesh->physics_body_id != 0;
}

static JPH_BodyInterface *physics_mesh_interface(const Mesh *mesh) {
    return physics_mesh_is_present(mesh)
               ? JPH_PhysicsSystem_GetBodyInterface(physics_system)
               : NULL;
}

bool physics_mesh_is_active(const Mesh *mesh, bool *active) {
    JPH_BodyInterface *interface = physics_mesh_interface(mesh);
    if (!interface || !active) return false;
    *active = JPH_BodyInterface_IsActive(interface, mesh->physics_body_id);
    return true;
}

bool physics_mesh_set_active(Mesh *mesh, bool active) {
    JPH_BodyInterface *interface = physics_mesh_interface(mesh);
    if (!interface || mesh->mass <= 0.0f) return false;
    if (active)
        JPH_BodyInterface_ActivateBody(interface, mesh->physics_body_id);
    else
        JPH_BodyInterface_DeactivateBody(interface, mesh->physics_body_id);
    return true;
}

bool physics_mesh_is_sensor(const Mesh *mesh, bool *sensor) {
    JPH_BodyInterface *interface = physics_mesh_interface(mesh);
    if (!interface || !sensor) return false;
    *sensor = JPH_BodyInterface_IsSensor(interface, mesh->physics_body_id);
    return true;
}

bool physics_mesh_get_velocity(const Mesh *mesh, bool angular,
                               float velocity[3]) {
    JPH_BodyInterface *interface = physics_mesh_interface(mesh);
    if (!interface || !velocity) return false;
    JPH_Vec3 value = {0};
    if (angular)
        JPH_BodyInterface_GetAngularVelocity(interface, mesh->physics_body_id,
                                             &value);
    else
        JPH_BodyInterface_GetLinearVelocity(interface, mesh->physics_body_id,
                                            &value);
    velocity[0] = value.x;
    velocity[1] = value.y;
    velocity[2] = value.z;
    return true;
}

bool physics_mesh_set_velocity(Mesh *mesh, bool angular,
                               const float velocity[3]) {
    JPH_BodyInterface *interface = physics_mesh_interface(mesh);
    if (!interface || !velocity || mesh->mass <= 0.0f) return false;
    JPH_Vec3 value = {velocity[0], velocity[1], velocity[2]};
    if (angular)
        JPH_BodyInterface_SetAngularVelocity(interface, mesh->physics_body_id,
                                             &value);
    else
        JPH_BodyInterface_SetLinearVelocity(interface, mesh->physics_body_id,
                                            &value);
    JPH_BodyInterface_ActivateBody(interface, mesh->physics_body_id);
    return true;
}

bool physics_mesh_is_present(const Mesh *mesh) {
    return physics_mesh_has_body(mesh) &&
           JPH_BodyInterface_IsAdded(JPH_PhysicsSystem_GetBodyInterface(physics_system),
                                     mesh->physics_body_id);
}

bool physics_mesh_set_present(Mesh *mesh, bool present) {
    if (!physics_mesh_has_body(mesh)) return false;
    JPH_BodyInterface *interface = JPH_PhysicsSystem_GetBodyInterface(physics_system);
    if (JPH_BodyInterface_IsAdded(interface, mesh->physics_body_id) == present)
        return true;
    if (present)
        JPH_BodyInterface_AddBody(interface, mesh->physics_body_id,
                                  mesh->mass > 0.0f ? JPH_Activation_Activate
                                                    : JPH_Activation_DontActivate);
    else
        JPH_BodyInterface_RemoveBody(interface, mesh->physics_body_id);
    return true;
}

ObsSurface physics_mesh_surface(const Mesh *mesh) {
    if (!physics_mesh_has_body(mesh)) return OBS_SURFACE_COUNT;
    const uint64_t tag = JPH_BodyInterface_GetUserData(
        JPH_PhysicsSystem_GetBodyInterface(physics_system), mesh->physics_body_id);
    return tag < OBS_SURFACE_COUNT ? (ObsSurface)tag : OBS_SURFACE_STONE;
}

bool physics_set_velocity(uint32_t body_id, const float velocity[3]) {
    if (!physics_system || !body_id || !velocity) return false;
    JPH_BodyInterface *interface = JPH_PhysicsSystem_GetBodyInterface(physics_system);
    if (!JPH_BodyInterface_IsAdded(interface, body_id) ||
        JPH_BodyInterface_GetMotionType(interface, body_id) != JPH_MotionType_Dynamic)
        return false;
    const JPH_Vec3 v = {velocity[0], velocity[1], velocity[2]};
    JPH_BodyInterface_SetLinearVelocity(interface, body_id, &v);
    return true;
}

/// Hulls

void *physics_hull_create(const float (*points)[3], uint32_t count) {
    if (!points || count < 4) return NULL;
    JPH_ConvexHullShapeSettings *settings = JPH_ConvexHullShapeSettings_Create(
        (const JPH_Vec3 *)points, count, 0.002f);
    if (!settings) return NULL;
    JPH_ConvexHullShape *hull = JPH_ConvexHullShapeSettings_CreateShape(settings);
    JPH_ShapeSettings_Destroy((JPH_ShapeSettings *)settings);
    return hull;
}

void physics_hull_free(void *hull) {
    if (hull) JPH_Shape_Destroy(hull);
}

bool physics_mesh_set_hull(Mesh *m, const void *hull, ObsSurface surface) {
    if (!physics_system || !m || !hull) return false;
    physics_destroy_body(m);
    mat4 rotation;
    vec3 scale;
    versor q;
    glm_decompose_rs(m->model, rotation, scale);
    glm_mat4_quat(rotation, q);
    glm_quat_normalize(q);
    const JPH_RVec3 at = {m->model[3][0], m->model[3][1], m->model[3][2]};
    const JPH_Quat turn = {q[0], q[1], q[2], q[3]};
    const bool moves = m->mass > 0.0f;
    JPH_BodyCreationSettings *settings = JPH_BodyCreationSettings_Create3(
        hull, &at, &turn, moves ? JPH_MotionType_Dynamic : JPH_MotionType_Static,
        moves ? OBJ_LAYER_MOVING : OBJ_LAYER_NON_MOVING);
    if (!settings) return false;
    if (moves) {
        JPH_MassProperties mass;
        JPH_BodyCreationSettings_SetOverrideMassProperties(
            settings, JPH_OverrideMassProperties_CalculateInertia);
        JPH_BodyCreationSettings_GetMassPropertiesOverride(settings, &mass);
        mass.mass = m->mass;
        JPH_BodyCreationSettings_SetMassPropertiesOverride(settings, &mass);
    }
    JPH_BodyCreationSettings_SetFriction(settings, m->friction);
    JPH_BodyCreationSettings_SetRestitution(settings, m->restitution);
    JPH_BodyCreationSettings_SetUserData(settings, (uint64_t)surface);
    JPH_BodyInterface *interface = JPH_PhysicsSystem_GetBodyInterface(physics_system);
    JPH_Body *body = JPH_BodyInterface_CreateBody(interface, settings);
    JPH_BodyCreationSettings_Destroy(settings);
    if (!body) return false;
    m->physics_body_id = JPH_Body_GetID(body);
    JPH_BodyInterface_AddBody(interface, m->physics_body_id, JPH_Activation_Activate);
    return true;
}

/// Mesh bodies

/* operation: 0 force, 1 impulse, 2 torque, 3 angular impulse. */
bool physics_mesh_apply(Mesh *mesh, int operation, const float vector[3]) {
    JPH_BodyInterface *interface = physics_mesh_interface(mesh);
    if (!interface || !vector || mesh->mass <= 0.0f ||
        operation < 0 || operation > 3)
        return false;
    JPH_Vec3 value = {vector[0], vector[1], vector[2]};
    switch (operation) {
    case 0:
        JPH_BodyInterface_AddForce(interface, mesh->physics_body_id, &value);
        break;
    case 1:
        JPH_BodyInterface_AddImpulse(interface, mesh->physics_body_id, &value);
        break;
    case 2:
        JPH_BodyInterface_AddTorque(interface, mesh->physics_body_id, &value);
        break;
    case 3:
        JPH_BodyInterface_AddAngularImpulse(interface, mesh->physics_body_id,
                                            &value);
        break;
    }
    JPH_BodyInterface_ActivateBody(interface, mesh->physics_body_id);
    return true;
}

bool physics_mesh_get_gravity_factor(const Mesh *mesh, float *factor) {
    JPH_BodyInterface *interface = physics_mesh_interface(mesh);
    if (!interface || !factor) return false;
    *factor =
        JPH_BodyInterface_GetGravityFactor(interface, mesh->physics_body_id);
    return true;
}

bool physics_mesh_set_gravity_factor(Mesh *mesh, float factor) {
    JPH_BodyInterface *interface = physics_mesh_interface(mesh);
    if (!interface || !isfinite(factor)) return false;
    JPH_BodyInterface_SetGravityFactor(interface, mesh->physics_body_id,
                                       factor);
    JPH_BodyInterface_ActivateBody(interface, mesh->physics_body_id);
    return true;
}

bool physics_mesh_set_sensor(Mesh *mesh, bool sensor) {
    JPH_BodyInterface *interface = physics_mesh_interface(mesh);
    if (!interface) return false;
    JPH_BodyInterface_SetIsSensor(interface, mesh->physics_body_id, sensor);
    return true;
}

bool physics_mesh_set_friction(Mesh *mesh, float friction) {
    JPH_BodyInterface *interface = physics_mesh_interface(mesh);
    if (!interface || !isfinite(friction) || friction < 0.0f ||
        friction > 1.0f)
        return false;
    JPH_BodyInterface_SetFriction(interface, mesh->physics_body_id, friction);
    mesh->friction = friction;
    return true;
}

bool physics_mesh_set_restitution(Mesh *mesh, float restitution) {
    JPH_BodyInterface *interface = physics_mesh_interface(mesh);
    if (!interface || !isfinite(restitution) || restitution < 0.0f ||
        restitution > 1.0f)
        return false;
    JPH_BodyInterface_SetRestitution(interface, mesh->physics_body_id,
                                    restitution);
    mesh->restitution = restitution;
    return true;
}

bool physics_mesh_get_motion_quality(const Mesh *mesh, int *quality) {
    JPH_BodyInterface *interface = physics_mesh_interface(mesh);
    if (!interface || !quality) return false;
    *quality = (int)JPH_BodyInterface_GetMotionQuality(interface,
                                                       mesh->physics_body_id);
    return true;
}

bool physics_mesh_set_motion_quality(Mesh *mesh, int quality) {
    JPH_BodyInterface *interface = physics_mesh_interface(mesh);
    if (!interface || quality < JPH_MotionQuality_Discrete ||
        quality > JPH_MotionQuality_LinearCast)
        return false;
    JPH_BodyInterface_SetMotionQuality(interface, mesh->physics_body_id,
                                       (JPH_MotionQuality)quality);
    return true;
}

bool physics_get_gravity(float gravity[3]) {
    if (!physics_system || !gravity) return false;
    JPH_Vec3 value = {0};
    JPH_PhysicsSystem_GetGravity(physics_system, &value);
    gravity[0] = value.x;
    gravity[1] = value.y;
    gravity[2] = value.z;
    return true;
}

bool physics_set_gravity(const float gravity[3]) {
    if (!physics_system || !gravity || !isfinite(gravity[0]) ||
        !isfinite(gravity[1]) || !isfinite(gravity[2]))
        return false;
    JPH_Vec3 value = {gravity[0], gravity[1], gravity[2]};
    JPH_PhysicsSystem_SetGravity(physics_system, &value);
    return true;
}

uint64_t physics_body_epoch(void) { return script_body_epoch; }

static PhysicsScriptBody *script_body_lookup(void *candidate) {
    for (PhysicsScriptBody *body = script_bodies; body; body = body->next)
        if ((void *)body == candidate && body->live) return body;
    return NULL;
}

void *physics_body_create(int shape_kind, const float position[3],
                          const float dimensions[3], float mass,
                          float friction, float restitution) {
    if (!physics_system || !position || !dimensions ||
        (shape_kind != 1 && shape_kind != 2) ||
        !isfinite(position[0]) || !isfinite(position[1]) ||
        !isfinite(position[2]) || !isfinite(dimensions[0]) ||
        !isfinite(dimensions[1]) || !isfinite(dimensions[2]) ||
        !isfinite(mass) || mass < 0.0f ||
        !isfinite(friction) || friction < 0.0f || friction > 1.0f ||
        !isfinite(restitution) || restitution < 0.0f || restitution > 1.0f)
        return NULL;
    JPH_Shape *shape = NULL;
    if (shape_kind == 1) {
        if (dimensions[0] <= 0.0f) return NULL;
        JPH_SphereShape *sphere = JPH_SphereShape_Create(dimensions[0]);
        shape = (JPH_Shape *)sphere;
    } else {
        if (dimensions[0] <= 0.0f || dimensions[1] <= 0.0f ||
            dimensions[2] <= 0.0f) return NULL;
        JPH_Vec3 half_extent = {dimensions[0], dimensions[1], dimensions[2]};
        JPH_BoxShape *box = JPH_BoxShape_Create(
            &half_extent, JPH_DEFAULT_CONVEX_RADIUS);
        shape = (JPH_Shape *)box;
    }
    if (!shape) return NULL;
    const JPH_RVec3 pos = {position[0], position[1], position[2]};
    const JPH_Quat rotation = {0.0f, 0.0f, 0.0f, 1.0f};
    const bool dynamic = mass > 0.0f;
    JPH_BodyCreationSettings *settings = JPH_BodyCreationSettings_Create3(
        shape, &pos, &rotation,
        dynamic ? JPH_MotionType_Dynamic : JPH_MotionType_Static,
        dynamic ? OBJ_LAYER_MOVING : OBJ_LAYER_NON_MOVING);
    if (!settings) {
        JPH_Shape_Destroy(shape);
        return NULL;
    }
    if (dynamic) {
        JPH_BodyCreationSettings_SetOverrideMassProperties(
            settings, JPH_OverrideMassProperties_CalculateInertia);
        JPH_MassProperties properties;
        JPH_BodyCreationSettings_GetMassPropertiesOverride(settings,
                                                           &properties);
        properties.mass = mass;
        JPH_BodyCreationSettings_SetMassPropertiesOverride(settings,
                                                           &properties);
    }
    JPH_BodyCreationSettings_SetFriction(settings, friction);
    JPH_BodyCreationSettings_SetRestitution(settings, restitution);
    JPH_BodyInterface *interface =
        JPH_PhysicsSystem_GetBodyInterface(physics_system);
    JPH_Body *created = JPH_BodyInterface_CreateBody(interface, settings);
    JPH_BodyCreationSettings_Destroy(settings);
    JPH_Shape_Destroy(shape);
    if (!created) return NULL;
    if (next_script_body_token <= 0 || next_script_body_token == INT64_MAX) {
        JPH_BodyInterface_DestroyBody(interface, JPH_Body_GetID(created));
        return NULL;
    }
    PhysicsScriptBody *record = calloc(1, sizeof(*record));
    if (!record) {
        const JPH_BodyID id = JPH_Body_GetID(created);
        JPH_BodyInterface_DestroyBody(interface, id);
        return NULL;
    }
    record->id = JPH_Body_GetID(created);
    record->token = next_script_body_token++;
    record->live = true;
    record->next = script_bodies;
    script_bodies = record;
    JPH_BodyInterface_AddBody(interface, record->id, JPH_Activation_Activate);
    return record;
}

int64_t physics_body_token(void *candidate) {
    PhysicsScriptBody *body = script_body_lookup(candidate);
    return body ? body->token : 0;
}

uint32_t physics_body_id(void *candidate) {
    PhysicsScriptBody *body = script_body_lookup(candidate);
    return body ? (uint32_t)body->id : 0;
}

void *physics_body_from_token(int64_t token) {
    if (token <= 0) return NULL;
    for (PhysicsScriptBody *body = script_bodies; body; body = body->next)
        if (body->live && body->token == token) return body;
    return NULL;
}

bool physics_body_destroy(void *candidate) {
    PhysicsScriptBody *body = script_body_lookup(candidate);
    if (!physics_system || !body) return false;
    JPH_BodyInterface *interface =
        JPH_PhysicsSystem_GetBodyInterface(physics_system);
    JPH_BodyInterface_RemoveAndDestroyBody(interface, body->id);
    body->live = false;
    return true;
}

bool physics_body_get_position(void *candidate, float position[3]) {
    PhysicsScriptBody *body = script_body_lookup(candidate);
    if (!physics_system || !body || !position) return false;
    JPH_RVec3 p = {0};
    JPH_BodyInterface_GetPosition(
        JPH_PhysicsSystem_GetBodyInterface(physics_system), body->id, &p);
    position[0] = (float)p.x;
    position[1] = (float)p.y;
    position[2] = (float)p.z;
    return true;
}

bool physics_body_get_rotation(void *candidate, float turn[4]) {
    PhysicsScriptBody *body = script_body_lookup(candidate);
    if (!physics_system || !body || !turn) return false;
    JPH_Quat q = {0, 0, 0, 1};
    JPH_BodyInterface_GetRotation(JPH_PhysicsSystem_GetBodyInterface(physics_system), body->id, &q);
    memcpy(turn, &q, 4 * sizeof(float));
    return true;
}

bool physics_body_set_position(void *candidate, const float position[3]) {
    PhysicsScriptBody *body = script_body_lookup(candidate);
    if (!physics_system || !body || !position ||
        !isfinite(position[0]) || !isfinite(position[1]) ||
        !isfinite(position[2])) return false;
    JPH_RVec3 p = {position[0], position[1], position[2]};
    JPH_BodyInterface_SetPosition(
        JPH_PhysicsSystem_GetBodyInterface(physics_system), body->id, &p,
        JPH_Activation_Activate);
    return true;
}

bool physics_body_get_velocity(void *candidate, float velocity[3]) {
    PhysicsScriptBody *body = script_body_lookup(candidate);
    if (!physics_system || !body || !velocity) return false;
    JPH_Vec3 v = {0};
    JPH_BodyInterface_GetLinearVelocity(
        JPH_PhysicsSystem_GetBodyInterface(physics_system), body->id, &v);
    velocity[0] = v.x;
    velocity[1] = v.y;
    velocity[2] = v.z;
    return true;
}

bool physics_body_set_velocity(void *candidate, const float velocity[3]) {
    PhysicsScriptBody *body = script_body_lookup(candidate);
    if (!physics_system || !body || !velocity ||
        JPH_BodyInterface_GetMotionType(
            JPH_PhysicsSystem_GetBodyInterface(physics_system), body->id) !=
            JPH_MotionType_Dynamic ||
        !isfinite(velocity[0]) || !isfinite(velocity[1]) ||
        !isfinite(velocity[2])) return false;
    const JPH_Vec3 v = {velocity[0], velocity[1], velocity[2]};
    JPH_BodyInterface *interface =
        JPH_PhysicsSystem_GetBodyInterface(physics_system);
    JPH_BodyInterface_SetLinearVelocity(interface, body->id, &v);
    JPH_BodyInterface_ActivateBody(interface, body->id);
    return true;
}

bool physics_body_apply(void *candidate, int operation,
                        const float vector[3]) {
    PhysicsScriptBody *body = script_body_lookup(candidate);
    if (!physics_system || !body || !vector || operation < 0 ||
        operation > 3 ||
        JPH_BodyInterface_GetMotionType(
            JPH_PhysicsSystem_GetBodyInterface(physics_system), body->id) !=
            JPH_MotionType_Dynamic ||
        !isfinite(vector[0]) || !isfinite(vector[1]) ||
        !isfinite(vector[2])) return false;
    JPH_BodyInterface *interface =
        JPH_PhysicsSystem_GetBodyInterface(physics_system);
    JPH_Vec3 v = {vector[0], vector[1], vector[2]};
    if (operation == 0)
        JPH_BodyInterface_AddForce(interface, body->id, &v);
    else if (operation == 1)
        JPH_BodyInterface_AddImpulse(interface, body->id, &v);
    else if (operation == 2)
        JPH_BodyInterface_AddTorque(interface, body->id, &v);
    else
        JPH_BodyInterface_AddAngularImpulse(interface, body->id, &v);
    JPH_BodyInterface_ActivateBody(interface, body->id);
    return true;
}

bool physics_body_is_active(void *candidate, bool *active) {
    PhysicsScriptBody *body = script_body_lookup(candidate);
    if (!physics_system || !body || !active) return false;
    *active = JPH_BodyInterface_IsActive(
        JPH_PhysicsSystem_GetBodyInterface(physics_system), body->id);
    return true;
}

bool physics_body_set_active(void *candidate, bool active) {
    PhysicsScriptBody *body = script_body_lookup(candidate);
    if (!physics_system || !body ||
        JPH_BodyInterface_GetMotionType(
            JPH_PhysicsSystem_GetBodyInterface(physics_system), body->id) !=
            JPH_MotionType_Dynamic) return false;
    JPH_BodyInterface *interface =
        JPH_PhysicsSystem_GetBodyInterface(physics_system);
    if (active)
        JPH_BodyInterface_ActivateBody(interface, body->id);
    else
        JPH_BodyInterface_DeactivateBody(interface, body->id);
    return true;
}

static bool cast_ray(const float origin[3], const float direction[3],
                     float max_distance, float *distance,
                     float position[3], ObsSurface *surface,
                     uint32_t *body_id) {
    if (!physics_system || !origin || !direction || !distance || !position ||
        !isfinite(max_distance) || max_distance <= 0.0f ||
        !isfinite(origin[0]) || !isfinite(origin[1]) ||
        !isfinite(origin[2]) || !isfinite(direction[0]) ||
        !isfinite(direction[1]) || !isfinite(direction[2]))
        return false;
    const float length = sqrtf(direction[0] * direction[0] +
                               direction[1] * direction[1] +
                               direction[2] * direction[2]);
    if (length <= 1.0e-6f) return false;
    const JPH_RVec3 start = {origin[0], origin[1], origin[2]};
    const JPH_Vec3 ray = {
        direction[0] / length * max_distance,
        direction[1] / length * max_distance,
        direction[2] / length * max_distance,
    };
    JPH_RayCastResult hit = {0};
    const JPH_NarrowPhaseQuery *query =
        JPH_PhysicsSystem_GetNarrowPhaseQuery(physics_system);
    if (!query || !JPH_NarrowPhaseQuery_CastRay(query, &start, &ray, &hit,
                                                 NULL, NULL, NULL))
        return false;
    *distance = hit.fraction * max_distance;
    position[0] = origin[0] + ray.x * hit.fraction;
    position[1] = origin[1] + ray.y * hit.fraction;
    position[2] = origin[2] + ray.z * hit.fraction;
    if (body_id) *body_id = hit.bodyID;
    if (surface) {
        const uint64_t tag = JPH_BodyInterface_GetUserData(
            JPH_PhysicsSystem_GetBodyInterface(physics_system), hit.bodyID);
        *surface = tag < OBS_SURFACE_COUNT ? (ObsSurface)tag : OBS_SURFACE_STONE;
    }
    return true;
}

bool physics_raycast(const float origin[3], const float direction[3],
                     float max_distance, float *distance,
                     float position[3]) {
    return cast_ray(origin, direction, max_distance, distance, position, NULL,
                    NULL);
}

bool physics_raycast_surface(const float origin[3], const float direction[3],
                             float max_distance, ObsSurface *surface) {
    float distance, position[3];
    return surface && cast_ray(origin, direction, max_distance, &distance,
                               position, surface, NULL);
}

bool physics_raycast_body(const float origin[3], const float direction[3],
                          float max_distance, uint32_t *body_id,
                          ObsSurface *surface) {
    float distance, position[3];
    return body_id && surface && cast_ray(origin, direction, max_distance, &distance,
                                          position, surface, body_id);
}

typedef struct {
    const uint32_t *own;
    uint32_t own_count;
    float nearest;
} GroundSearch;

static void nearest_ground(void *context, const JPH_RayCastResult *hit) {
    GroundSearch *search = context;
    if (hit->fraction >= search->nearest || hit->fraction <= 0.0f) return;
    for (uint32_t i = 0; i < search->own_count; ++i)
        if (search->own[i] == hit->bodyID) return;
    search->nearest = hit->fraction;
}

bool physics_ground_below(const float from[3], float most, const uint32_t *own,
                          uint32_t own_count, float *height) {
    if (!physics_system || !isfinite(from[0] + from[1] + from[2]) || !(most > 0.0f))
        return false;
    const JPH_NarrowPhaseQuery *query =
        JPH_PhysicsSystem_GetNarrowPhaseQuery(physics_system);
    if (!query) return false;
    const JPH_RVec3 start = {from[0], from[1], from[2]};
    const JPH_Vec3 ray = {0.0f, -most, 0.0f};
    const JPH_RayCastSettings settings = {
        .backFaceModeTriangles = JPH_BackFaceMode_IgnoreBackFaces,
        .backFaceModeConvex = JPH_BackFaceMode_IgnoreBackFaces,
        .treatConvexAsSolid = false};
    GroundSearch search = {own, own_count, INFINITY};
    (void)JPH_NarrowPhaseQuery_CastRay3(query, &start, &ray, &settings,
                                        JPH_CollisionCollectorType_AllHit,
                                        nearest_ground, &search, NULL, NULL,
                                        NULL, NULL);
    if (!isfinite(search.nearest)) return false;
    *height = from[1] - search.nearest * most;
    return true;
}

bool physics_mesh_set_surface(Mesh *mesh, ObsSurface surface) {
    if (!physics_mesh_has_body(mesh)) return false;
    JPH_BodyInterface_SetUserData(
        JPH_PhysicsSystem_GetBodyInterface(physics_system),
        mesh->physics_body_id, (uint64_t)surface);
    return true;
}

static void physics_count_point_overlap(void *context,
                                        const JPH_CollidePointResult *result) {
    uint64_t *count = context;
    if (count && result && *count < UINT64_MAX) ++*count;
}

bool physics_point_overlap_count(const float point[3], uint64_t *count) {
    if (!physics_system || !point || !count ||
        !isfinite(point[0]) || !isfinite(point[1]) || !isfinite(point[2]))
        return false;
    const JPH_RVec3 position = {point[0], point[1], point[2]};
    const JPH_NarrowPhaseQuery *query =
        JPH_PhysicsSystem_GetNarrowPhaseQuery(physics_system);
    if (!query) return false;
    *count = 0;
    (void)JPH_NarrowPhaseQuery_CollidePoint2(
        query, &position, JPH_CollisionCollectorType_AllHit,
        physics_count_point_overlap, count, NULL, NULL, NULL, NULL);
    return true;
}

/// Static level geometry

JPH_PhysicsSystem *physics_internal_system(void) { return physics_system; }

/* Returns 0 on failure, as Mesh.physics_body_id does. */
static JPH_BodyID add_static_shape(JPH_Shape *shape, const float position[3],
                                   const float rotation[4], ObsSurface surface) {
    if (!shape) return 0;
    const JPH_RVec3 pos = {position[0], position[1], position[2]};
    const JPH_Quat quat = {rotation[0], rotation[1], rotation[2], rotation[3]};
    JPH_BodyCreationSettings *settings = JPH_BodyCreationSettings_Create3(
        shape, &pos, &quat, JPH_MotionType_Static, OBJ_LAYER_NON_MOVING);
    JPH_BodyID body = 0;
    if (settings) {
        JPH_BodyCreationSettings_SetFriction(settings, 0.7f);
        JPH_BodyCreationSettings_SetUserData(settings, (uint64_t)surface);
        body = JPH_BodyInterface_CreateAndAddBody(
            JPH_PhysicsSystem_GetBodyInterface(physics_system), settings,
            JPH_Activation_DontActivate);
        if (body == UINT32_MAX /* cInvalidBodyID */) body = 0;
        JPH_BodyCreationSettings_Destroy(settings);
    }
    JPH_Shape_Destroy(shape);
    return body;
}

static JPH_BodyID add_static_box(const float center[3], const float half_extent[3],
                                 const float rotation[4], ObsSurface surface) {
    if (!physics_system || !center || !half_extent ||
        !(half_extent[0] > 0.0f) || !(half_extent[1] > 0.0f) ||
        !(half_extent[2] > 0.0f))
        return 0;
    const float identity[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    const JPH_Vec3 half = {half_extent[0], half_extent[1], half_extent[2]};
    /* Jolt rejects boxes thinner than their convex radius. */
    const float thinnest = fminf(half.x, fminf(half.y, half.z));
    const float radius = fminf(JPH_DEFAULT_CONVEX_RADIUS, thinnest * 0.5f);
    return add_static_shape((JPH_Shape *)JPH_BoxShape_Create(&half, radius),
                            center, rotation ? rotation : identity, surface);
}

bool physics_static_box_create(const float center[3],
                               const float half_extent[3],
                               const float rotation[4], ObsSurface surface) {
    return add_static_box(center, half_extent, rotation, surface) != 0;
}

bool physics_mesh_attach_box(Mesh *mesh, const float half_extent[3],
                             ObsSurface surface) {
    if (!physics_system || !mesh) return false;
    mat4 rotation;
    vec3 scale;
    versor q;
    glm_decompose_rs(mesh->model, rotation, scale);
    glm_mat4_quat(rotation, q);
    glm_quat_normalize(q);
    const JPH_BodyID body = add_static_box(mesh->model[3], half_extent, q, surface);
    if (!body) return false;
    physics_destroy_body(mesh);
    mesh->physics_body_id = body;
    mesh->collider_type = 1;
    mesh->mass = 0.0f;
    mesh->friction = 0.7f;
    return true;
}

bool physics_static_mesh_create(const float (*vertices)[3],
                                uint32_t vertex_count, const uint32_t *indices,
                                uint32_t index_count, ObsSurface surface) {
    if (!physics_system || !vertices || !indices || !vertex_count ||
        index_count < 3 || index_count % 3)
        return false;
    for (uint32_t i = 0; i < index_count; ++i)
        if (indices[i] >= vertex_count) return false;
    JPH_Shape *shape = every_triangle(vertices, vertex_count, indices, index_count);
    if (!shape) return false;
    const float origin[3] = {0}, identity[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    return add_static_shape(shape, origin, identity, surface) != 0;
}

void *physics_mesh_shape_create(const float (*vertices)[3], uint32_t vertex_count, const uint32_t *indices, uint32_t index_count) {
    return physics_system && vertex_count && index_count >= 3 ? every_triangle(vertices, vertex_count, indices, index_count) : NULL;
}
void physics_mesh_shape_free(void *shape) {
    if (shape) JPH_Shape_Destroy(shape);
}
uint32_t physics_static_shape_add(void *shape, ObsSurface surface) {
    if (!physics_system || !shape) return 0;
    return add_static_shape(shape, (float[3]){0}, (float[4]){0, 0, 0, 1}, surface);
}
void physics_static_shape_remove(uint32_t body) {
    if (physics_system && body)
        JPH_BodyInterface_RemoveAndDestroyBody(JPH_PhysicsSystem_GetBodyInterface(physics_system), body);
}
