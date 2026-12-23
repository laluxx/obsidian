#include "headless_script.h"
#include "native_read.h"
#include "../monad/runtime.h"
#include <inttypes.h>
#include <stdio.h>

bool obs_headless_script_step(uint32_t frame) {
    ObsMonadRuntime *host = obs_monad_engine();
    if (!obs_monad_engine_ready() || !obs_monad_on_owner_thread())
        return false;
    ObsNativeRead read = {0};
    monad_error_t error = {0};
    if (!obs_native_read_begin(&read, host->runtime, &host->publication, &error)) {
        fprintf(stderr, "Headless script pin: %s\n",
                error.message ? error.message : "generation unavailable");
        return false;
    }
    monad_i64_function_t step = NULL;
    const bool found = obs_native_read_find_i64(
        &read, "obsidian_script_step", &step, &error);
    const int64_t status = found && step ? step((int64_t)frame) : -1;
    obs_native_read_end(&read);
    if (!found || !step) {
        fprintf(stderr, "Headless script requires obsidian_script_step : "
                        "Int -> Int: %s\n",
                error.message ? error.message : "entry unavailable");
        return false;
    }
    if (status != 0)
        fprintf(stderr, "Headless script frame %u returned status %" PRId64 "\n",
                frame, status);
    return status == 0;
}
