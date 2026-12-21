#include "buffer.h"

#include <assert.h>
#include <string.h>

int main(void) {
  ObsBuffer one_line;
  obs_buffer_init(&one_line, 8, true);
  assert(obs_buffer_insert(&one_line, 'a'));
  assert(obs_buffer_insert(&one_line, 0x03bb));
  assert(!obs_buffer_insert(&one_line, '\n'));
  assert(!obs_buffer_insert(&one_line, '\t'));
  assert(one_line.bytes == 3 && one_line.point == 3);
  assert(obs_buffer_move_left(&one_line));
  assert(one_line.point == 1);
  assert(obs_buffer_move_right(&one_line));
  assert(one_line.point == 3);
  assert(obs_buffer_backspace(&one_line));
  assert(!strcmp(one_line.text, "a"));
  assert(one_line.point == 1);
  assert(obs_buffer_insert(&one_line, 'b'));
  assert(obs_buffer_set_point(&one_line, 0));
  assert(obs_buffer_delete(&one_line));
  assert(!strcmp(one_line.text, "b"));
  assert(obs_buffer_insert(&one_line, 'c'));
  assert(obs_buffer_set(&one_line, "1234567"));
  assert(!obs_buffer_insert(&one_line, '8'));
  assert(!obs_buffer_set(&one_line, "two\nlines"));
  assert(!obs_buffer_set(&one_line, "two\rline"));
  assert(!obs_buffer_set(&one_line, "tab\tline"));

  ObsBuffer multiline;
  obs_buffer_init(&multiline, 32, false);
  assert(obs_buffer_set(&multiline, "first\nsecond"));
  assert(multiline.bytes == strlen("first\nsecond"));
  obs_buffer_move_start(&multiline);
  assert(obs_buffer_set_point(&multiline, 5));
  assert(obs_buffer_insert(&multiline, '\n'));
  char copied[32];
  assert(obs_buffer_copy(&multiline, copied, sizeof(copied)));
  assert(!strcmp(copied, "first\n\nsecond"));
  assert(obs_buffer_select(&multiline, 0, 6));
  assert(multiline.mark_active && multiline.point == 6);
  assert(obs_buffer_insert(&multiline, 'X'));
  assert(!strcmp(multiline.text, "X\nsecond"));
  assert(obs_buffer_set_point(&multiline, 2));
  assert(obs_buffer_kill_line(&multiline));
  assert(!strcmp(multiline.text, "X\n"));
  assert(obs_buffer_insert(&multiline, 'y'));
  assert(!strcmp(multiline.text, "X\ny"));
  assert(obs_buffer_set(&multiline, "X\nsecond"));
  assert(obs_buffer_select(&multiline, 2, 5));
  assert(obs_buffer_move_left(&multiline));
  assert(multiline.point == 2 && !multiline.mark_active);
  assert(obs_buffer_set(&multiline, "X\nsecond"));
  assert(obs_buffer_set_point(&multiline, 2));
  obs_buffer_move_line_end(&multiline);
  assert(multiline.point == 8);
  multiline.read_only = true;
  assert(!obs_buffer_insert(&multiline, 'x'));
  assert(!obs_buffer_backspace(&multiline));
  assert(!obs_buffer_set(&multiline, "locked"));
  assert(!strcmp(multiline.text, "X\nsecond"));

  ObsBuffer history;
  obs_buffer_init(&history, 32, false);
  assert(obs_buffer_set(&history, "(+ 1 2)"));
  obs_buffer_history_add(&history);
  assert(obs_buffer_set(&history, "unsent"));
  assert(obs_buffer_history_move(&history, true));
  assert(!strcmp(history.text, "(+ 1 2)"));
  assert(obs_buffer_history_move(&history, false));
  assert(!strcmp(history.text, "unsent"));
  assert(obs_buffer_history_move(&history, true));
  assert(obs_buffer_insert(&history, '!'));
  assert(!strcmp(history.text, "(+ 1 2)!"));
  assert(obs_buffer_history_move(&history, true));
  assert(!strcmp(history.text, "(+ 1 2)"));
  assert(history.history_count == 1);
  obs_buffer_clear(&history);
  assert(!history.history_offset && !history.history_draft[0]);
  assert(!obs_buffer_history_move(&history, false));
  history.read_only = true;
  assert(!obs_buffer_history_move(&history, true));
  return 0;
}
