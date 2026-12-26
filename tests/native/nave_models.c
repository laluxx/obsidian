/// nave_models — heat along a rod and sand on a plate behave as the real ones do
#include "heat.h"
#include "plate.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static int s_failed;
static void expect(bool ok, const char *what, double got) {
    printf("%s %s (%g)\n", ok ? "ok  " : "FAIL", what, got);
    s_failed += !ok;
}

/// Heat

static int glowing(const ObsHeatRod *rod) {
    float color[3];
    int n = 0;
    for (int i = 0; i < OBS_HEAT_CELLS; ++i)
        n += obs_heat_glow(rod->kelvin[i], color) > 0.0f;
    return n;
}

static void heat(void) {
    const float air = 293.0f, flame = 1330.0f;
    const ObsHeatMatter *const all[4] = {&OBS_HEAT_COPPER, &OBS_HEAT_IRON, &OBS_HEAT_STAINLESS, &OBS_HEAT_QUARTZ};
    ObsHeatRod rod[4];
    for (int r = 0; r < 4; ++r) {
        obs_heat_start(&rod[r], all[r], 1.0f, 0.014f, air);
        for (int i = 0; i < 7200; ++i) /* two hours */
            obs_heat_step(&rod[r], flame, air, 1.0f);
        bool falls = true;
        for (int i = 1; i < OBS_HEAT_CELLS; ++i)
            falls = falls && rod[r].kelvin[i] <= rod[r].kelvin[i - 1] + 0.01f;
        expect(falls && rod[r].kelvin[0] < flame && rod[r].kelvin[OBS_HEAT_CELLS - 1] >= air - 0.01f,
               "it is hottest in the fire, and nowhere hotter than that", rod[r].kelvin[0]);
    }
    const float far = rod[0].kelvin[12];
    expect(far > rod[1].kelvin[12] + 40.0f && rod[1].kelvin[12] > rod[2].kelvin[12] && rod[2].kelvin[12] > rod[3].kelvin[12],
           "copper carries it farthest, then iron, steel and quartz", far);
    expect(glowing(&rod[3]) >= 1 && glowing(&rod[3]) < glowing(&rod[1]), "quartz glows only where it burns", glowing(&rod[3]));

    ObsHeatRod fine = rod[1], coarse = rod[1];
    for (int i = 0; i < 600; ++i)
        obs_heat_step(&fine, 0.0f, air, 0.1f);
    obs_heat_step(&coarse, 0.0f, air, 60.0f);
    expect(fabsf(fine.kelvin[0] - coarse.kelvin[0]) < 60.0f && coarse.kelvin[0] > air, "one long step is no worse than coarse", coarse.kelvin[0] - fine.kelvin[0]);
    float last = obs_heat_stored(&fine, air);
    bool cools = true;
    for (int i = 0; i < 100; ++i) {
        obs_heat_step(&fine, 0.0f, air, 30.0f);
        const float now = obs_heat_stored(&fine, air);
        cools = cools && now <= last && now > -1.0f;
        last = now;
    }
    expect(cools, "without fire it only ever cools", last);

    /* With no losses and no fire warmth moves, and none is made or lost: a
     * quench gives back exactly what the rod no longer has. */
    ObsHeatRod hot = rod[0];
    const float had = obs_heat_stored(&hot, air), gave = obs_heat_quench(&hot, air, 10.0f);
    expect(fabsf(had - gave - obs_heat_stored(&hot, air)) < 0.001f * had && gave > 0.5f * had, "water takes what the rod loses", gave / had);
    float red[3], white[3];
    const float dim = obs_heat_glow(900.0f, red), bright = obs_heat_glow(1300.0f, white);
    expect(obs_heat_glow(600.0f, red) == 0.0f && bright > 50.0f * dim, "it does not glow, then it does", bright / dim);
    (void)obs_heat_glow(900.0f, red);
    expect(red[1] < white[1] && white[2] < white[1], "from red towards yellow", white[1]);
}

/// Plate

static void plate(void) {
    ObsPlateMode modes[OBS_PLATE_MODES], thick[OBS_PLATE_MODES];
    const int count = obs_plate_modes(1.1f, 0.0045f, modes);
    (void)obs_plate_modes(1.1f, 0.009f, thick);
    bool rises = true, clear = true;
    for (int i = 0; i < count; ++i) {
        float much;
        rises = rises && (!i || modes[i].hz > modes[i - 1].hz * 1.02f);
        clear = clear && obs_plate_loudest(modes, count, modes[i].hz, &much) == i && much > 0.99f;
    }
    expect(rises && clear, "each figure has a pitch of its own", modes[0].hz);
    expect(fabsf(thick[3].hz / modes[3].hz - 2.0f) < 0.01f, "twice as thick is an octave higher", thick[3].hz / modes[3].hz);
    float much;
    (void)obs_plate_loudest(modes, count, sqrtf(modes[5].hz * modes[4].hz), &much);
    expect(much < 0.8f, "between two of them neither answers well", much);
    static float grains[2000][2];
    for (int m = 0; m < count; ++m) {
        srand(7);
        for (int i = 0; i < 2000; ++i)
            for (int a = 0; a < 2; ++a)
                grains[i][a] = (float)rand() / (float)RAND_MAX;
        float before = 0.0f, after = 0.0f;
        int quadrant[4] = {0}, loose = 0;
        for (int i = 0; i < 2000; ++i)
            before += fabsf(obs_plate_at(&modes[m], grains[i][0], grains[i][1])) / 2000.0f;
        obs_plate_settle(&modes[m], grains, 2000, 5u);
        for (int i = 0; i < 2000; ++i) {
            const float w = fabsf(obs_plate_at(&modes[m], grains[i][0], grains[i][1]));
            after += w / 2000.0f;
            loose += w > 0.05f || grains[i][0] < 0.0f || grains[i][0] > 1.0f || grains[i][1] < 0.0f || grains[i][1] > 1.0f;
            ++quadrant[(grains[i][0] > 0.5f) + 2 * (grains[i][1] > 0.5f)];
        }
        int least = 2000;
        for (int q = 0; q < 4; ++q)
            least = quadrant[q] < least ? quadrant[q] : least;
        expect(after < 0.05f * before && loose < 100 && least > 300, "sand lies where the plate stands still, all over it", loose);
    }
}

int main(void) {
    heat();
    plate();
    printf("%s\n", s_failed ? "FAILED" : "PASS: heat and plate");
    return s_failed ? EXIT_FAILURE : EXIT_SUCCESS;
}
