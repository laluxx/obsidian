/// repl_model.c — Deterministic, bounded, UTF-8 REPL input and transcript
#include "repl_model.h"
#include <string.h>

void obs_repl_model_init(ObsReplModel *m) {
  if (m) {
    memset(m, 0, sizeof(*m));
    obs_buffer_init(&m->input, OBS_REPL_SOURCE_CAP, false);
  }
}

bool obs_repl_model_insert(ObsReplModel *m, uint32_t codepoint) {
  if (!m || m->has_pending || m->executing)
    return false;
  if (codepoint < 0x20 && codepoint != '\n' && codepoint != '\t')
    return false;
  if (!obs_buffer_insert(&m->input, codepoint))
    return false;
  return true;
}

bool obs_repl_model_backspace(ObsReplModel *m) {
  return m && !m->has_pending && !m->executing &&
         obs_buffer_backspace(&m->input);
}

bool obs_repl_model_delete(ObsReplModel *m) {
  return m && !m->has_pending && !m->executing && obs_buffer_delete(&m->input);
}

bool obs_repl_model_move_left(ObsReplModel *m) {
  return m && !m->has_pending && !m->executing &&
         obs_buffer_move_left(&m->input);
}

bool obs_repl_model_move_right(ObsReplModel *m) {
  return m && !m->has_pending && !m->executing &&
         obs_buffer_move_right(&m->input);
}

void obs_repl_model_move_start(ObsReplModel *m) {
  if (m && !m->has_pending && !m->executing)
    obs_buffer_move_start(&m->input);
}

void obs_repl_model_move_end(ObsReplModel *m) {
  if (m && !m->has_pending && !m->executing)
    obs_buffer_move_end(&m->input);
}

/// Fixed-memory transcript
void obs_repl_model_line(ObsReplModel *m, ObsReplTone tone,
                         const char *message) {
  if (!m || !message)
    return;
  ObsReplLine *line = &m->lines[m->head];
  size_t len = strlen(message);
  if (len >= sizeof(line->text))
    len = sizeof(line->text) - 1;
  /* Never truncate a UTF-8 scalar in the transcript. */
  while (len && ((unsigned char)message[len] & 0xc0u) == 0x80u)
    --len;
  memcpy(line->text, message, len);
  line->text[len] = '\0';
  line->tone = tone;
  m->head = (m->head + 1u) % OBS_REPL_SCROLLBACK;
  if (m->count < OBS_REPL_SCROLLBACK)
    ++m->count;
}

const ObsReplLine *obs_repl_model_recent(const ObsReplModel *m, size_t offset) {
  if (!m || offset >= m->count)
    return NULL;
  size_t index =
      (m->head + OBS_REPL_SCROLLBACK - 1u - offset) % OBS_REPL_SCROLLBACK;
  return &m->lines[index];
}

/// Command submission and history
bool obs_repl_model_submit(ObsReplModel *m) {
  if (!m || m->has_pending || m->executing || !m->input.bytes)
    return false;
  memcpy(m->pending, m->input.text, m->input.bytes + 1);
  m->has_pending = true;
  ++m->submissions;
  obs_repl_model_line(m, OBS_REPL_COMMAND, m->input.text);
  obs_buffer_history_add(&m->input);
  obs_buffer_clear(&m->input);
  return true;
}

bool obs_repl_model_begin(ObsReplModel *m) {
  if (!m || !m->has_pending || m->executing)
    return false;
  m->executing = true;
  return true;
}

void obs_repl_model_finish(ObsReplModel *m, bool success) {
  if (!m || !m->executing)
    return;
  ++m->completed;
  if (!success)
    ++m->rejected;
  m->pending[0] = '\0';
  m->has_pending = false;
  m->executing = false;
}

bool obs_repl_model_history(ObsReplModel *m, bool older) {
  return m && !m->has_pending && !m->executing &&
         obs_buffer_history_move(&m->input, older);
}
