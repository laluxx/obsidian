/// character — first-person character controller on Jolt's CharacterVirtual
#include "character.h"
#include "physics_internal.h"
#include <math.h>
#include <stdlib.h>

#define TICK (1.0f / 120.0f)
#define MAX_TICKS_PER_UPDATE 12
#define EVENT_CAPACITY 16u
#define EYE_BELOW_TOP 0.12f
#define TAU 6.28318531f

const ObsCharacterTuning OBS_CHARACTER_TUNING_DEFAULT = {
    .radius = 0.30f,
    .stand_height = 1.80f,
    .crouch_height = 1.10f,
    .walk_speed = 2.7f,
    .sprint_speed = 5.2f,
    .crouch_speed = 1.3f,
    .acceleration = 20.0f,
    .deceleration = 24.0f,
    .air_acceleration = 7.0f,
    .gravity = 15.0f,
    .jump_height = 0.75f,
    .coyote_time = 0.12f,
    .jump_buffer = 0.12f,
    .step_height = 0.40f,
    .max_slope = 0.82f,
    .bob = 1.0f,
};

#define DEBRIS 32u /* loose pieces around the feet that are kept track of */
typedef struct { JPH_BodyID body; uint64_t tag; float mass, at[3]; } Debris;

struct ObsCharacter {
    ObsCharacterTuning tuning;
    JPH_CharacterVirtual *body;
    JPH_BodyFilter *filter;
    Debris debris[DEBRIS];
    uint32_t debris_count;
    JPH_Shape *stand_shape, *crouch_shape;

    float previous[3], current[3];
    float velocity[3];
    float accumulator;
    float coyote, jump_queued;
    float speed;
    bool jump_was_held, grounded, crouched, jumping, swimming;
    float water;        /* height of its surface */
    ObsSurface surface;

    /* view response */
    float eye_height, step_offset;
    float slide[2];     /* horizontal part of a stair step still to show */
    float before[3];    /* slide and step_offset one tick ago, to blend like feet */
    float dip, dip_velocity;
    float roll, bob_weight;
    float gait;         /* steps taken; a foot lands at each whole number */
    int foot;

    ObsCharacterEvent events[EVENT_CAPACITY];
    uint32_t event_head, event_tail;
};

/// Helpers

static float approach(float value, float target, float rate, float dt) {
    return target + (value - target) * expf(-rate * dt);
}

static JPH_Shape *standing_cylinder(float height, float radius) {
    /* A flat base lands squarely on stair treads. A capsule would perch on
     * their edges, which reads as ground too steep to stand on. */
    const float half = 0.5f * height;
    JPH_CylinderShape *cylinder = JPH_CylinderShape_Create(half, radius);
    if (!cylinder) return NULL;
    /* Origin at the feet keeps crouching and teleporting trivial. */
    const JPH_Vec3 offset = {0.0f, half, 0.0f};
    const JPH_Quat identity = {0.0f, 0.0f, 0.0f, 1.0f};
    JPH_Shape *shape = (JPH_Shape *)JPH_RotatedTranslatedShape_Create(
        &offset, &identity, (const JPH_Shape *)cylinder);
    JPH_Shape_Destroy((JPH_Shape *)cylinder);
    return shape;
}

static void push_event(ObsCharacter *c, ObsCharacterEventType type,
                       float intensity) {
    if (c->event_head - c->event_tail == EVENT_CAPACITY) ++c->event_tail;
    c->events[c->event_head++ % EVENT_CAPACITY] = (ObsCharacterEvent){
        .type = type,
        .surface = c->surface,
        .foot = c->foot,
        .intensity = fminf(fmaxf(intensity, 0.0f), 1.0f)};
}

static bool on_ground(ObsCharacter *c) {
    return JPH_CharacterBase_GetGroundState((JPH_CharacterBase *)c->body) ==
           JPH_GroundState_OnGround;
}

