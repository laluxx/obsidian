/// pool — a basin of real water: waves, floating things, foam and splashes
#include "pool.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define PI 3.14159265358979f
#define GRAVITY 9.81f
#define AIR_SECONDS 0.9f /* that bubbles take to come up */

/// State

typedef struct { float re, im; } Pair;

struct ObsPool {
    ObsPoolDesc desc;
    uint32_t n, m;        /* columns, rows */
    float cell[2];
    float (*cells)[4];    /* what is asked for */
    Pair *modes;          /* height and speed of each standing wave */
    Pair *grid, *scratch; /* forcing on the way in, the surface on the way out */
    float (*foam_next)[2]; /* on it, and air still under it */
    float spring[4];       /* x, z, speed, radius: water that wells up and spreads */
    float *rate, *fade;   /* of each mode */
    Pair *turn[2];        /* DCT twiddles, one set per direction */
    Pair *root[2];        /* FFT twiddles */
    uint32_t *flip[2];
    bool forced;
};

/// Transform

/* Two real grids at once, as the parts of one complex grid: a cosine transform
 * is linear, so they never mix. Four lines are worked abreast. */
#define ABREAST 8
typedef struct { float re[ABREAST], im[ABREAST]; } Wide;

static void fft(Wide *restrict x, uint32_t n, const uint32_t *flip,
                const Pair *root, bool back) {
    for (uint32_t i = 0; i < n; ++i)
        if (flip[i] > i) {
            const Wide t = x[i];
            x[i] = x[flip[i]];
            x[flip[i]] = t;
        }
    for (uint32_t half = 1; half < n; half *= 2)
        for (uint32_t k = 0; k < half; ++k) {
            const Pair w = root[k * (n / (2 * half))];
            const float wi = back ? -w.im : w.im;
            for (uint32_t i = k; i < n; i += 2 * half) {
                Wide *restrict a = &x[i], *restrict b = &x[i + half];
                for (int l = 0; l < ABREAST; ++l) {
                    const float re = b->re[l] * w.re - b->im[l] * wi;
                    const float im = b->re[l] * wi + b->im[l] * w.re;
                    b->re[l] = a->re[l] - re;
                    b->im[l] = a->im[l] - im;
                    a->re[l] += re;
                    a->im[l] += im;
                }
            }
        }
}

/* Makhoul's: a cosine transform of n numbers by a Fourier transform of n. With
 * two real lines in one complex one, X[k] and X[n-k] are untangled together. */
static void dct_lines(ObsPool *p, int way, Wide *restrict x, Wide *restrict y, bool back) {
    const uint32_t n = way ? p->m : p->n;
    const Pair *t = p->turn[way];
    if (!back) {
        for (uint32_t i = 0; i < n / 2; ++i) {
            y[i] = x[2 * i];
            y[n - 1 - i] = x[2 * i + 1];
        }
        fft(y, n, p->flip[way], p->root[way], false);
        for (uint32_t k = 0; k < n; ++k) {
            const Wide *a = &y[k], *b = &y[(n - k) % n];
            for (int l = 0; l < ABREAST; ++l) {
                /* Re(t F1[k]) with F1 = (a + conj b)/2, F2 = (a - conj b)/2i */
                const float r1 = 0.5f * (a->re[l] + b->re[l]), i1 = 0.5f * (a->im[l] - b->im[l]);
                const float r2 = 0.5f * (a->im[l] + b->im[l]), i2 = 0.5f * (b->re[l] - a->re[l]);
                x[k].re[l] = r1 * t[k].re - i1 * t[k].im;
                x[k].im[l] = r2 * t[k].re - i2 * t[k].im;
            }
        }
        return;
    }
    for (uint32_t k = 0; k < n; ++k)
        for (int l = 0; l < ABREAST; ++l) {
            const Wide *a = &x[k], *b = &x[(n - k) % n];
            const float z = k ? 1.0f : 0.0f;
            /* F[k] = conj(t) (X[k] - i X[n-k]) for each of the two lines */
            const float r1 = a->re[l] * t[k].re - z * b->re[l] * t[k].im;
            const float i1 = -z * b->re[l] * t[k].re - a->re[l] * t[k].im;
            const float r2 = a->im[l] * t[k].re - z * b->im[l] * t[k].im;
            const float i2 = -z * b->im[l] * t[k].re - a->im[l] * t[k].im;
            y[k].re[l] = r1 - i2;
            y[k].im[l] = i1 + r2;
        }
    fft(y, n, p->flip[way], p->root[way], true);
    for (uint32_t i = 0; i < n / 2; ++i) {
        x[2 * i] = y[i];
        x[2 * i + 1] = y[n - 1 - i];
    }
}

