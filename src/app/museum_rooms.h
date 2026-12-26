/// museum_rooms — what each room is called, and where it is
#pragma once
#include "museum_ambience.h"
#include <stdbool.h>

typedef struct {
  const char *name, *line;   /* said once, to whoever comes in */
  float x0, x1, z0, z1, y0, y1;
  ObsAmbience sounds;
} ObsRoom;

int obs_room_count(void);
const ObsRoom *obs_room(int index);
/* The innermost room around a point, or -1. */
int obs_room_at(const float point[3]);

/* `silent` while somebody else is speaking; the room then waits its turn. */
void obs_rooms_update(const float feet[3], bool silent, float dt);
bool obs_rooms_banner(const char **title, const char **line, float *alpha);
void obs_rooms_clear(void);
