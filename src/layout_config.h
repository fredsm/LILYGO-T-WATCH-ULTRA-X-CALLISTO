#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string>
#include <vector>
#include "shortcut_registry.h"

// Boot-time presentation only. No code, radio actions or executable paths.
constexpr const char* LAYOUT_PATH="/Settings/layout.txt";
// Internal active path is unchanged; SD profiles are separate named files.
constexpr const char* LAYOUT_DEFAULT_PATH="/Settings/layout_default.txt"; // legacy SD file
constexpr const char* LAYOUT_SD_DIR="/Layouts";
constexpr const char* LAYOUT_SD_PATH="/Layouts/layout.txt";
constexpr const char* LAYOUT_SD_DEFAULT_PATH="/Layouts/layout_default.txt";
constexpr unsigned LAYOUT_SD_MAX_FILES=64;
constexpr unsigned LAYOUT_SD_MAX_NAME=128;
constexpr size_t LAYOUT_MAX_BYTES=8192;
enum class HomeInput:uint8_t { SwipeLeft, SwipeRight, SwipeUp, SwipeDown, Back, Power, Count };
enum class LayoutSource:uint8_t { Embedded, Internal, Backup };
struct LayoutStatus { LayoutSource source; bool flash_ready, invalid_internal; };
enum class LayoutResult:uint8_t { Ok, NoSd, MissingFile, InvalidFile, FlashUnavailable, WriteFailed, FlashWriteFailed, ListLimit };

enum class HomeTarget:uint8_t {
    None, Time, Meshtastic, Tools, QuickControls, Settings, Gps, LoRa,
    WifiRadio, Bluetooth, Nfc, Calendar, Stopwatch, Timer, Alarm, Diagnostics, TaskManager, Shortcuts, RecentApps
};
constexpr unsigned LAYOUT_TOOL_COUNT=TOOL_ROOT_COUNT;
constexpr unsigned LAYOUT_CONTROL_COUNT=6;
constexpr unsigned LAYOUT_ACTION_COUNT=2;
constexpr unsigned LAYOUT_ADDON_MAX=16;
constexpr unsigned LAYOUT_ADDON_POOL=1536;
constexpr unsigned LAYOUT_MANAGER_SHORTCUT=LAYOUT_TOOL_COUNT+LAYOUT_ADDON_MAX;
constexpr unsigned LAYOUT_CHILD_BASE=LAYOUT_MANAGER_SHORTCUT+1;
// Pinned Tools Manager is not a policy-controlled catalog root.
constexpr unsigned LAYOUT_TOOLS_MANAGER_SHORTCUT=LAYOUT_CHILD_BASE+TOOL_CHILD_COUNT;
constexpr unsigned LAYOUT_SHORTCUT_COUNT=LAYOUT_TOOLS_MANAGER_SHORTCUT+1;
static_assert(LAYOUT_SHORTCUT_COUNT<=255,"Shortcut IDs must fit in uint8_t");
inline bool layout_is_child(unsigned id){return id>=LAYOUT_CHILD_BASE&&id<LAYOUT_TOOLS_MANAGER_SHORTCUT;}
constexpr unsigned LAYOUT_STACK_MAX=16;
constexpr unsigned LAYOUT_STACK_ADDON_BASE=unsigned(HomeTarget::RecentApps)+1;
struct HomeStack { bool configured; uint8_t count; uint8_t targets[LAYOUT_STACK_MAX]; };
inline int layout_stack_index(HomeInput input){
    return input==HomeInput::SwipeLeft?0:input==HomeInput::SwipeRight?1:input==HomeInput::Power?2:-1;
}
// Rows x columns; zero preserves the historical 4x4 default.
enum class ShortcutGrid:uint8_t { Grid4x4, Grid2x2, Grid3x2, Grid3x3, Grid4x3 };
constexpr unsigned SHORTCUT_GRID_COUNT=5;
inline const char* layout_shortcut_grid_name(ShortcutGrid grid){
    switch(grid){
        case ShortcutGrid::Grid2x2:return "2x2";
        case ShortcutGrid::Grid3x2:return "3x2";
        case ShortcutGrid::Grid3x3:return "3x3";
        case ShortcutGrid::Grid4x3:return "4x3";
        default:return "4x4";
    }
}
constexpr unsigned layout_shortcut_columns(ShortcutGrid grid){
    return grid==ShortcutGrid::Grid2x2||grid==ShortcutGrid::Grid3x2?2:grid==ShortcutGrid::Grid3x3||grid==ShortcutGrid::Grid4x3?3:4;
}
constexpr unsigned layout_shortcut_rows(ShortcutGrid grid){
    return grid==ShortcutGrid::Grid2x2?2:grid==ShortcutGrid::Grid3x2||grid==ShortcutGrid::Grid3x3?3:4;
}
constexpr unsigned layout_shortcut_capacity(ShortcutGrid grid){
    return layout_shortcut_columns(grid)*layout_shortcut_rows(grid);
}
// Artwork is built at its native size, not transformed as a whole widget.
// Quantize to 1/16 increments of the 180px design canvas so each grid has
// a stable scale and the existing compact artwork cache remains reusable.
constexpr int layout_shortcut_width(ShortcutGrid grid){return (352-5*(layout_shortcut_columns(grid)-1))/layout_shortcut_columns(grid);}
constexpr int layout_shortcut_height(ShortcutGrid grid){return (386-6*(layout_shortcut_rows(grid)-1))/layout_shortcut_rows(grid);}
constexpr int layout_tile_art_scale(int w,int h){
    // Use most of the available tile dimension. The 2x2 design scale is
    // 224/256: an 88px clock face becomes 77px, like the Time Tools cards.
    return (w<h?w:h)*92/100*256/180/16*16;
}
constexpr int layout_shortcut_art_scale(ShortcutGrid grid){
    return layout_tile_art_scale(layout_shortcut_width(grid),layout_shortcut_height(grid));
}
struct LayoutConfig {
    HomeStack stacks[3];
    HomeTarget home[static_cast<unsigned>(HomeInput::Count)];
    uint8_t tools[LAYOUT_TOOL_COUNT], tool_count;
    bool hidden[LAYOUT_TOOL_COUNT];
#ifdef TWATCH_ADDON_SDK
    // Dormant references are preserved independently of the installed catalog.
    char addon_pool[LAYOUT_ADDON_POOL];
    uint16_t addon_offsets[LAYOUT_ADDON_MAX],addon_used;
    uint8_t addon_count,addon_home[static_cast<unsigned>(HomeInput::Count)]; // 1-based
    bool addon_hidden[LAYOUT_ADDON_MAX];
    uint8_t placements[LAYOUT_TOOL_COUNT+LAYOUT_ADDON_MAX],placement_count;
#endif
    uint8_t shortcuts[LAYOUT_SHORTCUT_COUNT], shortcut_count;
    ShortcutGrid shortcut_grid;
    uint8_t controls[LAYOUT_CONTROL_COUNT], control_count;
    uint8_t actions[LAYOUT_ACTION_COUNT], action_count;
};
bool layout_settings_reachable_without_back(const LayoutConfig& config);
LayoutConfig layout_defaults();
const LayoutConfig& layout_default_config(); // immutable default or flash emergency layout
bool layout_prepare(); // UI owner: reserve live config before an apply transaction
// Atomic parse: invalid file leaves output unchanged. Input is bounded and writable.
bool layout_parse(char* text,size_t length,LayoutConfig& output);
// Overlay a valid file on a previously validated base; otherwise leave output alone.
bool layout_parse_overlay(char* text,size_t length,const LayoutConfig& base,LayoutConfig& output);
// Canonicalize old tool names and the previous factory order for active
// profile exports. Preserve user-defined order, unrelated keys and comments.
// Only the one-time installed-profile migration sets migrate_power.
bool layout_upgrade_text(const char* text,size_t length,std::string& output,bool* factory_changed=nullptr,
                         bool migrate_power=false);