static void read_surface(ObsCharacter *c) {
    const uint64_t tag =
        JPH_CharacterBase_GetGroundUserData((JPH_CharacterBase *)c->body);
    c->surface = tag < OBS_SURFACE_COUNT ? (ObsSurface)tag : OBS_SURFACE_STONE;
}

static void update_crouch(ObsCharacter *c, JPH_PhysicsSystem *system,
                          bool wanted) {
    if (wanted == c->crouched) return;
    /* Jolt rejects the taller shape when it would overlap, so the character
     * simply stays crouched until there is headroom. */
    if (JPH_CharacterVirtual_SetShape(
            c->body, wanted ? c->crouch_shape : c->stand_shape,
            wanted ? INFINITY : 0.02f, OBS_PHYSICS_LAYER_MOVING, system, c->filter,
            NULL))
        c->crouched = wanted;
}

/// Debris

bool obs_character_ignores(float mass, const float size[3]) {
    const float across = fmaxf(size[0], size[2]);
    const bool small = fmaxf(across, size[1]) < 0.30f;
    const bool flat = size[1] < 0.09f && across < 0.75f;
    return mass < 6.0f && (small || flat);
}

static bool JPH_API_CALL any_body(void *data, JPH_BodyID id) {
    (void)data, (void)id;
    return true;
}

/* Asked for every body near the capsule, several times in a tick. */
static bool JPH_API_CALL stands_in_the_way(void *data, const JPH_Body *asked) {
    ObsCharacter *c = data;
    JPH_Body *body = (JPH_Body *)asked;
    if (!JPH_Body_IsDynamic(body)) return true;
    const float inverse = JPH_MotionProperties_GetInverseMassUnchecked(
        JPH_Body_GetMotionPropertiesUnchecked(body));
    if (inverse <= 0.0f) return true;
    JPH_AABox box;
    JPH_Body_GetWorldSpaceBounds(body, &box);
    const float size[3] = {box.max.x - box.min.x, box.max.y - box.min.y,
                           box.max.z - box.min.z};
    if (!obs_character_ignores(1.0f / inverse, size)) return true;
    const JPH_BodyID id = JPH_Body_GetID(body);
    for (uint32_t i = 0; i < c->debris_count; ++i)
        if (c->debris[i].body == id) return false;
    if (c->debris_count < DEBRIS)
        c->debris[c->debris_count++] = (Debris){
            id, JPH_Body_GetUserData(body), 1.0f / inverse,
            {0.5f * (box.min.x + box.max.x), box.min.y, 0.5f * (box.min.z + box.max.z)}};
    return false;
}

/* Shoes part what lies before them, and crunch on what stays. */
static void push_debris(ObsCharacter *c, JPH_PhysicsSystem *system, bool stepped) {
    JPH_BodyInterface *bodies = JPH_PhysicsSystem_GetBodyInterface(system);
    const Debris *under = NULL;
    const float speed = hypotf(c->velocity[0], c->velocity[2]);
    const float reach = c->tuning.radius + 0.06f;
    for (uint32_t i = 0; i < c->debris_count; ++i) {
        const Debris *d = &c->debris[i];
        const float x = d->at[0] - c->current[0], z = d->at[2] - c->current[2];
        const float away = hypotf(x, z);
        if (away > reach || d->at[1] > c->current[1] + 0.35f) continue;
        if (!under || d->mass > under->mass) under = d;
        const float ahead = speed > 0.05f
            ? (x * c->velocity[0] + z * c->velocity[2]) / speed : -1.0f;
        if (speed < 0.4f || ahead < 0.0f || !c->grounded) continue;
        JPH_Vec3 now;
        JPH_BodyInterface_GetLinearVelocity(bodies, d->body, &now);
        const float nx = x / fmaxf(away, 0.02f), nz = z / fmaxf(away, 0.02f);
        const float wish = 0.55f * fminf(speed, 3.0f) * (1.0f - 0.5f * away / reach);
        const float lack = wish - (now.x * nx + now.z * nz);
        if (lack <= 0.0f) continue;
        JPH_BodyInterface_ActivateBody(bodies, d->body);
        JPH_BodyInterface_AddLinearVelocity(
            bodies, d->body, &(JPH_Vec3){nx * lack, 0.12f * lack, nz * lack});
    }
    if (stepped && under && c->grounded) {
        const ObsSurface floor = c->surface;
        c->surface = under->tag < OBS_SURFACE_COUNT ? (ObsSurface)under->tag : floor;
        push_event(c, OBS_CHARACTER_TREAD, 0.3f + 0.12f * speed);
        ObsCharacterEvent *e = &c->events[(c->event_head - 1u) % EVENT_CAPACITY];
        e->mass = under->mass;
        for (int a = 0; a < 3; ++a) e->at[a] = under->at[a];
        c->surface = floor;
    }
}

