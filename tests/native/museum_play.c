/// museum_play — the museum's things do what their labels promise, for somebody
/// who looks, clicks, holds, walks and throws like a visitor
#include "camera.h"
#include "chess.h"
#include "context.h"
#include "museum.h"
#include "museum_ambience.h"
#include "museum_bench.h"
#include "museum_chess.h"
#include "museum_fox.h"
#include "museum_glow.h"
#include "museum_hall.h"
#include "museum_nave.h"
#include "museum_north.h"
#include "museum_panel.h"
#include "museum_rain.h"
#include "museum_rooms.h"
#include "museum_sound.h"
#include "museum_storm.h"
#include "museum_suite.h"
#include "museum_worlds.h"
#include "physics.h"
#include "renderer.h"
#include "scene.h"
#include "spatial.h"
#include "vulkan_setup.h"
#include "window.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int s_failed;
static float s_loudest;

static void expect(bool ok, const char *what, double got) {
  printf("%s %s (%g)\n", ok ? "ok  " : "FAIL", what, got);
  s_failed += !ok;
}
static void step(ObsMuseumInput input) {
  static float mix[1600];
  physics_step(1.0f / 60.0f);
  obs_museum_update(&input, 1.0f / 60.0f);
  memset(mix, 0, sizeof(mix));
  obs_spatial_render(mix, 800);
  for (int i = 0; i < 1600; ++i)
    s_loudest = fmaxf(s_loudest, isfinite(mix[i]) ? fabsf(mix[i]) : 99.0f);
}
static void run(int frames) {
  while (frames-- > 0)
    step((ObsMuseumInput){0});
}
static void walk(int frames, bool fast) {
  while (frames-- > 0)
    step((ObsMuseumInput){.move = {0, 1}, .sprint = fast});
}
static void stand(float x, float y, float z, float yaw, float pitch) {
  obs_museum_place((float[]){x, y, z}, yaw, pitch);
  run(8);
}
/* Turns the head until `at` is in the middle, the way a mouse does. */
static void look_at(const float at[3]) {
  for (int i = 0; i < 4; ++i) {
    vec3 d;
    glm_vec3_sub((float *)at, camera.position, d);
    const float yaw = glm_deg(atan2f(d[2], d[0])), pitch = glm_deg(atan2f(d[1], hypotf(d[0], d[2])));
    const float now = glm_deg(atan2f(camera.front[2], camera.front[0])), up = glm_deg(asinf(camera.front[1]));
    step((ObsMuseumInput){.look = {remainderf(yaw - now, 360.0f), pitch - up}});
  }
}
static void click(void) {
  step((ObsMuseumInput){.click = true, .hold = true});
  run(2);
}
static int button(const char *label) {
  for (int b = 0; b < obs_museum_button_count(); ++b)
    if (!strcmp(obs_museum_button_label(b), label))
      return b;
  expect(false, label, -1);
  return 0;
}
static void loud(const char *where) {
  char text[96];
  snprintf(text, sizeof(text), "%s: heard, and never too loud", where);
  expect(s_loudest > 0.001f && s_loudest <= 1.01f, text, s_loudest);
  s_loudest = 0.0f;
}
static void press(const char *label) { obs_museum_press(button(label)); }

/// Chess

static void touch(int square) {
  float at[3];
  obs_chess_table_square(square, at);
  at[1] += 0.02f;
  look_at(at);
  click();
  run(60);
}
static void wait_for_moves(int count) {
  for (int i = 0; i < 900 && obs_chess_table_moves() < count; ++i) {
    step((ObsMuseumInput){0});
    usleep(2000); /* the other side thinks in its own time */
  }
}

