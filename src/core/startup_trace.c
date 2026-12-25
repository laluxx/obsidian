/// startup_trace — where the time before the first frame goes
#include "startup_trace.h"
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static uint64_t clock_ns(clockid_t id) {
    struct timespec t;
    clock_gettime(id, &t);
    return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
}

void obs_startup_mark(const char *phase) {
    static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    static int enabled = -1;
    static uint64_t first, last;
    pthread_mutex_lock(&lock);
    if (enabled < 0) {
        const char *setting = getenv("OBSIDIAN_STARTUP_TRACE");
        enabled = setting && !strcmp(setting, "1");
    }
    if (enabled) {
        const uint64_t now = clock_ns(CLOCK_MONOTONIC);
        if (!first)
            first = last = now;
        fprintf(stderr, "[startup] %8.1f ms %+8.1f  %s\n",
                (double)(now - first) / 1e6, (double)(now - last) / 1e6, phase);
        last = now;
    }
    pthread_mutex_unlock(&lock);
}
