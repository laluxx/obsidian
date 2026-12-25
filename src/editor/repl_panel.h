/// repl_panel.h — Monad REPL window hosted by the reusable editor UI system
#ifndef OBSIDIAN_REPL_PANEL_H
#define OBSIDIAN_REPL_PANEL_H
#include "font.h"
void obs_repl_panel_init(void);
void obs_repl_panel_cleanup(void);
void obs_repl_panel_toggle(void);
void obs_repl_panel_update(float dt, double mx, double my);
bool obs_repl_panel_mouse_move(double mx, double my);
bool obs_repl_panel_mouse_button(int button, int action, double mx, double my);
bool obs_repl_panel_wants_mouse(double mx, double my);
void obs_repl_panel_render(Font *font);
/* Older lines on a positive step. */
void obs_repl_panel_scroll(double steps);
/* Where it is drawn, from the bottom left. False while it is closed. */
bool obs_repl_panel_rect(float *x, float *y, float *width, float *height);
bool obs_repl_panel_active(void);
void obs_repl_panel_toggle_detached(void);
bool obs_repl_panel_show_diagnostic(const char *path, const char *reason);
#endif
