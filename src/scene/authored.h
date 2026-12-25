/// authored — what was edited by hand stays, whatever scripts write over it
#pragma once
#include "mesh_links.h"

/// Public interface

/* A script that moves or lights a mesh writes its own numbers into it, over
 * those somebody chose in the editor. This keeps the choice as a difference
 * from the script and puts it back on top of whatever the script writes: a
 * glow that was raised is raised by as much through every flicker, one that was
 * put out stays out, and something moved is moved along its whole way.
 *
 *   play:  scripts write -> obs_authored_apply()
 *   stop:  obs_authored_begin()     edit     obs_authored_end()  play again */

/* Remembers how every mesh looks now, for the end to compare with. */
bool obs_authored_begin(Scene *s);
/* Whatever changed since the beginning is a choice from here on; what was put
 * back as the script had it is one no longer. Returns how many meshes differ. */
size_t obs_authored_end(Scene *s);
/* Once a frame, after the scripts. Costs only what was edited. */
void obs_authored_apply(Scene *s, void (*changed)(size_t mesh));

/* The same for what a script does beside the mesh, such as the light a lamp
 * throws. Any may be NULL. */
void obs_authored_follow(size_t mesh, float position[3], float glow[3],
                         float *strength);
/* Paint and visibility chosen while playing replace those of the editor. */
void obs_authored_repaint(size_t mesh);
void obs_authored_clear(void);
