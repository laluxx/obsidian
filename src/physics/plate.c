/// plate — a square plate that is made to sing, and where sand comes to rest on it
#include "plate.h"
#include <math.h>

#define PI 3.14159265f
#define SHARP 14.0f /* of the resonance; sand and the bow keep it wide */

/// The plate

int obs_plate_modes(float side, float thick, ObsPlateMode modes[OBS_PLATE_MODES]) {
    static const int way[OBS_PLATE_MODES][3] = {{0, 2, 1}, {1, 3, -1}, {2, 3, 1}, {1, 5, 1}, {3, 5, -1}, {2, 6, 1},
                                                {4, 6, -1}, {3, 7, 1}, {5, 7, -1}, {2, 9, 1}, {6, 8, 1}, {5, 10, -1}};
    /* Bending waves of steel: 200 GPa, 7850 kg/m3, and a third to the side. */
    const float stiff = thick * sqrtf(2.0e11f / (12.0f * 7850.0f * (1.0f - 0.09f)));
    for (int i = 0; i < OBS_PLATE_MODES; ++i) {
        const int m = way[i][0], n = way[i][1];
        modes[i] = (ObsPlateMode){m, n, way[i][2], 0.5f * PI * stiff / (side * side) * (float)(m * m + n * n)};
    }
    return OBS_PLATE_MODES;
}

float obs_plate_at(const ObsPlateMode *p, float x, float y) {
    const float m = PI * (float)p->m, n = PI * (float)p->n;
    return cosf(m * x) * cosf(n * y) + (float)p->sign * cosf(n * x) * cosf(m * y);
}

float obs_plate_answers(const ObsPlateMode *p, float hz) {
    const float r = hz / p->hz, off = 1.0f - r * r;
    return 1.0f / sqrtf(1.0f + SHARP * SHARP * off * off / fmaxf(r * r, 1.0e-6f));
}

int obs_plate_loudest(const ObsPlateMode *modes, int count, float hz, float *much) {
    int best = 0;
    *much = 0.0f;
    for (int i = 0; i < count; ++i) {
        const float a = obs_plate_answers(&modes[i], hz);
        if (a > *much) {
            *much = a;
            best = i;
        }
    }
    return best;
}

/// The sand

static float unit(uint32_t *state) {
    *state = *state * 1664525u + 1013904223u;
    return (float)(*state >> 8) / 16777216.0f;
}

void obs_plate_settle(const ObsPlateMode *p, float (*grains)[2], size_t count, uint32_t seed) {
    const float d = 0.002f, longest = 0.35f / (float)(p->m > p->n ? p->m : p->n);
    for (size_t i = 0; i < count; ++i) {
        float x = grains[i][0], y = grains[i][1];
        for (int k = 0; k < 40; ++k) {
            const float w = obs_plate_at(p, x, y);
            if (fabsf(w) < 0.012f)
                break;
            const float gx = (obs_plate_at(p, x + d, y) - obs_plate_at(p, x - d, y)) / (2.0f * d);
            const float gy = (obs_plate_at(p, x, y + d) - obs_plate_at(p, x, y - d)) / (2.0f * d);
            const float steep = gx * gx + gy * gy;
            if (steep < 0.5f) { /* on a crest it is thrown anywhere */
                x += longest * (unit(&seed) - 0.5f);
                y += longest * (unit(&seed) - 0.5f);
            } else {
                const float step = fminf(fabsf(w) / sqrtf(steep), longest) * (w > 0.0f ? -1.0f : 1.0f) / sqrtf(steep);
                x += step * gx;
                y += step * gy;
            }
            x = fminf(fmaxf(x, 0.005f), 0.995f);
            y = fminf(fmaxf(y, 0.005f), 0.995f);
        }
        grains[i][0] = x;
        grains[i][1] = y;
    }
}
