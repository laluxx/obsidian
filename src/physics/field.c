/// field — a world as one ordered list of shapes that melt into, cut and stain each other
#include "field.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* Everything up to `eval` exists once more in shaders/field.glsl, line for line:
 * what one sees has to be what one stands on. tests/native/field_gpu.c compares them. */

/// Noise

static uint32_t hash3(int32_t x, int32_t y, int32_t z) {
    uint32_t h = (uint32_t)x * 0x8da6b343u ^ (uint32_t)y * 0xd8163841u ^ (uint32_t)z * 0xcb1ab31fu;
    h = (h ^ (h >> 15)) * 0x2c1b3c6du;
    h = (h ^ (h >> 12)) * 0x297a2d39u;
    return h ^ (h >> 15);
}
static float unit(uint32_t h) { return (float)(h >> 8) * (1.0f / 16777216.0f); }
static float between(float x, float low, float high) { return fminf(fmaxf(x, low), high); }
static float mix(float a, float b, float t) { return a + (b - a) * t; }

/* Value noise, -1..1, and how it slopes. */
static float noised(float x, float z, float slope[2]) {
    const float ix = floorf(x), iz = floorf(z), fx = x - ix, fz = z - iz;
    const float ux = fx * fx * fx * (fx * (fx * 6.0f - 15.0f) + 10.0f), uz = fz * fz * fz * (fz * (fz * 6.0f - 15.0f) + 10.0f);
    const float dx = 30.0f * fx * fx * (fx * (fx - 2.0f) + 1.0f), dz = 30.0f * fz * fz * (fz * (fz - 2.0f) + 1.0f);
    const int32_t i = (int32_t)ix, j = (int32_t)iz;
    const float a = 2.0f * unit(hash3(i, j, 7)) - 1.0f, b = 2.0f * unit(hash3(i + 1, j, 7)) - 1.0f;
    const float c = 2.0f * unit(hash3(i, j + 1, 7)) - 1.0f, d = 2.0f * unit(hash3(i + 1, j + 1, 7)) - 1.0f;
    slope[0] = dx * (b - a + (a - b - c + d) * uz);
    slope[1] = dz * (c - a + (a - b - c + d) * ux);
    return a + (b - a) * ux + (c - a) * uz + (a - b - c + d) * ux * uz;
}

/* Octaves that lie down where those before them are steep: plains stay plains. */
static float octaves(float x, float z, int count, float gain, float lacunarity) {
    float a = 0.0f, b = 1.0f, d[2] = {0.0f, 0.0f};
    for (int i = 0; i < count; ++i) {
        float s[2];
        const float n = noised(x, z, s);
        d[0] += s[0];
        d[1] += s[1];
        a += b * n / (1.0f + d[0] * d[0] + d[1] * d[1]);
        const float nx = (0.8f * x + 0.6f * z) * lacunarity;
        z = (-0.6f * x + 0.8f * z) * lacunarity;
        x = nx;
        b *= gain;
    }
    return a;
}

static float hills(const ObsEdit *e, float x, float z) { return e->size[1] * octaves(x * e->size[0], z * e->size[0], 4, 0.5f, 2.0f); }

static float low_of(float a, float b, float k) { /* the lower of two, rounded over k metres */
    const float h = fmaxf(k - fabsf(a - b), 0.0f) / fmaxf(k, 1e-4f);
    return fminf(a, b) - h * h * k * 0.25f;
}
static float high_of(float a, float b, float k) { return -low_of(-a, -b, k); }

/* Balls of all sizes at the corners of a grid (after Inigo Quilez). */
static float balls(const float p[3]) {
    const float ix = floorf(p[0]), iy = floorf(p[1]), iz = floorf(p[2]);
    const float f[3] = {p[0] - ix, p[1] - iy, p[2] - iz};
    float d = 10.0f;
    for (int k = 0; k < 8; ++k) {
        const int x = k & 1, y = k >> 1 & 1, z = k >> 2;
        const float r = 0.5f * unit(hash3((int32_t)ix + x, (int32_t)iy + y, (int32_t)iz + z));
        const float v[3] = {f[0] - (float)x, f[1] - (float)y, f[2] - (float)z};
        d = fminf(d, sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]) - r);
    }
    return d;
}

