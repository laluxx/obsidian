/// moved — all that is selected, moved as one, and every move can be taken back
#pragma once
#include <cglm/cglm.h>
#include <stdbool.h>

/// One move

/* A mesh, or a distance field, or with -1 for both whatever is selected: every
 * mesh and field of it, or the one bone. False when that is nothing. */
bool editor_moved_begin(int mesh, int field);
bool editor_moved_active(void);
int editor_moved_count(void);
bool editor_moved_has_mesh(int mesh);
bool editor_moved_has_field(int field);
int editor_moved_mesh(void); /* the first of them; -1 when it is a field */
bool editor_moved_bone(void); /* it is one */

/* As it was: where it turns around, how much room it takes, and its own axes. */
void editor_moved_pivot(vec3 pivot);
void editor_moved_home(vec3 home); /* its own origin; of several the middle */
void editor_moved_box(vec3 low, vec3 high);
void editor_moved_axes(mat3 axes);
bool editor_moved_several(void); /* more than one thing is selected */
/* The same of what is selected, before anything begins; false for nothing. */
bool editor_moved_look(vec3 pivot, mat3 axes);

/* In the world, and from how it was: never on top of the last one. */
void editor_moved_apply(mat4 transform);
/* Upright and square to the world again, where it is. */
bool editor_moved_straighten(void);
/* `what` was done, as in "Undid a turn"; NULL keeps no memory of it. */
void editor_moved_keep(const char *what);
void editor_moved_cancel(void);

/* What a move from how it was to `transform` stands on: how far down it is
 * from its lowest point to the ground. False without any. */
bool editor_moved_ground(mat4 transform, float *drop);

/// Taking it back

bool editor_moved_undo(void);
bool editor_moved_redo(void);
bool editor_moved_undo_available(double *when); /* when the last one was made */
void editor_moved_forget(void);