static void chess(void) {
  stand(-26.8f, 0.02f, -34.2f, 180.0f, -40.0f);
  press("Gentle");
  expect(obs_chess_table_piece(4) == OBS_CHESS_KING && obs_chess_table_piece(60) == -OBS_CHESS_KING, "the board is set up", 0);
  float near[3], far[3];
  obs_chess_table_square(4, near);
  obs_chess_table_square(60, far);
  expect(near[0] > far[0] + 0.5f, "white has its back to the visitor", near[0] - far[0]);
  touch(6);  /* the knight on g1 */
  touch(30); /* g4 */
  expect(obs_chess_table_moves() == 0, "a knight does not go straight", obs_chess_table_moves());
  touch(6);
  touch(21); /* f3, over the pawn in front */
  expect(obs_chess_table_piece(21) == OBS_CHESS_KNIGHT && !obs_chess_table_piece(6), "two clicks move a piece", obs_chess_table_piece(21));
  wait_for_moves(2);
  expect(obs_chess_table_moves() == 2, "and it is answered", obs_chess_table_moves());
  press("Take back");
  expect(obs_chess_table_moves() == 0 && obs_chess_table_piece(6) == OBS_CHESS_KNIGHT, "a move can be taken back", obs_chess_table_moves());
  press("Change sides");
  wait_for_moves(1);
  expect(obs_chess_table_moves() == 1, "with sides changed the other one begins", obs_chess_table_moves());
  press("Change sides");
  press("New game");
  press("It plays itself");
  wait_for_moves(4);
  expect(obs_chess_table_moves() >= 4, "it plays itself", obs_chess_table_moves());
  press("It plays itself");
  press("New game");
}

/// The other stands

static void bench(void) {
  stand(1.0f, 0.02f, -12.45f, -90.0f, -30.0f);
  expect(obs_bench_spread() > 0.25f, "white light falls apart in the prism", obs_bench_spread());
  press("Red");
  run(2);
  expect(obs_bench_spread() < 0.001f, "a single colour does not", obs_bench_spread());
  press("White");
  float before[3], after[3];
  obs_bench_thing(0, before);
  look_at(before);
  step((ObsMuseumInput){.click = true, .hold = true});
  for (int i = 0; i < 20; ++i)
    step((ObsMuseumInput){.hold = true, .look = {0.6f, 0.0f}});
  run(3);
  obs_bench_thing(0, after);
  expect(hypotf(after[0] - before[0], after[2] - before[2]) > 0.05f && !obs_bench_held(), "glass is moved by hand, and let go",
         hypotf(after[0] - before[0], after[2] - before[2]));
  press("Put it all back");
  run(2);
  obs_bench_thing(0, after);
  expect(hypotf(after[0] - before[0], after[2] - before[2]) < 0.001f, "and goes back", 0);
}

static void fox(void) {
  float at[3];
  expect(!obs_fox_out(), "the fox waits on its plinth", 0);
  press("Come along");
  stand(-8.0f, 0.02f, 0.4f, 0.0f, 0.0f);
  walk(240, false);
  run(240);
  obs_fox_at(at);
  const float away = hypotf(at[0] - camera.position[0], at[2] - camera.position[2]);
  expect(obs_fox_out() && away < 4.5f, "called, it follows", away);
  press("Go home");
}

/// The suite

static void suite(void) {
  int before = obs_suite_keys_played();
  stand(-22.6f, 0.02f, -11.5f, 180.0f, 0.0f);
  walk(200, false);
  expect(obs_suite_keys_played() - before >= 5, "keys sound underfoot", obs_suite_keys_played() - before);
  stand(-24.0f, 0.02f, -9.3f, 235.0f, -35.0f);
  before = obs_suite_keys_played();
  click();
  run(100);
  expect(obs_suite_keys_played() > before, "and under a ball", obs_suite_keys_played() - before);
  before = obs_suite_keys_played();
  press("Play something");
  run(300);
  expect(obs_suite_keys_played() - before > 25, "it can play by itself", obs_suite_keys_played() - before);
  press("Play something");
  /* All the way through, on foot: liquids, music, stars, books, cars. */
  stand(-25.75f, 0.02f, -2.5f, -90.0f, 0.0f);
  walk(700, true);
  expect(camera.position[2] < -35.0f, "one can walk from the liquids to the study", camera.position[2]);
  stand(-25.0f, 0.02f, -36.3f, 0.0f, 0.0f);
  walk(200, true);
  expect(camera.position[0] > -19.0f, "and out into the workshop", camera.position[0]);
}

/// Other worlds

