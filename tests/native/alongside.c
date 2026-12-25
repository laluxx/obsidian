/// Frames continue during work, publication excludes them, both ends are clean
#include "../../src/platform/alongside.h"
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <time.h>

static atomic_int frames;
static int shared[2]; /* unsynchronised on purpose: the gate must be enough */
static pthread_t main_thread;
static int limit;

static bool frame(void *data) {
    (void)data;
    assert(!pthread_equal(main_thread, pthread_self()));
    assert(shared[0] == shared[1]);
    const struct timespec ms = {.tv_nsec = 100000};
    nanosleep(&ms, NULL);
    assert(shared[0] == shared[1]);
    return atomic_fetch_add(&frames, 1) + 1 != limit;
}

static void work(void *data) {
    assert(pthread_equal(main_thread, pthread_self()));
    for (int i = 0; i < 200; ++i) {
        obs_frame_gate_lock();
        shared[0] = i;
        shared[1] = i;
        obs_frame_gate_unlock();
    }
    while (limit ? atomic_load(&frames) < limit : atomic_load(&frames) < 20)
        ;
    *(bool *)data = true;
}

int main(void) {
    main_thread = pthread_self();
    bool worked = false;
    assert(obs_run_alongside(work, &worked, frame, NULL) && worked);
    const int after = atomic_load(&frames);
    assert(after >= 20 && shared[0] == 199);

    /* A frame that says stop is not called again, and the work still ends. */
    atomic_store(&frames, 0);
    limit = 3;
    worked = false;
    assert(obs_run_alongside(work, &worked, frame, NULL) && worked);
    assert(atomic_load(&frames) == 3);

    obs_frame_gate_lock(); /* free afterwards */
    obs_frame_gate_unlock();
    puts("PASS: frames continue alongside work and never see half a publication");
}
