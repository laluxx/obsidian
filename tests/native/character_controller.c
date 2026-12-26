/// character_controller — real Jolt world, no renderer
#include "character.h"
#include "physics.h"
#include "scene.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { int steps, lands, jumps; ObsSurface last; } Heard;

static void run(ObsCharacter *c, ObsCharacterInput in, float seconds, float dt,
                Heard *heard, float *highest) {
    const int count = (int)lroundf(seconds / dt);
    for (int i = 0; i < count; ++i) {
        obs_character_update(c, &in, dt);
        ObsCharacterView view;
        obs_character_view(c, &view);
        assert(isfinite(view.eye[1]));
        if (highest) *highest = fmaxf(*highest, view.feet[1]);
        ObsCharacterEvent event;
        while (obs_character_poll_event(c, &event)) {
            assert(event.intensity >= 0.0f && event.intensity <= 1.0f);
            if (!heard) continue;
            heard->steps += event.type == OBS_CHARACTER_FOOTSTEP;
            heard->lands += event.type == OBS_CHARACTER_LAND;
            heard->jumps += event.type == OBS_CHARACTER_JUMP;
            heard->last = event.surface;
        }
    }
}

static ObsCharacterView view_of(ObsCharacter *c) {
    ObsCharacterView v;
    obs_character_view(c, &v);
    return v;
}

static void box(float x, float y, float z, float hx, float hy, float hz,
                ObsSurface surface) {
    assert(physics_static_box_create((float[]){x, y, z}, (float[]){hx, hy, hz},
                                     NULL, surface));
}

/* Steps met at any angle, speed and frame rate are climbed without stalling. */
static void test_oblique_steps(ObsCharacter *c) {
    const float rise = 0.16f, tread = 0.38f, front = -30.0f;
    for (int i = 0; i < 3; ++i)
        box(-30, rise * 0.5f * (float)(i + 1),
            front - tread * ((float)i + 0.5f), 7.0f,
            rise * 0.5f * (float)(i + 1), tread * 0.5f, OBS_SURFACE_STONE);
    box(-30, 1.5f * rise, front - 3 * tread - 2.0f, 7.0f, 1.5f * rise, 2.0f,
        OBS_SURFACE_STONE);
    const float rates[] = {1 / 30.0f, 1 / 60.0f, 1 / 240.0f};
    int tried = 0, stalled = 0;
    for (int gait = 0; gait < 3; ++gait)
        for (int r = 0; r < 3; ++r)
            for (int angle = -75; angle <= 75; angle += 15)
                for (int offset = 0; offset < 3; ++offset) {
                    const float side = angle > 0 ? -5.5f : angle ? 5.5f : 0.0f;
                    obs_character_teleport(
                        c, (float[]){-30.0f + side, 0.02f,
                                     front + 0.6f + 0.09f * (float)offset});
                    const ObsCharacterInput in = {
                        .move = {0, 1},
                        .yaw = (float)(angle - 90) * 0.01745329f,
                        .sprint = gait == 1,
                        .crouch = gait == 2};
                    float still = 0, worst = 0, last = view_of(c).feet[2];
                    for (float t = 0; t < 8.0f; t += rates[r]) {
                        run(c, in, rates[r], rates[r], NULL, NULL);
                        const float z = view_of(c).feet[2];
                        still = last - z < 1e-4f ? still + rates[r] : 0;
                        worst = fmaxf(worst, still);
                        last = z;
                        if (z < front - 3 * tread - 0.3f) break;
                    }
                    ++tried;
                    stalled += worst > 0.25f || view_of(c).feet[1] < 2.9f * rise;
                }
    printf("steps: %d of %d approaches stalled\n", stalled, tried);
    assert(!stalled);
}

/* Splinters lie about without lifting or stopping whoever walks over them; they
 * are pushed aside and heard. A crate still stands in the way. */