static void light_world(void) {
  stand(18.0f, -0.55f, 9.0f, -90.0f, 0.0f);
  walk(150, true);
  expect(obs_world_at(camera.position) == OBS_WORLD_GLOW, "the middle gate leads to the light", camera.position[0]);
  stand(1395.2f, 0.02f, -6.0f, 0.0f, 0.0f);
  int before = obs_glow_plucked();
  walk(200, true);
  expect(obs_glow_plucked() - before >= 2, "beams sound when one walks through them", obs_glow_plucked() - before);
  stand(1400.0f, 0.02f, -2.0f, -90.0f, 2.0f);
  before = obs_glow_plucked();
  click();
  run(60);
  expect(obs_glow_plucked() > before, "or throws something", obs_glow_plucked() - before);
  stand(1400.0f, 0.02f, -1.0f, -90.0f, 0.0f);
  walk(800, true);
  expect(camera.position[2] < -47.0f && camera.position[1] > 1.2f, "harp, gates and lamps are one straight walk", camera.position[2]);
  stand(1400.0f, 0.02f, -41.2f, 180.0f, 0.0f);
  walk(260, true);
  expect(camera.position[0] < 1386.0f, "to the colours", camera.position[0]);
  stand(1400.0f, 0.02f, -41.2f, 0.0f, 0.0f);
  walk(200, true);
  expect(camera.position[0] > 1413.0f, "and to the sky", camera.position[0]);
  float mix[3];
  press("Let it drift");
  press("Let it drift");
  press("Red"); /* the bench has one too: that must not matter here */
  run(200);
  obs_glow_mix(mix);
  expect(mix[0] >= 0.0f && mix[0] <= 1.0f && mix[1] <= 1.0f && mix[2] <= 1.0f, "colours stay colours", mix[0]);
}

static void elsewhere(void) {
  stand(692.0f, 0.02f, -11.5f, 180.0f, 0.0f);
  walk(100, true);
  expect(camera.position[0] < 689.5f, "a door that led nowhere leads to the hammam", camera.position[0]);
  stand(-727.0f, OBS_TOWN_HILL + 0.02f, -21.0f, 40.0f, 0.0f);
  expect(camera.position[1] > OBS_TOWN_HILL + 1.2f, "one stands in the belvedere", camera.position[1]);
  press("Let it go");
  run(600);
  expect(obs_worlds_lanterns_up() == 1, "a lantern flies", obs_worlds_lanterns_up());
}

static void rooms(void) {
  int wrong = 0;
  for (int i = 0; i < obs_room_count(); ++i) {
    const ObsRoom *r = obs_room(i);
    wrong += !r->name[0] || !r->line[0] || strlen(r->line) > 72 || !(r->x0 < r->x1 && r->z0 < r->z1 && r->y0 < r->y1);
    for (int k = 0; k < i; ++k)
      wrong += !strcmp(r->name, obs_room(k)->name);
  }
  expect(!wrong, "every room has a name and a line of its own", wrong);
  expect(obs_room_at((float[]){0, 0, 60}) < 0, "the meadow has none", 0);
  const char *title, *line;
  float alpha;
  press("Take back"); /* anything: time passes */
  stand(-26.0f, 0.02f, -9.0f, 180.0f, 0.0f);
  run(120);
  const bool speaks = obs_rooms_banner(&title, &line, &alpha);
  expect(!speaks || !strcmp(title, "The music room"), "it speaks for itself only", speaks);
}

static void press_machine(void) {
  const int b = button("PRESS");
  stand(-9.9f, 0.02f, 4.6f, 172.0f, -8.0f);
  obs_museum_press(b);
  run(60);
  expect(obs_hall_sample_lit(5), "the press comes down when it is told to", 0);
}

/// Knobs

