/// museum_play — the museum's things do what their labels promise, for somebody
/// who looks, clicks, holds, walks and throws like a visitor
#include "camera.h"
#include "chess.h"
#include "context.h"
#include "field_gpu.h"
#include "museum.h"
#include "museum_ambience.h"
#include "museum_bench.h"
#include "museum_chess.h"
#include "museum_field.h"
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
#include "museum_tour.h"
#include "museum_worlds.h"
#include "physics.h"
#include "renderer.h"
#include "scene.h"
#include "spatial.h"
#include "vulkan_setup.h"
#include "museum_sight.h"
#include "water.h"
#include "glass.h"
#include "debug_view.h"
#include "sdf_world.h"
#include "world_shape.h"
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

/// Nine lamps

static void lamps(void) {
  float brightest = 0.0f;
  for (int i = 1; i <= OBS_TOUR_PLACES; ++i)
    brightest = fmaxf(brightest, obs_tour_lamp(i));
  expect(brightest == 0.0f, "every lamp of the tour starts dark", brightest);
  const float globe[3] = {18.0f - 1.16f, -0.60f + 1.27f, 10.4f}; /* the fourth */
  stand(18.0f - 1.16f, -0.58f, 9.2f, 90.0f, 0.0f);
  look_at(globe);
  click();
  run(60);
  expect(obs_tour_lamp(4) == 0.0f, "and stays dark when clicked", obs_tour_lamp(4));
  step((ObsMuseumInput){.place = 4});
  run(120);
  expect(obs_tour_found(4) && obs_tour_lamp(4) > 0.9f, "going to its place lights it", obs_tour_lamp(4));
  expect(obs_tour_count() == 1 && obs_tour_lamp(5) == 0.0f, "and no other", obs_tour_count());
  stand(18.0f - 1.16f, -0.58f, 9.2f, 90.0f, 0.0f);
  look_at(globe);
  click();
  run(60);
  expect(obs_tour_lamp(4) < 0.05f, "from then on it has a switch", obs_tour_lamp(4));
  click();
  run(60);
  expect(obs_tour_lamp(4) > 0.9f, "that works both ways", obs_tour_lamp(4));
}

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
  run(30);
  expect(obs_north_waves() > 0.3f, "sound is seen in it", obs_north_waves());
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

  const float eye = camera.position[1], open = camera.fov;
  step((ObsMuseumInput){.zoom = 6.0f});
  run(60);
  const float near = tanf(0.0087266f * open) / tanf(0.0087266f * camera.fov);
  expect(near > 2.4f && near < 2.8f, "Ctrl and the wheel bring things nearer", near);
  expect(fabsf(camera.position[1] - eye) < 0.02f, "standing as tall as before", camera.position[1] - eye);
  step((ObsMuseumInput){.zoom = -40.0f});
  run(90);
  expect(fabsf(camera.fov - open) < 0.05f, "and let them go", camera.fov - open);

  stand(-29.9f, 0.02f, -44.7f, 90.0f, 0.0f);
  walk(260, false);
  expect(camera.position[1] > OBS_NORTH_ROOF + 1.2f, "the stair goes up to the roof", camera.position[1]);
  stand(-29.0f, OBS_NORTH_ROOF + 0.02f, -36.0f, 0.0f, 0.0f);
  run(60);
  expect(obs_ambience_here() == OBS_AMBIENCE_TERRACE, "it sounds like a roof", obs_ambience_here());
  expect(obs_north_waves() == 0.0f, "and its air stands still", obs_north_waves());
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
/// Everything in its place

/* What a room moves is built where the world begins. None of it may stay there. */
static void in_place(void) {
  int heap = 0;
  for (size_t i = 0; i < scene->meshes.count; ++i) {
    Mesh *m = &scene->meshes.items[i];
    vec3 box[2] = {{m->aabbMin[0], m->aabbMin[1], m->aabbMin[2]}, {m->aabbMax[0], m->aabbMax[1], m->aabbMax[2]}};
    glm_aabb_transform(box, m->model, box);
    const bool moved = m->model[3][0] != 0.0f || m->model[3][1] != 0.0f || m->model[3][2] != 0.0f;
    bool here = !moved && m->visible;
    for (int k = 0; k < 3; ++k)
      here = here && fabsf(box[0][k] + box[1][k]) < 0.2f && box[1][k] - box[0][k] < 3.0f;
    if (here)
      printf("  left behind: mesh %zu %s\n", i, m->name ? m->name : "");
    heap += here;
  }
  expect(heap == 0, "nothing lies in a heap where the world begins", heap);
}

/// The soft world

static float feet_y(void) { return camera.position[1]; }
static void draw_it(void *unused) { (void)unused; obs_museum_draw(); }
static float mass_at(float x, float y, float z) {
  ObsFieldAt at;
  obs_field_at(obs_field_world_field(), (float[]){x, y, z}, 4.0f, &at);
  return at.d;
}

