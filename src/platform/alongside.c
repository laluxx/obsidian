/// alongside — keep drawing while the main thread is busy
#include "alongside.h"
#include <pthread.h>
#include <stdatomic.h>

/* A plain mutex would let the helper take the gate again before the publisher
 * wakes, so the publisher announces itself and the helper steps aside. */
static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t s_freed = PTHREAD_COND_INITIALIZER;
static bool s_held;
static unsigned s_publishers;

void obs_frame_gate_lock(void) {
    pthread_mutex_lock(&s_lock);
    ++s_publishers;
    while (s_held)
        pthread_cond_wait(&s_freed, &s_lock);
    s_held = true;
    --s_publishers;
    pthread_mutex_unlock(&s_lock);
}

void obs_frame_gate_unlock(void) {
    pthread_mutex_lock(&s_lock);
    s_held = false;
    pthread_cond_broadcast(&s_freed);
    pthread_mutex_unlock(&s_lock);
}

static void gate_lock_for_frame(void) {
    pthread_mutex_lock(&s_lock);
    while (s_held || s_publishers)
        pthread_cond_wait(&s_freed, &s_lock);
    s_held = true;
    pthread_mutex_unlock(&s_lock);
}

typedef struct {
    bool (*frame)(void *);
    void *data;
    atomic_bool done;
} FrameLoop;

static void *run_frames(void *data) {
    FrameLoop *loop = data;
    bool more = true;
    while (more && !atomic_load_explicit(&loop->done, memory_order_acquire)) {
        gate_lock_for_frame();
        more = loop->frame(loop->data);
        obs_frame_gate_unlock();
    }
    return NULL;
}

bool obs_run_alongside(void (*work)(void *), void *work_data,
                       bool (*frame)(void *), void *frame_data) {
    FrameLoop loop = {.frame = frame, .data = frame_data};
    pthread_t helper;
    const bool started = pthread_create(&helper, NULL, run_frames, &loop) == 0;
    work(work_data);
    if (started) {
        atomic_store_explicit(&loop.done, true, memory_order_release);
        pthread_join(helper, NULL);
    }
    return started;
}