/* Stands before the knob called `label` and looks at it. */
static int before(const char *label, float x, float y, float z) {
  const int b = button(label);
  float at[3];
  obs_panel_position(b, at);
  stand(x, y, z, 0.0f, 0.0f);
  look_at(at);
  run(2);
  return b;
}
static void turn(float degrees) {
  step((ObsMuseumInput){.click = true, .hold = true});
  for (int i = 0; i < 20; ++i)
    step((ObsMuseumInput){.hold = true, .look = {degrees / 20.0f, 0}});
}
static void knobs(void) {
  float at[3];
  int b = button("Gravity");
  obs_panel_position(b, at);
  (void)before("Gravity", at[0], 0.02f, at[2] + 1.0f);
  const char *hint = obs_panel_hint(b);
  expect(hint && strstr(hint, "here"), "a knob says where it stands", hint != NULL);
  const float yaw = camera.yaw;
  turn(-60.0f);
  float pull[3];
  physics_get_gravity(pull);
  expect(obs_panel_held() == b, "a knob is held", obs_panel_held());
  expect(pull[1] > -8.5f, "turned to the left there is less of it", pull[1]);
  expect(fabsf(camera.yaw - yaw) < 0.5f, "and the head stays where it was", camera.yaw - yaw);
  run(3);
  const float left = pull[1];
  physics_get_gravity(pull);
  expect(obs_panel_held() < 0 && fabsf(pull[1] - left) < 0.2f, "let go, it stays", pull[1]);
  step((ObsMuseumInput){.focus = 3.0f});
  run(2);
  physics_get_gravity(pull);
  expect(pull[1] < left - 0.5f, "the wheel turns it too", pull[1]);
  click();
  run(60);
  physics_get_gravity(pull);
  expect(fabsf(pull[1] + 9.81f) < 0.3f, "a click lets it spring back", pull[1]);

  int silent = 0, knobs = 0;
  for (b = 0; b < obs_museum_button_count(); ++b) {
    if (obs_panel_button(b)->press != obs_panel_grab)
      continue;
    ++knobs;
    hint = obs_panel_hint(b);
    silent += !hint || !hint[0];
  }
  expect(knobs > 30 && !silent, "every knob has something to say", knobs);
}

/// The north

static void north(void) {
  stand(-27.4f, 0.02f, -36.6f, -90.0f, 0.0f);
  walk(90, false);
  expect(camera.position[2] < -39.4f, "a door leads out of the study", camera.position[2]);
  run(60);
  expect(obs_ambience_here() == OBS_AMBIENCE_LISTENING, "the listening room sounds like itself", obs_ambience_here());
  press("The deep");
  run(5);
  expect(obs_ambience_borrowed() == OBS_AMBIENCE_DEEP, "or like somewhere else", obs_ambience_borrowed());
  press("Nothing at all");
  run(240);
  s_loudest = 0.0f;
  run(240);
  expect(s_loudest < 0.012f, "or like nothing at all", s_loudest);
  press("This room");
  (void)before("Weather", -25.15f, 0.02f, -40.9f);
  turn(-400.0f);
  expect(obs_museum_sound_bus(OBS_BUS_WEATHER) < 0.02f, "a fader closes the weather", obs_museum_sound_bus(OBS_BUS_WEATHER));
  run(3);
  click();
  run(60);
  expect(obs_museum_sound_bus(OBS_BUS_WEATHER) > 0.5f, "and springs open", obs_museum_sound_bus(OBS_BUS_WEATHER));

  stand(-29.9f, 0.02f, -44.7f, 90.0f, 0.0f);
  walk(260, false);
  expect(camera.position[1] > OBS_NORTH_ROOF + 1.2f, "the stair goes up to the roof", camera.position[1]);
  stand(-29.0f, OBS_NORTH_ROOF + 0.02f, -36.0f, 0.0f, 0.0f);
  run(60);
  expect(obs_ambience_here() == OBS_AMBIENCE_TERRACE, "it sounds like a roof", obs_ambience_here());
  const int rung = obs_north_rung();
  press("Gale");
  run(900);
  expect(obs_north_rung() > rung + 3, "wind rings the chimes", obs_north_rung() - rung);
  press("Breeze");
  const float wide = camera.fov;
  (void)before("Hold, and look through", -23.6f, OBS_NORTH_ROOF + 0.02f, -31.6f);
  for (int i = 0; i < 90; ++i)
    step((ObsMuseumInput){.click = i == 0, .hold = true});
  expect(camera.fov < 0.35f * wide, "the telescope brings things near", camera.fov);
  run(120);
  expect(fabsf(camera.fov - wide) < 1.0f, "and puts them back", camera.fov);
  int hour = -1; /* the last of that name is the shadow */
  for (int b = 0; b < obs_museum_button_count(); ++b)
    if (!strcmp(obs_museum_button_label(b), "The hour"))
      hour = b;
  float at[3];
  obs_panel_position(hour, at);
  expect(at[1] > OBS_NORTH_ROOF, "the shadow can be taken", at[1]);
  stand(-28.6f, OBS_NORTH_ROOF + 0.02f, -34.6f, 0.0f, 0.0f);
  look_at(at);
  vec3 was;
  glm_vec3_copy(CTX_LIGHTING(&context)->sun.direction, was);
  turn(90.0f);
  run(3);
  expect(glm_vec3_distance(was, CTX_LIGHTING(&context)->sun.direction) > 0.1f, "and with it the sun", glm_vec3_distance(was, CTX_LIGHTING(&context)->sun.direction));
  press("Morning");
  run(200);
}

