/// baked.h — cooked data shipped beside the executable
#pragma once
#include <stdbool.h>
#include <stdio.h>

/* Everything under ~/.cache/obsidian is derived from assets and slow to make.
 * `make bake` puts a copy of it in one file, obsidian.baked, which is mapped on
 * demand, so that the first start on a new machine is as quick as any other.
 * It is not part of the executable because MonadC hashes that at every start. */

/* Opens a cache file for reading: the loose one if there is one, or else the
 * baked copy. NULL when neither exists. Callers keep validating what they read,
 * so data baked from an older asset is simply not used. */
FILE *obs_cache_open(const char *path);

/* A path without the part that differs between users: what follows
 * ".cache/obsidian/", or the whole path. */
const char *obs_cache_key(const char *path);

/* Remembers from now on which cache files are opened... */
void obs_bake_record(void);
/* ...and writes them all to one file, whole or not at all. */
bool obs_bake_write(const char *destination);