static float land(const ObsEdit *e, const float p[3], float fine) {
    const float steep = 2.2f * e->size[0] * e->size[1];
    float d = (p[1] - hills(e, p[0], p[2])) / sqrtf(1.0f + steep * steep);
    float s = e->size[2], q[3] = {p[0] / fmaxf(s, 1e-3f), p[1] / fmaxf(s, 1e-3f), p[2] / fmaxf(s, 1e-3f)};
    const int count = (int)(e->op >> 8 & 255u);
    for (int i = 0; i < count && s > fine && fabsf(d) < 2.0f * s + 1.0f; ++i) {
        const float n = high_of(s * balls(q), d - 0.1f * s, 0.3f * s);
        d = low_of(n, d, 0.3f * s);
        const float x = q[0], y = q[1], z = q[2];
        q[0] = 1.60f * y + 1.20f * z;
        q[1] = -1.60f * x + 0.72f * y - 0.96f * z;
        q[2] = -1.20f * x - 0.96f * y + 1.28f * z;
        s *= 0.5f;
    }
    return d;
}

/// Shapes

static float box(const float p[3], float hx, float hy, float hz, float round) {
    const float q[3] = {fabsf(p[0]) - hx + round, fabsf(p[1]) - hy + round, fabsf(p[2]) - hz + round};
    const float o[3] = {fmaxf(q[0], 0), fmaxf(q[1], 0), fmaxf(q[2], 0)};
    return sqrtf(o[0] * o[0] + o[1] * o[1] + o[2] * o[2]) + fminf(fmaxf(q[0], fmaxf(q[1], q[2])), 0.0f) - round;
}

/* A crowd on the land: crooked cubes on cubes, and here and there a ball. */
static float things(const ObsEdit *e, const ObsEdit *under, const float world[3], const float p[3], float fine, bool *ball) {
    const float away = sqrtf(p[0] * p[0] + p[2] * p[2]) - e->size[0], gap = e->size[1], size = e->size[2];
    *ball = false;
    if (size < 0.6f * fine || away > gap)
        return fmaxf(away, gap);
    float shift[2] = {0.0f, 0.0f}, base = 0.0f;
    if (under) { /* from here to where the land counts from */
        shift[0] = world[0] + under->row[0][3] - p[0];
        shift[1] = world[2] + under->row[2][3] - p[2];
        base = -under->row[1][3] - (world[1] - p[1]);
    }
    const float here = under ? hills(under, p[0] + shift[0], p[2] + shift[1]) + base : 0.0f;
    if (fabsf(p[1] - here) > 5.0f * size + gap)
        return fabsf(p[1] - here) - 4.0f * size;
    const int32_t ci = (int32_t)floorf(p[0] / gap), cj = (int32_t)floorf(p[2] / gap);
    float d = gap;
    for (int j = -1; j <= 1; ++j)
        for (int i = -1; i <= 1; ++i) {
            const uint32_t h = hash3(ci + i, cj + j, 31), g = hash3(ci + i, cj + j, 57);
            const float at[2] = {((float)(ci + i) + 0.5f + 0.5f * (unit(h) - 0.5f)) * gap, ((float)(cj + j) + 0.5f + 0.5f * (unit(h * 1664525u) - 0.5f)) * gap};
            const float rim = e->size[0] - sqrtf(at[0] * at[0] + at[1] * at[1]);
            if (rim < e->size[0] * 0.25f * unit(g * 1664525u))
                continue;
            const float up = under ? hills(under, at[0] + shift[0], at[1] + shift[1]) + base : 0.0f;
            const float v[3] = {p[0] - at[0], p[1] - up, p[2] - at[1]};
            if (unit(g) < e->size[3]) {
                const float r = size * (1.3f + 0.9f * unit(h * 22695477u)), y = v[1] - 0.8f * r;
                const float n = sqrtf(v[0] * v[0] + y * y + v[2] * v[2]) - r;
                if (n < d)
                    d = n, *ball = true;
                continue;
            }
            const int high = unit(h * 22695477u) < 0.35f ? 2 : 1;
            for (int k = 0; k < high; ++k) {
                const float turn = 6.2832f * unit(h * (uint32_t)(48271 + k)), lean = 0.5f * (unit(g * (uint32_t)(69621 + k)) - 0.5f);
                const float c = cosf(turn), s = sinf(turn), y = v[1] - size * (0.55f + 1.75f * (float)k);
                const float a = c * v[0] + s * v[2], b = -s * v[0] + c * v[2];
                const float q[3] = {a - lean * y, y + lean * a, b};
                const float n = 0.94f * box(q, size, size, size, 0.12f * size);
                if (n < d)
                    d = n, *ball = false;
            }
        }
    return d;
}

