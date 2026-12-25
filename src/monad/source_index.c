/// source_index — where every Monad definition is written, and who uses it
#include "source_index.h"
#include "atomic_file.h"
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

/// Reading forms

typedef enum { WORD, STRING, OPEN, CLOSE, END } Kind;

static bool in_word(char c) {
  return (unsigned char)c > ' ' && !strchr("()[]\"';`,", c);
}

/* The next piece from *at; remarks and quotes are passed over. */
static Kind next(const char *text, size_t *at, size_t *start) {
  size_t i = *at;
  for (;; ++i) {
    if (text[i] == ';')
      while (text[i] && text[i] != '\n')
        ++i;
    if (!text[i] || strchr("()[]\"", text[i]) || in_word(text[i]))
      break;
  }
  *start = i;
  Kind kind = END;
  if (text[i] == '(' || text[i] == '[')
    kind = OPEN, ++i;
  else if (text[i] == ')' || text[i] == ']')
    kind = CLOSE, ++i;
  else if (text[i] == '"') {
    kind = STRING;
    for (++i; text[i] && text[i] != '"'; ++i)
      if (text[i] == '\\' && text[i + 1])
        ++i;
    if (!text[i])
      kind = END; /* never closed */
    else
      ++i;
  } else if (text[i]) {
    kind = WORD;
    while (in_word(text[i]))
      ++i;
  }
  *at = i;
  return kind;
}

ObsFormState obs_source_form_state(const char *text) {
  size_t at = 0, start = 0, depth = 0, forms = 0;
  for (;;) {
    const Kind kind = next(text, &at, &start);
    if (kind == END) {
      if (depth || text[start])
        return OBS_FORM_OPEN;
      return forms == 0 ? OBS_FORM_EMPTY
             : forms == 1 ? OBS_FORM_WHOLE
                          : OBS_FORM_EXTRA;
    }
    if (kind == CLOSE) {
      if (!depth)
        return OBS_FORM_EXTRA;
      --depth;
    } else {
      forms += depth == 0;
      depth += kind == OPEN;
    }
  }
}

bool obs_source_form_name(const char *text, char *out, size_t capacity,
                          bool *procedure) {
  size_t at = 0, start = 0;
  *procedure = false;
  if (next(text, &at, &start) != OPEN || next(text, &at, &start) != WORD)
    return false;
  if (at - start == 6 && memcmp(text + start, "define", 6) == 0) {
    Kind kind = next(text, &at, &start);
    if (kind == OPEN) {
      *procedure = true;
      kind = next(text, &at, &start);
    }
    if (kind != WORD)
      return false;
  }
  if (at - start >= capacity)
    return false;
  memcpy(out, text + start, at - start);
  out[at - start] = '\0';
  return true;
}

bool obs_source_find_string(const char *text, const char *literal,
                            size_t *start, size_t *end) {
  const size_t length = strlen(literal);
  size_t at = 0, from = 0;
  for (Kind kind; (kind = next(text, &at, &from)) != END;)
    if (kind == STRING && at - from == length + 2 &&
        memcmp(text + from + 1, literal, length) == 0) {
      *start = from;
      *end = at;
      return true;
    }
  return false;
}

/// Index

struct ObsSourceIndex {
  ObsDefinition *items;
  size_t count, capacity;
  char **paths;
  size_t path_count;
  uint32_t *slots; /* 1 + the last definition of that name */
  size_t slot_count;
};

static uint32_t *slot(const ObsSourceIndex *index, const char *name,
                      size_t length) {
  uint64_t h = 14695981039346656037ull;
  for (size_t i = 0; i < length; ++i)
    h = (h ^ (unsigned char)name[i]) * 1099511628211ull;
  for (size_t i = h & (index->slot_count - 1);;
       i = (i + 1) & (index->slot_count - 1)) {
    uint32_t *at = &index->slots[i];
    if (!*at)
      return at;
    const char *other = index->items[*at - 1].name;
    if (strncmp(other, name, length) == 0 && !other[length])
      return at;
  }
}

static char *read_file(const char *path) {
  FILE *file = fopen(path, "rb");
  if (!file)
    return NULL;
  char *text = NULL;
  long size = 0;
  if (fseek(file, 0, SEEK_END) == 0 && (size = ftell(file)) >= 0) {
    rewind(file);
    text = malloc((size_t)size + 1);
    if (text)
      text[fread(text, 1, (size_t)size, file)] = '\0';
  }
  fclose(file);
  return text;
}

