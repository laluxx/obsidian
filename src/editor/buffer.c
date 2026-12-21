#include "buffer.h"

#include <string.h>

static size_t scalar_width_at(const char *text, size_t bytes, size_t offset) {
  if (!text || offset >= bytes)
    return 0;
  const unsigned char lead = (unsigned char)text[offset];
  size_t width = lead < 0x80             ? 1
                 : (lead & 0xe0) == 0xc0 ? 2
                 : (lead & 0xf0) == 0xe0 ? 3
                 : (lead & 0xf8) == 0xf0 ? 4
                                         : 1;
  if (width > bytes - offset)
    return 1;
  for (size_t i = 1; i < width; ++i)
    if (((unsigned char)text[offset + i] & 0xc0) != 0x80)
      return 1;
  return width;
}

static size_t previous_scalar(const char *text, size_t point) {
  if (!text || point == 0)
    return 0;
  size_t start = point - 1;
  while (start > 0 && ((unsigned char)text[start] & 0xc0) == 0x80)
    --start;
  return start;
}

static bool single_line_text_valid(const char *text, size_t bytes) {
  for (size_t i = 0; i < bytes; ++i) {
    const unsigned char byte = (unsigned char)text[i];
    if (byte < 0x20 || byte == 0x7f)
      return false;
  }
  return true;
}

void obs_buffer_init(ObsBuffer *buffer, size_t max_bytes, bool single_line) {
  if (!buffer)
    return;
  memset(buffer, 0, sizeof(*buffer));
  buffer->max_bytes = max_bytes == 0 || max_bytes > OBS_BUFFER_CAPACITY
                          ? OBS_BUFFER_CAPACITY
                          : max_bytes;
  buffer->single_line = single_line;
}

void obs_buffer_clear(ObsBuffer *buffer) {
  if (!buffer || buffer->read_only)
    return;
  buffer->text[0] = '\0';
  buffer->bytes = 0;
  buffer->point = 0;
  buffer->mark = 0;
  buffer->mark_active = false;
  buffer->history_offset = 0;
  buffer->history_draft[0] = '\0';
  ++buffer->revision;
}

bool obs_buffer_set(ObsBuffer *buffer, const char *text) {
  if (!buffer || buffer->read_only)
    return false;
  if (!text)
    text = "";
  size_t length = 0;
  while (length < buffer->max_bytes && text[length])
    ++length;
  if (length >= buffer->max_bytes)
    return false;
  if (buffer->single_line && !single_line_text_valid(text, length))
    return false;
  memcpy(buffer->text, text, length);
  buffer->text[length] = '\0';
  buffer->bytes = length;
  buffer->point = length;
  buffer->mark = length;
  buffer->mark_active = false;
  buffer->history_offset = 0;
  memcpy(buffer->history_draft, buffer->text, length + 1);
  ++buffer->revision;
  return true;
}

bool obs_buffer_insert(ObsBuffer *buffer, uint32_t codepoint) {
  if (!buffer || buffer->read_only || codepoint == 0 || codepoint > 0x10ffff ||
      (codepoint >= 0xd800 && codepoint <= 0xdfff) ||
      (buffer->single_line && codepoint < 0x20))
    return false;
  char encoded[4];
  size_t width;
  if (codepoint < 0x80) {
    encoded[0] = (char)codepoint;
    width = 1;
  } else if (codepoint < 0x800) {
    encoded[0] = (char)(0xc0 | (codepoint >> 6));
    encoded[1] = (char)(0x80 | (codepoint & 0x3f));
    width = 2;
  } else if (codepoint < 0x10000) {
    encoded[0] = (char)(0xe0 | (codepoint >> 12));
    encoded[1] = (char)(0x80 | ((codepoint >> 6) & 0x3f));
    encoded[2] = (char)(0x80 | (codepoint & 0x3f));
    width = 3;
  } else {
    encoded[0] = (char)(0xf0 | (codepoint >> 18));
    encoded[1] = (char)(0x80 | ((codepoint >> 12) & 0x3f));
    encoded[2] = (char)(0x80 | ((codepoint >> 6) & 0x3f));
    encoded[3] = (char)(0x80 | (codepoint & 0x3f));
    width = 4;
  }
  const size_t selection_start =
      buffer->mark_active && buffer->mark < buffer->point ? buffer->mark
                                                          : buffer->point;
  const size_t selection_end =
      buffer->mark_active && buffer->mark > buffer->point ? buffer->mark
                                                          : buffer->point;
  const size_t removed = selection_end - selection_start;
  if (width >= buffer->max_bytes - (buffer->bytes - removed))
    return false;
  memmove(buffer->text + selection_start + width, buffer->text + selection_end,
          buffer->bytes - selection_end + 1);
  memcpy(buffer->text + selection_start, encoded, width);
  buffer->point = selection_start + width;
  buffer->bytes = buffer->bytes - removed + width;
  buffer->mark_active = false;
  if (buffer->history_offset) {
    buffer->history_offset = 0;
    memcpy(buffer->history_draft, buffer->text, buffer->bytes + 1);
  }
  ++buffer->revision;
  return true;
}

