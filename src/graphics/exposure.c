/// exposure — how an eye settles on a scene's brightness
#include "exposure.h"
#include <math.h>

float obs_exposure_texel(float red, float green, float blue) {
  return log2f(0.2126f * red + 0.7152f * green + 0.0722f * blue + 1.0e-4f);
}

void obs_exposure_measured(ObsExposure *eye, float metered) {
  eye->metered = metered;
  if (isfinite(metered) && eye->adapted == 0.0f)
    eye->adapted = metered;
}

float obs_exposure_settle(ObsExposure *eye, float elapsed) {
  if (!isfinite(eye->metered) || eye->metered == 0.0f)
    return 1.0f;
  /* Eyes adjust to brightness faster than to the dark. */
  const float speed = eye->metered > eye->adapted ? 2.6f : 1.2f;
  eye->adapted += (eye->metered - eye->adapted) * (1.0f - expf(-speed * elapsed));
  /* Correct only part of the way, so dim rooms still read as dim. */
  return exp2f(fminf(fmaxf((-0.75f - eye->adapted) * 0.60f, -1.6f), 1.8f));
}