static float terrain(const ObsEdit *e, const float p[3], float fine) {
    int count = (int)(e->op >> 8 & 255u);
    float wave = 1.0f / fmaxf(e->size[0], 1e-4f);
    for (int i = 0; i < count; ++i, wave /= fmaxf(e->size[2], 1.0f))
        if (wave < fine) count = i;
    const float steep = 2.2f * e->size[0] * e->size[3];
    return (p[1] - e->size[3] * octaves(p[0] * e->size[0], p[2] * e->size[0], count, e->size[1], e->size[2])) / sqrtf(1.0f + steep * steep);
}

static float shape(const ObsEdit *e, const ObsEdit *under, const float world[3], float fine, bool *ball) {
    float p[3];
    for (int i = 0; i < 3; ++i)
        p[i] = (e->row[i][0] * world[0] + e->row[i][1] * world[1] + e->row[i][2] * world[2] + e->row[i][3]) / e->scale;
    *ball = false;
    fine /= e->scale;
    float d = 0.0f;
    switch (e->kind) {
    case OBS_EDIT_BALL: d = sqrtf(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]) - e->size[0]; break;
    case OBS_EDIT_BOX: d = box(p, e->size[0], e->size[1], e->size[2], e->size[3]); break;
    case OBS_EDIT_TERRAIN: d = terrain(e, p, fine); break;
    case OBS_EDIT_CAPSULE: {
        const float y = p[1] - between(p[1], -e->size[1], e->size[1]);
        d = sqrtf(p[0] * p[0] + y * y + p[2] * p[2]) - e->size[0];
        break;
    }
    case OBS_EDIT_RING: {
        const float r = sqrtf(p[0] * p[0] + p[2] * p[2]) - e->size[0];
        d = sqrtf(r * r + p[1] * p[1]) - e->size[1];
        break;
    }
    case OBS_EDIT_CYLINDER: {
        const float r = sqrtf(p[0] * p[0] + p[2] * p[2]) - e->size[0] + e->size[2], y = fabsf(p[1]) - e->size[1] + e->size[2];
        const float or_ = fmaxf(r, 0.0f), oy = fmaxf(y, 0.0f);
        d = sqrtf(or_ * or_ + oy * oy) + fminf(fmaxf(r, y), 0.0f) - e->size[2];
        break;
    }
    case OBS_EDIT_LAND: d = land(e, p, fine); break;
    case OBS_EDIT_THINGS: d = things(e, under, world, p, fine, ball); break;
    default: d = 1e6f; break;
    }
    return d * e->scale;
}

/* Clay is pale outside and bright within: bands of colour, by how deep it lies. */
static void strata(const ObsEdit *e, const float world[3], float color[3], float *rough) {
    const float x = world[0] + e->row[0][3], y = world[1] + e->row[1][3], z = world[2] + e->row[2][3];
    float unused[2];
    const float deep = hills(e, x, z) - y + 0.35f * noised(0.7f * x, 0.7f * z, unused);
    const float in = between((deep - 0.45f) / 0.5f, 0.0f, 1.0f), t = deep * 0.55f;
    static const float bands[6][3] = {{0.80f, 0.30f, 0.12f}, {0.86f, 0.60f, 0.20f}, {0.74f, 0.16f, 0.20f}, {0.16f, 0.36f, 0.42f}, {0.88f, 0.76f, 0.58f}, {0.32f, 0.13f, 0.38f}};
    const float at = t - 6.0f * floorf(t / 6.0f);
    const int i = (int)at % 6, n = (i + 1) % 6;
    const float w = between((at - floorf(at) - 0.8f) / 0.2f, 0.0f, 1.0f);
    for (int k = 0; k < 3; ++k)
        color[k] = mix(e->color[k], mix(bands[i][k], bands[n][k], w), in);
    *rough = mix(e->rough, 0.55f, in);
}