static bool add(ObsSourceIndex *index, ObsDefinition definition) {
  if (index->count == index->capacity) {
    const size_t more = index->capacity ? index->capacity * 2 : 512;
    ObsDefinition *items = realloc(index->items, more * sizeof(*items));
    if (!items)
      return false;
    index->items = items;
    index->capacity = more;
  }
  index->items[index->count++] = definition;
  return true;
}

static void read_forms(ObsSourceIndex *index, const char *path,
                       const char *text) {
  size_t at = 0, start = 0, begin = 0, depth = 0, line = 1, counted = 0;
  for (Kind kind; (kind = next(text, &at, &start)) != END;) {
    if (kind == OPEN && depth++ == 0)
      begin = start;
    if (kind != CLOSE || !depth || --depth)
      continue;
    for (; counted < begin; ++counted)
      line += text[counted] == '\n';
    ObsDefinition d = {.path = path, .start = begin, .line = line};
    char name[128];
    d.text = strndup(text + begin, at - begin);
    if (!d.text)
      return;
    const bool named =
        obs_source_form_name(d.text, name, sizeof(name), &d.procedure);
    const size_t length = named ? strlen(name) : 0;
    /* Of what is not a definition only the settings are worth finding. */
    const bool define = strncmp(d.text, "(define", 7) == 0 && d.text[7] == ' ';
    if (!named || (!define && (length < 5 || strcmp(name + length - 5, "-set!"))) ||
        !(d.name = strdup(name)) || !add(index, d)) {
      free(d.name);
      free(d.text);
    }
  }
}

static void link_uses(ObsSourceIndex *index) {
  size_t *found = malloc((index->count + 1) * sizeof(*found));
  uint32_t *seen = calloc(index->count + 1, sizeof(*seen));
  for (size_t i = 0; found && seen && i < index->count; ++i) {
    ObsDefinition *d = &index->items[i];
    size_t at = 0, start = 0, count = 0;
    for (Kind kind; (kind = next(d->text, &at, &start)) != END;) {
      if (kind != WORD)
        continue;
      const uint32_t other = *slot(index, d->text + start, at - start);
      if (!other || other - 1 == i || seen[other - 1] == i + 1)
        continue;
      seen[other - 1] = (uint32_t)i + 1;
      found[count++] = other - 1;
    }
    d->uses = count ? malloc(count * sizeof(*found)) : NULL;
    if (d->uses) {
      memcpy(d->uses, found, count * sizeof(*found));
      d->use_count = count;
    }
  }
  free(found);
  free(seen);
}

ObsSourceIndex *obs_source_index_open(const char *const *paths, size_t count) {
  ObsSourceIndex *index = calloc(1, sizeof(*index));
  if (!index || !(index->paths = calloc(count + 1, sizeof(char *)))) {
    free(index);
    return NULL;
  }
  for (size_t i = 0; i < count; ++i) {
    char *text = paths[i] ? read_file(paths[i]) : NULL;
    char *path = text ? strdup(paths[i]) : NULL;
    if (path) {
      index->paths[index->path_count++] = path;
      read_forms(index, path, text);
    }
    free(text);
  }
  index->slot_count = 64;
  while (index->slot_count < index->count * 2 + 2)
    index->slot_count *= 2;
  index->slots = calloc(index->slot_count, sizeof(*index->slots));
  if (!index->slots) {
    obs_source_index_free(index);
    return NULL;
  }
  for (size_t i = 0; i < index->count; ++i)
    *slot(index, index->items[i].name, strlen(index->items[i].name)) =
        (uint32_t)i + 1;
  link_uses(index);
  return index;
}

void obs_source_index_free(ObsSourceIndex *index) {
  if (!index)
    return;
  for (size_t i = 0; i < index->count; ++i) {
    free(index->items[i].name);
    free(index->items[i].text);
    free(index->items[i].uses);
  }
  for (size_t i = 0; i < index->path_count; ++i)
    free(index->paths[i]);
  free(index->paths);
  free(index->items);
  free(index->slots);
  free(index);
}