static void transform(ObsPool *p, Pair *grid, bool back) {
    Wide line[512], spare[512];
    for (int pass = 0; pass < 2; ++pass) {
        const uint32_t n = pass ? p->m : p->n, lines = pass ? p->n : p->m;
        const uint32_t along = pass ? p->n : 1, across = pass ? 1 : p->n;
        for (uint32_t at = 0; at < lines; at += ABREAST) {
            for (uint32_t i = 0; i < n; ++i)
                for (uint32_t l = 0; l < ABREAST; ++l) {
                    const Pair v = grid[i * along + (at + l) * across];
                    line[i].re[l] = v.re;
                    line[i].im[l] = v.im;
                }
            dct_lines(p, pass, line, spare, back);
            const float scale = back ? 1.0f : 1.0f / (float)n;
            for (uint32_t i = 0; i < n; ++i)
                for (uint32_t l = 0; l < ABREAST; ++l)
                    grid[i * along + (at + l) * across] =
                        (Pair){line[i].re[l] * scale, line[i].im[l] * scale};
        }
    }
}

/// Lifecycle

static bool power_of_two(uint32_t n) { return n >= 16 && n <= 512 && !(n & (n - 1)); }

float obs_pool_rate(const ObsPool *p, float k) {
    const ObsPoolDesc *d = &p->desc;
    return sqrtf((GRAVITY * k + d->tension / d->density * k * k * k) * tanhf(k * d->depth));
}

ObsPool *obs_pool_open(const ObsPoolDesc *desc) {
    if (!desc || !power_of_two(desc->columns) || !power_of_two(desc->rows) ||
        !(desc->max[0] > desc->min[0]) || !(desc->max[1] > desc->min[1]) || !(desc->depth > 0))
        return NULL;
    ObsPool *p = calloc(1, sizeof(*p));
    if (!p) return NULL;
    p->desc = *desc;
    ObsPoolDesc *d = &p->desc;
    if (d->density <= 0) d->density = 998.0f;
    if (d->viscosity <= 0) d->viscosity = 0.001f;
    if (d->tension <= 0) d->tension = 0.0728f;
    if (d->calm <= 0) d->calm = 0.12f;
    p->n = d->columns;
    p->m = d->rows;
    const size_t count = (size_t)p->n * p->m;
    for (int a = 0; a < 2; ++a)
        p->cell[a] = (d->max[a] - d->min[a]) / (float)(a ? p->m : p->n);
    p->cells = calloc(count, sizeof(*p->cells));
    p->modes = calloc(count, sizeof(*p->modes));
    p->grid = calloc(count, sizeof(*p->grid));
    p->scratch = calloc(count, sizeof(*p->scratch));
    p->foam_next = calloc(count, sizeof(*p->foam_next));
    p->rate = calloc(count, sizeof(float));
    p->fade = calloc(count, sizeof(float));
    bool ok = p->cells && p->modes && p->grid && p->scratch && p->foam_next && p->rate && p->fade;
    for (int a = 0; a < 2; ++a) {
        const uint32_t n = a ? p->m : p->n;
        p->turn[a] = calloc(n, sizeof(Pair));
        p->root[a] = calloc(n, sizeof(Pair));
        p->flip[a] = calloc(n, sizeof(uint32_t));
        if (!p->turn[a] || !p->root[a] || !p->flip[a]) {
            ok = false;
            continue;
        }
        for (uint32_t i = 0; i < n; ++i) {
            const double t = -3.14159265358979 * i / (2.0 * n);
            p->turn[a][i] = (Pair){(float)cos(t), (float)sin(t)};
            p->root[a][i] = (Pair){(float)cos(4.0 * t), (float)sin(4.0 * t)};
            uint32_t r = 0;
            for (uint32_t bit = 1, top = n / 2; bit < n; bit *= 2, top /= 2)
                if (i & bit) r |= top;
            p->flip[a][i] = r;
        }
    }
    if (!ok) {
        obs_pool_close(p);
        return NULL;
    }
    const float size[2] = {d->max[0] - d->min[0], d->max[1] - d->min[1]};
    for (uint32_t j = 0; j < p->m; ++j)
        for (uint32_t i = 0; i < p->n; ++i) {
            const float k = PI * hypotf((float)i / size[0], (float)j / size[1]);
            p->rate[j * p->n + i] = obs_pool_rate(p, k);
            /* Viscosity eats short waves (Lamb); walls and film nibble at all. */
            p->fade[j * p->n + i] = 2.0f * d->viscosity / d->density * k * k +
                                    d->calm * (0.35f + 0.02f * k);
        }
    return p;
}