void obs_field_eval(const ObsEdit *const *edits, const uint32_t *slots, uint32_t count, const float p[3], float fine, ObsFieldAt *at) {
    *at = (ObsFieldAt){.d = 1e6f, .slot = -1};
    const ObsEdit *under = NULL;
    for (uint32_t n = 0; n < count; ++n) {
        const ObsEdit *e = edits[n];
        bool ball;
        const float d = shape(e, under, p, fine, &ball);
        const uint32_t op = e->op & 255u;
        ObsFieldAt own = {.d = d, .rough = e->rough, .metal = e->metal, .slot = (int32_t)slots[n]};
        memcpy(own.color, e->color, sizeof(own.color));
        memcpy(own.glow, e->glow, sizeof(own.glow));
        if (e->kind == OBS_EDIT_LAND) {
            under = e;
            strata(e, p, own.color, &own.rough);
        } else if (e->kind == OBS_EDIT_THINGS) {
            memset(own.glow, 0, sizeof(own.glow));
            if (ball) {
                memcpy(own.color, e->glow, sizeof(own.color));
                own.rough = 0.28f;
            }
        }
        float h = 0.0f; /* how much of it shows */
        const float k = fmaxf(e->soft, 1e-4f);
        if (op == OBS_EDIT_ADD) {
            h = d < at->d ? 1.0f : 0.0f;
            at->d = fminf(at->d, d);
        } else if (op == OBS_EDIT_MELT) {
            h = between(0.5f + 0.5f * (at->d - d) / k, 0.0f, 1.0f);
            at->d = low_of(at->d, d, k);
        } else if (op == OBS_EDIT_CUT) {
            at->d = high_of(at->d, -d, k);
        } else {
            h = between(0.5f - 0.5f * d / k, 0.0f, 1.0f);
        }
        if (h <= 0.0f)
            continue;
        for (int i = 0; i < 3; ++i) {
            at->color[i] = mix(at->color[i], own.color[i], h);
            at->glow[i] = mix(at->glow[i], own.glow[i], h);
        }
        at->rough = mix(at->rough, own.rough, h);
        at->metal = mix(at->metal, own.metal, h);
        if (h > 0.5f && op != OBS_EDIT_STAIN)
            at->slot = own.slot;
    }
}

float obs_field_land(const ObsEdit *e, float x, float z) { return hills(e, x + e->row[0][3], z + e->row[2][3]) - e->row[1][3]; }

/// Edits

ObsEdit obs_edit(ObsEditKind kind, ObsEditOp op, const float at[3], const float size[4], const float color[3], float soft) {
    ObsEdit e = {.rough = 0.6f, .soft = soft, .scale = 1.0f, .kind = kind, .op = op | (kind == OBS_EDIT_LAND ? 7u << 8 : 0u)};
    for (int i = 0; i < 3; ++i) {
        e.row[i][i] = 1.0f;
        e.row[i][3] = -at[i];
    }
    memcpy(e.size, size, sizeof(e.size));
    memcpy(e.color, color, sizeof(e.color));
    return e;
}

void obs_edit_place(ObsEdit *e, const float at[3], const float q[4]) {
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    const float turn[3][3] = {{1 - 2 * (y * y + z * z), 2 * (x * y + w * z), 2 * (x * z - w * y)}, /* its transpose */
                              {2 * (x * y - w * z), 1 - 2 * (x * x + z * z), 2 * (y * z + w * x)},
                              {2 * (x * z + w * y), 2 * (y * z - w * x), 1 - 2 * (x * x + y * y)}};
    for (int i = 0; i < 3; ++i) {
        memcpy(e->row[i], turn[i], sizeof(turn[i]));
        e->row[i][3] = -(turn[i][0] * at[0] + turn[i][1] * at[1] + turn[i][2] * at[2]);
    }
}

void obs_edit_where(const ObsEdit *e, float at[3]) {
    for (int i = 0; i < 3; ++i)
        at[i] = -(e->row[0][i] * e->row[0][3] + e->row[1][i] * e->row[1][3] + e->row[2][i] * e->row[2][3]);
}

bool obs_edit_bounds(const ObsEdit *e, float low[3], float high[3]) {
    float half[3];
    const float *s = e->size;
    switch (e->kind) {
    case OBS_EDIT_BALL: half[0] = half[1] = half[2] = s[0]; break;
    case OBS_EDIT_BOX: memcpy(half, s, sizeof(half)); break;
    case OBS_EDIT_CAPSULE: half[0] = half[2] = s[0], half[1] = s[0] + s[1]; break;
    case OBS_EDIT_RING: half[0] = half[2] = s[0] + s[1], half[1] = s[1]; break;
    case OBS_EDIT_CYLINDER: half[0] = half[2] = s[0], half[1] = s[1]; break;
    case OBS_EDIT_THINGS: half[0] = half[2] = s[0] + s[1], half[1] = 60.0f; break;
    default: return false;
    }
    float at[3];
    obs_edit_where(e, at);
    for (int i = 0; i < 3; ++i) {
        const float reach = e->scale * (fabsf(e->row[0][i]) * half[0] + fabsf(e->row[1][i]) * half[1] + fabsf(e->row[2][i]) * half[2]) + e->soft;
        low[i] = at[i] - reach;
        high[i] = at[i] + reach;
    }
    return true;
}

