/* The file of cooked data beside an executable: what was opened while recording
 * can be read back after the loose files are gone, from any home folder. */
#include "baked.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void put(const char *path, const char *text) {
    FILE *f = fopen(path, "wb");
    assert(f && fputs(text, f) >= 0 && fclose(f) == 0);
}

int main(int argc, char **argv) {
    char pack[4096];
    const ssize_t n = readlink("/proc/self/exe", pack, sizeof(pack) - 8);
    assert(n > 0);
    strcpy(pack + n, ".baked");
    if (argc > 1) { /* second run: only the pack is left */
        char text[64] = {0};
        FILE *f = obs_cache_open("/somebody/else/.cache/obsidian/models/b.bin");
        assert(f && fread(text, 1, sizeof(text), f) == 6 && !strcmp(text, "second"));
        assert(fseek(f, 0, SEEK_END) == 0 && ftell(f) == 6);
        assert(fseek(f, 3, SEEK_SET) == 0 && fgetc(f) == 'o');
        fclose(f);
        assert(!obs_cache_open("/x/.cache/obsidian/models/never.bin"));
        assert(!obs_cache_open(NULL));
        return 0;
    }
    char root[] = "/tmp/obsidian-baked-XXXXXX", path[4][256];
    assert(mkdtemp(root));
    snprintf(path[0], 256, "%s/.cache", root);
    snprintf(path[1], 256, "%s/.cache/obsidian", root);
    snprintf(path[2], 256, "%s/.cache/obsidian/a.bin", root);
    snprintf(path[3], 256, "%s/.cache/obsidian/models", root);
    char second[300];
    snprintf(second, sizeof(second), "%s/b.bin", path[3]);
    assert(!mkdir(path[0], 0700) && !mkdir(path[1], 0700) && !mkdir(path[3], 0700));
    put(path[2], "first");
    put(second, "second");

    fclose(obs_cache_open(path[2])); /* not recorded yet */
    obs_bake_record();
    fclose(obs_cache_open(second));
    fclose(obs_cache_open(second)); /* once is enough */
    fclose(obs_cache_open(path[2]));
    assert(obs_bake_write(pack));
    assert(!unlink(path[2]) && !unlink(second) && !rmdir(path[3]) && !rmdir(path[1]) &&
           !rmdir(path[0]) && !rmdir(root));

    char command[4200];
    snprintf(command, sizeof(command), "'%s' again", argv[0]);
    assert(system(command) == 0);
    /* A cut-off pack is ignored as a whole. */
    struct stat info;
    assert(!stat(pack, &info) && !truncate(pack, info.st_size - 1));
    FILE *none = obs_cache_open("/x/.cache/obsidian/models/b.bin");
    assert(!none);
    assert(!unlink(pack));
    puts("baked: PASS");
    return 0;
}
