#ifndef OBSIDIAN_EDITOR_BUFFER_H
#define OBSIDIAN_EDITOR_BUFFER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define OBS_BUFFER_CAPACITY 4096u
#define OBS_BUFFER_HISTORY_CAPACITY 32u

typedef struct ObsBuffer {
  char text[OBS_BUFFER_CAPACITY];
  char history[OBS_BUFFER_HISTORY_CAPACITY][OBS_BUFFER_CAPACITY];
  char history_draft[OBS_BUFFER_CAPACITY];
  size_t bytes;
  size_t point; /* UTF-8 byte offset at a scalar boundary. */
  size_t mark;
  size_t max_bytes; /* Includes room for the trailing NUL. */
  size_t history_head;
  size_t history_count;
  size_t history_offset;
  bool mark_active;
  bool read_only;
  bool single_line;
  uint64_t revision;
} ObsBuffer;

void obs_buffer_init(ObsBuffer *buffer, size_t max_bytes, bool single_line);
void obs_buffer_clear(ObsBuffer *buffer);
bool obs_buffer_set(ObsBuffer *buffer, const char *text);
bool obs_buffer_insert(ObsBuffer *buffer, uint32_t codepoint);
bool obs_buffer_backspace(ObsBuffer *buffer);
bool obs_buffer_delete(ObsBuffer *buffer);
bool obs_buffer_kill_line(ObsBuffer *buffer);
bool obs_buffer_move_left(ObsBuffer *buffer);
bool obs_buffer_move_right(ObsBuffer *buffer);
void obs_buffer_move_start(ObsBuffer *buffer);
void obs_buffer_move_end(ObsBuffer *buffer);
void obs_buffer_move_line_start(ObsBuffer *buffer);
void obs_buffer_move_line_end(ObsBuffer *buffer);
bool obs_buffer_set_point(ObsBuffer *buffer, size_t byte_offset);
bool obs_buffer_select(ObsBuffer *buffer, size_t anchor, size_t point);
void obs_buffer_clear_selection(ObsBuffer *buffer);
bool obs_buffer_copy(const ObsBuffer *buffer, char *out, size_t capacity);
void obs_buffer_history_add(ObsBuffer *buffer);
bool obs_buffer_history_move(ObsBuffer *buffer, bool older);

#endif
