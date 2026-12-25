/// acoustics — how things sound, worked out from how they look and the air
#include "acoustics.h"
#include <math.h>
#include <stddef.h>

#define PI 3.14159265f
#define GPA 1.0e9f

static float limit(float x, float low, float high) {
    return fminf(fmaxf(x, low), high);
}
static float mix(float a, float b, float t) { return a + (b - a) * t; }
/* Physical constants span decades, so blend them by ratio. */
static float blend(float a, float b, float t) { return a * powf(b / a, t); }

static ObsMatter blend_matter(ObsMatter a, ObsMatter b, float t) {
    return (ObsMatter){blend(a.density, b.density, t), blend(a.young, b.young, t),
                       blend(a.loss, b.loss, t), mix(a.grit, b.grit, t),
                       blend(a.crack, b.crack, t)};
}

/// Matter

/* Metals show their identity in the colour of their reflection. */
static const struct { float color[3]; ObsMatter matter; } METALS[] = {
    {{0.56f, 0.57f, 0.58f}, {7850, 205 * GPA, 0.0006f, 0, 20000}}, /* steel */
    {{0.91f, 0.92f, 0.92f}, {2700, 70 * GPA, 0.0004f, 0, 9000}},  /* aluminium */
    {{0.95f, 0.93f, 0.88f}, {10500, 80 * GPA, 0.0012f, 0, 14000}}, /* silver */
    {{1.00f, 0.77f, 0.34f}, {19300, 79 * GPA, 0.0030f, 0, 16000}}, /* gold */
    {{0.95f, 0.64f, 0.54f}, {8960, 120 * GPA, 0.0020f, 0, 18000}}, /* copper */
    {{0.89f, 0.79f, 0.43f}, {8500, 103 * GPA, 0.0009f, 0, 15000}}, /* brass */
    {{0.54f, 0.50f, 0.45f}, {4500, 112 * GPA, 0.0010f, 0, 17000}}, /* titanium */
};

static ObsMatter metal(const float color[3]) {
    float total = 0.0f, density = 0.0f, young = 0.0f, loss = 0.0f, crack = 0.0f;
    for (size_t i = 0; i < sizeof(METALS) / sizeof(METALS[0]); ++i) {
        float away = 1.0e-4f;
        for (int c = 0; c < 3; ++c)
            away += (color[c] - METALS[i].color[c]) * (color[c] - METALS[i].color[c]);
        const float w = 1.0f / (away * away * away);
        total += w;
        density += w * logf(METALS[i].matter.density);
        young += w * logf(METALS[i].matter.young);
        loss += w * logf(METALS[i].matter.loss);
        crack += w * logf(METALS[i].matter.crack);
    }
    return (ObsMatter){expf(density / total), expf(young / total),
                       expf(loss / total), 0.0f, expf(crack / total)};
}

/* Denser glass bends light more: from water through window to flint. */
static ObsMatter clear(float ior) {
    const ObsMatter light = {1180, 3 * GPA, 0.040f, 0, 400};     /* acrylic, resin */
    const ObsMatter window = {2500, 70 * GPA, 0.0018f, 0, 30};
    const ObsMatter crystal = {3900, 58 * GPA, 0.0007f, 0, 25}; /* leaded, rings on */
    if (ior < 1.50f) return blend_matter(light, window, limit((ior - 1.40f) / 0.10f, 0, 1));
    return blend_matter(window, crystal, limit((ior - 1.52f) / 0.25f, 0, 1));
}

static const ObsMatter OPAQUE[OBS_SURFACE_COUNT] = {
    [OBS_SURFACE_STONE] = {2500, 45 * GPA, 0.008f, 0.5f, 300},
    [OBS_SURFACE_WOOD] = {620, 11 * GPA, 0.018f, 0.4f, 900},
    [OBS_SURFACE_GRASS] = {1300, 0.02f * GPA, 0.35f, 0.9f, 2000},
    [OBS_SURFACE_METAL] = {7850, 205 * GPA, 0.0010f, 0.2f, 18000},
    [OBS_SURFACE_GLASS] = {2500, 70 * GPA, 0.0018f, 0.1f, 30},
    [OBS_SURFACE_CARPET] = {300, 0.01f * GPA, 0.40f, 0.8f, 8000},
    [OBS_SURFACE_GRAVEL] = {1700, 0.3f * GPA, 0.20f, 1.0f, 100},
    [OBS_SURFACE_WATER] = {1000, 0.05f * GPA, 0.30f, 0.0f, 100},
};

