/// startup_trace — where the time before the first frame goes
#ifndef OBS_STARTUP_TRACE_H
#define OBS_STARTUP_TRACE_H

/* With OBSIDIAN_STARTUP_TRACE=1, prints the milliseconds since the previous
 * mark and since the first one. Costs one branch otherwise. Any thread. */
void obs_startup_mark(const char *phase);

#endif
