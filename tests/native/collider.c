/* Which simple shape a mesh is: every kind must be recognised as itself, in any
 * direction and size, and nothing hollow or crooked may pass for one of them. */
#undef NDEBUG
#include "collider.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#define PI 3.14159265f
#define ROUND 48
#define RINGS 25

static float p[ROUND * RINGS * 2][3];
static uint32_t index_of[ROUND * RINGS * 12], points, indices;

/* A surface told by its outline, turned about `axis`: closed at both ends. */
static void turned(float (*radius)(float), float half, int axis, int steps) {
    points = indices = 0;
    for (int r = 0; r <= steps; ++r)
        for (int i = 0; i < ROUND; ++i) {
            const float t = (float)r / (float)steps, a = 2.0f * PI * (float)i / ROUND;
            const float up = -half * cosf(PI * t), wide = radius(up);
            p[points][axis] = up;
            p[points][(axis + 1) % 3] = wide * cosf(a);
            p[points++][(axis + 2) % 3] = wide * sinf(a);
        }
    for (int r = 0; r < steps; ++r)
        for (int i = 0; i < ROUND; ++i) {
            const uint32_t a = (uint32_t)(r * ROUND + i), b = (uint32_t)(r * ROUND + (i + 1) % ROUND);
            const uint32_t quad[6] = {a, a + ROUND, b, b, a + ROUND, b + ROUND};
            memcpy(index_of + indices, quad, sizeof(quad));
            indices += 6;
        }
}
static float size = 1.0f;
static float ball(float y) { return sqrtf(fmaxf(size * size - y * y, 0.0f)); }
static float pill(float y) {
    const float over = fmaxf(fabsf(y) - 2.0f * size, 0.0f);
    return sqrtf(fmaxf(size * size - over * over, 0.0f));
}
static float drum(float y) { return fabsf(y) > 1.4999f * size ? 0.0f : size; }
static float cone(float y) { return 0.5f * (size - y); }

static void block(float x, float y, float z) {
    points = 8;
    indices = 0;
    for (uint32_t i = 0; i < 8; ++i)
        for (int a = 0; a < 3; ++a) p[i][a] = (i >> a & 1 ? 1.0f : -1.0f) * (float[]){x, y, z}[a];
    for (int a = 0; a < 3; ++a)
        for (uint32_t side = 0; side < 2; ++side) {
            const uint32_t u = 1u << (a + 1) % 3, v = 1u << (a + 2) % 3, o = side << a;
            const uint32_t quad[6] = {o, side ? o + u : o + v, o + u + v, o, o + u + v, side ? o + v : o + u};
            memcpy(index_of + indices, quad, sizeof(quad));
            indices += 6;
        }
}
static void push(float x, float y, float z) {
    for (uint32_t i = 0; i < points; ++i) p[i][0] += x, p[i][1] += y, p[i][2] += z;
}
static float match[OBS_COLLIDER_COUNT];
static int first(void) { /* what the editor's rule would settle on, before wrapping */
    assert(obs_collider_match((const float(*)[3])p, points, index_of, indices, match));
    for (int k = 1; k <= OBS_COLLIDER_CYLINDER; ++k)
        if (match[k] >= 0.84f) return k;
    return OBS_COLLIDER_HULL;
}

int main(void) {
    for (int s = 0; s < 3; ++s) {
        size = (const float[]){0.02f, 1.0f, 40.0f}[s];
        for (int axis = 0; axis < 3; ++axis) {
            turned(ball, size, axis, 24);
            push(3.0f * size, -size, 0.5f * size);
            assert(first() == OBS_COLLIDER_BALL);
            turned(pill, 3.0f * size, axis, 24);
            assert(first() == OBS_COLLIDER_PILL);
            float low[3], high[3];
            for (int a = 0; a < 3; ++a) high[a] = a == axis ? 3.0f * size : size, low[a] = -high[a];
            const ObsColliderForm f = obs_collider_form(OBS_COLLIDER_PILL, low, high, NULL);
            assert(f.axis == axis && fabsf(f.radius - size) < 1e-3f * size && fabsf(f.reach - 2.0f * size) < 1e-3f * size);
            turned(drum, 1.5f * size, axis, 24);
            assert(first() == OBS_COLLIDER_CYLINDER);
            turned(cone, size, axis, 24);
            assert(first() == OBS_COLLIDER_HULL);
        }
        block(size, size, size);
        assert(first() == OBS_COLLIDER_BOX);
        block(size, 0.1f * size, 7.0f * size);
        push(size, size, size);
        assert(first() == OBS_COLLIDER_BOX);
        block(size, 0.0f, size); /* a floor */
        assert(first() == OBS_COLLIDER_BOX);
    }
    /* A room is not a block: two boxes, one inside out inside the other. */
    size = 1.0f;
    block(0.9f, 0.9f, 0.9f);
    float inner[8][3];
    memcpy(inner, p, sizeof(inner));
    block(1.0f, 1.0f, 1.0f);
    memcpy(p + 8, inner, sizeof(inner));
    for (uint32_t i = 0; i < 36; i += 3) {
        index_of[36 + i] = index_of[i] + 8;
        index_of[37 + i] = index_of[i + 2] + 8;
        index_of[38 + i] = index_of[i + 1] + 8;
    }
    points = 16;
    indices = 72;
    assert(first() == OBS_COLLIDER_HULL);
    assert(match[OBS_COLLIDER_HULL] < 2.3f); /* its walls, not its room */
    /* Scale and mirroring are lengths, never negative ones. */
    const ObsColliderForm f = obs_collider_form(OBS_COLLIDER_BOX, (float[]){0, 0, 0}, (float[]){1, 2, 3}, (float[]){2, 1, -1});
    assert(f.half[0] == 1.0f && f.half[1] == 1.0f && f.half[2] == 1.5f && f.centre[2] == -1.5f);
    /* Nonsense is told apart, not measured. */
    index_of[0] = 9999;
    assert(!obs_collider_match((const float(*)[3])p, points, index_of, indices, match));
    assert(!obs_collider_match(NULL, 0, NULL, 0, match));
    puts("PASS: colliders are recognised");
    return 0;
}