/* Nobody said what it is, so judge as people do: warm brown is timber, gloss
 * is glaze, and anything pale and dull is plaster or stone. */
static ObsMatter guess(const ObsPbr *p) {
    const ObsMatter glazed = {2350, 60 * GPA, 0.0030f, 0.1f, 55};
    const float *c = p->color;
    const float light = (c[0] + c[1] + c[2]) / 3.0f;
    const float warm = limit((c[0] - 1.35f * c[2]) / fmaxf(c[0], 0.01f) * 2.2f, 0, 1) *
                       limit((c[0] - c[1]) / fmaxf(c[0], 0.01f) * 5.0f, 0, 1) *
                       limit((0.55f - light) * 4.0f, 0, 1) *
                       limit((p->roughness - 0.2f) * 6.0f, 0, 1);
    const ObsMatter hard = blend_matter(glazed, OPAQUE[OBS_SURFACE_STONE],
                                        limit((p->roughness - 0.25f) * 2.5f, 0, 1));
    return blend_matter(hard, OPAQUE[OBS_SURFACE_WOOD], warm);
}

ObsMatter obs_matter_from_pbr(const ObsPbr *p, ObsSurface hint) {
    const float rough = limit(p->roughness, 0, 1);
    ObsMatter m = (unsigned)hint < OBS_SURFACE_COUNT ? OPAQUE[hint] : guess(p);
    /* Paint hides metal, so a tag may claim it; bare metal is told by eye. */
    m = blend_matter(m, clear(p->ior > 1.0f ? p->ior : 1.5f),
                     limit((p->transmission - 0.2f) / 0.5f, 0, 1));
    m = blend_matter(m, metal(p->color), limit((p->metallic - 0.3f) / 0.5f, 0, 1));
    /* A rough skin scratches, and its pores and rust swallow a little sound. */
    m.grit = limit(mix(m.grit, 1.0f, 0.5f) * rough, 0, 1);
    m.loss = fminf(m.loss * (0.8f + 1.4f * rough * rough), 0.5f);
    return m;
}

float obs_matter_speed(const ObsMatter *m) { return sqrtf(m->young / m->density); }

/// Bodies

float obs_body_mass(const ObsBody *b) {
    const float volume = b->size[0] * b->size[1] * b->size[2];
    float inner = 1.0f;
    for (int a = 0; a < 3; ++a)
        inner *= b->wall > 0.0f ? limit(1.0f - 2.0f * b->wall / b->size[a], 0, 1) : 0.0f;
    return fmaxf(b->matter.density * volume * (1.0f - inner), 1.0e-4f);
}

float obs_body_toughness(const ObsBody *b) {
    const float x = b->size[0], y = b->size[1], z = b->size[2];
    return b->matter.crack * 2.0f * (x * y + y * z + z * x);
}

float obs_body_strength(const ObsBody *b, float toughness) {
    float s[3] = {fabsf(b->size[0]), fabsf(b->size[1]), fabsf(b->size[2])};
    for (int i = 0; i < 2; ++i)
        for (int k = 0; k < 2; ++k)
            if (s[k] < s[k + 1]) { const float t = s[k]; s[k] = s[k + 1]; s[k + 1] = t; }
    const float thin = fmaxf(s[2], 0.0005f), young = b->matter.young;
    const float wall = b->wall > 0.0f ? b->wall * 2.0f : thin;
    /* Metres it gives way for each newton: squeezed, or bent between its ends. */
    const float squeezed = 1.0f / (young * wall);
    const float bent = thin < 0.2f * s[1]
        ? s[0] * s[0] * s[0] / (4.0f * young * s[1] * thin * thin * thin) : 0.0f;
    /* A slow crack needs less than a blow, most of which goes elsewhere. */
    return sqrtf(2.0f * 0.2f * toughness / (squeezed + bent));
}