static void test_debris(ObsCharacter *c) {
    assert(obs_character_ignores(0.05f, (float[]){0.12f, 0.05f, 0.08f}));
    assert(obs_character_ignores(1.8f, (float[]){0.5f, 0.02f, 0.4f}));
    assert(!obs_character_ignores(0.5f, (float[]){0.5f, 0.5f, 0.5f}));
    assert(!obs_character_ignores(20.0f, (float[]){0.2f, 0.2f, 0.2f}));
    box(400, -0.5f, 0, 30, 0.5f, 6, OBS_SURFACE_STONE);
    enum { PIECES = 60 };
    void *piece[PIECES];
    float before[PIECES][3];
    for (int i = 0; i < PIECES; ++i) {
        const float at[3] = {396.0f + 0.12f * (float)i, 0.06f, 0.11f * (float)(i % 5 - 2)};
        piece[i] = physics_body_create(2, at, (float[]){0.045f, 0.055f, 0.04f}, 0.06f, 0.55f, 0.1f);
        assert(piece[i]);
    }
    for (int i = 0; i < 60; ++i) physics_step(1 / 60.0f);
    for (int i = 0; i < PIECES; ++i) assert(physics_body_get_position(piece[i], before[i]));
    obs_character_teleport(c, (float[]){394.0f, 0.02f, 0});
    int trodden = 0;
    float highest = 0.0f, eye = 0.0f, slowest = 1e9f;
    for (int i = 0; i < 300; ++i) {
        obs_character_update(c, &(ObsCharacterInput){.move = {0, 1}}, 1 / 60.0f);
        physics_step(1 / 60.0f);
        const ObsCharacterView v = view_of(c);
        highest = fmaxf(highest, v.feet[1]);
        if (i == 30) eye = v.eye[1];
        if (i > 30) {
            slowest = fminf(slowest, v.speed);
            assert(fabsf(v.eye[1] - eye) < 0.05f);
            assert(v.grounded);
        }
        ObsCharacterEvent e;
        while (obs_character_poll_event(c, &e))
            trodden += e.type == OBS_CHARACTER_TREAD && e.mass > 0.03f && e.mass < 0.1f;
    }
    int moved = 0;
    for (int i = 0; i < PIECES; ++i) {
        float now[3];
        assert(physics_body_get_position(piece[i], now) && now[1] > -0.05f);
        moved += hypotf(now[0] - before[i][0], now[2] - before[i][2]) > 0.05f;
    }
    printf("debris: feet at most %.3f, slowest %.2f m/s, %d trodden on, %d moved\n",
           (double)highest, (double)slowest, trodden, moved);
    assert(highest < 0.03f && slowest > 2.5f && trodden > 3 && moved > 10);
    for (int i = 0; i < PIECES; ++i) (void)physics_body_destroy(piece[i]);

    void *crate = physics_body_create(2, (float[]){400, 0.5f, 0}, (float[]){0.5f, 0.5f, 0.5f}, 400.0f, 0.9f, 0);
    assert(crate);
    obs_character_teleport(c, (float[]){397.0f, 0.02f, 0});
    for (int i = 0; i < 120; ++i) {
        obs_character_update(c, &(ObsCharacterInput){.move = {0, 1}}, 1 / 60.0f);
        physics_step(1 / 60.0f);
    }
    assert(view_of(c).feet[0] < 399.6f);
    (void)physics_body_destroy(crate);
}

/* Out of its depth it floats with the eyes dry, dives, comes up and gets out. */
static void test_swimming(ObsCharacter *c) {
    const float surface = 40.0f, floor = 36.0f;
    box(200, floor - 0.5f, 0, 20, 0.5f, 20, OBS_SURFACE_STONE);
    box(212, floor + 1.0f, 0, 2, 3.05f, 20, OBS_SURFACE_STONE); /* a rim, 5 cm above */
    obs_character_teleport(c, (float[]){200, floor + 0.5f, 0});
    obs_character_set_water(c, surface);
    const ObsCharacterInput idle = {0};
    run(c, idle, 9.0f, 1 / 60.0f, NULL, NULL);
    ObsCharacterView v = view_of(c);
    assert(v.swimming && !v.grounded);
    assert(v.eye[1] > surface + 0.05f && v.eye[1] < surface + 0.5f);
    const float rest = v.feet[1];
    run(c, idle, 2.0f, 1 / 60.0f, NULL, NULL);
    assert(fabsf(view_of(c).feet[1] - rest) < 0.01f); /* without bobbing for ever */

    const ObsCharacterInput dive = {.move = {0, 1}, .yaw = 1.5707963f, .pitch = -1.2f};
    run(c, dive, 1.5f, 1 / 60.0f, NULL, NULL);
    assert(view_of(c).eye[1] < surface - 0.8f);
    /* The same at any frame rate. */
    const float deep = view_of(c).feet[1];
    obs_character_teleport(c, (float[]){200, rest, 0});
    run(c, idle, 1.0f, 1 / 144.0f, NULL, NULL);
    run(c, dive, 1.5f, 1 / 144.0f, NULL, NULL);
    assert(fabsf(view_of(c).feet[1] - deep) < 0.15f);
    run(c, idle, 6.0f, 1 / 60.0f, NULL, NULL);
    assert(view_of(c).eye[1] > surface);

    /* Level strokes, then a kick over the rim. */
    obs_character_teleport(c, (float[]){206, rest, 0});
    ObsCharacterInput stroke = {.move = {0, 1}};
    run(c, stroke, 3.0f, 1 / 60.0f, NULL, NULL);
    assert(view_of(c).feet[0] < 210.0f && view_of(c).feet[0] > 209.0f);
    for (int i = 0; i < 4 && !view_of(c).grounded; ++i) {
        stroke.jump = true;
        run(c, stroke, 0.5f, 1 / 60.0f, NULL, NULL);
        stroke.jump = false;
        run(c, stroke, 0.2f, 1 / 60.0f, NULL, NULL);
    }
    run(c, idle, 0.5f, 1 / 60.0f, NULL, NULL);
    v = view_of(c);
    assert(v.grounded && !v.swimming && v.feet[1] > surface);

    /* Being moved with the world does not stop anyone. */
    obs_character_set_water(c, -INFINITY);
    box(200, 60, 0, 30, 0.5f, 5, OBS_SURFACE_STONE);
    box(200, 80, 0, 30, 0.5f, 5, OBS_SURFACE_STONE);
    obs_character_teleport(c, (float[]){190, 60.52f, 0});
    run(c, (ObsCharacterInput){.move = {0, 1}}, 1.0f, 1 / 60.0f, NULL, NULL);
    const ObsCharacterView before = view_of(c);
    obs_character_shift(c, (float[]){2, 20, 1});
    v = view_of(c);
    assert(fabsf(v.feet[0] - before.feet[0] - 2) < 1e-3f && fabsf(v.feet[1] - before.feet[1] - 20) < 1e-3f);
    run(c, (ObsCharacterInput){.move = {0, 1}}, 1 / 60.0f, 1 / 60.0f, NULL, NULL);
    assert(view_of(c).speed > 0.9f * before.speed && view_of(c).grounded);
}

