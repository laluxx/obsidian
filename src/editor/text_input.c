/// text_input — which field the keyboard writes into
#include "editor_internal.h"

/// State

static void (*s_active_text_input_cb)(uint32_t) = NULL;

/// Implementation

bool editor_text_input_is_active(void) {
  return s_active_text_input_cb != NULL;
}

void set_active_text_input(void (*cb)(uint32_t)) {
  s_active_text_input_cb = cb;
}

void editor_process_text_codepoint(uint32_t codepoint) {
  if (s_active_text_input_cb)
    s_active_text_input_cb(codepoint);
}

static char translate_key_to_char(int key, int mods) {
  if (mods & (GLFW_MOD_CONTROL | GLFW_MOD_ALT | GLFW_MOD_SUPER))
    return 0;
  char c = 0;
  if (key >= GLFW_KEY_A && key <= GLFW_KEY_Z) {
    c = (mods & GLFW_MOD_SHIFT) ? key : key + 32;
  } else if (key >= GLFW_KEY_0 && key <= GLFW_KEY_9) {
    const char shifted_nums[] = ")!@#$%^&*(";
    c = (mods & GLFW_MOD_SHIFT) ? shifted_nums[key - GLFW_KEY_0] : key;
  } else if (key == GLFW_KEY_SPACE) {
    c = ' ';
  } else if (key == GLFW_KEY_MINUS) {
    c = (mods & GLFW_MOD_SHIFT) ? '_' : '-';
  } else if (key == GLFW_KEY_EQUAL) {
    c = (mods & GLFW_MOD_SHIFT) ? '+' : '=';
  } else if (key == GLFW_KEY_LEFT_BRACKET) {
    c = (mods & GLFW_MOD_SHIFT) ? '{' : '[';
  } else if (key == GLFW_KEY_RIGHT_BRACKET) {
    c = (mods & GLFW_MOD_SHIFT) ? '}' : ']';
  } else if (key == GLFW_KEY_BACKSLASH) {
    c = (mods & GLFW_MOD_SHIFT) ? '|' : '\\';
  } else if (key == GLFW_KEY_SEMICOLON) {
    c = (mods & GLFW_MOD_SHIFT) ? ':' : ';';
  } else if (key == GLFW_KEY_APOSTROPHE) {
    c = (mods & GLFW_MOD_SHIFT) ? '"' : '\'';
  } else if (key == GLFW_KEY_COMMA) {
    c = (mods & GLFW_MOD_SHIFT) ? '<' : ',';
  } else if (key == GLFW_KEY_PERIOD) {
    c = (mods & GLFW_MOD_SHIFT) ? '>' : '.';
  } else if (key == GLFW_KEY_SLASH) {
    c = (mods & GLFW_MOD_SHIFT) ? '?' : '/';
  } else if (key == GLFW_KEY_GRAVE_ACCENT) {
    c = (mods & GLFW_MOD_SHIFT) ? '~' : '`';
  }
  return c;
}

bool editor_process_text_input(int key, int action, int mods) {
  if (s_active_text_input_cb) {
    if (action == GLFW_PRESS || action == GLFW_REPEAT) {
      char c = translate_key_to_char(key, mods);
      if (c != 0) {
        s_active_text_input_cb(c);
        return true;
      }
    }
  }
  return false;
}
