/// ui_api — the interface, open to Monad: panels, rows, toolbar and guide
#pragma once
#include "icons.h"
#include <stdbool.h>
#include <stddef.h>

typedef struct MonadLiveEvaluator MonadLiveEvaluator;
typedef struct RuntimeValue RuntimeValue;

/// What Monad asked for
//
// Lists are replaced whole and never changed in place, so a frame drawn while
// the language is still loading sees either the old one or the new one.

typedef struct {
  ObsIcon icon; /* none starts a new group */
  char *tip, *command, *state;
} ObsTool;
typedef struct {
  size_t count;
  ObsTool items[];
} ObsTools;
const ObsTools *obs_monad_ui_tools(void); /* NULL until there is one */

typedef struct {
  ObsIcon icon;
  char *title;
  size_t count; /* pairs of what and how */
  char **text;
} ObsGuideGroup;
typedef struct {
  size_t count;
  ObsGuideGroup items[];
} ObsGuide;
const ObsGuide *obs_monad_ui_guide(void);

/// Panels on the right

size_t obs_monad_ui_panel_count(void);
const char *obs_monad_ui_panel_name(size_t index);
ObsIcon obs_monad_ui_panel_icon(size_t index);
size_t obs_monad_ui_panel_shown(void);
void obs_monad_ui_panel_show(size_t index);
/* The procedure that draws it, and what stopped it, or NULL. */
const char *obs_monad_ui_panel_procedure(size_t index);
const char *obs_monad_ui_panel_trouble(size_t index);
/* Draws rows down from `row` and returns where they ended. */
float obs_monad_ui_render_panel(float x, float row, float w);

/// Commands and states

/* Runs after the frame is drawn, as if its key had been pressed. */
bool obs_monad_ui_command(const char *name);
void obs_monad_ui_run_commands(void);
/* "snap", "shadows", "panel:World"… False for unknown names too. */
bool obs_monad_ui_state(const char *name);

/// Runtime hooks

bool obs_monad_ui_register_live_api(MonadLiveEvaluator *evaluator);
/* A panel drawn by a procedure of that name goes on with this one. */
void obs_monad_ui_redefined(const char *name, RuntimeValue *closure);
void obs_monad_ui_discard_live_callbacks(void);