/// Tree of boxes

enum { NODES = 2 * OBS_FIELD_SLOTS, CHANGES = 512 };

struct ObsField {
    ObsEdit edits[OBS_FIELD_SLOTS];
    bool used[OBS_FIELD_SLOTS];
    int32_t leaf[OBS_FIELD_SLOTS]; /* -1: none, or everywhere */
    uint32_t count, slots;
    ObsFieldNode nodes[NODES];
    int32_t parent[NODES], spare[NODES];
    uint32_t spare_count, node_count;
    int32_t root;
    uint32_t wide[8], wide_count;
    ObsFieldBox changes[CHANGES];
    uint64_t changed, everything; /* running numbers; the last time all of it did */
    uint64_t version;
};

static float skin(const float low[3], const float high[3]) {
    const float x = high[0] - low[0], y = high[1] - low[1], z = high[2] - low[2];
    return x * y + y * z + z * x;
}
static void join(const ObsFieldNode *a, const ObsFieldNode *b, float low[3], float high[3]) {
    for (int i = 0; i < 3; ++i) {
        low[i] = fminf(a->low[i], b->low[i]);
        high[i] = fmaxf(a->high[i], b->high[i]);
    }
}
static int32_t take(ObsField *f) { return f->spare_count ? f->spare[--f->spare_count] : (int32_t)f->node_count++; }

/* Swaps a child with its cousin where that makes the boxes smaller, so that a
 * long row of edits does not become a long branch. */
static void settle(ObsField *f, int32_t i) {
    for (; i >= 0; i = f->parent[i]) {
        ObsFieldNode *n = &f->nodes[i];
        for (int side = 0; side < 2; ++side) {
            const int32_t near = side ? n->right : n->left, far = side ? n->left : n->right;
            ObsFieldNode *c = &f->nodes[near];
            if (c->left < 0)
                continue;
            const float now = skin(c->low, c->high);
            for (int k = 0; k < 2; ++k) {
                const int32_t stays = k ? c->right : c->left, goes = k ? c->left : c->right;
                float low[3], high[3];
                join(&f->nodes[far], &f->nodes[stays], low, high);
                if (skin(low, high) >= now * 0.999f)
                    continue;
                c->left = stays;
                c->right = far;
                memcpy(c->low, low, sizeof(low));
                memcpy(c->high, high, sizeof(high));
                *(side ? &n->left : &n->right) = goes;
                f->parent[far] = near;
                f->parent[goes] = i;
                break;
            }
        }
        join(&f->nodes[n->left], &f->nodes[n->right], n->low, n->high);
    }
}

static void insert(ObsField *f, uint32_t slot, const float low[3], const float high[3]) {
    const int32_t leaf = take(f);
    f->nodes[leaf] = (ObsFieldNode){{low[0], low[1], low[2]}, -1 - (int32_t)slot, {high[0], high[1], high[2]}, -1};
    f->leaf[slot] = leaf;
    f->parent[leaf] = -1;
    if (f->root < 0) {
        f->root = leaf;
        return;
    }
    int32_t at = f->root;
    while (f->nodes[at].left >= 0) {
        float cost[2];
        for (int k = 0; k < 2; ++k) {
            const ObsFieldNode *c = &f->nodes[k ? f->nodes[at].right : f->nodes[at].left];
            float l[3], h[3];
            join(c, &f->nodes[leaf], l, h);
            cost[k] = skin(l, h) - (c->left < 0 ? 0.0f : skin(c->low, c->high));
        }
        at = cost[1] < cost[0] ? f->nodes[at].right : f->nodes[at].left;
    }
    const int32_t up = f->parent[at], both = take(f);
    f->parent[both] = up;
    f->parent[at] = f->parent[leaf] = both;
    f->nodes[both].left = at;
    f->nodes[both].right = leaf;
    if (up < 0)
        f->root = both;
    else
        *(f->nodes[up].left == at ? &f->nodes[up].left : &f->nodes[up].right) = both;
    settle(f, both);
}