static bool delete_selection(ObsBuffer *buffer) {
  if (!buffer || !buffer->mark_active || buffer->mark == buffer->point)
    return false;
  const size_t start =
      buffer->mark < buffer->point ? buffer->mark : buffer->point;
  const size_t end =
      buffer->mark > buffer->point ? buffer->mark : buffer->point;
  memmove(buffer->text + start, buffer->text + end, buffer->bytes - end + 1);
  buffer->bytes -= end - start;
  buffer->point = start;
  buffer->mark = start;
  buffer->mark_active = false;
  if (buffer->history_offset) {
    buffer->history_offset = 0;
    memcpy(buffer->history_draft, buffer->text, buffer->bytes + 1);
  }
  ++buffer->revision;
  return true;
}

bool obs_buffer_backspace(ObsBuffer *buffer) {
  if (!buffer || buffer->read_only)
    return false;
  if (delete_selection(buffer))
    return true;
  if (buffer->point == 0)
    return false;
  const size_t start = previous_scalar(buffer->text, buffer->point);
  const size_t width = buffer->point - start;
  memmove(buffer->text + start, buffer->text + buffer->point,
          buffer->bytes - buffer->point + 1);
  buffer->bytes -= width;
  buffer->point = start;
  buffer->mark_active = false;
  if (buffer->history_offset) {
    buffer->history_offset = 0;
    memcpy(buffer->history_draft, buffer->text, buffer->bytes + 1);
  }
  ++buffer->revision;
  return true;
}

bool obs_buffer_delete(ObsBuffer *buffer) {
  if (!buffer || buffer->read_only)
    return false;
  if (delete_selection(buffer))
    return true;
  if (buffer->point >= buffer->bytes)
    return false;
  const size_t width =
      scalar_width_at(buffer->text, buffer->bytes, buffer->point);
  memmove(buffer->text + buffer->point, buffer->text + buffer->point + width,
          buffer->bytes - buffer->point - width + 1);
  buffer->bytes -= width;
  buffer->mark_active = false;
  ++buffer->revision;
  return true;
}

bool obs_buffer_kill_line(ObsBuffer *buffer) {
  if (!buffer || buffer->read_only || buffer->point >= buffer->bytes)
    return false;
  size_t end = buffer->point;
  while (end < buffer->bytes && buffer->text[end] != '\n')
    end += scalar_width_at(buffer->text, buffer->bytes, end);
  if (end == buffer->point)
    return false;
  memmove(buffer->text + buffer->point, buffer->text + end,
          buffer->bytes - end + 1);
  buffer->bytes -= end - buffer->point;
  buffer->mark_active = false;
  ++buffer->revision;
  return true;
}

bool obs_buffer_move_left(ObsBuffer *buffer) {
  if (!buffer)
    return false;
  if (buffer->mark_active && buffer->mark != buffer->point) {
    buffer->point = buffer->mark < buffer->point ? buffer->mark : buffer->point;
    buffer->mark_active = false;
    return true;
  }
  if (buffer->point == 0)
    return false;
  buffer->point = previous_scalar(buffer->text, buffer->point);
  buffer->mark_active = false;
  return true;
}

bool obs_buffer_move_right(ObsBuffer *buffer) {
  if (!buffer)
    return false;
  if (buffer->mark_active && buffer->mark != buffer->point) {
    buffer->point = buffer->mark > buffer->point ? buffer->mark : buffer->point;
    buffer->mark_active = false;
    return true;
  }
  if (buffer->point >= buffer->bytes)
    return false;
  buffer->point += scalar_width_at(buffer->text, buffer->bytes, buffer->point);
  buffer->mark_active = false;
  return true;
}

