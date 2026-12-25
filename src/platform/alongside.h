/// alongside — keep drawing while the main thread is busy
///
/// The language must be compiled on the thread that will later call it, and
/// that takes seconds. So the frame loop moves instead: a helper thread runs it
/// until the work is done, then ends, and the caller carries on with the loop.
/// The two never touch the same state except inside the gate.
#ifndef OBS_ALONGSIDE_H
#define OBS_ALONGSIDE_H

#include <stdbool.h>

/* Runs work on this thread while another calls frame until work returns or
 * frame returns false. Both have finished on return. Without a helper thread
 * the work just runs; false says so. */
bool obs_run_alongside(void (*work)(void *), void *work_data,
                       bool (*frame)(void *), void *frame_data);

/* Held by the helper for each whole frame. The work takes it to publish what
 * frames read; it waits for at most one frame. Free when nothing is running. */
void obs_frame_gate_lock(void);
void obs_frame_gate_unlock(void);

#endif