/// The great hall

static void nave(void) {
  press("Morning");
  stand(6.4f, 0.02f, -43.4f, -90.0f, 0.0f);
  walk(260, false);
  expect(camera.position[2] < -51.0f, "the passage leads through", camera.position[2]);
  run(20);
  expect(obs_ambience_here() == OBS_AMBIENCE_NAVE, "it sounds like itself", obs_ambience_here());

  press("Let go");
  float apart = 0.0f, together = 1.0f;
  for (int i = 0; i < 1800; ++i) { /* half a round: every other one is back, the rest are across */
    run(1);
    for (int b = 1; b < OBS_NAVE_BALLS; ++b)
      apart = fmaxf(apart, fabsf(obs_nave_swing(b) - obs_nave_swing(0)));
  }
  for (int b = 0; b < OBS_NAVE_BALLS; ++b)
    together = fminf(together, obs_nave_swing(b) * (b % 2 ? -1.0f : 1.0f) / 0.30f);
  expect(apart > 0.4f, "the balls part", apart);
  expect(together > 0.75f, "and half a round later stand in two rows", together);
  press("Hold them");
  run(240);
  expect(fabsf(obs_nave_swing(3)) < 0.03f, "they can be held", obs_nave_swing(3));

  printf("loudest so far %g\n", (double)s_loudest);
  int rung = obs_nave_rung();
  (void)before("Strike it", 10.6f, 0.02f, -65.0f); /* the last of that name hangs last */
  click();
  expect(obs_nave_rung() == rung + 1, "a tube rings when it is touched", obs_nave_rung() - rung);
  run(60);
  rung = obs_nave_rung();
  stand(10.3f, 0.02f, -68.15f, 0.0f, 0.0f);
  for (int i = 0; i < 5 && obs_nave_rung() == rung; ++i) {
    look_at((float[]){12.7f, 3.3f, -68.15f});
    click();
    run(90);
  }
  expect(obs_nave_rung() > rung, "and when a ball hits it", obs_nave_rung() - rung);

  printf("loudest so far %g\n", (double)s_loudest);
  stand(11.4f, 0.02f, -52.8f, -90.0f, -20.0f);
  expect(obs_nave_figure() < 0, "the sand lies anyhow", obs_nave_figure());
  press("The next figure");
  run(300);
  const int first = obs_nave_figure();
  expect(first >= 0, "it takes a shape", first);
  press("The next figure");
  run(300);
  expect(obs_nave_figure() == first + 1, "and another", obs_nave_figure());
  printf("loudest so far %g\n", (double)s_loudest);
  press("Smooth the sand");
  run(90);
  expect(obs_nave_figure() < 0, "until somebody brushes it", obs_nave_figure());

  (void)before("Fire", 1.6f, 0.02f, -67.0f);
  turn(400.0f);
  run(900);
  expect(obs_nave_kelvin(1, 0) > 1100.0f, "iron gets hot enough to shine", obs_nave_kelvin(1, 0));
  expect(obs_nave_kelvin(0, 12) > obs_nave_kelvin(3, 12) + 60.0f, "copper passes it on and quartz does not", obs_nave_kelvin(0, 12) - obs_nave_kelvin(3, 12));
  press("Into the water");
  run(120);
  expect(obs_nave_kelvin(1, 0) < 700.0f, "water puts it out", obs_nave_kelvin(1, 0));

  stand(-0.9f, 0.02f, -50.65f, -90.0f, 0.0f);
  walk(330, false);
  expect(camera.position[1] > 5.9f, "the stair goes up to the bridge", camera.position[1]);
  stand(0.8f, 4.62f, -61.5f, 0.0f, 0.0f);
  walk(300, false);
  expect(camera.position[1] > 5.9f && camera.position[0] > 11.5f, "and that across", camera.position[0]);
}