/// Water

#define FLOAT_DEPTH 1.42f /* of the feet, when only the head looks out */

/* True when the tick was a swimmer's; walking takes over in the shallows. */
static bool swim(ObsCharacter *c, const ObsCharacterInput *input) {
    const ObsCharacterTuning *t = &c->tuning;
    const float deep = c->water - c->current[1];
    if (c->jumping && c->velocity[1] > 0.0f) {
        c->swimming = false; /* on the way out */
        return false;
    }
    /* Leaving takes a little less water than entering, so it never flickers. */
    c->swimming = deep > (c->swimming ? 1.12f : 1.28f);
    if (!c->swimming) {
        /* Legs find it heavy going long before that. */
        if (deep > 0.05f && c->grounded) {
            const float slow = 1.0f - fminf(deep / 1.3f, 1.0f) * 0.045f;
            c->velocity[0] *= slow;
            c->velocity[2] *= slow;
        }
        return false;
    }
    const float top = t->swim_speed > 0.0f ? t->swim_speed : 1.9f;
    const float speed = input->sprint ? top * 1.7f : top;
    float strafe = input->move[0], forward = input->move[1];
    const float length = hypotf(strafe, forward);
    if (length > 1.0f) {
        strafe /= length;
        forward /= length;
    }
    const float cy = cosf(input->yaw), sy = sinf(input->yaw);
    /* At the surface a glance down does not make one dive. */
    const bool afloat = deep < FLOAT_DEPTH + 0.12f;
    const bool level = afloat && input->pitch > -0.55f;
    const float cp = level ? 1.0f : cosf(input->pitch);
    const float sp = level ? 0.0f : sinf(input->pitch);
    const float wish[3] = {
        (cy * forward * cp - sy * strafe) * speed,
        forward * sp * speed + (input->jump ? speed : 0.0f) -
            (input->crouch ? speed : 0.0f),
        (sy * forward * cp + cy * strafe) * speed};
    const float drag = 1.0f - expf(-3.2f * TICK);
    for (int i = 0; i < 3; ++i) c->velocity[i] += (wish[i] - c->velocity[i]) * drag;
    /* Lungs are a float: gently up, and to rest with the eyes above water. */
    const float above = FLOAT_DEPTH - deep;
    if (above < 0.0f)
        c->velocity[1] += fminf(-above * 6.0f, 1.0f) * 1.1f * TICK;
    else
        c->velocity[1] += (-above * 30.0f - 5.0f * c->velocity[1]) * TICK;
    /* Pushing against a wall, arms and a kick lift one over its edge. */
    if (input->jump && !c->jump_was_held && afloat) {
        const bool wall = length > 0.3f && c->speed < 0.35f * top;
        c->velocity[1] = sqrtf(2.0f * t->gravity * (wall ? FLOAT_DEPTH + 0.35f : 0.35f));
        c->swimming = false;
        c->jumping = true;
        push_event(c, OBS_CHARACTER_JUMP, 0.4f);
    }
    c->jump_was_held = input->jump;
    c->jump_queued = c->coyote = 0.0f;
    return true;
}

/// Simulation

