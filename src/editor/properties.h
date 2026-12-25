/// properties — everything editable, by name
#pragma once
#include <stdbool.h>
#include <stddef.h>

/// Public interface

typedef enum {
  OBS_PROPERTY_NUMBER, /* a slider where both limits make sense */
  OBS_PROPERTY_WHOLE,
  OBS_PROPERTY_SWITCH,
  OBS_PROPERTY_CHOICE,
  OBS_PROPERTY_COLOR,  /* three or four components */
  OBS_PROPERTY_VECTOR, /* three */
  OBS_PROPERTY_TEXT,   /* to read only */
} ObsPropertyKind;

typedef struct ObsProperty ObsProperty;
struct ObsProperty {
  const char *name;  /* "mesh.roughness": what it belongs to, then what it is */
  const char *label; /* for people */
  ObsPropertyKind kind;
  float low, high, speed; /* equal limits: unbounded; speed is per pixel */
  const char *choices;    /* "One|Two", by value from 0 */
  /* Values travel as floats; a switch is 0 or 1. False where it does not
   * apply now, as for a mesh when none is selected. */
  bool (*read)(const ObsProperty *property, float value[4]);
  bool (*write)(const ObsProperty *property, const float value[4]);
  bool (*text)(const ObsProperty *property, char *out, size_t size);
  void *at;      /* where a global lives */
  size_t offset; /* where a field of the selected mesh lives */
};

/* "mesh." ones are about the selected mesh; the rest are about the scene. */
size_t obs_property_count(void);
const ObsProperty *obs_property_at(size_t index);
const ObsProperty *obs_property_find(const char *name);

bool obs_property_read(const ObsProperty *property, float value[4]);
/* Limits are applied, and whatever depends on the value is refreshed. False
 * where it cannot be written; the value is then unchanged. */
bool obs_property_write(const ObsProperty *property, const float value[4]);
/* The value as people read it, whatever the kind. */
bool obs_property_text(const ObsProperty *property, char *out, size_t size);
/* Back to what it was at first sight. Only for the scene's own. */
bool obs_property_changed(const ObsProperty *property);
void obs_property_reset(const ObsProperty *property);
