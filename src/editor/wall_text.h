/// wall_text — writing on whatever is under the pointer
#pragma once
#include <stdbool.h>

typedef struct {
  char font[128];  /* a family, or a file */
  float height;    /* of a capital, in metres; 0 suits the distance */
  float color[3];  /* below 0: dark on light and light on dark */
} ObsWallTextStyle;

/* Remembers the surface under the pointer, or the text there, to be written
 * on. What is typed in the minibuffer shows up on it at once. */
bool wall_text_aim(const ObsWallTextStyle *style);
/* Asks for the text; `command` then gets it. */
bool wall_text_read(const char *command);
/* Makes it an object like any other; an empty string changes nothing. What was
 * asked for is first carried in front of the eye, wherever one looks and flies. */
bool wall_text_put(const char *string);
/* While it is carried: RET sets it down, Escape lets go of it, + and - size it.
 * True when the key was meant for it. */
bool wall_text_key(int key, int action);
bool wall_text_carried(void);
void wall_text_render(void); /* every editor frame */
void wall_text_cleanup(void);