static void test_character(void) {
    static Scene world;
    scene_init(&world);
    scene = &world;
    physics_init();
    assert(physics_is_initialized());
    /* Yaw 0 walks towards +x. Floor top is y = 0. */
    box(0, -0.5f, 0, 60, 0.5f, 60, OBS_SURFACE_STONE);
    for (int i = 0; i < 5; ++i) /* 0.18 m risers at z = 10 */
        box(4.0f + i * 0.35f + 5.0f, 0.09f + i * 0.09f, 10, 5.0f,
            0.09f + i * 0.09f, 1.5f, OBS_SURFACE_WOOD);
    box(6, 1.0f, 20, 0.2f, 1.0f, 3, OBS_SURFACE_STONE); /* wall */
    box(3, 1.65f, 30, 1.0f, 0.25f, 2, OBS_SURFACE_STONE); /* low beam, 1.4 m */
    box(3, 0.01f, -10, 6, 0.01f, 2, OBS_SURFACE_GRASS); /* 2 cm slab */

    ObsCharacter *c = obs_character_create((float[]){0, 0.3f, 0}, NULL);
    assert(c);
    const ObsCharacterInput idle = {0};
    const ObsCharacterInput walk = {.move = {0, 1}};
    ObsCharacterInput sprint = walk;
    sprint.sprint = true;
    run(c, idle, 1.0f, 1 / 60.0f, NULL, NULL);
    assert(view_of(c).grounded && fabsf(view_of(c).feet[1]) < 0.04f);

    /* Speed, cadence and distance agree across frame rates. */
    float reference = 0;
    const float rates[] = {1 / 30.0f, 1 / 60.0f, 1 / 144.0f, 1 / 500.0f};
    int reference_steps = 0;
    for (int i = 0; i < 4; ++i) {
        obs_character_teleport(c, (float[]){0, 0.02f, 0});
        run(c, idle, 0.5f, 1 / 60.0f, NULL, NULL);
        Heard heard = {0};
        run(c, walk, 3.0f, rates[i], &heard, NULL);
        const ObsCharacterView v = view_of(c);
        assert(fabsf(v.speed - OBS_CHARACTER_TUNING_DEFAULT.walk_speed) < 0.1f);
        assert(fabsf(v.feet[2]) < 0.01f);
        if (!i) { reference = v.feet[0]; reference_steps = heard.steps; }
        assert(fabsf(v.feet[0] - reference) < 0.06f);
        assert(heard.steps >= 5 && abs(heard.steps - reference_steps) <= 1);
    }

    /* Strafing right while facing +x moves towards +z, like the camera. */
    obs_character_teleport(c, (float[]){0, 0.02f, 0});
    run(c, (ObsCharacterInput){.move = {1, 0}}, 1.0f, 1 / 60.0f, NULL, NULL);
    assert(view_of(c).feet[2] > 1.5f && fabsf(view_of(c).feet[0]) < 0.01f);
    /* Diagonals are not faster. */
    obs_character_teleport(c, (float[]){0, 0.02f, 0});
    run(c, (ObsCharacterInput){.move = {1, 1}}, 1.5f, 1 / 60.0f, NULL, NULL);
    assert(view_of(c).speed < OBS_CHARACTER_TUNING_DEFAULT.walk_speed + 0.1f);

    /* Holding jump jumps once, to the configured height, and lands. */
    obs_character_teleport(c, (float[]){0, 0.02f, 0});
    run(c, idle, 0.5f, 1 / 60.0f, NULL, NULL);
    Heard heard = {0};
    float highest = 0;
    run(c, (ObsCharacterInput){.jump = true}, 2.0f, 1 / 60.0f, &heard,
        &highest);
    assert(heard.jumps == 1 && heard.lands == 1);
    assert(fabsf(highest - OBS_CHARACTER_TUNING_DEFAULT.jump_height) < 0.08f);

    /* Stairs are climbed without jumping, and the eye glides over risers. */
    obs_character_teleport(c, (float[]){2, 0.02f, 10});
    run(c, idle, 0.5f, 1 / 60.0f, NULL, NULL);
    heard = (Heard){0};
    float previous_eye = view_of(c).eye[1], fastest = 0;
    for (int i = 0; i < 180; ++i) {
        run(c, walk, 1 / 60.0f, 1 / 60.0f, &heard, NULL);
        const float eye = view_of(c).eye[1];
        fastest = fmaxf(fastest, fabsf(eye - previous_eye));
        previous_eye = eye;
    }
    printf("stairs: climbed to %.2f m at x=%.2f, largest eye step %.3f m/frame\n",
           view_of(c).feet[1], view_of(c).feet[0], fastest);
    assert(fabsf(view_of(c).feet[1] - 0.90f) < 0.05f);
    assert(heard.last == OBS_SURFACE_WOOD && heard.jumps == 0);
    assert(fastest < 0.07f);

    /* The same flight works from a standstill against the riser, crouched. */
    obs_character_teleport(c, (float[]){3.68f, 0.02f, 10});
    run(c, (ObsCharacterInput){.move = {0, 1}, .crouch = true}, 3.0f,
        1 / 60.0f, NULL, NULL);
    assert(fabsf(view_of(c).feet[1] - 0.90f) < 0.05f);
    run(c, idle, 0.6f, 1 / 60.0f, NULL, NULL);
    /* Walking back down stays on the treads instead of launching off. */
    heard = (Heard){0};
    run(c, (ObsCharacterInput){.move = {0, -1}, .sprint = true}, 2.5f,
        1 / 60.0f, &heard, NULL);
    assert(fabsf(view_of(c).feet[1]) < 0.05f && heard.lands == 0);

    /* Walls stop the character and silence the feet. */
    obs_character_teleport(c, (float[]){3, 0.02f, 20});
    run(c, sprint, 2.0f, 1 / 60.0f, NULL, NULL);
    heard = (Heard){0};
    run(c, sprint, 1.0f, 1 / 60.0f, &heard, NULL);
    assert(view_of(c).feet[0] < 5.6f && heard.steps == 0);

    /* Crouch to pass a beam; no standing up inside it. */
    obs_character_teleport(c, (float[]){0, 0.02f, 30});
    run(c, walk, 2.0f, 1 / 60.0f, NULL, NULL);
    assert(view_of(c).feet[0] < 1.9f);
    ObsCharacterInput sneak = walk;
    sneak.crouch = true;
    run(c, sneak, 1.6f, 1 / 60.0f, NULL, NULL);
    assert(view_of(c).feet[0] > 2.4f);
    run(c, idle, 0.5f, 1 / 60.0f, NULL, NULL);
    assert(view_of(c).crouched && view_of(c).eye_height < 1.1f);
    run(c, sneak, 2.0f, 1 / 60.0f, NULL, NULL);
    run(c, idle, 0.6f, 1 / 60.0f, NULL, NULL);
    assert(!view_of(c).crouched && view_of(c).eye_height > 1.6f);

    /* The surface under the feet is reported. */
    obs_character_teleport(c, (float[]){0, 0.05f, -10});
    heard = (Heard){0};
    run(c, walk, 2.0f, 1 / 60.0f, &heard, NULL);
    assert(heard.steps > 2 && heard.last == OBS_SURFACE_GRASS);

    test_oblique_steps(c);
    test_debris(c);
    test_swimming(c);
    obs_character_destroy(c);
    physics_cleanup();
    assert(!obs_character_create((float[]){0, 0, 0}, NULL));
}

int main(void) {
    test_character();
    puts("ok: character controller");
    return 0;
}