void obs_pool_close(ObsPool *p) {
    if (!p) return;
    free(p->cells);
    free(p->modes);
    free(p->grid);
    free(p->scratch);
    free(p->foam_next);
    free(p->rate);
    free(p->fade);
    for (int a = 0; a < 2; ++a) {
        free(p->turn[a]);
        free(p->root[a]);
        free(p->flip[a]);
    }
    free(p);
}

const ObsPoolDesc *obs_pool_desc(const ObsPool *p) { return &p->desc; }

/// Disturbing it

typedef struct { int from[2], to[2]; } Patch;

static Patch patch(const ObsPool *p, float x, float z, float reach) {
    Patch out;
    const float at[2] = {x, z};
    for (int a = 0; a < 2; ++a) {
        const int last = (int)(a ? p->m : p->n) - 1;
        out.from[a] = (int)fminf(fmaxf(floorf((at[a] - reach - p->desc.min[a]) / p->cell[a]), 0), (float)last + 1);
        out.to[a] = (int)fminf(fmaxf(ceilf((at[a] + reach - p->desc.min[a]) / p->cell[a]), -1), (float)last);
    }
    return out;
}

static float centre(const ObsPool *p, int axis, int i) {
    return p->desc.min[axis] + ((float)i + 0.5f) * p->cell[axis];
}

static void press(ObsPool *p, float x, float z, float radius, float height, float speed) {
    if (!isfinite(x + z + radius + height + speed)) return;
    /* Narrower than two cells it would only be noise: wider, and as much less. */
    const float least = 1.5f * fmaxf(p->cell[0], p->cell[1]);
    const float wide = fmaxf(radius, least);
    const float share = (radius / wide) * (radius / wide);
    const Patch at = patch(p, x, z, 2.6f * wide);
    for (int j = at.from[1]; j <= at.to[1]; ++j)
        for (int i = at.from[0]; i <= at.to[0]; ++i) {
            const float dx = centre(p, 0, i) - x, dz = centre(p, 1, j) - z;
            const float g = share * expf(-(dx * dx + dz * dz) / (wide * wide));
            Pair *cell = &p->grid[(size_t)j * p->n + (size_t)i];
            cell->re += height * g;
            cell->im += speed * g;
        }
    p->forced = true;
}