/* True when a foot came down. */
static bool tick_gait(ObsCharacter *c, float distance) {
    const ObsCharacterTuning *t = &c->tuning;
    const bool walking = c->grounded && c->speed > 0.35f;
    c->bob_weight = approach(c->bob_weight,
                             walking ? fminf(c->speed / t->walk_speed, 1.5f) : 0,
                             walking ? 7.0f : 10.0f, TICK);
    if (!walking) {
        /* Finish a nearly complete stride with one soft step, then rest so
         * the next departure is heard promptly. */
        if (c->grounded) {
            const float phase = c->gait - floorf(c->gait);
            if (c->speed < 0.3f && phase > 0.55f && phase < 0.999f) {
                c->foot ^= 1;
                push_event(c, OBS_CHARACTER_FOOTSTEP, 0.22f);
                c->gait = ceilf(c->gait);
            }
            if (c->speed < 0.05f && phase < 0.55f && phase > 0.0f)
                c->gait = floorf(c->gait);
        }
        return false;
    }
    if (c->gait == floorf(c->gait)) c->gait += 0.55f;
    const float stride = 0.55f + 0.28f * c->speed;
    const float before = floorf(c->gait);
    c->gait += distance / stride;
    const bool stepped = floorf(c->gait) > before;
    if (stepped) {
        c->foot ^= 1;
        push_event(c, OBS_CHARACTER_FOOTSTEP,
                   (c->crouched ? 0.18f : 0.30f) +
                       0.55f * c->speed / t->sprint_speed);
    }
    if (c->gait > 1024.0f) c->gait -= 1024.0f;
    return stepped;
}