static void withdraw(ObsField *f, uint32_t slot) {
    const int32_t leaf = f->leaf[slot];
    if (leaf < 0)
        return;
    f->leaf[slot] = -1;
    const int32_t both = f->parent[leaf];
    f->spare[f->spare_count++] = leaf;
    if (both < 0) {
        f->root = -1;
        return;
    }
    const int32_t other = f->nodes[both].left == leaf ? f->nodes[both].right : f->nodes[both].left, up = f->parent[both];
    f->spare[f->spare_count++] = both;
    f->parent[other] = up;
    if (up < 0) {
        f->root = other;
        return;
    }
    *(f->nodes[up].left == both ? &f->nodes[up].left : &f->nodes[up].right) = other;
    settle(f, up);
}

/// Field

ObsField *obs_field_open(void) {
    ObsField *f = calloc(1, sizeof(*f));
    if (!f)
        return NULL;
    f->root = -1;
    f->everything = f->changed = 1;
    memset(f->leaf, -1, sizeof(f->leaf));
    return f;
}
void obs_field_close(ObsField *f) { free(f); }
const ObsEdit *obs_field_get(const ObsField *f, uint32_t slot) { return f && slot < OBS_FIELD_SLOTS && f->used[slot] ? &f->edits[slot] : NULL; }
uint32_t obs_field_count(const ObsField *f) { return f ? f->count : 0; }

static void touched(ObsField *f, const ObsEdit *e) {
    ObsFieldBox box;
    if (obs_edit_bounds(e, box.low, box.high))
        f->changes[f->changed++ % CHANGES] = box;
    else
        f->everything = ++f->changed;
}

void obs_field_set(ObsField *f, uint32_t slot, const ObsEdit *edit) {
    if (!f || slot >= OBS_FIELD_SLOTS || (!edit && !f->used[slot]) || (edit && f->used[slot] && !memcmp(edit, &f->edits[slot], sizeof(*edit))))
        return;
    if (f->used[slot]) {
        touched(f, &f->edits[slot]);
        withdraw(f, slot);
        for (uint32_t i = 0; i < f->wide_count; ++i)
            if (f->wide[i] == slot) {
                memmove(&f->wide[i], &f->wide[i + 1], (f->wide_count - i - 1) * sizeof(f->wide[0]));
                --f->wide_count;
            }
        f->used[slot] = false;
        --f->count;
    }
    ++f->version;
    if (edit) {
        float low[3], high[3];
        f->edits[slot] = *edit;
        const bool bounded = obs_edit_bounds(edit, low, high);
        if (!bounded && f->wide_count == 8)
            return;
        f->used[slot] = true;
        ++f->count;
        if (bounded) {
            insert(f, slot, low, high);
        } else {
            uint32_t i = f->wide_count++;
            for (; i && f->wide[i - 1] > slot; --i)
                f->wide[i] = f->wide[i - 1];
            f->wide[i] = slot;
        }
        touched(f, edit);
        if (slot >= f->slots)
            f->slots = slot + 1;
    }
    while (f->slots && !f->used[f->slots - 1])
        --f->slots;
}

uint32_t obs_field_changes(const ObsField *f, uint64_t *cursor, ObsFieldBox *boxes, uint32_t most, bool *everything) {
    const uint64_t from = *cursor, count = f->changed - from;
    *cursor = f->changed;
    *everything = from < f->everything || count > most || count > CHANGES;
    if (*everything)
        return 0;
    for (uint64_t i = 0; i < count; ++i)
        boxes[i] = f->changes[(from + i) % CHANGES];
    return (uint32_t)count;
}

void obs_field_view(const ObsField *f, ObsFieldView *view) {
    *view = (ObsFieldView){.nodes = f->nodes, .node_count = f->node_count, .root = f->root, .wide_count = f->wide_count,
                           .edits = f->edits, .slots = f->slots, .version = f->version};
    memcpy(view->wide, f->wide, sizeof(view->wide));
}

static int depth(const ObsField *f, int32_t i) {
    if (i < 0)
        return 0;
    const ObsFieldNode *n = &f->nodes[i];
    if (n->left < 0)
        return 1;
    const int a = depth(f, n->left), b = depth(f, n->right);
    return 1 + (a > b ? a : b);
}
int obs_field_depth(const ObsField *f) { return depth(f, f->root); }