void obs_pool_push(ObsPool *p, float x, float z, float radius, float height) {
    press(p, x, z, radius, height, 0.0f);
}
void obs_pool_strike(ObsPool *p, float x, float z, float radius, float speed) {
    press(p, x, z, radius, 0.0f, speed);
}
static void whiten(ObsPool *p, float x, float z, float radius, float amount, int what) {
    if (!isfinite(x + z + radius + amount) || !(amount > 0.0f)) return;
    radius = fmaxf(radius, 1.5f * fmaxf(p->cell[0], p->cell[1]));
    const Patch at = patch(p, x, z, 2.0f * radius);
    for (int j = at.from[1]; j <= at.to[1]; ++j)
        for (int i = at.from[0]; i <= at.to[0]; ++i) {
            const float dx = centre(p, 0, i) - x, dz = centre(p, 1, j) - z;
            float *foam = &p->cells[(size_t)j * p->n + (size_t)i][what];
            *foam = fminf(*foam + amount * expf(-(dx * dx + dz * dz) / (radius * radius)), 1.5f);
        }
}
void obs_pool_foam(ObsPool *p, float x, float z, float radius, float amount) {
    whiten(p, x, z, radius, amount, 2);
}
void obs_pool_aerate(ObsPool *p, float x, float z, float radius, float amount) {
    whiten(p, x, z, radius, amount, 3);
}

/// Time

static float sample(const ObsPool *p, float x, float z, int what) {
    const float u = fminf(fmaxf((x - p->desc.min[0]) / p->cell[0] - 0.5f, 0), (float)p->n - 1.001f);
    const float v = fminf(fmaxf((z - p->desc.min[1]) / p->cell[1] - 0.5f, 0), (float)p->m - 1.001f);
    const uint32_t i = (uint32_t)u, j = (uint32_t)v;
    const float s = u - (float)i, t = v - (float)j;
    const float (*c)[4] = (const float (*)[4])&p->cells[(size_t)j * p->n + i];
    return (c[0][what] * (1 - s) + c[1][what] * s) * (1 - t) +
           (c[p->n][what] * (1 - s) + c[p->n + 1][what] * s) * t;
}

void obs_pool_flow(const ObsPool *p, float x, float z, float flow[2]) {
    const float dx = x - p->spring[0], dz = z - p->spring[1], r = p->spring[3];
    const float v = p->spring[2] > 0.0f ? 2.0f * p->spring[2] * r / (dx * dx + dz * dz + r * r) : 0.0f;
    flow[0] = v * dx;
    flow[1] = v * dz;
}
void obs_pool_spring(ObsPool *p, float x, float z, float speed, float radius) {
    const bool fine = p && isfinite(x + z + speed) && radius > 0.0f && isfinite(radius);
    if (p) memcpy(p->spring, (float[4]){fine ? x : 0, fine ? z : 0, fine ? fmaxf(speed, 0) : 0,
                                        fine ? radius : 1}, sizeof(p->spring));
}
const float *obs_pool_spring_of(const ObsPool *p) { return p->spring; }