size_t obs_source_index_count(const ObsSourceIndex *index) {
  return index ? index->count : 0;
}
const ObsDefinition *obs_source_index_at(const ObsSourceIndex *index,
                                         size_t i) {
  return index && i < index->count ? &index->items[i] : NULL;
}
const ObsDefinition *obs_source_index_find(const ObsSourceIndex *index,
                                           const char *name) {
  const uint32_t at =
      index && name && *name ? *slot(index, name, strlen(name)) : 0;
  return at ? &index->items[at - 1] : NULL;
}

/// Walking

size_t obs_source_index_trace(const ObsSourceIndex *index, const char *root,
                              const char *literal, const ObsDefinition **out,
                              size_t capacity) {
  const ObsDefinition *first = obs_source_index_find(index, root);
  if (!first || !capacity)
    return 0;
  size_t *queue = malloc(index->count * sizeof(*queue));
  size_t *from = malloc(index->count * sizeof(*from));
  size_t length = 0;
  if (queue && from) {
    for (size_t i = 0; i < index->count; ++i)
      from[i] = SIZE_MAX;
    size_t head = 0, tail = 0;
    queue[tail++] = (size_t)(first - index->items);
    from[queue[0]] = queue[0];
    while (head < tail) {
      const size_t at = queue[head++];
      const ObsDefinition *d = &index->items[at];
      size_t start, end;
      if (obs_source_find_string(d->text, literal, &start, &end)) {
        for (size_t i = at;; i = from[i]) {
          ++length;
          if (from[i] == i)
            break;
        }
        size_t place = length;
        for (size_t i = at;; i = from[i]) {
          if (--place < capacity)
            out[place] = &index->items[i];
          if (from[i] == i)
            break;
        }
        if (length > capacity)
          length = capacity;
        break;
      }
      for (size_t i = 0; i < d->use_count; ++i)
        if (from[d->uses[i]] == SIZE_MAX) {
          from[d->uses[i]] = at;
          queue[tail++] = d->uses[i];
        }
    }
  }
  free(queue);
  free(from);
  return length;
}

size_t obs_source_index_users(const ObsSourceIndex *index, const char *name,
                              const ObsDefinition **out, size_t capacity) {
  const ObsDefinition *target = obs_source_index_find(index, name);
  bool *reach = target ? calloc(index->count, 1) : NULL;
  if (!reach)
    return 0;
  reach[target - index->items] = true;
  /* Mostly one pass, since things are defined before they are used. */
  for (bool more = true; more;) {
    more = false;
    for (size_t i = 0; i < index->count; ++i)
      for (size_t u = 0; !reach[i] && u < index->items[i].use_count; ++u)
        if (index->items[i].procedure && reach[index->items[i].uses[u]])
          more = reach[i] = true;
  }
  size_t count = 0;
  for (size_t i = 0; i < index->count && count < capacity; ++i)
    if (reach[i] && &index->items[i] != target &&
        obs_source_index_find(index, index->items[i].name) == &index->items[i])
      out[count++] = &index->items[i];
  free(reach);
  return count;
}

/// Writing

const char *obs_source_replace(const ObsDefinition *definition,
                               const char *text) {
  /* What a link points at is replaced, not the link. */
  char path[PATH_MAX];
  struct stat info;
  if (!realpath(definition->path, path) || stat(path, &info) != 0)
    return "The file is gone";
  char *old = read_file(path);
  if (!old)
    return "The file cannot be read";
  const size_t length = strlen(definition->text), size = strlen(old);
  const char *trouble = NULL;
  if ((off_t)size != info.st_size || definition->start + length > size ||
      memcmp(old + definition->start, definition->text, length) != 0)
    trouble = "The file has changed since; nothing was written";
  const size_t new_length = strlen(text);
  char *whole = trouble ? NULL : malloc(size - length + new_length + 1);
  if (!trouble && !whole)
    trouble = "Out of memory";
  if (whole) {
    memcpy(whole, old, definition->start);
    memcpy(whole + definition->start, text, new_length);
    memcpy(whole + definition->start + new_length,
           old + definition->start + length,
           size - definition->start - length);
    if (!obs_atomic_write_bytes(path, whole, size - length + new_length))
      trouble = "The file cannot be written";
    else
      (void)chmod(path, info.st_mode & 07777);
  }
  free(whole);
  free(old);
  return trouble;
}
