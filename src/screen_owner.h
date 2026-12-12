#pragma once
#include <lvgl.h>
// Ownership is metadata, not a launchable tool. Root screen only.
struct ScreenOwner {const char* tool;const char* screen;};
void screen_owner_set(lv_obj_t* root,const char* tool,const char* name);
ScreenOwner screen_owner_get(const lv_obj_t* root);
inline lv_obj_t* owned_screen_create(const char* tool,const char* name){
    auto* root=lv_obj_create(nullptr);if(root)screen_owner_set(root,tool,name);return root;
}