void obs_pool_step(ObsPool *p, float dt) {
    if (!(dt > 0.0f)) return;
    const size_t count = (size_t)p->n * p->m;
    if (p->forced) {
        transform(p, p->grid, false);
        for (size_t k = 1; k < count; ++k) { /* the mean stays: water is kept */
            p->modes[k].re += p->grid[k].re;
            p->modes[k].im += p->grid[k].im;
        }
        p->forced = false;
    }
    for (size_t k = 1; k < count; ++k) {
        const float w = p->rate[k], fade = expf(-p->fade[k] * dt);
        const float c = cosf(w * dt) * fade, s = sinf(w * dt) * fade;
        const Pair a = p->modes[k];
        Pair next = {a.re * c + a.im * s / w, a.im * c - a.re * w * s};
        if (fabsf(next.re) + fabsf(next.im) < 1.0e-12f) next = (Pair){0, 0};
        p->modes[k] = next;
    }
    memcpy(p->scratch, p->modes, count * sizeof(Pair));
    transform(p, p->scratch, true);
    /* Foam thins out, spreads a little, and gathers where water churns. */
    const float thin = expf(-dt / 3.2f), spread = fminf(dt * 0.9f, 0.2f);
    const float rise = 1.0f - expf(-dt / AIR_SECONDS);
    const bool carried = p->spring[2] > 0.0f;
    for (uint32_t j = 0; j < p->m; ++j)
        for (uint32_t i = 0; i < p->n; ++i) {
            const size_t at = (size_t)j * p->n + i;
            const size_t l = i ? at - 1 : at, r = i + 1 < p->n ? at + 1 : at;
            const size_t u = j ? at - p->n : at, d = j + 1 < p->m ? at + p->n : at;
            const float mean = 0.25f * (p->cells[l][2] + p->cells[r][2] + p->cells[u][2] + p->cells[d][2]);
            const float sx = (p->scratch[r].re - p->scratch[l].re) / (2.0f * p->cell[0]);
            const float sz = (p->scratch[d].re - p->scratch[u].re) / (2.0f * p->cell[1]);
            /* Water only turns white once it is steep enough to fall over. */
            const float breaking = fmaxf(sx * sx + sz * sz - 1.1f, 0.0f);
            float now = p->cells[at][2], air = p->cells[at][3];
            if (carried && (mean > 1.0e-4f || air > 1.0e-4f)) {
                float from[2];
                const float x = p->desc.min[0] + ((float)i + 0.5f) * p->cell[0];
                const float z = p->desc.min[1] + ((float)j + 0.5f) * p->cell[1];
                obs_pool_flow(p, x, z, from);
                now = sample(p, x - from[0] * dt, z - from[1] * dt, 2);
                air = sample(p, x - from[0] * dt, z - from[1] * dt, 3);
                /* Spreading, it thins. */
                const float dx = x - p->spring[0], dz = z - p->spring[1], r = p->spring[3];
                const float wide = dx * dx + dz * dz + r * r;
                now /= 1.0f + dt * 4.0f * p->spring[2] * r * r * r / (wide * wide);
            }
            const float up = air * rise; /* what surfaces floats, for a while */
            p->foam_next[at][0] = fminf((now + (mean - now) * spread) * thin + 0.55f * up +
                                        fminf(breaking, 1.0f) * dt * 2.0f, 1.5f);
            p->foam_next[at][1] = air - up;
        }
    for (size_t k = 0; k < count; ++k) {
        p->cells[k][0] = p->scratch[k].re;
        p->cells[k][1] = p->scratch[k].im;
        p->cells[k][2] = p->foam_next[k][0];
        p->cells[k][3] = p->foam_next[k][1];
    }
    memset(p->grid, 0, count * sizeof(Pair));
}

/// Asking it

bool obs_pool_over(const ObsPool *p, float x, float z) {
    return x >= p->desc.min[0] && x <= p->desc.max[0] && z >= p->desc.min[1] && z <= p->desc.max[1];
}

float obs_pool_height(const ObsPool *p, float x, float z) {
    return p->desc.level + (obs_pool_over(p, x, z) ? sample(p, x, z, 0) : 0.0f);
}
void obs_pool_slope(const ObsPool *p, float x, float z, float slope[2]) {
    const float hx = p->cell[0], hz = p->cell[1];
    slope[0] = (sample(p, x + hx, z, 0) - sample(p, x - hx, z, 0)) / (2.0f * hx);
    slope[1] = (sample(p, x, z + hz, 0) - sample(p, x, z - hz, 0)) / (2.0f * hz);
}
const float (*obs_pool_cells(const ObsPool *p))[4] { return (const float (*)[4])p->cells; }

