#pragma once
#include <lvgl.h>

void tools_screen_create();
void tools_screen_show();
bool tools_screen_is_active();

void tools_screen_apply_layout();

// Title-free Home favorites, 16 tiles per page.
bool tool_shortcuts_show_first();
bool tool_shortcuts_show_last();
// Explicit target: enter from the first/last page, using the chosen gesture direction.
bool tool_shortcuts_show_explicit(bool last,bool forward_left);
// Move within the grid only; false at a boundary (or when empty).
bool tool_shortcuts_page_step(bool forward);
bool tool_shortcuts_resume();
bool tool_shortcuts_step(bool forward);
bool tool_shortcuts_active();
void tool_shortcuts_edit();
bool tool_shortcuts_editor_back();

void tools_manager_show();
bool tools_manager_is_active();
bool tools_manager_back();

void tools_toggle_handshake();
