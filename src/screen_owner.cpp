#include "screen_owner.h"
#include "diagnostic_log.h"
#include "crash_history.h"
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include "storage_manager.h"
namespace {
struct Entry{const lv_obj_t* root;char tool[32],screen[32];};
constexpr unsigned capacity=192;
Entry* entries=nullptr;
void on_event(lv_event_t* e){
    auto* root=static_cast<lv_obj_t*>(lv_event_get_current_target(e));
    if(lv_event_get_target(e)!=root)return;
    if(lv_event_get_code(e)==LV_EVENT_DELETE){for(unsigned i=0;i<capacity;++i)if(auto& a=entries[i];true)if(a.root==root){a.root=nullptr;break;}return;}
    auto owner=screen_owner_get(root);
    // Only catalog identities can enter the log. Screen names can be dynamic.
    int id=tool_catalog_index(owner.tool);
    if(id>=0) CALLISTO_LOG(id, Debug, ScreenLoaded);
    else if(!strcmp(owner.tool,"Tools Manager")) CALLISTO_LOG(diaglog::Tools, Info, ScreenLoaded);
    else if(!strcmp(owner.tool,"Add-on Manager")) CALLISTO_LOG(diaglog::Addons, Info, ScreenLoaded);
    crash_mark(CrashLane::UI,owner.tool,owner.screen,"Screen load");
}
}
void screen_owner_set(lv_obj_t* root,const char* tool,const char* name){
    if(!root)return;if(!entries){entries=static_cast<Entry*>(storage_allocate(capacity*sizeof(Entry)));if(!entries)return;memset(entries,0,capacity*sizeof(Entry));}Entry* slot=nullptr;
    for(unsigned i=0;i<capacity;++i)if(auto& a=entries[i];true){if(a.root==root){slot=&a;break;}if(!a.root&&!slot)slot=&a;}
    if(!slot)return;
    if(!slot->root){slot->root=root;lv_obj_add_event_cb(root,on_event,LV_EVENT_SCREEN_LOAD_START,nullptr);lv_obj_add_event_cb(root,on_event,LV_EVENT_DELETE,nullptr);}
    snprintf(slot->tool,sizeof(slot->tool),"%s",tool?tool:"");snprintf(slot->screen,sizeof(slot->screen),"%s",name?name:"");
}
ScreenOwner screen_owner_get(const lv_obj_t* root){
    if(!entries)return {"Unmapped","Unmapped"};
    for(unsigned i=0;i<capacity;++i)if(const auto& a=entries[i];true)if(root&&a.root==root)return {a.tool,a.screen};
    return {"Unmapped","Unmapped"};
}
