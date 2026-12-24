/// autofocus — decides what a lens should be sharp at, and how far to open
#pragma once
#include <stdbool.h>
#include <stdint.h>

/// Public interface

/* Points of the picture that are measured: one in the middle and three rings
 * around it. Offsets are fractions of the image height. */
#define OBS_FOCUS_POINTS 33u
void obs_focus_point(uint32_t index, float offset[2]);

typedef struct {
  float dioptres;  /* where the lens is; its distance is 1 / dioptres */
  float opening;   /* 0..1, share of the wanted aperture that suits the scene */
  float target, rival, waited;
  bool following;
} ObsAutofocus;

#define OBS_AUTOFOCUS_DEFAULT ((ObsAutofocus){.dioptres = 0.2f, .opening = 0.2f, .target = 0.2f})

/* distance: metres along the view at every point, larger than 0; infinity for
 * the sky. NULL holds the last subject. motion: 0 still .. 1 looking around or
 * running, when a wide lens would only smear. blur: radius of blur, in image
 * heights, for one dioptre of defocus with the aperture fully open. */
void obs_autofocus_update(ObsAutofocus *lens, const float *distance,
                          float motion, float blur, float dt);