static void tick(ObsCharacter *c, JPH_PhysicsSystem *system,
                 const ObsCharacterInput *input) {
    const ObsCharacterTuning *t = &c->tuning;
    c->debris_count = 0;
    update_crouch(c, system, input->crouch);

    JPH_CharacterVirtual_UpdateGroundVelocity(c->body);
    JPH_Vec3 ground = {0};
    c->coyote = fmaxf(c->coyote - TICK, 0.0f);
    if (c->grounded && !c->jumping) {
        JPH_CharacterBase_GetGroundVelocity((JPH_CharacterBase *)c->body,
                                            &ground);
        c->coyote = t->coyote_time;
    }

    const bool swimming = swim(c, input);
    float strafe = input->move[0], forward = input->move[1];
    const float length = hypotf(strafe, forward);
    if (length > 1.0f) {
        strafe /= length;
        forward /= length;
    }
    if (!swimming) {
    const float speed = c->crouched                        ? t->crouch_speed
                        : input->sprint && forward > 0.1f ? t->sprint_speed
                                                          : t->walk_speed;
    const float cy = cosf(input->yaw), sy = sinf(input->yaw);
    const float wish_x = (cy * forward - sy * strafe) * speed + ground.x;
    const float wish_z = (sy * forward + cy * strafe) * speed + ground.z;
    const float rate = !c->grounded     ? t->air_acceleration
                       : length > 0.01f ? t->acceleration
                                        : t->deceleration;
    float dx = wish_x - c->velocity[0], dz = wish_z - c->velocity[2];
    const float change = hypotf(dx, dz), limit = rate * TICK;
    if (change > limit) {
        dx *= limit / change;
        dz *= limit / change;
    }
    /* Without input the air keeps momentum instead of braking. */
    if (c->grounded || length > 0.01f) {
        c->velocity[0] += dx;
        c->velocity[2] += dz;
    }

    c->jump_queued = input->jump && !c->jump_was_held
                         ? t->jump_buffer
                         : fmaxf(c->jump_queued - TICK, 0.0f);
    c->jump_was_held = input->jump;
    if (c->jump_queued > 0.0f && c->coyote > 0.0f && !c->crouched) {
        c->velocity[1] = sqrtf(2.0f * t->gravity * t->jump_height);
        c->jump_queued = c->coyote = 0.0f;
        c->jumping = true;
        push_event(c, OBS_CHARACTER_JUMP, 0.45f);
    } else if (c->grounded && !c->jumping) {
        c->velocity[1] = ground.y;
    } else {
        /* Releasing early shortens the jump; falling is slightly heavier. */
        const float weight = c->velocity[1] < 0.0f              ? 1.25f
                             : c->jumping && !input->jump ? 2.0f
                                                                : 1.0f;
        c->velocity[1] = fmaxf(c->velocity[1] - t->gravity * weight * TICK,
                               -40.0f);
    }

    }

    JPH_Vec3 velocity = {c->velocity[0], c->velocity[1], c->velocity[2]};
    if (!c->grounded && !swimming) {
        const JPH_Vec3 desired = velocity;
        JPH_CharacterVirtual_CancelVelocityTowardsSteepSlopes(c->body, &desired,
                                                              &velocity);
    }
    JPH_CharacterVirtual_SetLinearVelocity(c->body, &velocity);
    const JPH_ExtendedUpdateSettings step = {
        .stickToFloorStepDown = {0.0f, swimming ? 0.0f : -t->step_height, 0.0f},
        .walkStairsStepUp = {0.0f, t->step_height, 0.0f},
        /* Enough to land on the tread even when it is met at an angle; the
         * view absorbs the extra distance below. */
        .walkStairsMinStepForward = 0.12f,
        .walkStairsStepForwardTest = 0.15f,
        /* Climb at almost any angle; Jolt's default gives up beyond 75 degrees. */
        .walkStairsCosAngleForwardContact = 0.03f,
        .walkStairsStepDownExtra = {0.0f, 0.0f, 0.0f},
    };
    JPH_CharacterVirtual_ExtendedUpdate(c->body, TICK, &step,
                                        OBS_PHYSICS_LAYER_MOVING, system,
                                        c->filter, NULL);

    JPH_RVec3 position;
    JPH_CharacterVirtual_GetPosition(c->body, &position);
    for (int i = 0; i < 3; ++i) c->previous[i] = c->current[i];
    c->before[0] = c->slide[0];
    c->before[1] = c->step_offset;
    c->before[2] = c->slide[1];
    c->current[0] = (float)position.x;
    c->current[1] = (float)position.y;
    c->current[2] = (float)position.z;
    const float moved_x = c->current[0] - c->previous[0];
    const float moved_y = c->current[1] - c->previous[1];
    const float moved_z = c->current[2] - c->previous[2];

    /* Bleed speed that walls and ceilings absorbed. A walker pressing against
     * a riser keeps its intent, which is what the stair test measures. */
    const float real_x = moved_x / TICK, real_z = moved_z / TICK;
    if ((!c->grounded || length < 0.01f) &&
        hypotf(real_x, real_z) < hypotf(c->velocity[0], c->velocity[2])) {
        c->velocity[0] += (real_x - c->velocity[0]) * 0.3f;
        c->velocity[2] += (real_z - c->velocity[2]) * 0.3f;
    }
    if (c->velocity[1] > 0.0f && moved_y < 0.25f * c->velocity[1] * TICK)
        c->velocity[1] = 0.0f;

    const bool was_grounded = c->grounded;
    const float impact = -c->velocity[1];
    c->grounded = !swimming && on_ground(c) && !(c->jumping && c->velocity[1] > 0.0f);
    if (c->grounded) {
        read_surface(c);
        c->jumping = false;
        if (!was_grounded && impact > 1.2f) {
            c->foot ^= 1;
            push_event(c, OBS_CHARACTER_LAND, impact / 8.0f);
            c->dip_velocity -= fminf(impact * 0.16f, 1.3f);
            c->gait = floorf(c->gait);
        }
    }
    /* Stairs move the body in jumps; let the eye glide over whatever its
     * velocity does not explain. */
    const float leap = moved_y - velocity.y * TICK;
    if (!c->jumping && fabsf(leap) > 0.03f) {
        c->step_offset -= leap;
        const float shown =
            fminf(hypotf(velocity.x, velocity.z) * TICK /
                      fmaxf(hypotf(moved_x, moved_z), 1.0e-5f), 1.0f);
        c->slide[0] -= moved_x * (1.0f - shown);
        c->slide[1] -= moved_z * (1.0f - shown);
    }
    c->step_offset = approach(c->step_offset, 0.0f, 11.0f, TICK);
    for (int i = 0; i < 2; ++i)
        c->slide[i] = approach(c->slide[i], 0.0f, 14.0f, TICK);

    const float ground_x = moved_x - ground.x * TICK;
    const float ground_z = moved_z - ground.z * TICK;
    const float distance = hypotf(ground_x, ground_z);
    c->speed = approach(c->speed, distance / TICK, 30.0f, TICK);
    const bool stepped = tick_gait(c, distance);
    push_debris(c, system, stepped || (c->grounded && !was_grounded && impact > 1.2f));

    c->dip_velocity += (-190.0f * c->dip - 22.0f * c->dip_velocity) * TICK;
    c->dip += c->dip_velocity * TICK;
    c->eye_height = approach(
        c->eye_height,
        (c->crouched ? t->crouch_height : t->stand_height) - EYE_BELOW_TOP,
        11.0f, TICK);
    c->roll = approach(c->roll, strafe * 0.006f * t->bob, 6.0f, TICK);
}

