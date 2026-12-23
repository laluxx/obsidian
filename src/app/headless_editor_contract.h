#ifndef OBS_HEADLESS_EDITOR_CONTRACT_H
#define OBS_HEADLESS_EDITOR_CONTRACT_H

#include <stdbool.h>

/* Requires an initialized editor and its published real Monad image. */
bool obs_headless_editor_search_contract(void);

#endif
