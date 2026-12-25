/// source_index — where every Monad definition is written, and who uses it
#pragma once
#include <stdbool.h>
#include <stddef.h>

typedef struct {
  char *name;       /* the form's own word for things like toolbar-set! */
  const char *path; /* borrowed from the index */
  char *text;       /* the whole form */
  size_t start;     /* byte in its file */
  size_t line;      /* from 1 */
  bool procedure;   /* (define (name …) …), safe to run again */
  size_t *uses;     /* definitions named inside, by index */
  size_t use_count;
} ObsDefinition;

typedef struct ObsSourceIndex ObsSourceIndex;

/* Files are given in the order they load; a later definition wins. Those that
 * cannot be read are left out. */
ObsSourceIndex *obs_source_index_open(const char *const *paths, size_t count);
void obs_source_index_free(ObsSourceIndex *index);
size_t obs_source_index_count(const ObsSourceIndex *index);
const ObsDefinition *obs_source_index_at(const ObsSourceIndex *index, size_t i);
const ObsDefinition *obs_source_index_find(const ObsSourceIndex *index,
                                           const char *name);

/* The way from `root` to the nearest definition that spells out `literal`, a
 * string without its quotes, root first. Zero when nothing does. */
size_t obs_source_index_trace(const ObsSourceIndex *index, const char *root,
                              const char *literal, const ObsDefinition **out,
                              size_t capacity);

/* Every procedure that reaches `name`, in the order to run them again. */
size_t obs_source_index_users(const ObsSourceIndex *index, const char *name,
                              const ObsDefinition **out, size_t capacity);

/* Where "literal" stands in `text`, outside remarks; false if nowhere. The
 * range includes the quotes. */
bool obs_source_find_string(const char *text, const char *literal,
                            size_t *start, size_t *end);

typedef enum {
  OBS_FORM_WHOLE,
  OBS_FORM_OPEN,  /* something is not closed yet */
  OBS_FORM_EXTRA, /* or closed too often, or there is more than one */
  OBS_FORM_EMPTY,
} ObsFormState;
ObsFormState obs_source_form_state(const char *text);
/* The defined name, or the form's first word. */
bool obs_source_form_name(const char *text, char *out, size_t capacity,
                          bool *procedure);

/* Puts `text` in place of the definition, if its file still says what it did
 * when it was read. NULL, or why not. */
const char *obs_source_replace(const ObsDefinition *definition,
                               const char *text);
