/// museum_rooms — what each room is called, and where it is
#include "museum_rooms.h"
#include "museum_kit.h"

#include <string.h>

/// The rooms

/* Small ones before those they lie in. */
static const ObsRoom ROOMS[] = {
    {"The breaking room", "Everything here has a last day. One pane does not know it", -20.8f, -5.0f, 1.0f, 12.0f, -0.5f, 6.0f, OBS_AMBIENCE_BREAKING},
    {"Four liquids", "The same tank four times. Only the stuff is different", -30.7f, -21.3f, -7.9f, -0.3f, -0.5f, 4.0f, OBS_AMBIENCE_LIQUIDS},
    {"The music room", "Walk on the keys. Throw something, if you must", -30.7f, -21.6f, -19.4f, -8.2f, -0.5f, 6.0f, OBS_AMBIENCE_MUSIC},
    {"The planetarium", "Eight worlds on wires, and the sky they belong to", -30.7f, -21.6f, -29.3f, -19.7f, -0.5f, 6.5f, OBS_AMBIENCE_PLANETS},
    {"The study", "The fire is lit, and it is your move", -30.7f, -21.6f, -38.9f, -29.6f, -0.5f, 3.4f, OBS_AMBIENCE_STUDY},
    {"The listening room", "Hold a knob and turn it. The whole house hears you", -28.75f, -21.6f, -45.2f, -39.2f, -0.5f, 3.4f, OBS_AMBIENCE_LISTENING},
    {"The stair", "Up, and out", -31.0f, -28.75f, -45.2f, -39.2f, -0.5f, 5.0f, OBS_AMBIENCE_STUDY},
    {"The roof", "Take the sun by its shadow, and turn the day", -31.3f, -21.2f, -39.3f, -29.5f, 3.5f, 9.0f, OBS_AMBIENCE_TERRACE},
    {"The workshop", "Two cars that never go anywhere", -21.0f, -8.0f, -45.4f, -28.4f, -0.5f, 5.0f, OBS_AMBIENCE_WORKSHOP},
    {"The passage", "Mind your head. Not for long", 4.9f, 7.9f, -50.0f, -45.4f, -0.5f, 3.0f, OBS_AMBIENCE_NAVE},
    {"The nave", "Fourteen metres of air, and the light has all day to cross them", -1.7f, 14.5f, -80.0f, -50.0f, -0.6f, 14.5f, OBS_AMBIENCE_NAVE},
    {"The hammam", "Lie down. The stone has been warm for a hundred years", 679.0f, 691.0f, -16.2f, -6.8f, -0.5f, 5.0f, OBS_AMBIENCE_HAMMAM},
    {"The deep room", "Out of one's depth, at last", 693.6f, 706.4f, -42.0f, -22.4f, -4.0f, 9.0f, OBS_AMBIENCE_DEEP},
    {"A room without a roof", "It has been raining in here for years", 730.6f, 739.4f, -15.6f, -6.8f, -1.0f, 11.0f, OBS_AMBIENCE_ROOFLESS},
    {"The baths", "Somebody left the water running, and never came back", 690.6f, 731.0f, -22.4f, 0.4f, -1.5f, 6.0f, OBS_AMBIENCE_BATHS},
    {"The harp", "Thirteen strings that are not there. Put a hand through one", 1394.0f, 1406.0f, -12.0f, 0.2f, -0.5f, 7.0f, OBS_AMBIENCE_HARP},
    {"Nine gates", "Each one a step of the scale", 1398.0f, 1402.0f, -30.4f, -12.0f, -0.5f, 4.0f, OBS_AMBIENCE_GATES},
    {"Colour, and nothing else", "Red and green make yellow. Nobody believes it at first", 1373.5f, 1388.7f, -47.6f, -34.8f, -0.5f, 5.5f, OBS_AMBIENCE_COLOR},
    {"A piece of sky", "Sit down and look up. The walls change; the sky only seems to", 1411.3f, 1423.0f, -46.6f, -35.8f, -0.5f, 5.5f, OBS_AMBIENCE_SKYSPACE},
    {"Two hundred lamps", "They breathe. Stand still, and so will you", 1388.6f, 1411.4f, -52.4f, -30.4f, -1.0f, 6.0f, OBS_AMBIENCE_LAMPS},
    {"The hall under the hill", "It was dark in here until the stones began to grow", -1431.0f, -1400.0f, -38.0f, -10.0f, -45.0f, -6.0f, OBS_AMBIENCE_UNDER},
    {"The soft world", "One shape, all of it. Whatever you throw becomes the world", -1700.0f, -1060.0f, -300.0f, -0.2f, -200.0f, 200.0f, OBS_AMBIENCE_SOFT},
    {"The rose hill", "Take a lantern. Let it go", 669.0f - 1400.0f, 677.0f - 1400.0f, -25.0f, -17.0f, 6.0f, 13.0f, OBS_AMBIENCE_HILL},
    {"The rose town", "One weighs half as much here. Nobody has said why", -760.0f, -640.0f, -60.0f, 60.0f, -5.0f, 60.0f, OBS_AMBIENCE_TOWN},
};
#define COUNT ((int)(sizeof(ROOMS) / sizeof(ROOMS[0])))

static struct {
  bool met[COUNT];
  int speaks, waits; /* one more than the room, 0 for none */
  float since;       /* it began to speak */
  float inside;      /* seconds in the room that waits */
} rooms;

int obs_room_count(void) { return COUNT; }
const ObsRoom *obs_room(int i) { return i >= 0 && i < COUNT ? &ROOMS[i] : NULL; }
int obs_room_at(const float p[3]) {
  for (int i = 0; i < COUNT; ++i) {
    const ObsRoom *r = &ROOMS[i];
    if (p[0] >= r->x0 && p[0] <= r->x1 && p[2] >= r->z0 && p[2] <= r->z1 && p[1] >= r->y0 && p[1] <= r->y1)
      return i;
  }
  return -1;
}

/// Time

void obs_rooms_update(const float feet[3], bool silent, float dt) {
  const int here = obs_room_at(feet) + 1;
  rooms.since += dt;
  rooms.inside = here == rooms.waits ? rooms.inside + dt : 0.0f;
  rooms.waits = here;
  if (rooms.speaks && here != rooms.speaks && rooms.inside > 0.4f)
    rooms.since = fmaxf(rooms.since, 5.0f); /* one has moved on */
  if (rooms.speaks && (silent || rooms.since > 6.0f))
    rooms.speaks = 0;
  /* It lets one look around first; a doorway alone does not count. */
  if (here && !silent && !rooms.met[here - 1] && rooms.inside > 0.8f) {
    rooms.met[here - 1] = true;
    rooms.speaks = here;
    rooms.since = 0.0f;
  } else if (here && silent) {
    rooms.met[here - 1] = true; /* whoever speaks says the same */
  }
}

bool obs_rooms_banner(const char **title, const char **line, float *alpha) {
  const ObsRoom *r = obs_room(rooms.speaks - 1);
  if (!r)
    return false;
  *title = r->name;
  *line = r->line;
  *alpha = obs_smooth(0.0f, 0.8f, rooms.since) * obs_smooth(6.0f, 5.0f, rooms.since);
  return *alpha > 0.01f;
}

void obs_rooms_clear(void) { memset(&rooms, 0, sizeof(rooms)); }
