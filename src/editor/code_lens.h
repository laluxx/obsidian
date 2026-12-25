/// code_lens — the Monad behind whatever is under the pointer, to read and change
#pragma once
#include <stdbool.h>

/* A control says where it is and either the command it runs, or the panel
 * procedure that draws it and a string that singles it out in there. Ignored
 * unless the pointer is on it. */
void ed_lens_offer(float x, float y, float w, float h, const char *command,
                   const char *panel, const char *literal);

/* While on, pointing shows the code and a click holds on to it. A right click
 * does the latter at any time. */
bool code_lens_on(void);
void code_lens_toggle(void);
bool code_lens_hold(void); /* what is under the pointer; false if nothing */
void code_lens_close(void);
/* The definition of a name, by itself. */
bool code_lens_open(const char *name);

bool code_lens_contains(double x, double y); /* Y-up */
bool code_lens_mouse_button(int button, int action);
/* Before the controls are drawn: takes the clicks that are not for them. */
void code_lens_begin(void);
void code_lens_update(float dt);
void code_lens_render(void);
void code_lens_cleanup(void);
