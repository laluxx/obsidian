#ifndef OBS_HEADLESS_SCRIPT_H
#define OBS_HEADLESS_SCRIPT_H

#include <stdbool.h>
#include <stdint.h>

/* Owner thread; execute obsidian_script_step : Int -> Int under a native pin.
 * Zero means success. A missing entry or nonzero guest status fails the job. */
bool obs_headless_script_step(uint32_t frame);

#endif