/* On whatever is up there. */
static void stand_on(float x, float z, float yaw, float pitch) {
  float t = 0, n[3];
  ObsFieldAt at;
  const float up = obs_field_world_door() + 45.0f;
  (void)obs_field_ray(obs_field_world_field(), (float[]){x, up, z}, (float[]){0, -1, 0}, 90.0f, false, &t, n, &at);
  stand(x, up - t + 0.3f, z, yaw, pitch);
  run(60);
}
static void soft_world(void) {
  /* In by the last gate, on foot. */
  stand(22.8f, -0.58f, 8.0f, -90.0f, 0.0f);
  walk(150, false);
  expect(obs_world_at(camera.position) == OBS_WORLD_FIELD, "the last gate leads to the soft world", camera.position[0]);
  walk(170, false);
  run(60);
  const float door = obs_field_world_door();
  expect(camera.position[2] < -1.0f, "one walks out of the corridor", camera.position[2]);
  expect(feet_y() > door + 0.4f && feet_y() < door + 2.4f, "and stands on the terrace", feet_y() - door);
  expect(obs_field_world_pieces() > 20, "there is ground for bodies", obs_field_world_pieces());

  /* What is thrown stays, sticks and carries. */
  const int before = obs_field_world_edits();
  stand_on(-1392.0f, -16.0f, -90.0f, -35.0f);
  obs_field_world_hold(OBS_HAND_CLAY);
  click();
  run(120);
  expect(obs_field_world_edits() == before + 1, "a ball of clay sticks", obs_field_world_edits() - before);
  const ObsEdit *ball = NULL;
  for (uint32_t i = 1024; !ball && i < 3800; ++i)
    ball = obs_field_get(obs_field_world_field(), i);
  float at[3] = {0};
  if (ball)
    obs_edit_where(ball, at);
  expect(mass_at(at[0], at[1], at[2]) < 0.0f, "where it hit there is more world now", mass_at(at[0], at[1], at[2]));

  /* Under one's own feet: down, and down again. */
  stand_on(-1392.0f, -16.0f, -90.0f, -88.0f);
  const float high = feet_y();
  for (int i = 0; i < 260; ++i)
    step((ObsMuseumInput){.dig = true});
  run(60);
  const float deep = feet_y();
  expect(high - deep > 3.0f && high - deep < 60.0f, "one can dig oneself in", high - deep);
  const int dug = obs_field_world_edits();
  if (obs_headless_render_frame(draw_it, NULL) && obs_headless_render_frame(draw_it, NULL)) {
    ObsFieldGpuFaults f;
    expect(obs_field_gpu_check(&context, &f) && !f.foreign && !f.astray && !f.missing, "every brick is where it belongs", f.foreign + f.astray + f.missing);
  }
  for (int i = 0; i < 600; ++i)
    step((ObsMuseumInput){.rewind = true});
  expect(obs_field_world_edits() == before && dug > before + 5, "and take all of it back", obs_field_world_edits() - before);
  run(60);

  /* The tunnel opens, and closes behind. */
  stand_on(-1392.0f, -16.0f, -90.0f, -20.0f);
  obs_field_world_hold(OBS_HAND_TUNNEL);
  float p[3];
  for (int k = 0; k < 3; ++k)
    p[k] = camera.position[k] + 14.0f * camera.front[k];
  const float solid = mass_at(p[0], p[1], p[2]);
  click();
  run(90);
  const float open = mass_at(p[0], p[1], p[2]);
  expect(solid < 0.0f && open > 0.5f, "a tunnel opens through the hill", open);
  run(840);
  expect(fabsf(mass_at(p[0], p[1], p[2]) - solid) < 0.01f, "and is gone again", mass_at(p[0], p[1], p[2]));

  /* Whoever is in one is neither shut in the stone nor let fall through it. */
  stand_on(-1392.0f, -16.0f, -90.0f, -20.0f);
  run(30);
  float least = INFINITY, lowest = INFINITY;
  const float high_up = camera.position[1];
  for (int shot = 0; shot < 6; ++shot) { /* one after the other, deeper each time, while running */
    click();
    for (int i = 0; i < 150; ++i) {
      step((ObsMuseumInput){.move = {0, 1}, .sprint = true});
      least = fminf(least, mass_at(camera.position[0], camera.position[1] - 0.6f, camera.position[2]));
      lowest = fminf(lowest, camera.position[1]);
    }
  }
  expect(least > 0.05f, "running through one tunnel after another one stays out of the stone", least);
  expect(lowest > high_up - 90.0f, "and does not fall out of the world", high_up - lowest);
  run(60 * 20);
  expect(mass_at(camera.position[0], camera.position[1] - 0.6f, camera.position[2]) > 0.05f, "nor does it close on whoever waits in it", mass_at(camera.position[0], camera.position[1] - 0.6f, camera.position[2]));

  /* Cubes fall, rest and grow in. */
  obs_field_world_hold(OBS_HAND_CUBE);
  click();
  run(60 * 15);
  expect(obs_field_world_edits() == before + 1, "a cube becomes part of the ground", obs_field_world_edits() - before);
  step((ObsMuseumInput){.rewind = true});
  run(5);

  /* The editor finds them where they are seen: a shape set down, and a hollow in the hill. */
  stand_on(-1392.0f, -16.0f, -90.0f, 0.0f);
  run(3);
  if (obs_headless_render_frame(draw_it, NULL)) {
    const float in[3] = {camera.position[0], camera.position[1] + 8.0f, camera.position[2]};
    const int32_t ring = obs_sdf_world_add("Test ring", SDF_TYPE_RING, SDF_OP_SMOOTH_UNION, in, NULL, (float[]){1.2f, 0.3f, 0, 0}, (float[]){1, 0, 0}, 0.2f, 0.5f);
    run(3);
    float far = 0;
    int found = obs_world_shape_under((float[]){in[0] + 1.2f, in[1] + 5.0f, in[2]}, (float[]){0, -1, 0}, 50.0f, &far);
    expect(ring >= 0 && found == ring && fabsf(far - 4.7f) < 0.05f, "a ray finds the shape it meets", far);
    found = obs_world_shape_under((float[]){in[0], in[1] + 5.0f, in[2]}, (float[]){0, -1, 0}, 50.0f, &far);
    expect(found >= 0 && found != ring, "and through its middle what lies below", found);
    float out[4], half[3];
    obs_world_shape_stretch(SDF_TYPE_RING, scene->sdfs[ring].size, (float[]){2, 1, 1}, out);
    expect(out[0] == 2.4f && out[1] == 0.3f, "a ring pulled wide keeps its thickness", out[0]);
    memcpy(scene->sdfs[ring].size, out, sizeof(out));
    expect(obs_world_shape_extent(&scene->sdfs[ring], half) && fabsf(half[0] - 2.7f) < 1e-4f, "and fills more", half[0]);
    run(3);
    found = obs_world_shape_under((float[]){in[0] + 2.4f, in[1] + 5.0f, in[2]}, (float[]){0, -1, 0}, 50.0f, &far);
    expect(found == ring, "where it is now", found);
    int hall = 0;
    while (hall < (int)scene->sdf_count && !(scene->sdfs[hall].world && scene->sdfs[hall].operation == SDF_OP_SMOOTH_SUBTRACT && scene->sdfs[hall].type == SDF_TYPE_SPHERE && scene->sdfs[hall].size[0] > 6.0f))
      ++hall;
    float where[3];
    if (hall < (int)scene->sdf_count) {
      const ObsEdit e = *obs_field_get(obs_field_world_field(), (uint32_t)hall);
      obs_edit_where(&e, where);
      int walls = 0;
      for (int i = 0; i < 24; ++i) {
        const float a = 0.2618f * (float)i;
        walls += obs_world_shape_under(where, (float[]){cosf(a), 0, sinf(a)}, 20.0f, &far) == hall;
      }
      expect(walls > 4, "a wall belongs to what cut it", walls);
    }
    scene->sdfs[ring].world = 0;
    scene->sdfs[ring].size[0] = 0.001f;
    run(3);
  }

  /* The scene's own shapes are the world. */
  for (uint32_t i = 0; i < scene->sdf_count; ++i)
    if (scene->sdfs[i].world && scene->sdfs[i].type == SDF_TYPE_BOX && scene->sdfs[i].color[2] > 0.6f && scene->sdfs[i].color[1] < 0.2f) {
      float where[3];
      const ObsEdit e = *obs_field_get(obs_field_world_field(), i);
      obs_edit_where(&e, where);
      const float was = scene->sdfs[i].size[0];
      const float inside = mass_at(where[0], where[1] + 2.0f, where[2]);
      scene->sdfs[i].size[0] = scene->sdfs[i].size[1] = scene->sdfs[i].size[2] = 0.4f;
      run(3);
      expect(inside < 0.0f && mass_at(where[0], where[1] + 2.0f, where[2]) > 0.0f, "what the editor changes, changes there", inside);
      scene->sdfs[i].size[0] = scene->sdfs[i].size[1] = scene->sdfs[i].size[2] = was;
      run(3);
      break;
    }
  stand(-1400.0f, door + 1.0f, -3.0f, 90.0f, 0.0f);
  run(30);
  walk(260, false);
  expect(obs_world_at(camera.position) == OBS_WORLD_MUSEUM, "and the corridor leads home", camera.position[0]);
}