void obs_buffer_move_start(ObsBuffer *buffer) {
  if (buffer) {
    buffer->point = 0;
    buffer->mark_active = false;
  }
}

void obs_buffer_move_end(ObsBuffer *buffer) {
  if (buffer) {
    buffer->point = buffer->bytes;
    buffer->mark_active = false;
  }
}

void obs_buffer_move_line_start(ObsBuffer *buffer) {
  if (!buffer)
    return;
  while (buffer->point > 0 && buffer->text[buffer->point - 1] != '\n')
    --buffer->point;
  buffer->mark_active = false;
}

void obs_buffer_move_line_end(ObsBuffer *buffer) {
  if (!buffer)
    return;
  while (buffer->point < buffer->bytes && buffer->text[buffer->point] != '\n')
    buffer->point +=
        scalar_width_at(buffer->text, buffer->bytes, buffer->point);
  buffer->mark_active = false;
}

bool obs_buffer_set_point(ObsBuffer *buffer, size_t byte_offset) {
  if (!buffer || byte_offset > buffer->bytes)
    return false;
  if (byte_offset < buffer->bytes &&
      ((unsigned char)buffer->text[byte_offset] & 0xc0) == 0x80)
    return false;
  buffer->point = byte_offset;
  return true;
}

bool obs_buffer_select(ObsBuffer *buffer, size_t anchor, size_t point) {
  if (!buffer || anchor > buffer->bytes || point > buffer->bytes)
    return false;
  if ((anchor < buffer->bytes &&
       ((unsigned char)buffer->text[anchor] & 0xc0) == 0x80) ||
      (point < buffer->bytes &&
       ((unsigned char)buffer->text[point] & 0xc0) == 0x80))
    return false;
  buffer->mark = anchor;
  buffer->point = point;
  buffer->mark_active = true;
  return true;
}

void obs_buffer_clear_selection(ObsBuffer *buffer) {
  if (buffer)
    buffer->mark_active = false;
}

bool obs_buffer_copy(const ObsBuffer *buffer, char *out, size_t capacity) {
  if (!buffer || !out || capacity <= buffer->bytes)
    return false;
  memcpy(out, buffer->text, buffer->bytes + 1);
  return true;
}

void obs_buffer_history_add(ObsBuffer *buffer) {
  if (!buffer || buffer->read_only || !buffer->bytes)
    return;
  memcpy(buffer->history[buffer->history_head], buffer->text,
         buffer->bytes + 1);
  buffer->history_head =
      (buffer->history_head + 1u) % OBS_BUFFER_HISTORY_CAPACITY;
  if (buffer->history_count < OBS_BUFFER_HISTORY_CAPACITY)
    ++buffer->history_count;
  buffer->history_offset = 0;
  buffer->history_draft[0] = '\0';
}

static bool history_set_text(ObsBuffer *buffer, const char *text) {
  if (!buffer || !text)
    return false;
  size_t length = 0;
  while (length < buffer->max_bytes && text[length])
    ++length;
  if (length >= buffer->max_bytes ||
      (buffer->single_line && !single_line_text_valid(text, length)))
    return false;
  memcpy(buffer->text, text, length);
  buffer->text[length] = '\0';
  buffer->bytes = length;
  buffer->point = length;
  buffer->mark = length;
  buffer->mark_active = false;
  ++buffer->revision;
  return true;
}

bool obs_buffer_history_move(ObsBuffer *buffer, bool older) {
  if (!buffer || buffer->read_only || !buffer->history_count)
    return false;
  if (older) {
    if (buffer->history_offset == buffer->history_count)
      return false;
    if (!buffer->history_offset)
      memcpy(buffer->history_draft, buffer->text, buffer->bytes + 1);
    ++buffer->history_offset;
  } else if (buffer->history_offset) {
    --buffer->history_offset;
  } else {
    return false;
  }
  if (buffer->history_offset == 0)
    return history_set_text(buffer, buffer->history_draft);
  const size_t index = (buffer->history_head + OBS_BUFFER_HISTORY_CAPACITY -
                        buffer->history_offset) %
                       OBS_BUFFER_HISTORY_CAPACITY;
  return history_set_text(buffer, buffer->history[index]);
}
