#pragma once
#include <cstring>

// Catalog is data-only for the layout parser. All user-facing tool and folder
// identities are declared in one place; internal UI features have no entry.
enum class ToolKind { Tool, Folder };
enum class ToolId : unsigned {
#define ROOT_TOOL(key,label,kind,action) key,
#define CHILD_TOOL(key,ref,parent,label,action) key,
#include "shortcut_registry_entries.inc"
#undef ROOT_TOOL
#undef CHILD_TOOL
    Count
};
constexpr unsigned TOOL_ROOT_COUNT=0
#define ROOT_TOOL(key,label,kind,action) +1
#define CHILD_TOOL(key,ref,parent,label,action)
#include "shortcut_registry_entries.inc"
#undef ROOT_TOOL
#undef CHILD_TOOL
;
constexpr unsigned TOOL_CATALOG_COUNT=static_cast<unsigned>(ToolId::Count);
constexpr unsigned TOOL_CHILD_COUNT=TOOL_CATALOG_COUNT-TOOL_ROOT_COUNT;
struct ToolEntry {
    const char* reference;
    const char* parent; // nullptr = root, otherwise a folder's stable reference
    const char* label;
    ToolKind kind;
};
inline const ToolEntry* tool_catalog_entry(unsigned index){
    static const ToolEntry entries[]={
#define ROOT_TOOL(key,label,kind,action) {label,nullptr,label,ToolKind::kind},
#define CHILD_TOOL(key,ref,parent,label,action) {ref,parent,label,ToolKind::Tool},
#include "shortcut_registry_entries.inc"
#undef ROOT_TOOL
#undef CHILD_TOOL
    };
    static_assert(sizeof(entries)/sizeof(*entries)==TOOL_CATALOG_COUNT,"Tool inventory mismatch");
    return index<TOOL_CATALOG_COUNT?&entries[index]:nullptr;
}
// Reserved legacy identities remain valid for existing ACLs and stored layouts,
// but must never be offered or launched through the production tool catalog.
inline bool tool_catalog_listed(unsigned i){
    return i<TOOL_CATALOG_COUNT && i!=unsigned(ToolId::Mifare) && i!=unsigned(ToolId::NfcEmulator);
}
// Keep existing layouts, saved tool references and Vault ACLs compatible.
inline const char* canonical_tool_reference(const char* ref){
    if(!ref)return nullptr;
    if(!strcmp(ref,"Time"))return "Time Tools";
    if(!strcmp(ref,"Task Mgr"))return "Task Manager";
    return ref;
}
inline int tool_catalog_index(const char* ref){
    ref=canonical_tool_reference(ref);
    if(ref)for(unsigned i=0;i<TOOL_CATALOG_COUNT;++i)
        if(!strcmp(ref,tool_catalog_entry(i)->reference))return int(i);
    return -1;
}
// Old feature refs are migrated only if the corresponding standalone tool
// still exists. Internal features deliberately have no legacy alias.
inline int tool_catalog_shortcut_index(const char* ref){
    int id=tool_catalog_index(ref);
    if(id>=0||!ref||strncmp(ref,"feature:",8))return id;
    for(unsigned i=TOOL_ROOT_COUNT;i<TOOL_CATALOG_COUNT;++i)
        if(!strcmp(ref+8,tool_catalog_entry(i)->reference+5))return int(i);
    return -1;
}
bool tool_catalog_available(unsigned index);
bool tool_catalog_open(unsigned index);
bool tool_catalog_open(ToolId id);
bool tool_catalog_open_home_recent(unsigned index);
// Folder entry respects execution policy, while layout hiding affects only root/favorites presentation.
bool tool_catalog_open_from_folder(ToolId id);
bool tool_folder_show(const char* parent);
bool tool_folder_active();
bool tool_folder_back();
bool tool_folder_return(const char* parent);

// The same screen can be opened from the catalog, favorites or Home.
enum class ToolLaunchOrigin : unsigned char { None, Tools, Shortcuts, Home, Recent, HomeRecent };
bool tool_launch_from_tools(); // catalog OR favorite, for shared navigation paths
void tool_launch_clear();
void tool_launch_set_origin(ToolLaunchOrigin origin);
void tool_launch_capture_root();
bool tool_launch_return_to_origin();
bool tool_launch_direct_child(const char* parent);
bool tool_launch_home_root();
bool tool_launch_home_recent();
bool tool_launch_time_child();