/// Asking

uint32_t obs_field_gather(const ObsField *f, const float low[3], const float high[3], bool live, uint32_t *slots, uint32_t most) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < f->wide_count && n < most; ++i)
        slots[n++] = f->wide[i];
    int32_t stack[128];
    int top = 0;
    if (f->root >= 0)
        stack[top++] = f->root;
    while (top && n < most) {
        const ObsFieldNode *k = &f->nodes[stack[--top]];
        if (k->low[0] > high[0] || k->low[1] > high[1] || k->low[2] > high[2] || k->high[0] < low[0] || k->high[1] < low[1] || k->high[2] < low[2])
            continue;
        if (k->left >= 0) {
            if (top < 126) {
                stack[top++] = k->left;
                stack[top++] = k->right;
            }
            continue;
        }
        const uint32_t slot = (uint32_t)(-1 - k->left);
        if (!live && f->edits[slot].op >> 16 & OBS_EDIT_LIVE)
            continue;
        uint32_t i = n++;
        for (; i && slots[i - 1] > slot; --i)
            slots[i] = slots[i - 1];
        slots[i] = slot;
    }
    return n;
}

static uint32_t around(const ObsField *f, const float a[3], const float b[3], float reach, bool live, uint32_t *slots, const ObsEdit **edits) {
    float low[3], high[3];
    for (int i = 0; i < 3; ++i) {
        low[i] = fminf(a[i], b[i]) - reach;
        high[i] = fmaxf(a[i], b[i]) + reach;
    }
    const uint32_t n = obs_field_gather(f, low, high, live, slots, OBS_FIELD_NEAR);
    for (uint32_t i = 0; i < n; ++i)
        edits[i] = &f->edits[slots[i]];
    return n;
}

void obs_field_at(const ObsField *f, const float p[3], float reach, ObsFieldAt *at) {
    uint32_t slots[OBS_FIELD_NEAR];
    const ObsEdit *edits[OBS_FIELD_NEAR];
    const uint32_t n = around(f, p, p, reach, true, slots, edits);
    obs_field_eval(edits, slots, n, p, 0.0f, at);
    at->d = fminf(at->d, reach);
}

static void normal_of(const ObsEdit **edits, const uint32_t *slots, uint32_t n, const float p[3], float normal[3]) {
    float sum = 0.0f;
    for (int i = 0; i < 3; ++i) {
        float q[3] = {p[0], p[1], p[2]};
        ObsFieldAt a, b;
        q[i] += 0.02f;
        obs_field_eval(edits, slots, n, q, 0.03f, &a);
        q[i] -= 0.04f;
        obs_field_eval(edits, slots, n, q, 0.03f, &b);
        normal[i] = a.d - b.d;
        sum += normal[i] * normal[i];
    }
    sum = 1.0f / sqrtf(fmaxf(sum, 1e-20f));
    for (int i = 0; i < 3; ++i)
        normal[i] *= sum;
}

bool obs_field_ray(const ObsField *f, const float from[3], const float way[3], float most, bool live, float *distance, float normal[3], ObsFieldAt *hit) {
    if (!f || !f->count)
        return false;
    const float STRIDE = 3.0f, REACH = 1.0f;
    uint32_t slots[OBS_FIELD_NEAR];
    const ObsEdit *edits[OBS_FIELD_NEAR];
    for (float start = 0.0f; start < most; start += STRIDE) {
        const float end = fminf(start + STRIDE, most);
        const float a[3] = {from[0] + way[0] * start, from[1] + way[1] * start, from[2] + way[2] * start};
        const float b[3] = {from[0] + way[0] * end, from[1] + way[1] * end, from[2] + way[2] * end};
        const uint32_t n = around(f, a, b, REACH, live, slots, edits);
        for (float t = start; n && t < end;) {
            const float p[3] = {from[0] + way[0] * t, from[1] + way[1] * t, from[2] + way[2] * t};
            ObsFieldAt at;
            obs_field_eval(edits, slots, n, p, 0.03f, &at);
            if (at.d < 0.004f + 0.0004f * t) {
                *distance = t;
                if (normal)
                    normal_of(edits, slots, n, p, normal);
                if (hit)
                    *hit = at;
                return true;
            }
            t += fmaxf(fminf(at.d, REACH) * 0.85f, 0.004f);
        }
    }
    return false;
}

/// Bodies' surface