/// API

ObsCharacter *obs_character_create(const float feet[3],
                                   const ObsCharacterTuning *tuning) {
    JPH_PhysicsSystem *system = physics_internal_system();
    if (!system || !feet) return NULL;
    ObsCharacter *c = calloc(1, sizeof(*c));
    if (!c) return NULL;
    c->tuning = tuning ? *tuning : OBS_CHARACTER_TUNING_DEFAULT;
    c->stand_shape = standing_cylinder(c->tuning.stand_height, c->tuning.radius);
    c->crouch_shape =
        standing_cylinder(c->tuning.crouch_height, c->tuning.radius);
    static const JPH_BodyFilter_Procs procs = {any_body, stands_in_the_way};
    JPH_BodyFilter_SetProcs(&procs);
    c->filter = JPH_BodyFilter_Create(c);
    if (!c->stand_shape || !c->crouch_shape || !c->filter) {
        obs_character_destroy(c);
        return NULL;
    }
    JPH_CharacterVirtualSettings settings;
    JPH_CharacterVirtualSettings_Init(&settings);
    settings.base.up = (JPH_Vec3){0.0f, 1.0f, 0.0f};
    /* Only contacts near the base count as standing on something. */
    settings.base.supportingVolume =
        (JPH_Plane){{0.0f, 1.0f, 0.0f}, -0.1f};
    settings.base.maxSlopeAngle = c->tuning.max_slope;
    settings.base.enhancedInternalEdgeRemoval = true;
    settings.base.shape = c->stand_shape;
    settings.mass = 75.0f;
    settings.maxStrength = 160.0f;
    const JPH_RVec3 position = {feet[0], feet[1], feet[2]};
    const JPH_Quat identity = {0.0f, 0.0f, 0.0f, 1.0f};
    c->body = JPH_CharacterVirtual_Create(&settings, &position, &identity, 0,
                                          system);
    if (!c->body) {
        obs_character_destroy(c);
        return NULL;
    }
    c->eye_height = c->tuning.stand_height - EYE_BELOW_TOP;
    obs_character_teleport(c, feet);
    c->water = -INFINITY;
    return c;
}

void obs_character_destroy(ObsCharacter *c) {
    if (!c) return;
    if (c->body) JPH_CharacterBase_Destroy((JPH_CharacterBase *)c->body);
    if (c->filter) JPH_BodyFilter_Destroy(c->filter);
    if (c->stand_shape) JPH_Shape_Destroy(c->stand_shape);
    if (c->crouch_shape) JPH_Shape_Destroy(c->crouch_shape);
    free(c);
}

