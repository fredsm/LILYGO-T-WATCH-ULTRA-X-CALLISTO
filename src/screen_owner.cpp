#include "screen_owner.h"
#include "crash_history.h"
#include <cstring>
#include <cstdio>
namespace {
struct Entry{const lv_obj_t* root;char tool[32],screen[32];};
Entry entries[192]{};
void on_event(lv_event_t* e){
    auto* root=static_cast<lv_obj_t*>(lv_event_get_current_target(e));
    if(lv_event_get_target(e)!=root)return;
    if(lv_event_get_code(e)==LV_EVENT_DELETE){for(auto& a:entries)if(a.root==root){a.root=nullptr;break;}return;}
    auto owner=screen_owner_get(root);crash_mark(CrashLane::UI,owner.tool,owner.screen,"Screen load");
}
}
void screen_owner_set(lv_obj_t* root,const char* tool,const char* name){
    if(!root)return;Entry* slot=nullptr;
    for(auto& a:entries){if(a.root==root){slot=&a;break;}if(!a.root&&!slot)slot=&a;}
    if(!slot)return;
    if(!slot->root){slot->root=root;lv_obj_add_event_cb(root,on_event,LV_EVENT_SCREEN_LOAD_START,nullptr);lv_obj_add_event_cb(root,on_event,LV_EVENT_DELETE,nullptr);}
    snprintf(slot->tool,sizeof(slot->tool),"%s",tool?tool:"");snprintf(slot->screen,sizeof(slot->screen),"%s",name?name:"");
}
ScreenOwner screen_owner_get(const lv_obj_t* root){
    for(const auto& a:entries)if(root&&a.root==root)return {a.tool,a.screen};
    return {"Unmapped","Unmapped"};
}