double obs_pool_energy(const ObsPool *p) {
    /* Potential and kinetic, mode by mode; the two swap all the time. */
    double sum = 0.0;
    for (uint32_t j = 0; j < p->m; ++j)
        for (uint32_t i = 0; i < p->n; ++i) {
            const size_t k = (size_t)j * p->n + i;
            if (!k) continue;
            const double w = p->rate[k], a = p->modes[k].re, v = p->modes[k].im / w;
            const float kk = PI * hypotf((float)i / (p->desc.max[0] - p->desc.min[0]),
                                         (float)j / (p->desc.max[1] - p->desc.min[1]));
            const double stiff = GRAVITY + p->desc.tension / p->desc.density * kk * kk;
            /* Mean square of cos cos is a quarter, or a half along a wall. The
             * transform's own amplitudes are half of each cosine's. */
            const double share = (i ? 2.0 : 1.0) * (j ? 2.0 : 1.0);
            sum += 0.5 * stiff * share * (a * a + v * v);
        }
    return sum * p->desc.density * (p->desc.max[0] - p->desc.min[0]) *
           (p->desc.max[1] - p->desc.min[1]);
}

/// Things in it

ObsPoolLift obs_pool_carry(ObsPool *p, const ObsPoolBody *b, float sunk_before, float dt) {
    enum { SIDE = 4, POINTS = SIDE * SIDE * SIDE };
    ObsPoolLift out = {0};
    const float reach = b->round ? b->half[0]
                                 : sqrtf(b->half[0] * b->half[0] + b->half[1] * b->half[1] +
                                         b->half[2] * b->half[2]);
    if (!(dt > 0) || !obs_pool_over(p, b->position[0], b->position[2]) ||
        b->position[1] - reach > p->desc.level + 0.6f ||
        b->position[1] + reach < p->desc.level - p->desc.depth - 0.1f)
        return out;
    /* The body is a lattice of small volumes, each pushed by what it displaces. */
    const float volume = b->round ? 4.18879f * b->half[0] * b->half[0] * b->half[0]
                                  : 8.0f * b->half[0] * b->half[1] * b->half[2];
    int inside = 0, wet = 0;
    float at[POINTS][3];
    float under[POINTS];
    for (int i = 0; i < POINTS; ++i) {
        const float u[3] = {((float)(i % SIDE) + 0.5f) * 2.0f / SIDE - 1.0f,
                            ((float)(i / SIDE % SIDE) + 0.5f) * 2.0f / SIDE - 1.0f,
                            ((float)(i / SIDE / SIDE) + 0.5f) * 2.0f / SIDE - 1.0f};
        if (b->round && u[0] * u[0] + u[1] * u[1] + u[2] * u[2] > 1.0f) continue;
        for (int a = 0; a < 3; ++a)
            at[inside][a] = u[0] * b->half[0] * b->axis[0][a] + u[1] * b->half[1] * b->axis[1][a] +
                            u[2] * b->half[2] * b->axis[2][a];
        const float *o = at[inside];
        const float fine = reach / SIDE;
        const float depth = obs_pool_height(p, b->position[0] + o[0], b->position[2] + o[2]) -
                            (b->position[1] + o[1]);
        under[inside] = fminf(fmaxf(depth / (2.0f * fine) + 0.5f, 0.0f), 1.0f);
        wet += under[inside] > 0.0f;
        ++inside;
    }
    if (!wet) return out;
    const float piece = volume / (float)inside, rho = p->desc.density;
    const float area = powf(volume, 2.0f / 3.0f) / powf((float)inside, 2.0f / 3.0f);
    float displaced = 0.0f;
    float drag[3] = {0}, drag_turn[3] = {0}, current[2];
    obs_pool_flow(p, b->position[0], b->position[2], current);
    for (int i = 0; i < inside; ++i) {
        if (under[i] <= 0.0f) continue;
        const float *o = at[i], s = under[i];
        displaced += s;
        float slope[2];
        obs_pool_slope(p, b->position[0] + o[0], b->position[2] + o[2], slope);
        const float lift = rho * GRAVITY * piece * s;
        const float up[3] = {-lift * slope[0], lift, -lift * slope[1]};
        /* The water itself rises and falls here. */
        const float flow = sample(p, b->position[0] + o[0], b->position[2] + o[2], 1);
        const float v[3] = {b->velocity[0] - current[0] + b->spin[1] * o[2] - b->spin[2] * o[1],
                            b->velocity[1] + b->spin[2] * o[0] - b->spin[0] * o[2] - flow,
                            b->velocity[2] - current[1] + b->spin[0] * o[1] - b->spin[1] * o[0]};
        const float speed = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        const float slow = s * (0.5f * rho * 1.05f * area * speed +
                                22.0f * p->desc.viscosity * reach / (float)inside +
                                rho * piece * 0.9f); /* waves it sheds, 1/s */
        for (int a = 0; a < 3; ++a) {
            const int c = (a + 1) % 3, d = (a + 2) % 3;
            out.force[a] += up[a];
            out.torque[a] += o[c] * up[d] - o[d] * up[c];
            drag[a] -= slow * v[a];
            drag_turn[a] -= slow * (o[c] * v[d] - o[d] * v[c]);
        }
    }
    /* Drag may stop a body within a step but never send it back. */
    const float pull = sqrtf(drag[0] * drag[0] + drag[1] * drag[1] + drag[2] * drag[2]) * dt;
    const float past[2] = {b->velocity[0] - current[0], b->velocity[2] - current[1]};
    const float has = b->mass * sqrtf(past[0] * past[0] + b->velocity[1] * b->velocity[1] + past[1] * past[1]);
    const float some = pull > 0.7f * has && pull > 0 ? 0.7f * has / pull : 1.0f;
    const float turning = 0.4f * b->mass * reach * reach *
                          sqrtf(b->spin[0] * b->spin[0] + b->spin[1] * b->spin[1] + b->spin[2] * b->spin[2]);
    const float twist = sqrtf(drag_turn[0] * drag_turn[0] + drag_turn[1] * drag_turn[1] +
                              drag_turn[2] * drag_turn[2]) * dt;
    const float less = twist > 0.7f * turning && twist > 0 ? 0.7f * turning / twist : 1.0f;
    for (int a = 0; a < 3; ++a) {
        out.force[a] += drag[a] * some;
        out.torque[a] += drag_turn[a] * less;
    }
    out.sunk = displaced / (float)inside;

    /* And back: the room it takes, the water must find elsewhere, so it stands
     * higher here; the momentum it loses near the surface, the surface gets. */
    const float wide = cbrtf(volume) * 0.62f;
    const float change = (out.sunk - sunk_before) * volume;
    const float near = expf(-fmaxf(p->desc.level - b->position[1] - reach, 0.0f) / fmaxf(reach, 0.05f));
    if (fabsf(change) > 0.0f)
        obs_pool_push(p, b->position[0], b->position[2], wide,
                      0.55f * near * change / (PI * wide * wide));
    const float mass = rho * wide * wide * wide * 3.0f;
    obs_pool_strike(p, b->position[0], b->position[2], wide,
                    fminf(fmaxf(-drag[1] * some * dt / mass, -3.0f), 3.0f) * near);
    const float speed = sqrtf(b->velocity[0] * b->velocity[0] + b->velocity[1] * b->velocity[1] +
                              b->velocity[2] * b->velocity[2]);
    /* Skimming in sideways opens the surface far less than coming down on it. */
    if (sunk_before <= 0.0f && b->velocity[1] < -0.25f)
        out.entry = sqrtf(b->velocity[1] * b->velocity[1] +
                          0.2f * (speed * speed - b->velocity[1] * b->velocity[1]));
    /* Moving at the surface it churns: a wake. */
    if (out.sunk > 0.02f && out.sunk < 0.98f && speed > 1.8f)
        obs_pool_foam(p, b->position[0], b->position[2], wide * 1.2f, (speed - 1.8f) * dt * 1.4f);
    return out;
}
