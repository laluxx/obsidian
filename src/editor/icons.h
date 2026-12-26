/// icons — every picture of the interface, from one small texture
#pragma once
#include "common.h"
#include <stdbool.h>

/* Each is assets/editor-icons/NAME.svg, drawn in white on a 24 unit grid and
 * coloured when shown. Adding a row and a file is all a new icon takes. */
#define OBS_ICONS(X)                                                           \
  X(CHEVRON_RIGHT, "chevron-right")                                            \
  X(CHEVRON_DOWN, "chevron-down")                                              \
  X(CLOSE, "close")                                                            \
  X(CHECK, "check")                                                            \
  X(PLUS, "plus")                                                              \
  X(SEARCH, "search")                                                          \
  X(LOCK, "lock")                                                              \
  X(EYE, "eye")                                                                \
  X(EYE_OFF, "eye-off")                                                        \
  X(FOLDER, "folder")                                                          \
  X(FOLDER_OPEN, "folder-open")                                                \
  X(FILE, "file")                                                              \
  X(FILE_TEXT, "file-text")                                                    \
  X(FILE_TXT, "file-txt")                                                      \
  X(SHATTER, "shatter")                                                        \
  X(TEXT, "text")                                                              \
  X(FILE_CODE, "file-code")                                                    \
  X(FILE_IMAGE, "file-image")                                                  \
  X(FILE_MODEL, "file-model")                                                  \
  X(FILE_AUDIO, "file-audio")                                                  \
  X(FILE_FONT, "file-font")                                                    \
  X(SAVE, "save")                                                              \
  X(UNDO, "undo")                                                              \
  X(INFO, "info")                                                              \
  X(WARNING, "warning")                                                        \
  X(ERROR, "error")                                                            \
  X(SUCCESS, "success")                                                        \
  X(HELP, "help")                                                              \
  X(KEYBOARD, "keyboard")                                                      \
  X(COMMAND, "command")                                                        \
  X(CODE, "code")                                                              \
  X(LOADING, "loading")                                                        \
  X(DRAG, "drag")                                                              \
  X(COPY, "copy")                                                              \
  X(TRASH, "trash")                                                            \
  X(HOME, "home")                                                              \
  X(PANEL_LEFT, "panel-left")                                                  \
  X(PANEL_RIGHT, "panel-right")                                                \
  X(PANEL_BOTTOM, "panel-bottom")                                              \
  X(SLIDERS, "sliders")                                                        \
  X(STATS, "stats")                                                            \
  X(PLAY, "play")                                                              \
  X(PAUSE, "pause")                                                            \
  X(STOP, "stop")                                                              \
  X(MOVE, "move")                                                              \
  X(ROTATE, "rotate")                                                          \
  X(SCALE, "scale")                                                            \
  X(SNAP, "snap")                                                              \
  X(GROUND, "ground")                                                          \
  X(AXES, "axes")                                                              \
  X(OBJECT_MODE, "object-mode")                                                \
  X(EDIT_MODE, "edit-mode")                                                    \
  X(SUN, "sun")                                                                \
  X(CLOUD, "cloud")                                                            \
  X(PICTURE, "picture")                                                        \
  X(KEY, "key")                                                                \
  X(KEY_BEZIER, "key-bezier")                                                  \
  X(SCENE, "scene")                                                            \
  X(CUBE, "cube")                                                              \
  X(SPHERE, "sphere")                                                          \
  X(CYLINDER, "cylinder")                                                      \
  X(CONE, "cone")                                                              \
  X(TORUS, "torus")                                                            \
  X(CAPSULE, "capsule")                                                        \
  X(PLANE, "plane")                                                            \
  X(CIRCLE, "circle")                                                          \
  X(ICOSPHERE, "icosphere")                                                    \
  X(CAMERA, "camera")                                                          \
  X(LIGHT, "light")                                                            \
  X(WORLD, "world")                                                            \
  X(MATERIAL, "material")                                                      \
  X(BONE, "bone")                                                              \
  X(SKELETON, "skeleton")                                                      \
  X(GROUP, "group")                                                            \
  X(MODEL, "model")                                                            \
  X(BLOB, "blob")                                                              \
  X(TERRAIN, "terrain")                                                        \
  X(COLLIDER, "collider")                                                      \
  X(VIEW_TREE, "view-tree")                                                    \
  X(VIEW_NORMALS, "view-normals")                                              \
  X(VIEW_GAUGE, "view-gauge")                                                  \
  X(VIEW_BRICKS, "view-bricks")                                                \
  X(VIEW_LEVELS, "view-levels")                                                \
  X(VIEW_MARCH, "view-march")                                                  \
  X(VIEW_REFRESH, "view-refresh")                                              \
  X(VIEW_ISO, "view-iso")                                                      \
  X(VIEW_XRAY, "view-xray")                                                    \
  X(VIEW_ONCE, "view-once")                                                    \
  X(LENS, "lens")

typedef enum {
  OBS_ICON_NONE,
#define X(id, name) OBS_ICON_##id,
  OBS_ICONS(X)
#undef X
  OBS_ICON_COUNT
} ObsIcon;

#define OBS_ICON_SIZE 18.0f  /* drawn at exactly the size it was made for */
#define OBS_ICON_LARGE 40.0f /* and the other one, for empty panels */

bool obs_icons_init(void);
/* `x, y` is the bottom left corner. Sizes in between are filtered. */
void obs_icon_draw(ObsIcon icon, float x, float y, float size, Color tint);
/* Centred in a box: how nearly every button wants it. */
void obs_icon_center(ObsIcon icon, float x, float y, float width, float height,
                     Color tint);
/* The picture that suits a file, by its extension. */
/* NONE when there is no such picture. */
ObsIcon obs_icon_named(const char *name);
ObsIcon obs_icon_for_file(const char *name);