void obs_character_tune(ObsCharacter *c, const ObsCharacterTuning *tuning) {
    if (!c || !tuning) return;
    ObsCharacterTuning t = *tuning;
    t.radius = c->tuning.radius;
    t.stand_height = c->tuning.stand_height;
    t.crouch_height = c->tuning.crouch_height;
    t.max_slope = c->tuning.max_slope;
    c->tuning = t;
}

void obs_character_teleport(ObsCharacter *c, const float feet[3]) {
    JPH_PhysicsSystem *system = physics_internal_system();
    if (!c || !system || !feet) return;
    const JPH_RVec3 position = {feet[0], feet[1], feet[2]};
    JPH_CharacterVirtual_SetPosition(c->body, &position);
    JPH_CharacterVirtual_RefreshContacts(c->body, OBS_PHYSICS_LAYER_MOVING,
                                         system, c->filter, NULL);
    for (int i = 0; i < 3; ++i) {
        c->previous[i] = c->current[i] = feet[i];
        c->velocity[i] = 0.0f;
    }
    c->slide[0] = c->slide[1] = 0.0f;
    c->before[0] = c->before[1] = c->before[2] = 0.0f;
    c->accumulator = c->step_offset = c->dip = c->dip_velocity = 0.0f;
    c->speed = c->coyote = c->jump_queued = 0.0f;
    c->jumping = false;
    c->grounded = on_ground(c);
    if (c->grounded) read_surface(c);
}

void obs_character_update(ObsCharacter *c, const ObsCharacterInput *input,
                          float delta_time) {
    JPH_PhysicsSystem *system = physics_internal_system();
    if (!c || !system || !input || !(delta_time > 0.0f)) return;
    c->accumulator += fminf(delta_time, MAX_TICKS_PER_UPDATE * TICK);
    while (c->accumulator >= TICK) {
        tick(c, system, input);
        c->accumulator -= TICK;
    }
}

void obs_character_shift(ObsCharacter *c, const float delta[3]) {
    JPH_PhysicsSystem *system = physics_internal_system();
    if (!c || !system || !delta) return;
    for (int i = 0; i < 3; ++i) {
        c->previous[i] += delta[i];
        c->current[i] += delta[i];
    }
    const JPH_RVec3 position = {c->current[0], c->current[1], c->current[2]};
    JPH_CharacterVirtual_SetPosition(c->body, &position);
    JPH_CharacterVirtual_RefreshContacts(c->body, OBS_PHYSICS_LAYER_MOVING,
                                         system, c->filter, NULL);
}

void obs_character_set_water(ObsCharacter *c, float surface) {
    if (c) c->water = surface;
}

void obs_character_view(const ObsCharacter *c, ObsCharacterView *out) {
    if (!c || !out) return;
    const float alpha = c->accumulator / TICK;
    for (int i = 0; i < 3; ++i)
        out->feet[i] =
            c->previous[i] + (c->current[i] - c->previous[i]) * alpha;
    const float after[3] = {c->slide[0], c->step_offset, c->slide[1]};
    float glide[3];
    for (int i = 0; i < 3; ++i)
        glide[i] = c->before[i] + (after[i] - c->before[i]) * alpha;
    /* The head is lowest as a foot lands and highest at mid-stance. */
    const float weight = c->bob_weight * c->tuning.bob;
    const float lift = -cosf(c->gait * TAU) * 0.014f * weight;
    out->eye[0] = out->feet[0] + glide[0];
    out->eye[1] =
        out->feet[1] + c->eye_height + glide[1] + c->dip + lift;
    out->eye[2] = out->feet[2] + glide[2];
    out->roll = c->roll + sinf(c->gait * 0.5f * TAU) * 0.0016f * weight;
    out->speed = c->speed;
    out->eye_height = c->eye_height;
    out->grounded = c->grounded;
    out->crouched = c->crouched;
    out->swimming = c->swimming;
    out->surface = c->surface;
}

bool obs_character_poll_event(ObsCharacter *c, ObsCharacterEvent *out) {
    if (!c || !out || c->event_head == c->event_tail) return false;
    *out = c->events[c->event_tail++ % EVENT_CAPACITY];
    return true;
}
