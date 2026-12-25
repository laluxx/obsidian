/// source_index — definitions are found, traced, and put back where they were
#include "source_index.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void put(const char *path, const char *text) {
  FILE *f = fopen(path, "wb");
  assert(f && fwrite(text, 1, strlen(text), f) == strlen(text) && !fclose(f));
}
static char *get(const char *path) {
  static char text[4096];
  FILE *f = fopen(path, "rb");
  assert(f);
  text[fread(text, 1, sizeof(text) - 1, f)] = '\0';
  fclose(f);
  return text;
}

int main(void) {
  char a[] = "/tmp/obs-source-a-XXXXXX", b[] = "/tmp/obs-source-b-XXXXXX";
  close(mkstemp(a));
  close(mkstemp(b));
  put(a, ";; not (a form \"\n"
         "(define speed 1.0)\n"
         "(define (leaf) ; says \"no\"\n  (row \"Speed (m)\" speed))\n\n"
         "(define (section)\n  (leaf))\n"
         "(define (panel name)\n  (section) (panel name))\n"
         "(define (other) \"Speed (m)\")\n"
         "(toolbar-set! (list \"Speed (m)\"))\n"
         "(define-key map \"x\" other)\n");
  put(b, "(define (other)\n  \"later\")\n");
  chmod(a, 0644);
  ObsSourceIndex *index =
      obs_source_index_open((const char *[]){a, "/nowhere", b}, 3);
  assert(index && obs_source_index_count(index) == 7);

  const ObsDefinition *leaf = obs_source_index_find(index, "leaf");
  assert(leaf && leaf->procedure && leaf->line == 3 && !strcmp(leaf->path, a));
  assert(!obs_source_index_find(index, "speed")->procedure);
  assert(obs_source_index_find(index, "toolbar-set!"));
  assert(!obs_source_index_find(index, "define-key"));
  assert(!obs_source_index_find(index, "lea") && !obs_source_index_find(index, ""));
  assert(!strcmp(obs_source_index_find(index, "other")->path, b)); /* later wins */

  const ObsDefinition *way[8];
  assert(obs_source_index_trace(index, "panel", "Speed (m)", way, 8) == 3);
  assert(!strcmp(way[0]->name, "panel") && !strcmp(way[1]->name, "section") &&
         way[2] == leaf);
  assert(obs_source_index_trace(index, "panel", "no", way, 8) == 0); /* remark */
  assert(obs_source_index_trace(index, "missing", "Speed (m)", way, 8) == 0);

  /* Running these again in order rebinds every caller, itself not included. */
  assert(obs_source_index_users(index, "speed", way, 8) == 3 && way[0] == leaf);
  assert(obs_source_index_users(index, "leaf", way, 8) == 2);
  assert(obs_source_index_users(index, "panel", way, 8) == 0);

  assert(obs_source_form_state("(a (b \")\") ; (\n)") == OBS_FORM_WHOLE);
  assert(obs_source_form_state("(a \"") == OBS_FORM_OPEN);
  assert(obs_source_form_state("(a (b)") == OBS_FORM_OPEN);
  assert(obs_source_form_state("(a))") == OBS_FORM_EXTRA);
  assert(obs_source_form_state("(a) (b)") == OBS_FORM_EXTRA);
  assert(obs_source_form_state(" ; nothing\n") == OBS_FORM_EMPTY);

  /* Saving touches that form alone, and keeps the file's permissions. */
  assert(!obs_source_replace(leaf, "(define (leaf) 1)"));
  assert(strstr(get(a), "(define speed 1.0)\n(define (leaf) 1)\n\n(define (section)"));
  struct stat info;
  assert(!stat(a, &info) && (info.st_mode & 0777) == 0644);
  assert(obs_source_replace(leaf, "(again)")); /* the file is no longer that */
  assert(!strstr(get(a), "(again)"));

  obs_source_index_free(index);
  unlink(a);
  unlink(b);
  puts("PASS source index");
}
