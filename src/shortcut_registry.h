#pragma once
#include <cstring>

// Stable persisted references, independent of Tools order and add-on slots.
// Data-only lookups can be used by the layout parser without linking LVGL.
enum class ShortcutFeature : unsigned {
#define SHORTCUT_FEATURE(key,ref,parent,label,action) key,
#include "shortcut_registry_entries.inc"
#undef SHORTCUT_FEATURE
    Count
};
constexpr unsigned SHORTCUT_FEATURE_COUNT=static_cast<unsigned>(ShortcutFeature::Count);
struct ShortcutEntry {
    const char* reference;
    const char* parent;
    const char* label;
};
inline const ShortcutEntry* shortcut_feature(unsigned index){
    static const ShortcutEntry entries[]={
#define SHORTCUT_FEATURE(key,ref,parent,label,action) {ref,parent,label},
#include "shortcut_registry_entries.inc"
#undef SHORTCUT_FEATURE
    };
    static_assert(sizeof(entries)/sizeof(*entries)==SHORTCUT_FEATURE_COUNT,"Shortcut inventory mismatch");
    return index<SHORTCUT_FEATURE_COUNT?&entries[index]:nullptr;
}
inline int shortcut_feature_index(const char* reference){
    if(reference)for(unsigned i=0;i<SHORTCUT_FEATURE_COUNT;++i)
        if(!strcmp(reference,shortcut_feature(i)->reference))return int(i);
    return -1;
}
bool shortcut_feature_available(unsigned index);
// True means dispatch was admitted; the destination may still decline a busy resource.
bool shortcut_feature_open(unsigned index);