/// Weather

static void weather(void) {
  stand(-6.0f, 0.02f, 24.0f, 60.0f, 5.0f);
  obs_museum_rain_set(0.0f);
  run(300);
  const int before_it = obs_storm_strikes();
  run(600);
  expect(obs_storm_strikes() == before_it, "no lightning out of a clear sky", obs_storm_strikes());
  vec3 d;
  const int heard = obs_storm_thunders();
  obs_storm_strike(680.0f); /* two seconds away */
  run(1);
  expect(obs_storm_flash(d) > 0.3f, "it is seen at once", obs_storm_flash(d));
  run(105);
  expect(obs_storm_thunders() == heard, "and heard later", obs_storm_thunders() - heard);
  run(20);
  expect(obs_storm_thunders() == heard + 1, "as much as it is far", obs_storm_thunders() - heard);
  expect(obs_storm_flash(d) <= 0.0f, "by then it is dark again", obs_storm_flash(d));
  obs_museum_rain_set(120.0f);
  run(60 * 40);
  expect(obs_storm_strikes() > before_it + 3, "a downpour brings a storm", obs_storm_strikes() - before_it);
  obs_museum_rain_set(0.0f);
  run(60);
}

/// Another world

static void arrival(void) {
  stand(18.0f, 0.62f, 6.0f, -90.0f, 0.0f);
  run(60);
  const float fov = camera.fov;
  float widest = 0.0f;
  for (int i = 0; i < 400 && camera.position[0] < 1000.0f; ++i)
    walk(1, true);
  expect(camera.position[0] > 1000.0f, "a passage leads to the light world", camera.position[0]);
  for (int i = 0; i < 30; ++i) {
    run(1);
    widest = fmaxf(widest, camera.fov);
  }
  expect(widest > fov + 3.0f, "which opens around one", widest - fov);
  run(500);
  expect(fabsf(camera.fov - fov) < 0.5f, "and is there", camera.fov - fov);
  const int calls = obs_ambience_calls();
  stand(-6.0f, 0.02f, 24.0f, 0.0f, 0.0f);
  run(60 * 60);
  expect(obs_ambience_calls() > calls + 2, "something calls in the meadow within a minute", obs_ambience_calls() - calls);
  expect(obs_ambience_calls() < calls + 40, "and is not a crowd", obs_ambience_calls() - calls);
}

/* All of them, or those named on the command line. */
static const struct { const char *name; void (*play)(void); } PARTS[] = {
    {"chess", chess},
    {"bench", bench},
    {"fox", fox},
    {"press machine", press_machine},
    {"suite", suite},
    {"rooms", rooms},
    {"light world", light_world},
    {"elsewhere", elsewhere},
    {"knobs", knobs},
    {"north", north},
    {"nave", nave},
    {"weather", weather},
    {"arrival", arrival},
};

int main(int argc, char **argv) {
  setenv("OBSIDIAN_AUDIO", "off", 1);
  obs_set_editor_enabled(false);
  if (!obs_headless_init(160, 90, true))
    return EXIT_FAILURE;
  init_free_type();
  if (!obs_museum_init())
    return EXIT_FAILURE;
  run(30);
  expect(obs_museum_button_count() < 700, "there is room for more buttons", obs_museum_button_count());
  expect(scene->tree.count < SCENE_TREE_MAX_NODES - 1024, "and for more things", scene->tree.count);
  for (size_t i = 0; i < sizeof(PARTS) / sizeof(PARTS[0]); ++i) {
    bool wanted = argc < 2;
    for (int a = 1; a < argc; ++a)
      wanted = wanted || !strcmp(argv[a], PARTS[i].name);
    if (!wanted)
      continue;
    PARTS[i].play();
    loud(PARTS[i].name);
  }
  obs_museum_shutdown();
  printf("%s\n", s_failed ? "FAILED" : "PASS: museum, played");
  return s_failed ? EXIT_FAILURE : EXIT_SUCCESS;
}
