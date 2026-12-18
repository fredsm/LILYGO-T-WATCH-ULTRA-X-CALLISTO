#pragma once
#include <lvgl.h>

void tools_screen_create();
void tools_screen_show();
bool tools_screen_is_active();

void tools_screen_apply_layout();
void tools_artwork_tick(); // one idle capture at most, UI owner

// Title-free Home favorites, paginated using the configured grid.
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

// Lightweight, session-only usage history and launcher.
struct RecentToolItem {
    unsigned id;
    const char* reference;
    const char* label;
    const char* parent;
    unsigned count;
};
struct RecentToolsView {
    RecentToolItem recent[6],frequent[6];
    unsigned recent_count,frequent_count;
};
void recent_tools_note(unsigned catalog_id);
void settings_screen_launch();
RecentToolsView recent_tools_view();
void recent_tools_show();
void recent_tools_resume();
bool recent_tools_active();
bool recent_tools_back();
// Physical Home Back traverses a bounded snapshot, without recording launches.
void recent_tools_cycle_start();
void recent_tools_cycle_next();
void recent_tools_cycle_cancel();
#ifdef TWATCH_ADDON_SDK
void recent_tools_cycle_addon_back();
void recent_tools_cycle_addon_returned();
void recent_tools_cycle_addon_tick();
void recent_tools_cycle_addon_suspend();
#endif