/* Candidates for an ear: at most one mode per band of pitch, lowest first. */
static uint32_t gather(float hz, float level, uint32_t count,
                       ObsMode modes[OBS_BODY_MODES]) {
    if (hz < 28.0f || hz > 15000.0f || count >= OBS_BODY_MODES) return count;
    if (count && hz < modes[count - 1].hz * 1.16f) {
        modes[count - 1].level += 0.4f * level;
        return count;
    }
    modes[count] = (ObsMode){.hz = hz, .level = level};
    return count + 1u;
}

uint32_t obs_body_modes(const ObsBody *body, const ObsAir *air,
                        ObsMode modes[OBS_BODY_MODES]) {
    float a = fabsf(body->size[0]), b = fabsf(body->size[1]), c = fabsf(body->size[2]);
#define ORDER(x, y) if (x < y) { const float t = x; x = y; y = t; }
    ORDER(a, b) ORDER(b, c) ORDER(a, b)
#undef ORDER
    c = fmaxf(c, 0.0005f), b = fmaxf(b, c), a = fmaxf(a, b);
    const float speed = obs_matter_speed(&body->matter);
    const float skin = body->wall > 0.0f ? fminf(body->wall, c * 0.5f) : c;
    uint32_t count = 0;
    if (c > 0.45f * b) {
        /* A lump, whose modes crowd together; a shell's walls also bend, far
         * lower than a solid could. */
        static const float ratio[] = {1.0f,  1.19f, 1.43f, 1.74f, 2.05f, 2.43f,
                                      2.92f, 3.51f, 4.22f, 5.06f, 6.10f, 7.30f};
        const float solid = 0.42f * speed / a;
        const float bending = 1.9f * speed * skin / (a * a);
        const float base = body->wall > 0.0f ? fminf(solid, bending) : solid;
        for (int i = 0; i < 12; ++i)
            count = gather(base * ratio[i], 1.0f / (1.0f + 0.25f * (float)i), count, modes);
        /* Too stiff to be heard ringing: what is left is a tick. */
        if (!count) modes[count++] = (ObsMode){.hz = 11000.0f, .level = 1.0f};
    } else if (b < 0.2f * a) {
        /* A bar free at both ends. */
        for (int i = 0; i < 14; ++i) {
            const float k = i ? (2.0f * (float)i + 3.0f) / 2.0f : 1.5056f;
            count = gather(PI / (2.0f * sqrtf(12.0f)) * k * k * speed * skin / (a * a),
                           1.0f / (1.0f + 0.3f * (float)i), count, modes);
        }
    } else {
        /* A plate, walked through in order of pitch. */
        const float base = PI / (2.0f * sqrtf(12.0f)) * speed * skin;
        float last = 0.0f;
        for (int step = 0; step < 400 && count < OBS_BODY_MODES; ++step) {
            /* Skip over what one ear cannot tell apart. */
            const float least = count ? modes[count - 1].hz * 1.30f : 0.0f;
            float best = INFINITY;
            for (int m = 1; m <= 24; ++m)
                for (int n = 1; n <= 24; ++n) {
                    const float k = (float)(m * m) / (a * a) + (float)(n * n) / (b * b);
                    if (k > last * 1.0001f && k < best && base * k >= least) best = k;
                }
            last = best;
            const float hz = base * best;
            if (!isfinite(best) || hz > 15000.0f) break;
            count = gather(hz, 1.0f / (1.0f + 0.22f * (float)count), count, modes);
        }
        if (!count) modes[count++] = (ObsMode){.hz = 9000.0f, .level = 1.0f};
    }
    /* Three things end a note: the material, whatever holds it, and the sound
     * it gives away to the air. */
    const float heavy = body->matter.density * skin;
    const float drag = obs_air_density(air) * obs_air_speed(air) / heavy;
    float energy = 0.0f;
    for (uint32_t i = 0; i < count; ++i) {
        ObsMode *m = &modes[i];
        const float radiates = m->hz * a / (m->hz * a + 0.7f * obs_air_speed(air));
        const float rate = PI * m->hz * body->matter.loss +
                           body->damping * powf(m->hz / 300.0f, 0.35f) +
                           0.25f * drag * radiates + 0.6f;
        m->decay = 1.0f / rate;
        /* Large slow motions slip around the edges instead of being heard. */
        m->level *= m->hz / (m->hz + 450.0f);
        energy += m->level * m->level;
    }
    energy = energy > 0.0f ? 1.0f / sqrtf(energy) : 0.0f;
    for (uint32_t i = 0; i < count; ++i) modes[i].level *= energy;
    return count;
}