// Serialize validated profiles using explicit stacks, omitting retired inventories.
// Preserve unrelated text; return false if expansion would exceed the layout limit.
bool layout_canonical_text(const char* text,size_t length,const LayoutConfig& parsed,std::string& output);
bool layout_embedded_valid();
const char* layout_embedded_data(size_t& size);
const char* layout_tool_name(unsigned id);
int layout_tool_id(const char* name); // canonical built-in ID, or -1 if unavailable
const LayoutConfig& layout_config();
LayoutStatus layout_status();
void layout_load(); // boot: internal flash only, independent of SD
LayoutResult layout_save_text(const char* text,size_t length); // validate, persist, apply
// Names are basenames from /Layouts, or the exact legacy /Settings/layout.txt.
LayoutResult layout_list_sd(std::vector<std::string>& names);
LayoutResult layout_import_sd(const char* name="layout.txt"); // explicit transfer; never at boot
LayoutResult layout_export_sd(bool defaults);
LayoutResult layout_restore_defaults();
bool layout_initialize_flash(); // explicit destructive confirmation required by UI
const char* layout_result_message(LayoutResult result);

// Remote worker stages SD and optionally persists FFat using a private state
// snapshot; only the UI owner publishes the resulting config.
LayoutResult layout_store_download(const char*,size_t,bool,LayoutStatus&,LayoutConfig&);
void layout_finish_download(LayoutResult,bool,const LayoutStatus&,const LayoutConfig&);
void layout_open_home(HomeInput input);
bool layout_active_text(std::string& text);
LayoutResult layout_set_shortcuts(const char* list,const char* grid=nullptr);
bool layout_radio_step(bool forward);

void layout_stack_reset();
bool layout_stack_active();
bool layout_stack_step(bool forward);
bool layout_stack_swipe(bool left);