bool obs_field_mesh(const ObsEdit *const *edits, const uint32_t *slots, uint32_t count, const float origin[3], float cell, int cells, ObsFieldMesh *out) {
    *out = (ObsFieldMesh){0};
    /* One cell more on the low side, so that every edge in here has its four. */
    const int n = cells + 2, m = cells + 1;
    float *d = malloc((size_t)(n * n * n) * sizeof(*d));
    int32_t *which = malloc((size_t)(m * m * m) * sizeof(*which));
    if (!d || !which) {
        free(d);
        free(which);
        return false;
    }
#define D(i, j, k) d[((i) * n + (j)) * n + (k)]
#define W(i, j, k) which[((i) * m + (j)) * m + (k)]
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < n; ++j)
            for (int k = 0; k < n; ++k) {
                const float p[3] = {origin[0] + (float)(i - 1) * cell, origin[1] + (float)(j - 1) * cell, origin[2] + (float)(k - 1) * cell};
                ObsFieldAt at;
                obs_field_eval(edits, slots, count, p, 0.7f * cell, &at);
                D(i, j, k) = at.d;
            }
    uint32_t points = 0, faces = 0;
    for (int pass = 0; pass < 2; ++pass) { /* how many, then which */
        if (pass) {
            if (!points || !faces)
                break;
            out->points = malloc(points * sizeof(*out->points));
            out->indices = malloc(faces * 6 * sizeof(*out->indices));
            if (!out->points || !out->indices)
                break;
        }
        points = faces = 0;
        for (int i = 0; i < m; ++i)
            for (int j = 0; j < m; ++j)
                for (int k = 0; k < m; ++k) {
                    float sum[3] = {0};
                    int crossings = 0;
                    for (int axis = 0; axis < 3; ++axis)
                        for (int e = 0; e < 4; ++e) {
                            int a[3] = {0}, b[3];
                            a[(axis + 1) % 3] = e & 1;
                            a[(axis + 2) % 3] = e >> 1;
                            memcpy(b, a, sizeof(b));
                            b[axis] = 1;
                            const float u = D(i + a[0], j + a[1], k + a[2]), v = D(i + b[0], j + b[1], k + b[2]);
                            if ((u < 0) == (v < 0))
                                continue;
                            const float t = u / (u - v);
                            for (int c = 0; c < 3; ++c)
                                sum[c] += (float)a[c] + t * (float)(b[c] - a[c]);
                            ++crossings;
                        }
                    W(i, j, k) = crossings ? (int32_t)points++ : -1;
                    if (crossings && pass) {
                        const int at[3] = {i - 1, j - 1, k - 1};
                        for (int c = 0; c < 3; ++c)
                            out->points[points - 1][c] = origin[c] + ((float)at[c] + sum[c] / (float)crossings) * cell;
                    }
                }
        for (int i = 1; i < m; ++i)
            for (int j = 1; j < m; ++j)
                for (int k = 1; k < m; ++k)
                    for (int axis = 0; axis < 3; ++axis) {
                        int e[3] = {i, j, k};
                        const float u = D(i, j, k);
                        ++e[axis];
                        const float v = D(e[0], e[1], e[2]);
                        if ((u < 0) == (v < 0))
                            continue;
                        if (pass) {
                            int o[2][3] = {{0}, {0}};
                            o[0][(axis + 1) % 3] = 1;
                            o[1][(axis + 2) % 3] = 1;
                            const uint32_t q[4] = {(uint32_t)W(i, j, k), (uint32_t)W(i - o[0][0], j - o[0][1], k - o[0][2]),
                                                   (uint32_t)W(i - o[0][0] - o[1][0], j - o[0][1] - o[1][1], k - o[0][2] - o[1][2]),
                                                   (uint32_t)W(i - o[1][0], j - o[1][1], k - o[1][2])};
                            static const int order[2][6] = {{0, 1, 2, 0, 2, 3}, {0, 2, 1, 0, 3, 2}};
                            for (int c = 0; c < 6; ++c)
                                out->indices[faces * 6 + (uint32_t)c] = q[order[u >= 0][c]];
                        }
                        ++faces;
                    }
    }
#undef D
#undef W
    free(d);
    free(which);
    if (points && faces && out->points && out->indices) {
        out->point_count = points;
        out->index_count = faces * 6;
    } else {
        free(out->points);
        free(out->indices);
        *out = (ObsFieldMesh){0};
    }
    return true;
}
