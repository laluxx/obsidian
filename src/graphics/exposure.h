/// exposure — how an eye settles on a scene's brightness
#pragma once
#include <stdbool.h>

/// Public interface

/* Both in log2 of luminance; 0 means nothing was measured yet. */
typedef struct { float metered, adapted; } ObsExposure;

/* The mean over a small picture is geometric, so one lamp does not count for
 * a whole room. Add every texel, then store sum / texels in `metered`. */
float obs_exposure_texel(float red, float green, float blue);
void obs_exposure_measured(ObsExposure *eye, float metered);
/* What to multiply scene light by after `elapsed` seconds. */
float obs_exposure_settle(ObsExposure *eye, float elapsed);
