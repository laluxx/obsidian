#include "headless_editor_contract.h"
#include "editor.h"
#include "keychords.h"
#include "live_editor.h"
#include <GLFW/glfw3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

bool obs_headless_editor_search_contract(void) {
    char root[] = "/tmp/obsidian-search-XXXXXX";
    if (!mkdtemp(root))
        return false;
    char directory[256], first[256], second[256];
    snprintf(directory, sizeof(directory), "%s/nested", root);
    snprintf(first, sizeof(first), "%s/match-one.txt", root);
    snprintf(second, sizeof(second), "%s/nested/match-two.txt", root);
    bool ok = mkdir(directory, 0700) == 0;
    FILE *file = ok ? fopen(first, "w") : NULL;
    ok = file && fclose(file) == 0;
    file = ok ? fopen(second, "w") : NULL;
    ok = file && fclose(file) == 0;

    char saved_path[sizeof(editor.file_manager.current_path)];
    memcpy(saved_path, editor.file_manager.current_path, sizeof(saved_path));
    const int saved_selection = editor.file_manager.selected_index;
    const bool panel_was_open = editor.panels[PANEL_RIGHT].open;
    snprintf(editor.file_manager.current_path,
             sizeof(editor.file_manager.current_path), "%s", root);
    file_manager_refresh();
    if (ok)
        ok = keychord_process_key_with_stack(GLFW_KEY_S, GLFW_PRESS,
                                             GLFW_MOD_CONTROL);
    ObsEditorSearchState state = editor_search_state();
    ok = ok && state.active && editor_text_input_is_active() &&
         keymap_get_overriding() && state.match_count == 0;
    if (ok) {
        const char *query = "match";
        for (const char *p = query; *p; ++p)
            editor_process_text_codepoint((unsigned char)*p);
        state = editor_search_state();
        ok = strcmp(state.query, query) == 0 && state.match_count == 2 &&
             state.current_index == 0;
    }
    if (ok) {
        ok = keychord_process_key_with_stack(GLFW_KEY_N, GLFW_PRESS,
                                             GLFW_MOD_CONTROL) &&
             editor_search_state().current_index == 1 &&
             keychord_process_key_with_stack(GLFW_KEY_N, GLFW_PRESS,
                                             GLFW_MOD_CONTROL) &&
             editor_search_state().current_index == 0;
    }
    if (ok) {
        ok = keychord_process_key_with_stack(GLFW_KEY_G, GLFW_PRESS,
                                             GLFW_MOD_CONTROL) &&
             !editor_search_state().active && !editor_text_input_is_active() &&
             !keymap_get_overriding();
    }
    // Always release modal input before destroying the fixture paths.
    if (editor_search_state().active) {
        KeyChordBinding *cancel =
            obs_monad_live_editor_find_binding("search", "C-g");
        if (cancel)
            keychord_invoke_binding(cancel);
    }
    memcpy(editor.file_manager.current_path, saved_path, sizeof(saved_path));
    editor.file_manager.selected_index = saved_selection;
    file_manager_refresh();
    if (!panel_was_open)
        editor_close_panel(PANEL_RIGHT);
    unlink(second);
    unlink(first);
    rmdir(directory);
    rmdir(root);
    fprintf(ok ? stdout : stderr,
            "Headless Monad filesystem search: nested matches, wrapping, "
            "C-g cancellation %s\n", ok ? "PASS" : "FAIL");
    return ok;
}