/// Behind the picture

static void sight(void) {
  stand(0.5f, 1.0f, -4.0f, -90.0f, 0.0f);
  run(30);
  const float at[2] = {camera.position[0], camera.position[2]}, yaw = camera.yaw;
  const int heard = obs_sight_answers();
  for (int v = OBS_DEBUG_NONE + 1; v < OBS_DEBUG_COUNT; ++v) {
    step((ObsMuseumInput){.view = obs_debug_view_info((ObsDebugView)v)->key});
    expect(obs_debug_view_current() == (ObsDebugView)v, obs_debug_view_info((ObsDebugView)v)->name, v);
    run(20);
  }
  run(120);
  expect(obs_debug_view_presence() > 0.95f, "the last one comes in whole", obs_debug_view_presence());
  expect(obs_sight_answers() > heard, "and can be heard", obs_sight_answers() - heard);
  step((ObsMuseumInput){.view = obs_debug_view_info(obs_debug_view_current())->key});
  run(240);
  expect(obs_debug_view_current() == OBS_DEBUG_NONE && obs_debug_view_presence() < 0.02f, "the same key leaves", obs_debug_view_presence());
  expect(hypotf(camera.position[0] - at[0], camera.position[2] - at[1]) < 0.02f && fabsf(camera.yaw - yaw) < 0.01f, "nobody has moved", 0);
  step((ObsMuseumInput){.view = '?'});
  expect(obs_debug_view_current() == OBS_DEBUG_NONE, "other keys mean nothing", 0);

  /* The glass is taken by its name, follows, stays, and is closed. */
  expect(!obs_glass_shown() && !obs_glass_contains(80, 45), "no glass until it is asked for", 0);
  obs_glass_open(0);
  run(90);
  float low[2] = {1e6f, 1e6f}, high[2] = {-1e6f, -1e6f};
  const int w = (int)context.drawExtent.width, h = (int)context.drawExtent.height;
#define SPAN() do { low[0] = low[1] = 1e6f; high[0] = high[1] = -1e6f; \
    for (int y = -h; y < 2 * h; y += 2) for (int x = -w; x < 2 * w; x += 2) if (obs_glass_contains(x, y)) { \
      low[0] = fminf(low[0], (float)x); high[0] = fmaxf(high[0], (float)x); low[1] = fminf(low[1], (float)y); high[1] = fmaxf(high[1], (float)y); } } while (0)
  SPAN();
  expect(high[0] > low[0] && high[1] > low[1], "it is somewhere", high[0] - low[0]);
  const float was = low[0], grip[2] = {low[0] + 16.0f, high[1] - 14.0f};
  step((ObsMuseumInput){.glass = {grip[0], grip[1], false, true}});
  for (int i = 0; i < 60; ++i)
    step((ObsMuseumInput){.glass = {grip[0] - (float)i, grip[1], true, true}});
  step((ObsMuseumInput){.glass = {grip[0] - 60.0f, grip[1], false, true}});
  run(90);
  SPAN();
  expect(was - low[0] > 20.0f, "it goes where it is dragged, up to the edge", was - low[0]);
  const float rest = low[0];
  run(60);
  SPAN();
  expect(fabsf(low[0] - rest) <= 2.0f, "and stays there", low[0] - rest);
  expect(obs_glass_page_count() >= 6, "the museum has its map on it", obs_glass_page_count());
  for (int page = 0; page < obs_glass_page_count(); ++page) {
    obs_glass_open(page);
    run(4);
    expect(obs_headless_render_frame(draw_it, NULL), "every page can be drawn", page);
  }
  obs_glass_toggle();
  run(90);
  expect(!obs_glass_shown() && !obs_glass_contains(0.5 * (low[0] + high[0]), 0.5 * (low[1] + high[1])), "closed, it is in nobody's way", 0);
#undef SPAN

  /* What is behind walls is not worked on, and comes back when it is seen. */
  stand(0.5f, 1.0f, -4.0f, -90.0f, 0.0f);
  run(5);
  for (int i = 0; i < 6; ++i)
    (void)obs_headless_render_frame(draw_it, NULL);
  const ObsWaterSight walls = obs_water_sight();
  expect(walls.asked > 0 && walls.hidden > 0, "water behind walls is left alone", walls.hidden);
  int pool = 0;
  while (pool < 8 && !obs_water_look(pool))
    ++pool;
  expect(pool < 8, "there is a pool", pool);
}

static const struct { const char *name; void (*play)(void); } PARTS[] = {
    {"in place", in_place}, /* before anybody has been anywhere */
    {"lamps", lamps}, /* first: the others go places */
    {"soft world", soft_world},
    {"sight", sight},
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
