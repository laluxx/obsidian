/// baked.c — cooked data shipped beside the executable
#include "baked.h"
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

/// Layout
/* [blob, padded to 64]...[BakedEntry]...[BakedTrailer]. Offsets count from the
 * start of the file. Native byte order: it stays beside the binary it was made
 * for. */
enum { BAKED_NAME = 240, BAKED_ALIGN = 64 };

typedef struct {
    char name[BAKED_NAME];
    uint64_t offset, size;
} BakedEntry;

typedef struct {
    uint64_t index, count;
    char magic[8];
} BakedTrailer;

static const char baked_magic[8] = {'O', 'B', 'S', 'B', 'A', 'K', 'E', '1'};

static bool read_trailer(int fd, uint64_t size, BakedTrailer *out) {
    BakedTrailer t;
    if (size < sizeof(t) ||
        pread(fd, &t, sizeof(t), (off_t)(size - sizeof(t))) != (ssize_t)sizeof(t) ||
        memcmp(t.magic, baked_magic, sizeof(baked_magic)) != 0)
        return false;
    const uint64_t end = size - sizeof(t);
    if (t.index > end || t.index % BAKED_ALIGN ||
        (end - t.index) / sizeof(BakedEntry) != t.count ||
        (end - t.index) % sizeof(BakedEntry))
        return false;
    *out = t;
    return true;
}

/// Reading
static struct {
    pthread_once_t once;
    const unsigned char *bytes;
    const BakedEntry *entries;
    uint64_t count, index;
} baked = {.once = PTHREAD_ONCE_INIT};

static void map_companion(void) {
    char path[4096];
    const ssize_t length = readlink("/proc/self/exe", path, sizeof(path) - 7);
    if (length <= 0 || (size_t)length >= sizeof(path) - 7)
        return;
    memcpy(path + length, ".baked", 7);
    const int fd = open(path, O_RDONLY | O_CLOEXEC);
    struct stat info;
    BakedTrailer t;
    if (fd < 0)
        return;
    if (fstat(fd, &info) == 0 && info.st_size > 0 &&
        read_trailer(fd, (uint64_t)info.st_size, &t)) {
        void *map = mmap(NULL, (size_t)info.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
        if (map != MAP_FAILED) {
            baked.bytes = map;
            baked.entries = (const BakedEntry *)(const void *)(baked.bytes + t.index);
            baked.count = t.count;
            baked.index = t.index;
        }
    }
    close(fd);
}

const char *obs_cache_key(const char *path) {
    static const char home[] = ".cache/obsidian/";
    const char *found = path ? strstr(path, home) : NULL;
    return found ? found + sizeof(home) - 1 : path;
}

static FILE *open_baked(const char *path) {
    pthread_once(&baked.once, map_companion);
    const char *key = obs_cache_key(path);
    for (uint64_t i = 0; i < baked.count; ++i) {
        const BakedEntry *e = &baked.entries[i];
        if (strncmp(e->name, key, BAKED_NAME) != 0)
            continue;
        if (!e->size || e->offset > baked.index || e->size > baked.index - e->offset)
            return NULL;
        /* Read-only: "rb" never writes through the pointer. */
        return fmemopen((void *)(uintptr_t)(baked.bytes + e->offset), (size_t)e->size,
                        "rb");
    }
    return NULL;
}

/// Recording
static struct {
    pthread_mutex_t lock;
    bool on;
    char **paths;
    size_t count, capacity;
} record = {.lock = PTHREAD_MUTEX_INITIALIZER};

void obs_bake_record(void) {
    pthread_mutex_lock(&record.lock);
    record.on = true;
    pthread_mutex_unlock(&record.lock);
}

static void note(const char *path) {
    pthread_mutex_lock(&record.lock);
    bool known = !record.on;
    for (size_t i = 0; !known && i < record.count; ++i)
        known = strcmp(record.paths[i], path) == 0;
    if (!known && record.count == record.capacity) {
        const size_t capacity = record.capacity ? record.capacity * 2 : 64;
        char **grown = realloc(record.paths, capacity * sizeof(*grown));
        if (grown) {
            record.paths = grown;
            record.capacity = capacity;
        }
    }
    if (!known && record.count < record.capacity) {
        char *copy = strdup(path);
        if (copy)
            record.paths[record.count++] = copy;
    }
    pthread_mutex_unlock(&record.lock);
}

FILE *obs_cache_open(const char *path) {
    if (!path)
        return NULL;
    FILE *loose = fopen(path, "rb");
    if (loose)
        note(path);
    return loose ? loose : open_baked(path);
}

/// Writing
static bool copy_bytes(int from, int to, uint64_t size) {
    static unsigned char block[1 << 20];
    while (size) {
        const ssize_t n = read(from, block, size < sizeof(block) ? size : sizeof(block));
        if (n <= 0)
            return false;
        for (ssize_t done = 0; done < n;) {
            const ssize_t put = write(to, block + done, (size_t)(n - done));
            if (put <= 0)
                return false;
            done += put;
        }
        size -= (uint64_t)n;
    }
    return true;
}

static bool pad(int fd, uint64_t *at) {
    static const char zero[BAKED_ALIGN];
    const size_t n = (BAKED_ALIGN - *at % BAKED_ALIGN) % BAKED_ALIGN;
    *at += n;
    return write(fd, zero, n) == (ssize_t)n;
}

bool obs_bake_write(const char *destination) {
    char partial[4096];
    const int length = snprintf(partial, sizeof(partial), "%s.part", destination);
    if (length < 0 || (size_t)length >= sizeof(partial))
        return false;
    const int out = open(partial, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    BakedEntry *entries = calloc(record.count + 1, sizeof(*entries));
    BakedTrailer t = {0};
    memcpy(t.magic, baked_magic, sizeof(t.magic));
    uint64_t at = 0;
    bool ok = out >= 0 && entries;
    for (size_t i = 0; ok && i < record.count; ++i) {
        BakedEntry *e = &entries[t.count];
        const char *key = obs_cache_key(record.paths[i]);
        const int file = open(record.paths[i], O_RDONLY | O_CLOEXEC);
        struct stat blob;
        ok = pad(out, &at) && file >= 0 && fstat(file, &blob) == 0 &&
             strlen(key) < sizeof(e->name) &&
             copy_bytes(file, out, (uint64_t)blob.st_size);
        if (ok) {
            strcpy(e->name, key);
            e->offset = at;
            e->size = (uint64_t)blob.st_size;
            at += e->size;
            ++t.count;
        } else {
            fprintf(stderr, "[BAKE] cannot add %s\n", record.paths[i]);
        }
        if (file >= 0)
            close(file);
    }
    ok = ok && t.count && pad(out, &at);
    t.index = at;
    const size_t index_size = (size_t)t.count * sizeof(*entries);
    ok = ok && write(out, entries, index_size) == (ssize_t)index_size &&
         write(out, &t, sizeof(t)) == (ssize_t)sizeof(t);
    if (out >= 0)
        ok = close(out) == 0 && ok;
    free(entries);
    if (!ok || rename(partial, destination) != 0) {
        (void)unlink(partial);
        return false;
    }
    printf("[BAKE] %llu files, %.0f MB in %s\n", (unsigned long long)t.count,
           (double)at / 1e6, destination);
    return true;
}