float obs_contact_time(const ObsBody *a, const ObsBody *b, float speed) {
    const float ma = obs_body_mass(a), mb = obs_body_mass(b);
    const float mass = ma * mb / (ma + mb);
    const float stiff = 1.1f * a->matter.young * b->matter.young /
                        (a->matter.young + b->matter.young);
    const float radius = 0.5f * fmaxf(fminf(fminf(a->size[0], a->size[1]), a->size[2]), 0.004f);
    const float t = 2.87f * powf(mass * mass / (radius * stiff * stiff *
                                                fmaxf(speed, 0.05f)), 0.2f);
    return limit(t, 0.00003f, 0.02f);
}

ObsBody obs_ground_body(ObsSurface surface) {
    if ((unsigned)surface >= OBS_SURFACE_COUNT) surface = OBS_SURFACE_STONE;
    ObsBody b = {.matter = OPAQUE[surface], .size = {0.6f, 0.6f, 0.022f}, .damping = 75.0f};
    switch (surface) {
    case OBS_SURFACE_WOOD: /* a board over joists */
        b = (ObsBody){b.matter, {1.10f, 0.24f, 0.026f}, 0.0f, 16.0f};
        break;
    case OBS_SURFACE_METAL: /* a plate bolted to a frame */
        b = (ObsBody){b.matter, {0.72f, 0.60f, 0.009f}, 0.0f, 5.0f};
        break;
    case OBS_SURFACE_GLASS:
        b = (ObsBody){b.matter, {0.62f, 0.50f, 0.021f}, 0.0f, 14.0f};
        break;
    default: break;
    }
    return b;
}

/// Air

float obs_air_speed(const ObsAir *a) {
    /* Damp air is lighter, and a little faster. */
    const float kelvin = a->temperature + 273.15f;
    const float vapour = a->humidity * 0.6108f *
                         expf(17.27f * a->temperature / (a->temperature + 237.3f)) /
                         a->pressure;
    return 331.3f * sqrtf(kelvin / 273.15f) * (1.0f + 0.16f * vapour);
}

float obs_air_density(const ObsAir *a) {
    return a->pressure * 1000.0f / (287.05f * (a->temperature + 273.15f));
}

float obs_air_absorption(const ObsAir *a, float hz) {
    const float kelvin = a->temperature + 273.15f, t = kelvin / 293.15f;
    const float p = a->pressure / 101.325f;
    const float saturated = powf(10.0f, -6.8346f * powf(273.16f / kelvin, 1.261f) + 4.6151f);
    const float h = fmaxf(100.0f * a->humidity * saturated / p, 1.0e-3f);
    const float oxygen = p * (24.0f + 4.04e4f * h * (0.02f + h) / (0.391f + h));
    const float nitrogen = p / sqrtf(t) *
                           (9.0f + 280.0f * h * expf(-4.170f * (powf(t, -1.0f / 3.0f) - 1.0f)));
    const float f2 = hz * hz;
    return 8.686f * f2 *
           (1.84e-11f / p * sqrtf(t) +
            powf(t, -2.5f) * (0.01275f * expf(-2239.1f / kelvin) / (oxygen + f2 / oxygen) +
                              0.1068f * expf(-3352.0f / kelvin) / (nitrogen + f2 / nitrogen)));
}

float obs_air_cutoff(const ObsAir *a, float metres) {
    float low = 200.0f, high = 20000.0f;
    if (metres <= 0.0f || obs_air_absorption(a, high) * metres < 3.0f) return high;
    for (int i = 0; i < 12; ++i) {
        const float middle = sqrtf(low * high);
        if (obs_air_absorption(a, middle) * metres < 3.0f) low = middle;
        else high = middle;
    }
    return low;
}
