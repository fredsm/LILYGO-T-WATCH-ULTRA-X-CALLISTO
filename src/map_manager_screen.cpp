#include "crash_history.h"
#include "fault_recovery.h"
#include "screen_owner.h"
#include "map_manager_screen.h"
#include "map_dropdown_style.h"
#include "map_scope.h"
#include "waypoint_groups.h"
#include "map_search_builder.h"
#include "power_manager.h"
#include "map_profile_config.h"
#include "map_online_config.h"
#include "map_online_cache.h"
#include "map_pack_manager.h"
#include "map_active_index.h"
#include "map_download.h"
#include "map_delegated_route.h"
#include <SD.h>
#include "map_tile_loader.h"
#include "map_screen.h"
#include "storage_manager.h"
#include "edge_navigation.h"
#include "keyboard_manager.h"
#include "watch_display_geometry.h"
#include <lvgl.h>
#include <atomic>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <algorithm>
namespace {
using namespace maps;
lv_obj_t* screen=nullptr;
lv_obj_t* content=nullptr;
Scope* draft_ptr=nullptr;
#define draft (*draft_ptr)
char folder[scope_path_capacity]="/maps/mapsdata";
unsigned page=0;
FolderPage* listing=nullptr;
ScopedCatalog* catalog=nullptr;
LayerRules* rules=nullptr;
unsigned layer_page=0,expanded_file=scoped_limit;
enum class View:uint8_t{Folders,Layers,Profiles,Pack,Connectivity,Indexes,Download,Routing,Home,Collections,SearchIndex,SearchProvider,Providers,SelectedCollections};
bool applying_collections=false;
OnlineConfig* online_draft=nullptr;
unsigned online_edit=0;
bool online_advanced=false;
DelegatedRouteConfig* routing_draft=nullptr;unsigned routing_edit=0;
RemoteSearchConfig* search_draft=nullptr;unsigned search_edit=0;
bool cache_clear_busy=false,cache_clear_confirm=false;
PackOperation* operation=nullptr;
PackOutcome* outcome=nullptr;
bool pack_busy=false,pack_edit=false,pack_confirm=false,pack_changed=false,file_rules_applied=false;
bool inbox=false;
uint32_t layer_generation=0;
// Pack details and search-index creation are mutually exclusive views.
char selected_archive[scope_path_capacity]{};

unsigned profile_slot=0;
bool profile_edit=false,profile_rename=false,profile_confirm_delete=false;
int profile_detail=-1;
lv_obj_t* profile_field=nullptr;
lv_obj_t* profile_keyboard=nullptr;
View view=View::Home;
View folders_parent=View::Collections;
struct Job{FolderPage* folders=nullptr;Scope scope;char folder[scope_path_capacity];unsigned page;View view;bool force=false,validate=false;};
std::atomic<bool> done{false};
bool busy=false,ok=false,loaded=false,dirty=false,rules_dirty=false;
bool settings_ready=true;
lv_obj_t* selection_label=nullptr;
uint32_t generation=0;
const char* message="";
struct IndexReport{
    LibraryIndex library;
    LibraryRefreshStats refresh;
    unsigned active=0,invalid=0,overlays=0,duplicates=0,zoom_counts[max_zoom+1]{};
    uint32_t active_ms=0,catalog_bytes=0,active_bytes=0,lookup_us=0;
    bool active_ready=false,truncated=false;
};
IndexReport* index_report=nullptr;
unsigned index_page=0;
bool force_index=false;
bool build_discard_confirm=false;
DownloadRequest* download_draft=nullptr;
unsigned download_edit=0;
DownloadState last_download_state=DownloadState::Idle;
void release_index(){std::free(index_report);index_report=nullptr;}

void render();
void render_content();
void request();
void release_catalog();
void capture_profile(MapProfileConfig& c){
    if(!load_active_profile_config(c)){
        load_online_config(c.online);load_delegated_route_config(c.routing);load_remote_search_config(c.remote_search);
    }
    if(download_draft)c.download=*download_draft;
    map_profile_current(c);
}
bool save_download_preferences(){
    auto c=map_config_scratch<MapProfileConfig>();if(!c)return false;capture_profile(*c);return valid_profile_config(*c)&&save_active_profile_config(*c);
}
void apply_profile(unsigned slot){
    if(map_download_busy()){message="Pause the active download before applying a profile.";render();return;}
    auto* r=static_cast<LayerRules*>(storage_allocate(sizeof(LayerRules)));if(!r){message="Not enough memory.";render();return;}new(r) LayerRules{};
    auto scope=map_config_scratch<Scope>();auto c=map_config_scratch<MapProfileConfig>();
    if(!scope||!c){std::free(r);message="Not enough memory.";render();return;}
    capture_profile(*c);bool legacy=false;char name[profile_name_capacity]{};
    bool ok=load_full_map_profile(slot,name,*scope,*r,*c,legacy)&&apply_full_map_profile(*scope,*r,*c);std::free(r);
    if(!ok){message="Profile apply failed; existing settings retained.";render();return;}
    if(download_draft)*download_draft=c->download;
    dirty=false;release_index();release_catalog();std::free(rules);rules=nullptr;map_screen_manager_return(true);
}
void pack_request(PackAction action,const char* destination=nullptr);
void open_pack(lv_event_t* e);
bool work(const char*,const void* data,size_t size){
    if(size!=sizeof(Job))return false;
    const auto& job=*static_cast<const Job*>(data);crash_mark(CrashLane::Storage,"tool:gps/map",job.view==View::Indexes?"Map index":"Map Manager","Read collections / index");StorageAccess access;
    if(!access)return false;
    if(job.view==View::Folders)return job.folders&&list_folders(job.folder,job.page,*job.folders);
    if(job.view==View::Indexes){
        if(!index_report||!rules)return false;
        auto& report=*index_report;
        if(!refresh_library_index(report.library,job.force,&report.refresh,job.validate?&job.scope:nullptr))return false;
        auto* memory=storage_allocate(sizeof(SpatialIndex));if(!memory)return false;
        auto* active=new(memory) SpatialIndex{};
        uint32_t start=millis();
        bool good=build_active_index(job.scope,rules,report.library,*active);
        report.active_ms=millis()-start;
        if(good){
            for(unsigned i=0;i<active->count;++i)report.active+=pack_eligible(*active,i);report.truncated=active->truncated;
            for(int z=0;z<=max_zoom;++z)report.zoom_counts[z]=zoom_candidate_count(*active,z);
            // Representative lookup benchmark, not an on-device rendering FPS claim.
            unsigned order[scoped_limit];uint32_t begin=micros();
            for(int i=0;i<64;++i)rank_candidates(*active,job.scope,{8,i*4,128},order,scoped_limit);
            report.lookup_us=(micros()-begin)/64;
            report.active_ready=true;
            report.active_bytes=sizeof(SpatialIndex);
        }
        std::free(active);
        for(unsigned i=0;i<report.library.count;++i){
            const auto& e=report.library.entries[i];
            report.invalid+=e.status==LibraryStatus::Unreadable||e.status==LibraryStatus::Unsupported;
            report.overlays+=e.status==LibraryStatus::Overlay;
            for(unsigned j=0;j<i;++j)if(possible_duplicate(e,report.library.entries[j])){++report.duplicates;break;}
        }
        auto file=SD.open(library_index_path,FILE_READ);if(file){report.catalog_bytes=file.size();file.close();}
        return good;
    }
    if(!catalog)return false;
    return scan_managed_collections(job.scope,*catalog);
}
void complete(bool success){ok=success;done.store(true,std::memory_order_release);}
void release_listing(){
    std::free(listing);
    listing=nullptr;
}
void release_catalog(){
    if(busy)return; // The worker borrows these buffers until completion.
    release_listing();
    if(catalog){catalog->~ScopedCatalog();std::free(catalog);catalog=nullptr;}
}
void request(){
    if(busy)return;loaded=false;
    if((view==View::Indexes||applying_collections)&&!recovery_operation_allowed(RecoveryOperation::MapIndex)){applying_collections=false;message="Index quarantined. Use Diagnostics / Recovery Manager or Maps recovery.";render();return;}
    if(view==View::Indexes||applying_collections){release_index();auto* mem=storage_allocate(sizeof(IndexReport));if(!mem){message="Not enough memory for index report.";render();return;}index_report=new(mem) IndexReport{};}
    if(view==View::Layers)expanded_file=scoped_limit;
    if(view==View::Layers&&!catalog){
        auto* mem=storage_allocate(sizeof(ScopedCatalog));
        if(!mem){message="Not enough memory for file list.";render();return;}
        catalog=new(mem) ScopedCatalog{};
    }
    if(view==View::Folders&&!applying_collections&&!listing){
        auto* mem=storage_allocate(sizeof(FolderPage));
        if(!mem){message="Not enough memory for folders. Refresh to retry.";render();return;}
        listing=new(mem) FolderPage{};
    }
    auto* job=static_cast<Job*>(storage_allocate(sizeof(Job)));
    if(!job){release_listing();message="Not enough memory. Retry.";render();return;}
    new(job) Job{};
    job->view=applying_collections?View::Indexes:view;job->validate=applying_collections;
    if(job->view==View::Folders)job->folders=listing;
    job->scope=draft;
    if(job->view==View::Indexes){remove_collections_under(job->scope,track_data_root);remove_collections_under(job->scope,waypoint_group_root);remove_collections_under(job->scope,car_history_root);}
    if(inbox&&view==View::Layers){
        new(&job->scope) Scope{};
        std::strcpy(job->scope.primary,in_folder(folder,map_data_root)?map_inbox_root:"/map/inbox");
    }
    std::memcpy(job->folder,folder,sizeof(folder));
    job->page=page;job->force=force_index;force_index=false;
    generation=storage_stats().media_generation;done.store(false,std::memory_order_relaxed);busy=true;
    if(!storage_submit_owned_completion("/map",job,sizeof(Job),work,generation,complete)){
        busy=false;release_listing();message="SD unavailable or busy. Retry.";
    }else message=applying_collections?"Validating and indexing selected collections...":"Reading SD...";
    render();
}
constexpr uint32_t navigation_color=0x152B39, action_color=0x233E50,
    commit_color=0x20634E, destructive_color=0x702F3A;
lv_obj_t* label(const char* text,uint32_t color=0xe0e8eb){
    auto* l=lv_label_create(content);lv_obj_set_width(l,350);lv_label_set_long_mode(l,LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_color(l,lv_color_hex(color),0);lv_obj_set_style_text_font(l,&lv_font_montserrat_16,0);lv_label_set_text(l,text);return l;
}
void style_button(lv_obj_t* b,uint32_t color){
    lv_obj_set_style_bg_color(b,lv_color_hex(color),0);
    lv_obj_set_style_bg_opa(b,LV_OPA_COVER,0);
    lv_obj_set_style_radius(b,12,0);
    lv_obj_set_style_border_width(b,0,0);
    lv_obj_set_style_shadow_width(b,0,0);
    lv_obj_set_style_pad_all(b,0,0);
}
void row_button(const char* text,lv_event_cb_t cb,uintptr_t arg,uint32_t color,bool arrow){
    auto* b=lv_button_create(content);lv_obj_set_size(b,350,52);style_button(b,color);
    auto* l=lv_label_create(b);lv_obj_set_width(l,arrow?294:326);lv_label_set_long_mode(l,LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(l,&lv_font_montserrat_16,0);
    lv_obj_set_style_text_color(l,lv_color_hex(0xF1F6FA),0);
    lv_obj_align(l,LV_ALIGN_LEFT_MID,12,0);lv_label_set_text(l,text);
    if(arrow){auto* a=lv_label_create(b);lv_label_set_text(a,LV_SYMBOL_RIGHT);lv_obj_align(a,LV_ALIGN_RIGHT_MID,-12,0);}
    lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,reinterpret_cast<void*>(arg));
    if(busy)lv_obj_add_state(b,LV_STATE_DISABLED);
}
void button(const char* text,lv_event_cb_t cb,uintptr_t arg=0){row_button(text,cb,arg,action_color,false);}
void nav_button(const char* text,lv_event_cb_t cb,uintptr_t arg=0){row_button(text,cb,arg,navigation_color,true);}
void commit_button(const char* text,lv_event_cb_t cb,uintptr_t arg=0){row_button(text,cb,arg,commit_color,false);}
void destructive_button(const char* text,lv_event_cb_t cb,uintptr_t arg=0){row_button(text,cb,arg,destructive_color,false);}
lv_obj_t* fixed_button(const char* text,int width,int height,int x,int y){
    auto* b=lv_button_create(screen);lv_obj_set_size(b,width,height);lv_obj_set_pos(b,x,y);style_button(b,navigation_color);
    auto* l=lv_label_create(b);lv_label_set_text(l,text);lv_obj_set_style_text_font(l,&lv_font_montserrat_16,0);lv_obj_center(l);
    lv_obj_add_event_cb(b,[](lv_event_t*){map_manager_back();},LV_EVENT_CLICKED,nullptr);
    if(busy)lv_obj_add_state(b,LV_STATE_DISABLED);
    return b;
}
// Selectors are visually distinct from navigation and commit actions.
void dropdown(const char* title,const char* options,unsigned selected,lv_event_cb_t cb){
    label(title);
    auto* d=lv_dropdown_create(content);lv_obj_set_width(d,350);
    lv_dropdown_set_options(d,options);lv_dropdown_set_selected(d,selected);
    map_style_dropdown(d);
    lv_obj_add_event_cb(d,cb,LV_EVENT_VALUE_CHANGED,nullptr);
}
void mark_collection_dirty(){dirty=true;char text[64];std::snprintf(text,sizeof(text),"%u selected collections (unsaved)",collection_count(draft));if(selection_label)lv_label_set_text(selection_label,text);}
unsigned choice(lv_event_t* e){return lv_dropdown_get_selected(static_cast<lv_obj_t*>(lv_event_get_target(e)));}
void toggle(const char* title,bool on,lv_event_cb_t cb){
    auto* row=lv_obj_create(content);lv_obj_set_size(row,350,52);lv_obj_remove_style_all(row);
    lv_obj_set_size(row,350,52);lv_obj_clear_flag(row,LV_OBJ_FLAG_SCROLLABLE);
    auto* l=lv_label_create(row);lv_label_set_text(l,title);lv_obj_set_width(l,260);lv_label_set_long_mode(l,LV_LABEL_LONG_WRAP);lv_obj_align(l,LV_ALIGN_LEFT_MID,0,0);
    auto* sw=lv_switch_create(row);lv_obj_align(sw,LV_ALIGN_RIGHT_MID,0,0);
    if(on)lv_obj_add_state(sw,LV_STATE_CHECKED);lv_obj_add_event_cb(sw,cb,LV_EVENT_VALUE_CHANGED,nullptr);
}
bool checked(lv_event_t* e){return lv_obj_has_state(static_cast<lv_obj_t*>(lv_event_get_target(e)),LV_STATE_CHECKED);}
unsigned extra_index(const char* p){for(unsigned i=0;i<draft.count;++i)if(!std::strcmp(p,draft.additional[i]))return i;return additional_limit;}
void remove_extra(unsigned i){if(i>=draft.count)return;for(unsigned j=i+1;j<draft.count;++j)std::memcpy(draft.additional[j-1],draft.additional[j],scope_path_capacity);--draft.count;draft.additional[draft.count][0]=0;}
void set_primary(lv_event_t*){if(map_inbox_path(folder)){message="Inbox is for staged imports only.";render();return;}remove_extra(extra_index(folder));std::snprintf(draft.primary,sizeof(draft.primary),"%s",folder);dirty=true;render();}
void toggle_extra(lv_event_t*){
    if(map_inbox_path(folder)){message="Inbox is for staged imports only.";render();return;}
    unsigned i=extra_index(folder);
    if(i<draft.count)remove_extra(i);
    else if(std::strcmp(folder,draft.primary)&&draft.count<additional_limit)std::snprintf(draft.additional[draft.count++],scope_path_capacity,"%s",folder);
    else {message="Primary folder or additional folder limit.";render();return;}
    dirty=true;render();
}
void toggle_collection_path(const char* path){
    bool selected=collection_selected(draft,path);
    if(!selected&&collection_covers(draft,path)){message="Included by parent. Use Manage Files to disable individual files.";render();return;}
    auto next=map_config_scratch<Scope>();
    if(!next){message="Not enough memory.";render();return;}
    *next=draft;
    // A selected parent replaces explicit child selections, except the
    // separate GPS collections which require their own opt-in.
    if(!selected)for(unsigned i=0;i<collection_count(*next);){
        const char* child=collection_path(*next,i);
        if(collection_path_covers(path,child)){
            char copy[scope_path_capacity];std::strcpy(copy,child);
            if(!set_collection(*next,copy,false)){message="Invalid selection.";render();return;}
        }else ++i;
    }
    if(!set_collection(*next,path,!selected)){message="Collection limit reached or invalid path.";render();return;}
    draft=*next;dirty=true;message="";render();
}
const char* collection_mark(const char* path){
    if(collection_covers(draft,path))return "[x]";
    for(unsigned i=0;i<collection_count(draft);++i)if(collection_path_covers(path,collection_path(draft,i)))return "[~]";
    return "[ ]";
}
void toggle_current(lv_event_t*){toggle_collection_path(folder);}
void toggle_listed(lv_event_t* e){
    unsigned i=unsigned(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));if(!listing||i>=listing->count)return;
    char path[scope_path_capacity];int n=std::snprintf(path,sizeof(path),"%s/%s",folder,listing->names[i]);
    if(n<0||size_t(n)>=sizeof(path)){message="Collection path too long.";render();return;}toggle_collection_path(path);
}
void remove_selected(lv_event_t* e){
    unsigned i=unsigned(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));const char* p=collection_path(draft,i);if(!p)return;
    char path[scope_path_capacity];std::snprintf(path,sizeof(path),"%s",p);toggle_collection_path(path);
}
void parent(lv_event_t*){const char* root=map_folder_root(folder);if(root&&std::strcmp(folder,root)){*std::strrchr(folder,'/')=0;page=0;request();}}
void child(lv_event_t* e){
    unsigned i=unsigned(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));if(!listing||i>=listing->count)return;
    char next[scope_path_capacity];int n=std::snprintf(next,sizeof(next),"%s/%s",folder,listing->names[i]);
    if(n<0||size_t(n)>=sizeof(next)){message="Folder path too long.";render();return;}
    std::snprintf(folder,sizeof(folder),"%s",next);page=0;request();
}
bool same_basemap_collections(){
    // Independent recording and waypoint paths never participate in the
    // basemap index. Only their selection may change without validation.
    auto* mem=static_cast<Scope*>(storage_allocate(2*sizeof(Scope)));if(!mem)return false;
    auto& previous=*new(mem) Scope;auto& next=*new(mem+1) Scope;next=draft;
    if(!load_scope(previous))clear_collections(previous);
    Scope* scopes[]={&previous,&next};
    for(auto* scope:scopes){
        remove_collections_under(*scope,track_data_root);
        remove_collections_under(*scope,waypoint_group_root);
        remove_collections_under(*scope,car_history_root);
    }
    const unsigned count=collection_count(next);
    bool same=count==collection_count(previous);
    if(count)same=same&&previous.version==next.version;
    for(unsigned i=0;same&&i<count;++i)same=!std::strcmp(collection_path(previous,i),collection_path(next,i));
    std::free(mem);return same;
}
void finish_apply(bool basemap_changed){
    // The index report and folder/file list are no longer borrowed by a worker.
    release_index();release_catalog();
    const bool saved=rules_dirty?save_map_settings(draft,*rules):save_map_collections(draft);
    if(!saved){message="Cannot save collections to internal flash. Previous collections retained.";render();return;}
    if(!basemap_changed)refresh_scope_index_rules(draft,*rules);
    dirty=rules_dirty=false;std::free(rules);rules=nullptr;map_screen_manager_return(true,basemap_changed);
}
void apply_file_rule(const LayerRule& rule){
    const auto old=layer_rule(*rules,rule.path);
    if(!set_layer_rule(*rules,rule)){message="File settings limit reached.";render();return;}
    if(pack_changed&&rules_dirty){dirty=true;message="Apply to save file settings after archive changes.";render();return;}
    auto committed=map_config_scratch<Scope>();
    if(committed&&!load_scope(*committed))clear_collections(*committed);
    if(!committed||!save_map_settings(*committed,*rules)){
        set_layer_rule(*rules,old);message="Cannot save file settings.";render();return;
    }
    rules_dirty=false;file_rules_applied=true;
    refresh_scope_index_rules(*committed,*rules);
    message="File settings saved.";render();
}
void apply(lv_event_t*){
    if(!rules||busy)return;
    if(!valid_scope(draft)){message="Invalid collection selection. Previous collections retained.";render();return;}
    if(!pack_changed&&same_basemap_collections()){finish_apply(false);return;}
    applying_collections=true;request();if(!busy){applying_collections=false;release_index();render();}
}
bool pack_work(const char*,const void* payload,size_t size){
    if(size!=sizeof(PackOperation)||!outcome)return false;
    const auto& op=*static_cast<const PackOperation*>(payload);
    if(op.action==PackAction::Inspect){StorageAccess access;if(!access)return false;manage_pack(op,*outcome);}
    else manage_pack(op,*outcome);
    return true;
}
void pack_request(PackAction action,const char* dest){
    if(busy)return;
    if(!operation){auto* p=storage_allocate(sizeof(PackOperation));if(p)operation=new(p) PackOperation{};}
    if(!outcome){auto* p=storage_allocate(sizeof(PackOutcome));if(p)outcome=new(p) PackOutcome{};}
    if(!operation||!outcome){message="Not enough memory.";render();return;}
    *operation=PackOperation{};operation->action=action;std::snprintf(operation->source,sizeof(operation->source),"%s",selected_archive);
    if(dest)std::snprintf(operation->destination,sizeof(operation->destination),"%s",dest);
    auto* job=static_cast<PackOperation*>(storage_allocate(sizeof(PackOperation)));if(!job){message="Not enough memory.";render();return;}
    new(job) PackOperation(*operation);
    *outcome=PackOutcome{};done.store(false,std::memory_order_relaxed);busy=true;pack_busy=true;
    generation=layer_generation;
    bool accepted=action==PackAction::Inspect?
        storage_submit_owned_completion("/map",job,sizeof(*job),pack_work,generation,complete):
        storage_submit_sensitive_maintenance_owned(job,sizeof(*job),pack_work,generation,complete);
    if(!accepted){busy=false;pack_busy=false;message="SD busy or card changed. Refresh and retry.";}
    else message="Working on map pack...";
    render();
}
void open_pack(lv_event_t* e){
    unsigned i=unsigned(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));
    if(!catalog||i>=catalog->count||catalog->layers[i].kind!=LayerKind::Archive)return;
    std::snprintf(selected_archive,sizeof(selected_archive),"%s",catalog->layers[i].path);
    pack_edit=false;pack_confirm=false;view=View::Pack;pack_request(PackAction::Inspect);
}
void pack_back(){
    pack_edit=false;pack_confirm=false;view=View::Layers;layer_page=0;request();
}
bool clear_cache_work(const char*,const void*,size_t){return online_cache_clear();}
void clear_cache_request(){
    if(busy)return;
    auto* token=storage_allocate(1);if(!token){message="Not enough memory.";render();return;}
    generation=storage_stats().media_generation;done.store(false,std::memory_order_relaxed);busy=true;cache_clear_busy=true;cache_clear_confirm=false;
    if(!storage_submit_sensitive_maintenance_owned(token,1,clear_cache_work,generation,complete)){busy=false;cache_clear_busy=false;message="SD busy or unavailable.";}
    else message="Clearing downloaded tiles...";
    render();
}
unsigned page_state(){
    switch(view){
        case View::Download:return download_edit;
        case View::SearchIndex:return build_discard_confirm;
        case View::Pack:return pack_edit?1:pack_confirm?2:0;
        case View::Routing:return routing_edit;
        case View::SearchProvider:return search_edit;
        case View::Connectivity:return unsigned(online_advanced)*16+online_edit+(cache_clear_confirm?8:0);
        case View::Profiles:return unsigned(profile_detail+1)*4+(profile_edit?1:profile_confirm_delete?2:0);
        case View::Folders:return page;
        case View::Layers:return layer_page;
        case View::Indexes:return index_page;
        default:return 0;
    }
}
void render(){
    if(!screen)return;
    static View last_view=View::Home;
    static unsigned last_state=0;
    const unsigned state=page_state();
    const int scroll=content&&last_view==view&&last_state==state&&!profile_keyboard&&!busy?lv_obj_get_scroll_y(content):0;
    last_view=view;last_state=state;
    if(view==View::Download)crash_mark(CrashLane::UI,"tool:gps/map","Download Map Data","Rebuild download page");
    if(profile_keyboard){watch_keyboard_hide(profile_keyboard);profile_keyboard=nullptr;profile_field=nullptr;}
    lv_obj_clean(screen);
    const char* titles[]={"Browse & Select","Manage Files","Map Profiles","Archive Details","Map Provider","Index Manager","Download Map Data","Routing Provider","Map Manager","Map Collections","Search Index","Search Provider","Providers","Selected Collections"};
    const char* title=view==View::Connectivity&&online_advanced?"Advanced map settings":titles[unsigned(view)];
    screen_owner_set(screen,"tool:gps/map",title);
    if(view==View::Download)crash_mark(CrashLane::UI,"tool:gps/map","Download Map Data","Render download page");
    auto* heading=lv_label_create(screen);
    lv_obj_set_width(heading,350);lv_label_set_long_mode(heading,LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(heading,LV_TEXT_ALIGN_CENTER,0);
    lv_obj_set_style_text_font(heading,&lv_font_montserrat_20,0);
    lv_obj_set_style_text_color(heading,lv_color_hex(0xF1F6FA),0);
    lv_label_set_text(heading,title);lv_obj_align(heading,LV_ALIGN_TOP_MID,0,70);
    fixed_button("Back",88,34,36,30);
    content=lv_obj_create(screen);lv_obj_remove_style_all(content);
    lv_obj_set_size(content,370,338);lv_obj_align(content,LV_ALIGN_TOP_MID,0,104);
    lv_obj_set_style_pad_row(content,10,0);
    lv_obj_set_flex_flow(content,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(content,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
    lv_obj_add_flag(content,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(content,LV_DIR_VER);
    lv_obj_set_scrollbar_mode(content,LV_SCROLLBAR_MODE_AUTO);
    lv_obj_clear_flag(content,LV_OBJ_FLAG_SCROLL_CHAIN_VER);
    auto* cancel=fixed_button("Cancel",118,40,(WATCH_DISPLAY_WIDTH-118)/2,450);
    render_content();
    if(profile_keyboard)lv_obj_add_flag(cancel,LV_OBJ_FLAG_HIDDEN);
    else if(scroll){lv_obj_update_layout(content);lv_obj_scroll_to_y(content,std::max<int32_t>(0,std::min<int32_t>(scroll,lv_obj_get_scroll_bottom(content))),LV_ANIM_OFF);}
}
void render_content(){
    selection_label=nullptr;
    if(!settings_ready){label("Map settings unavailable. Reopen or retry; existing settings are preserved.",0xffda45);button("Retry settings",[](lv_event_t*){map_manager_show();});return;}
    if(view==View::Collections||view==View::SelectedCollections||view==View::Folders||view==View::Layers||view==View::Profiles){
        char selection[64];std::snprintf(selection,sizeof(selection),"%u selected collections%s",collection_count(draft),dirty?" (unsaved)":"");selection_label=label(selection,0x55ddff);
    }
    if(*message)label(message,0xffda45);
    if(busy)return;
    if(view==View::Download){

        if(!download_draft)return;
        auto p=map_download_progress();char info[128];const char* states[]={"Idle","Connecting","Downloading","Validating","Complete","Paused","Failed"};
        std::snprintf(info,sizeof(info),"%s | %llu / %llu bytes",states[unsigned(p.state)],(unsigned long long)p.received,(unsigned long long)p.total);label(info);
        if(map_download_busy()){button("Pause download",[](lv_event_t*){map_download_pause();});return;}

        if(download_edit==3){label("Discard staged download bytes? Installed maps are not affected.");destructive_button("Confirm discard",[](lv_event_t*){download_edit=0;message=map_download_discard()?"Pending transfer discarded.":"Cannot discard pending transfer.";render();});return;}
        if(download_edit){
            label(download_edit==1?"HTTPS download URL":download_edit==4?"Vault reference":"Destination path");
            profile_field=lv_textarea_create(content);lv_obj_set_width(profile_field,350);lv_textarea_set_one_line(profile_field,true);lv_textarea_set_max_length(profile_field,download_edit==1?255:download_edit==4?128:scope_path_capacity-1);
            lv_textarea_set_text(profile_field,download_edit==1?download_draft->url:download_edit==4?download_draft->auth.reference:download_draft->destination);
            profile_keyboard=watch_keyboard_create(screen,KeyboardProfile::Standard);
            lv_obj_add_event_cb(profile_keyboard,[](lv_event_t*){const char* t=lv_textarea_get_text(profile_field);if(download_edit==1)std::snprintf(download_draft->url,sizeof(download_draft->url),"%s",t);else if(download_edit==4)std::snprintf(download_draft->auth.reference,sizeof(download_draft->auth.reference),"%s",t);else std::snprintf(download_draft->destination,sizeof(download_draft->destination),"%s",t);download_edit=0;render();},LV_EVENT_READY,nullptr);
            lv_obj_add_event_cb(profile_keyboard,[](lv_event_t*){download_edit=0;render();},LV_EVENT_CANCEL,nullptr);watch_keyboard_show(profile_keyboard,profile_field);return;
        }
        label(download_draft->url[0]?download_draft->url:"Enter HTTPS URL");label(download_draft->destination[0]?download_draft->destination:"Enter destination under /maps/mapsdata");
        button("Edit download URL",[](lv_event_t*){download_edit=1;render();});button("Edit destination path",[](lv_event_t*){download_edit=2;render();});
        label(download_draft->auth.reference[0]?download_draft->auth.reference:"Authentication: none");button("Edit Vault reference",[](lv_event_t*){download_edit=4;render();});
        commit_button("Save download settings",[](lv_event_t*){message=save_download_preferences()?"Download settings saved.":"Invalid download settings or save failed.";render();});
        commit_button("Start / resume download",[](lv_event_t*){message=map_download_start(*download_draft)?"Download started.":"Invalid path, network/SD unavailable or worker busy.";render();});
        destructive_button("Discard pending download",[](lv_event_t*){download_edit=3;render();});
        label("Resume requires the same URL, destination and strong ETag. No overwrite.");return;
    }
    if(view==View::SearchIndex){
        auto progress=search_build_progress();char info[160];

        label(search_build_phase_name(progress.phase),0x55ddff);
        if(progress.source[0])label(progress.source);if(progress.output[0])label(progress.output);
        std::snprintf(info,sizeof(info),"Tiles: %lu | Locations: %lu\nPostings: %lu",(unsigned long)progress.tiles,(unsigned long)progress.records,(unsigned long)progress.postings);label(info);
        if(progress.total){std::snprintf(info,sizeof(info),"Stage: %lu / %lu",(unsigned long)progress.processed,(unsigned long)progress.total);label(info);}
        if(progress.message[0])label(progress.message);
        if(search_build_running()){button("Pause build",[](lv_event_t*){search_build_pause();render();});return;}
        if(build_discard_confirm){label("Discard only staged search build files? Installed indexes and maps are retained.");destructive_button("Confirm discard",[](lv_event_t*){build_discard_confirm=false;message=search_build_discard()?"":"SD busy, unavailable or insufficient memory.";render();});return;}
        if(selected_archive[0]){label(selected_archive);commit_button("Build search index",[](lv_event_t*){message=search_build_start(selected_archive)?"":"SD busy, insufficient memory or invalid archive.";render();});}
        commit_button("Resume interrupted build",[](lv_event_t*){message=search_build_resume()?"":"SD busy, unavailable or insufficient memory.";render();});
        destructive_button("Discard staged build",[](lv_event_t*){build_discard_confirm=true;render();});
        label("Explicit local build. Keep the source archive unchanged; charging recommended. Existing indexes are not overwritten.");return;
    }
    if(view==View::Indexes){

        nav_button("Search Index",[](lv_event_t*){selected_archive[0]=0;build_discard_confirm=false;release_index();view=View::SearchIndex;render();});
        button("Refresh indexes",[](lv_event_t*){index_page=0;request();});
        button("Force rebuild indexes",[](lv_event_t*){force_index=true;index_page=0;request();});
        label("Indexes are disposable. Rebuild does not change map files.");
        if(!loaded||!index_report)return;
        const auto& r=*index_report;char info[224];
        std::snprintf(info,sizeof(info),"Library: %u files | Active: %u archives\nOverlays: %u | Invalid/unsupported: %u\nPossible duplicate archives: %u%s",r.library.count,r.active,r.overlays,r.invalid,r.duplicates,r.truncated?" | Limit reached":"");label(info);
        std::snprintf(info,sizeof(info),"Reused %u | Inspected %u | Removed %u\nCatalog refresh: %lu ms\nRAM build: %lu ms\nSample lookup: %lu us",r.refresh.reused,r.refresh.inspected,r.refresh.removed,(unsigned long)r.refresh.duration_ms,(unsigned long)r.active_ms,(unsigned long)r.lookup_us);label(info);
        std::snprintf(info,sizeof(info),"Catalog: %lu bytes (%s)\nRAM selection: %lu bytes (%s)",(unsigned long)r.catalog_bytes,r.refresh.cache_written?"written":r.refresh.cache_read?"reused":"not saved",(unsigned long)r.active_bytes,r.active_ready?"ready":"failed");label(info);
        const auto perf=last_tile_stats();
        if(perf.opens){
            label("Last local map session (cumulative)");
            std::snprintf(info,sizeof(info),"Opens %u | Header hits %u | Paired reads %u\nRoot hits %u | Leaf hits %u | Misses %u\nParent tiles %u | Directory cache %u KiB",
                unsigned(perf.opens),unsigned(perf.header_hits),unsigned(perf.paired),unsigned(perf.root_hits),
                unsigned(perf.leaf_hits),unsigned(perf.misses),unsigned(perf.parents),unsigned(perf.bytes/1024));label(info);
            std::snprintf(info,sizeof(info),"Open/header %u ms | Lookup %u ms\nRead/seek %u ms | Inflate %u ms\nRender %u ms",
                unsigned(perf.open_ms),unsigned(perf.directory_ms),unsigned(perf.read_ms),unsigned(perf.inflate_ms),unsigned(perf.render_ms));label(info);
        }
        label("Archive candidates by zoom:");
        for(int z=0;z<=max_zoom;z+=5){char line[100]{};size_t used=0;for(int j=z;j<z+5&&j<=max_zoom;++j){int n=std::snprintf(line+used,sizeof(line)-used,"z%d:%u  ",j,r.zoom_counts[j]);if(n<0||size_t(n)>=sizeof(line)-used)break;used+=n;}label(line);}
        label("Library files (header compatibility, not full verification)",0x55ddff);
        unsigned end=std::min(r.library.count,(index_page+1)*5);
        for(unsigned i=index_page*5;i<end;++i){
            const auto& e=r.library.entries[i];label(e.pack.path);
            const char* status=e.status==LibraryStatus::Compatible?"Compatible":e.status==LibraryStatus::Overlay?"Overlay discovered":e.status==LibraryStatus::Unsupported?"Unsupported":"Unreadable / invalid";
            std::snprintf(info,sizeof(info),"%s | %llu bytes",status,(unsigned long long)e.bytes);label(info,e.status==LibraryStatus::Unreadable||e.status==LibraryStatus::Unsupported?0xff8888:0xe0e8eb);
            if(e.issue!=FileIssue::None)label(file_issue_name(e.issue),0xffda45);
            if(e.kind==LayerKind::Archive){std::snprintf(info,sizeof(info),"%s | z%u-%u | %u part(s)",e.pack.tile_type==1?"Vector":e.pack.tile_type==2?"Raster":"Unknown",unsigned(e.pack.min_zoom),unsigned(e.pack.max_zoom),unsigned(e.parts));label(info);}
            if(e.status==LibraryStatus::Compatible&&e.kind==LayerKind::Archive&&e.pack.tile_type==1&&valid_archive_path(e.pack.path)&&!search_build_running())button("Build search index for this archive",[](lv_event_t* ev){unsigned i=unsigned(reinterpret_cast<uintptr_t>(lv_event_get_user_data(ev)));if(!index_report||i>=index_report->library.count)return;std::snprintf(selected_archive,sizeof(selected_archive),"%s",index_report->library.entries[i].pack.path);build_discard_confirm=false;release_index();view=View::SearchIndex;message="";render();},i);
            for(unsigned j=0;j<i;++j)if(possible_duplicate(e,r.library.entries[j])){label("Possible duplicate (not automatically removed)",0xffda45);break;}
        }
        if(index_page)button("Previous files",[](lv_event_t*){--index_page;render();});
        if(end<r.library.count)button("Next files",[](lv_event_t*){++index_page;render();});
        return;
    }
    if(view==View::Pack){
        if(pack_edit){
            label("New archive filename (include .pmtiles)");
            profile_field=lv_textarea_create(content);lv_obj_set_width(profile_field,350);lv_textarea_set_one_line(profile_field,true);lv_textarea_set_max_length(profile_field,79);
            lv_textarea_set_text(profile_field,std::strrchr(selected_archive,'/')+1);
            profile_keyboard=watch_keyboard_create(screen,KeyboardProfile::Standard);
            lv_obj_add_event_cb(profile_keyboard,[](lv_event_t*){
                const char* name=lv_textarea_get_text(profile_field);
                char path[scope_path_capacity];size_t prefix=size_t(std::strrchr(selected_archive,'/')-selected_archive)+1;
                int n=std::snprintf(path,sizeof(path),"%.*s%s",int(prefix),selected_archive,name);
                if(std::strchr(name,'/')||n<0||size_t(n)>=sizeof(path)||!valid_archive_path(path)){message="Invalid archive name.";pack_edit=false;render();return;}
                pack_edit=false;pack_request(PackAction::Rename,path);
            },LV_EVENT_READY,nullptr);
            lv_obj_add_event_cb(profile_keyboard,[](lv_event_t*){pack_edit=false;render();},LV_EVENT_CANCEL,nullptr);
            watch_keyboard_show(profile_keyboard,profile_field);return;
        }
        label(selected_archive,0x55ddff);
        if(pack_confirm){
            label("Permanently delete this map pack?",0xff8888);
            destructive_button("Confirm delete",[](lv_event_t*){pack_confirm=false;pack_request(PackAction::Delete);});
            return;
        }
        if(outcome&&operation&&operation->action==PackAction::Inspect){
            auto& d=outcome->details;char info[192];
            std::snprintf(info,sizeof(info),"%s | %llu bytes | %u part(s)\nZoom %u-%u\n%s",
                d.tile_type==1?"Vector":d.tile_type==2?"Raster":"Unknown",
                (unsigned long long)d.bytes,d.parts,unsigned(d.min_zoom),unsigned(d.max_zoom),
                d.compatible?(d.root_valid?"Header/root verified":"Root unverified"):"Unsupported or invalid");
            label(info);
            if(d.sampled){
                std::snprintf(info,sizeof(info),"Tile samples readable: %u/%u",d.passed,d.sampled);
                label(info,d.passed==d.sampled?0x55ddff:0xff9955);
            }
            if(d.bounds){std::snprintf(info,sizeof(info),"Bounds %.4f, %.4f to %.4f, %.4f",d.west,d.south,d.east,d.north);label(info);}
        }
        button("Validate again",[](lv_event_t*){pack_request(PackAction::Inspect);});
        button("Rename archive",[](lv_event_t*){pack_edit=true;render();});
        destructive_button("Delete archive",[](lv_event_t*){pack_confirm=true;render();});return;
    }
    if(view==View::Routing){
        if(routing_edit){
            label(routing_edit==1?"Routing endpoint":"Vault reference");
            profile_field=lv_textarea_create(content);lv_obj_set_width(profile_field,340);lv_textarea_set_one_line(profile_field,true);lv_textarea_set_max_length(profile_field,routing_edit==1?255:128);lv_textarea_set_text(profile_field,routing_edit==1?routing_draft->url:routing_draft->auth.reference);
            profile_keyboard=watch_keyboard_create(screen,KeyboardProfile::Standard);
            lv_obj_add_event_cb(profile_keyboard,[](lv_event_t*){const char* t=lv_textarea_get_text(profile_field);if(routing_edit==1)std::snprintf(routing_draft->url,sizeof(routing_draft->url),"%s",t);else std::snprintf(routing_draft->auth.reference,sizeof(routing_draft->auth.reference),"%s",t);routing_edit=0;render();},LV_EVENT_READY,nullptr);
            lv_obj_add_event_cb(profile_keyboard,[](lv_event_t*){routing_edit=0;render();},LV_EVENT_CANCEL,nullptr);watch_keyboard_show(profile_keyboard,profile_field);return;
        }
        toggle("Provider enabled",routing_draft->enabled,[](lv_event_t* e){routing_draft->enabled=checked(e);});
        dropdown("Protocol","CALLISTO JSON\nValhalla",unsigned(delegated_route_protocol(*routing_draft)),[](lv_event_t* e){routing_draft->version=2;routing_draft->protocol=RouteProtocol(choice(e));});
        label(routing_draft->url[0]?routing_draft->url:"No endpoint configured.");button("Edit routing endpoint",[](lv_event_t*){routing_edit=1;render();});
        label(routing_draft->auth.reference[0]?routing_draft->auth.reference:"Authentication: none");button("Edit Vault reference",[](lv_event_t*){routing_edit=2;render();});
        toggle("Allow private HTTP",routing_draft->allow_http,[](lv_event_t* e){routing_draft->allow_http=checked(e);});
        char line[64];std::snprintf(line,sizeof(line),"Timeout: %u seconds",unsigned(routing_draft->timeout_s));button(line,[](lv_event_t*){routing_draft->timeout_s=routing_draft->timeout_s>=120?5:routing_draft->timeout_s+5;render();});
        label("HTTPS verified; private numeric IPv4 HTTP only without credentials. Use the Delegated route engine to send coordinates. For Valhalla enter the full /route endpoint.");
        commit_button("Save routing provider",[](lv_event_t*){message=save_delegated_route_config(*routing_draft)?"Routing provider saved.":"Invalid endpoint or authentication settings.";render();});
        return;
    }
    if(view==View::SearchProvider){
        if(search_edit){
            label(search_edit==1?"Search endpoint":"Vault reference");
            profile_field=lv_textarea_create(content);lv_obj_set_width(profile_field,340);lv_textarea_set_one_line(profile_field,true);lv_textarea_set_max_length(profile_field,search_edit==1?255:128);
            lv_textarea_set_text(profile_field,search_edit==1?search_draft->url:search_draft->auth.reference);
            profile_keyboard=watch_keyboard_create(screen,KeyboardProfile::Standard);
            lv_obj_add_event_cb(profile_keyboard,[](lv_event_t*){const char* t=lv_textarea_get_text(profile_field);if(search_edit==1)std::snprintf(search_draft->url,sizeof(search_draft->url),"%s",t);else std::snprintf(search_draft->auth.reference,sizeof(search_draft->auth.reference),"%s",t);search_edit=0;render();},LV_EVENT_READY,nullptr);
            lv_obj_add_event_cb(profile_keyboard,[](lv_event_t*){search_edit=0;render();},LV_EVENT_CANCEL,nullptr);watch_keyboard_show(profile_keyboard,profile_field);return;
        }
        dropdown("Mode","Offline\nAuto (offline first)\nOnline (local + remote)",unsigned(search_draft->mode),[](lv_event_t* e){search_draft->mode=Connectivity(choice(e));});
        label(search_draft->url[0]?search_draft->url:"No endpoint configured.");button("Edit search endpoint",[](lv_event_t*){search_edit=1;render();});
        label(search_draft->auth.reference[0]?search_draft->auth.reference:"Authentication: none");button("Edit Vault reference",[](lv_event_t*){search_edit=2;render();});
        toggle("Allow private HTTP",search_draft->allow_http,[](lv_event_t* e){search_draft->allow_http=checked(e);});
        char line[64];std::snprintf(line,sizeof(line),"Timeout: %u seconds",unsigned(search_draft->timeout_s));button(line,[](lv_event_t*){search_draft->timeout_s=search_draft->timeout_s>=120?5:search_draft->timeout_s+5;render();});
        label("CALLISTO JSON search. Only the typed query is sent; no GPS coordinates or personal records.");
        commit_button("Save search provider",[](lv_event_t*){message=save_remote_search_config(*search_draft)?"Search provider saved.":"Invalid endpoint or authentication settings.";render();});
        return;
    }
    if(view==View::Connectivity){
        if(cache_clear_confirm){
            label("Delete all downloaded cache tiles? Installed map packs are not affected.",0xff8888);
            destructive_button("Confirm clear cache",[](lv_event_t*){clear_cache_request();});
            return;
        }
        if(online_edit){
            label(online_edit==1?"HTTPS URL":online_edit==3?"Vault reference":"Attribution");
            profile_field=lv_textarea_create(content);lv_obj_set_width(profile_field,350);lv_textarea_set_one_line(profile_field,true);
            lv_textarea_set_max_length(profile_field,online_edit==1?255:online_edit==3?128:127);
            lv_textarea_set_text(profile_field,online_edit==1?online_draft->url:online_edit==3?online_draft->auth.reference:online_draft->attribution);
            profile_keyboard=watch_keyboard_create(screen,KeyboardProfile::Standard);
            lv_obj_add_event_cb(profile_keyboard,[](lv_event_t*){
                const char* t=lv_textarea_get_text(profile_field);
                if(online_edit==1)std::snprintf(online_draft->url,sizeof(online_draft->url),"%s",t);
                else if(online_edit==3)std::snprintf(online_draft->auth.reference,sizeof(online_draft->auth.reference),"%s",t);
                else std::snprintf(online_draft->attribution,sizeof(online_draft->attribution),"%s",t);
                online_edit=0;render();
            },LV_EVENT_READY,nullptr);
            lv_obj_add_event_cb(profile_keyboard,[](lv_event_t*){online_edit=0;render();},LV_EVENT_CANCEL,nullptr);
            watch_keyboard_show(profile_keyboard,profile_field);return;
        }
        if(!online_advanced){
        toggle("Provider enabled",online_draft->selected,[](lv_event_t* e){online_draft->selected=checked(e);});
        dropdown("Provider type","XYZ PNG\nXYZ MVT\nRemote PMTiles",unsigned(online_draft->type),[](lv_event_t* e){online_draft->type=OnlineType(choice(e));online_draft->role=SourceRole::Auto;});
        dropdown("Mode","Offline\nAuto (offline first)\nOnline (network first)",unsigned(online_draft->mode),[](lv_event_t* e){online_draft->mode=Connectivity(choice(e));});
        label(online_draft->url[0]?online_draft->url:"No online provider configured");
        label(online_draft->attribution[0]?online_draft->attribution:"Provider attribution required");
        label("HTTPS tile templates or PMTiles archive URLs. Offline is the default.");
        label("Online requests reveal the viewed map area to your provider.");
        button("Edit HTTPS URL",[](lv_event_t*){online_edit=1;render();});
        button("Edit attribution",[](lv_event_t*){online_edit=2;render();});
        label(online_draft->auth.reference[0]?online_draft->auth.reference:"Authentication: none");button("Edit Vault reference",[](lv_event_t*){online_edit=3;render();});
        label("Vault API record: user maps, detail exact HTTPS origin, secret complete Authorization value; custom fields are headers. Empty reference = none.");
        nav_button("Advanced map settings",[](lv_event_t*){online_advanced=true;render();});
        }else{

        char layer_setting[72];std::snprintf(layer_setting,sizeof(layer_setting),"Role: %s",source_role_name(online_draft->role));
        button(layer_setting,[](lv_event_t*){for(unsigned i=0;i<4;++i){online_draft->role=SourceRole((unsigned(online_draft->role)+1)%4);if(!(online_draft->type==OnlineType::PNG&&online_draft->role==SourceRole::VectorOverlay)&&!(online_draft->type==OnlineType::MVT&&online_draft->role==SourceRole::RasterOverlay))break;}render();});
        std::snprintf(layer_setting,sizeof(layer_setting),"Priority: %u",unsigned(online_draft->priority));
        button(layer_setting,[](lv_event_t*){online_draft->priority=(online_draft->priority+10)%110;render();});
        if(online_source_role(*online_draft)!=SourceRole::Base){
            std::snprintf(layer_setting,sizeof(layer_setting),"Group: %u (%s)",unsigned(online_draft->group),online_draft->group?"exclusive":"additive");
            button(layer_setting,[](lv_event_t*){online_draft->group=(online_draft->group+1)%5;render();});
            std::snprintf(layer_setting,sizeof(layer_setting),"Opacity: %u%%",unsigned(online_draft->opacity));
            button(layer_setting,[](lv_event_t*){online_draft->opacity=(online_draft->opacity+20)%120;render();});
            std::snprintf(layer_setting,sizeof(layer_setting),"Layer order: %u",unsigned(online_draft->order));
            button(layer_setting,[](lv_event_t*){online_draft->order=(online_draft->order+1)%8;render();});
        }
        char range[48];std::snprintf(range,sizeof(range),"Online zoom: %u-%u",unsigned(online_draft->min_zoom),unsigned(online_draft->max_zoom));label(range);
        button("Change minimum zoom",[](lv_event_t*){online_draft->min_zoom=(online_draft->min_zoom+1)%(online_draft->max_zoom+1);render();});
        button("Change maximum zoom",[](lv_event_t*){online_draft->max_zoom=online_draft->max_zoom>=18?online_draft->min_zoom:online_draft->max_zoom+1;render();});
        toggle("Disk cache",online_draft->cache_enabled,[](lv_event_t* e){online_draft->cache_enabled=checked(e);});
        label("Enable only if your provider permits persistent caching.");
        destructive_button("Clear downloaded tile cache",[](lv_event_t*){cache_clear_confirm=true;render();});
        }
        commit_button("Save map provider",[](lv_event_t*){
            if(!save_online_config(*online_draft)){message="Invalid HTTPS template / attribution or save failed.";render();return;}
            message="Map provider saved.";online_advanced=false;view=View::Providers;render();
        });
        return;
    }
    if(view==View::Home){
    if(crash_maps_blocked()){label("Previous Maps operation interrupted. SD scan paused.");button("Retry Maps initialization",[](lv_event_t*){crash_maps_retry();release_index();release_catalog();std::free(rules);rules=nullptr;map_screen_manager_return(true);});}
    nav_button("Map Profiles",[](lv_event_t*){view=View::Profiles;profile_edit=false;profile_detail=-1;profile_confirm_delete=false;release_catalog();render();});
    nav_button("Map Collections",[](lv_event_t*){view=View::Collections;render();});
    nav_button("Providers",[](lv_event_t*){message="";view=View::Providers;render();});
    nav_button("Download Map Data",[](lv_event_t*){
        if(!recovery_operation_allowed(RecoveryOperation::MapDownload)){message="Downloads quarantined. Use Diagnostics / Recovery Manager.";render();return;}
        crash_mark(CrashLane::UI,"tool:gps/map","Download Map Data","Load download settings");
        if(!download_draft){
            auto request=map_config_scratch<DownloadRequest>();
            auto c=map_config_scratch<MapProfileConfig>();
            if(!request||!c){message="Not enough memory.";render();return;}
            if(load_active_profile_config(*c))*request=c->download;
            download_draft=request.release();
        }
        message="";download_edit=0;view=View::Download;release_catalog();render();
    });
    nav_button("Index Manager",[](lv_event_t*){release_catalog();view=View::Indexes;index_page=0;request();});
    return;
    }
    if(view==View::Providers){
    nav_button("Map Provider",[](lv_event_t*){
        if(!online_draft){auto* p=storage_allocate(1024);if(!p){message="Not enough memory.";render();return;}online_draft=new(p) OnlineConfig{};}
        load_online_config(*online_draft);message="";online_edit=0;online_advanced=false;cache_clear_confirm=false;view=View::Connectivity;release_catalog();render();
    });
    nav_button("Search Provider",[](lv_event_t*){if(!search_draft){auto* p=storage_allocate(sizeof(RemoteSearchConfig));if(!p){message="Not enough memory.";render();return;}search_draft=new(p) RemoteSearchConfig{};}load_remote_search_config(*search_draft);message="";search_edit=0;view=View::SearchProvider;release_catalog();render();});
    nav_button("Routing Provider",[](lv_event_t*){if(!routing_draft){auto* p=storage_allocate(1024);if(!p){message="Not enough memory.";render();return;}routing_draft=new(p) DelegatedRouteConfig{};}load_delegated_route_config(*routing_draft);message="";routing_edit=0;view=View::Routing;release_catalog();render();});

    return;
    }
    if(view==View::Profiles){

        if(profile_edit){
            label(profile_rename?"Rename profile":"Save current Maps settings");
            profile_field=lv_textarea_create(content);lv_obj_set_width(profile_field,350);lv_textarea_set_one_line(profile_field,true);lv_textarea_set_max_length(profile_field,profile_name_capacity-1);
            char name[profile_name_capacity]{};if(map_profile_name(profile_slot,name,sizeof(name)))lv_textarea_set_text(profile_field,name);
            profile_keyboard=watch_keyboard_create(screen,KeyboardProfile::Standard);
            lv_obj_add_event_cb(profile_keyboard,[](lv_event_t*){
                auto c=map_config_scratch<MapProfileConfig>();if(!c){message="Not enough memory.";return;}capture_profile(*c);
                const char* name=lv_textarea_get_text(profile_field);
                bool ok=profile_rename?rename_full_map_profile(profile_slot,name):save_full_map_profile(profile_slot,name,draft,*rules,*c);
                if(!ok){message="Profile save failed. Check configuration and name.";return;}
                profile_edit=false;profile_detail=int(profile_slot);message="Profile saved.";render();
            },LV_EVENT_READY,nullptr);
            lv_obj_add_event_cb(profile_keyboard,[](lv_event_t*){profile_edit=false;render();},LV_EVENT_CANCEL,nullptr);
            watch_keyboard_show(profile_keyboard,profile_field);return;
        }
        if(profile_detail>=0){
            unsigned slot=unsigned(profile_detail);char name[profile_name_capacity]{};
            if(profile_confirm_delete){
                if(map_profile_name(slot,name,sizeof(name)))label(name,0x55ddff);
                label("Delete this saved profile? Active settings are retained.");
                destructive_button("Confirm delete",[](lv_event_t*){if(delete_map_profile(unsigned(profile_detail))){profile_detail=-1;message="Profile deleted.";}else message="Delete failed.";profile_confirm_delete=false;render();});
                return;
            }
            auto* r=static_cast<LayerRules*>(storage_allocate(sizeof(LayerRules)));if(!r){label("Not enough memory.");return;}new(r) LayerRules{};
            auto s=map_config_scratch<Scope>();auto config=map_config_scratch<MapProfileConfig>();
            if(!s||!config){std::free(r);label("Not enough memory.");return;}
            const auto& c=*config;bool legacy=false;bool ok=load_full_map_profile(slot,name,*s,*r,*config,legacy);
            if(ok){
                label(name,0x55ddff);
                if(legacy)label("Legacy collection-only profile; applying retains current other settings.");
                char info[100];std::snprintf(info,sizeof(info),"%u collections | %u file overrides",collection_count(*s),r->count);label(info);
                for(unsigned i=0;i<collection_count(*s);++i)label(collection_path(*s,i));
                if(!legacy){
                    label(connectivity_name(c.online.mode));label(c.online.url[0]?c.online.url:"Map provider: not configured");
                    label(route_protocol_name(delegated_route_protocol(c.routing)));label(c.routing.url[0]?c.routing.url:"Routing provider: not configured");
                    label(c.remote_search.mode==Connectivity::Offline?"Search: Offline":c.remote_search.mode==Connectivity::Auto?"Search: Auto":"Search: Online");label(c.remote_search.url[0]?c.remote_search.url:"Search provider: not configured");
                    label(c.download.url[0]?c.download.url:"Download: not configured");
                    label(c.download.destination);label(travel_profile_name(TravelProfile(c.travel)));
                }
            }std::free(r);
            if(ok){
                commit_button("Apply profile",[](lv_event_t*){apply_profile(unsigned(profile_detail));});
                commit_button("Update from current settings",[](lv_event_t*){profile_slot=unsigned(profile_detail);profile_rename=false;profile_edit=true;render();});
                button("Rename",[](lv_event_t*){profile_slot=unsigned(profile_detail);profile_rename=true;profile_edit=true;render();});
                destructive_button("Delete profile",[](lv_event_t*){profile_confirm_delete=true;render();});
            }else label("Profile unavailable.");
            return;
        }
        for(unsigned i=0;i<profile_limit;++i){
            char name[profile_name_capacity]{},title[64];bool exists=map_profile_name(i,name,sizeof(name));
            std::snprintf(title,sizeof(title),"%u: %s",i+1,exists?name:"Save current as new");
            nav_button(title,[](lv_event_t* e){unsigned i=unsigned(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));char name[profile_name_capacity]{};if(map_profile_name(i,name,sizeof(name)))profile_detail=int(i);else{profile_slot=i;profile_rename=false;profile_edit=true;}render();},i);
        }return;
    }
    if(view==View::Collections){
        nav_button("Browse & Select",[](lv_event_t*){folders_parent=View::Collections;view=View::Folders;std::snprintf(folder,sizeof(folder),"%s",map_data_root);page=0;request();});
        nav_button("Selected Collections",[](lv_event_t*){view=View::SelectedCollections;render();});
        nav_button("Manage Files",[](lv_event_t*){inbox=false;view=View::Layers;layer_page=0;request();});
        dropdown("Basemap preference","Vector (default)\nRaster\nVector only\nRaster only\nNone\nHybrid",unsigned(draft.basemap),[](lv_event_t* e){draft.basemap=BasemapPreference(choice(e));mark_collection_dirty();});
        dropdown("Overlap preference","Map priority\nPrimary folder first\nMost specific coverage",unsigned(draft.overlap),[](lv_event_t* e){draft.overlap=OverlapPreference(choice(e));mark_collection_dirty();});
        commit_button("Apply collection settings",apply);
        return;
    }
    if(view==View::SelectedCollections){
        if(!collection_count(draft))label("None selected.");
        for(unsigned i=0;i<collection_count(draft);++i){label(collection_path(draft,i));destructive_button("Remove selection",remove_selected,i);}
        if(collection_count(draft))destructive_button("Clear all selections",[](lv_event_t*){clear_collections(draft);dirty=true;render();});
        commit_button("Apply collection settings",apply);
        return;
    }
    if(view==View::Layers){
        nav_button("Browse & Select",[](lv_event_t*){inbox=false;folders_parent=View::Layers;view=View::Folders;std::snprintf(folder,sizeof(folder),"%s",map_data_root);page=0;release_catalog();request();});
        if(dirty||rules_dirty||pack_changed)commit_button("Apply collection settings",apply);
        button("Refresh files",[](lv_event_t*){layer_page=0;request();});
        if(loaded&&catalog){
            if(catalog->missing)label("Some selected data is missing or unavailable (check Vault and SD).",0xffda45);
            if(inbox)label(collection_count(draft)==1?"Import inbox - destination: selected collection":"Select exactly one collection to import an archive.",0x55ddff);
            unsigned skipped=0;for(unsigned i=0;i<catalog->count;++i)skipped+=catalog->layers[i].issue!=FileIssue::None;
            char summary[80];std::snprintf(summary,sizeof(summary),"%u discovered files, %u skipped%s",catalog->count,skipped,catalog->truncated?" (limit reached)":"");label(summary);
            const char* kinds[]={"PMTiles","GPX","GeoJSON","KML","Waypoint group","Car location history","Unknown data","Recorded track"};
            const unsigned end=std::min(catalog->count,(layer_page+1)*4);
            for(unsigned i=layer_page*4;i<end;++i){
                auto& item=catalog->layers[i];auto rule=layer_rule(*rules,item.path);
                const char* kind=item.kind==LayerKind::Archive?(item.tile_type==1?"Vector PMTiles":item.tile_type==2?"Raster PMTiles":"Unsupported / invalid PMTiles"):kinds[unsigned(item.kind)];
                label(kind,0x55ddff);label(item.path);
                if(item.issue!=FileIssue::None){label(file_issue_name(item.issue),0xffda45);continue;}
                if(inbox)continue;
                button(rule.enabled?"Enabled - tap to disable":"Disabled - tap to enable",[](lv_event_t* e){
                    unsigned i=unsigned(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));auto r=layer_rule(*rules,catalog->layers[i].path);r.enabled=!r.enabled;
                    apply_file_rule(r);
                },i);
                if(item.kind==LayerKind::Archive){
                    button(expanded_file==i?"Hide file details":"File details",[](lv_event_t* e){
                        unsigned index=unsigned(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));
                        expanded_file=expanded_file==index?scoped_limit:index;render();
                    },i);
                    if(expanded_file!=i)continue;
                    if(valid_archive_path(item.path))nav_button("Archive details / manage",open_pack,i);
                    char role[64];std::snprintf(role,sizeof(role),"Role: %s",source_role_name(rule.role));
                    button(role,[](lv_event_t* e){
                        unsigned i=unsigned(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));auto& item=catalog->layers[i];auto r=layer_rule(*rules,item.path);
                        auto overlay=item.tile_type==1?SourceRole::VectorOverlay:SourceRole::RasterOverlay;
                        r.role=r.role==SourceRole::Auto?SourceRole::Base:r.role==SourceRole::Base?overlay:SourceRole::Auto;
                        apply_file_rule(r);
                    },i);
                    if(rule.role==SourceRole::RasterOverlay||rule.role==SourceRole::VectorOverlay){
                        char setting[64];std::snprintf(setting,sizeof(setting),"Group: %u (%s)",unsigned(rule.group),rule.group?"exclusive":"additive");
                        button(setting,[](lv_event_t* e){unsigned i=unsigned(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));auto r=layer_rule(*rules,catalog->layers[i].path);r.group=(r.group+1)%5;apply_file_rule(r);},i);
                        std::snprintf(setting,sizeof(setting),"Opacity: %u%%",unsigned(rule.opacity));
                        button(setting,[](lv_event_t* e){unsigned i=unsigned(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));auto r=layer_rule(*rules,catalog->layers[i].path);r.opacity=r.opacity>=100?20:std::min(100,int(r.opacity)+20);apply_file_rule(r);},i);
                        std::snprintf(setting,sizeof(setting),"Layer order: %u",unsigned(rule.order));
                        button(setting,[](lv_event_t* e){unsigned i=unsigned(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));auto r=layer_rule(*rules,catalog->layers[i].path);r.order=(r.order+1)%8;apply_file_rule(r);},i);
                    }
                    char setting[64];std::snprintf(setting,sizeof(setting),"Minimum display zoom: %u",unsigned(rule.min_zoom));
                    button(setting,[](lv_event_t* e){unsigned i=unsigned(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));auto r=layer_rule(*rules,catalog->layers[i].path);r.min_zoom=(r.min_zoom+1)%(r.max_zoom+1);apply_file_rule(r);},i);
                    std::snprintf(setting,sizeof(setting),"Maximum display zoom: %u",unsigned(rule.max_zoom));
                    button(setting,[](lv_event_t* e){unsigned i=unsigned(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));auto r=layer_rule(*rules,catalog->layers[i].path);r.max_zoom=r.max_zoom>=18?r.min_zoom:r.max_zoom+1;apply_file_rule(r);},i);
                    char priority[48];std::snprintf(priority,sizeof(priority),"Priority %u (tap to change)",unsigned(rule.priority));
                    button(priority,[](lv_event_t* e){
                        unsigned i=unsigned(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));auto r=layer_rule(*rules,catalog->layers[i].path);r.priority=(r.priority+10)%110;
                        apply_file_rule(r);
                    },i);
                }
            }
            if(layer_page)button("Previous files",[](lv_event_t*){--layer_page;render();});
            if(end<catalog->count)button("Next files",[](lv_event_t*){++layer_page;render();});
        }
        return;
    }
    label(folder,0x55ddff);
    label("Select folders or files. GPS collections are selected separately.");
    button(collection_selected(draft,folder)?"Deselect this folder":collection_covers(draft,folder)?"Included by parent":"Select this folder",toggle_current);
    if(map_folder_root(folder)&&std::strcmp(folder,map_folder_root(folder)))nav_button("Parent folder",parent);
    button("Refresh folders",[](lv_event_t*){request();});
    if(loaded&&listing){
        if(!listing->count)label("No supported files or subfolders here.");
        for(unsigned i=0;i<listing->count;++i){
            char path[scope_path_capacity];int n=std::snprintf(path,sizeof(path),"%s/%s",folder,listing->names[i]);if(n<0||size_t(n)>=sizeof(path))continue;
            char title[104];std::snprintf(title,sizeof(title),"%s %s",collection_mark(path),listing->names[i]);
            if(listing->files[i])button(title,toggle_listed,i);
            else {
                auto* row=lv_obj_create(content);lv_obj_remove_style_all(row);lv_obj_set_size(row,350,52);lv_obj_clear_flag(row,LV_OBJ_FLAG_SCROLLABLE);
                auto* select=lv_button_create(row);lv_obj_set_size(select,282,52);lv_obj_align(select,LV_ALIGN_LEFT_MID,0,0);style_button(select,action_color);
                auto* name=lv_label_create(select);lv_obj_set_width(name,258);lv_label_set_long_mode(name,LV_LABEL_LONG_DOT);lv_obj_set_style_text_font(name,&lv_font_montserrat_16,0);lv_obj_set_style_text_color(name,lv_color_hex(0xF1F6FA),0);lv_label_set_text(name,title);lv_obj_align(name,LV_ALIGN_LEFT_MID,12,0);
                lv_obj_add_event_cb(select,toggle_listed,LV_EVENT_CLICKED,reinterpret_cast<void*>(uintptr_t(i)));
                auto* open=lv_button_create(row);lv_obj_set_size(open,58,52);lv_obj_align(open,LV_ALIGN_RIGHT_MID,0,0);style_button(open,navigation_color);
                auto* arrow=lv_label_create(open);lv_label_set_text(arrow,LV_SYMBOL_RIGHT);lv_obj_set_style_text_color(arrow,lv_color_hex(0xF1F6FA),0);lv_obj_center(arrow);
                lv_obj_add_event_cb(open,child,LV_EVENT_CLICKED,reinterpret_cast<void*>(uintptr_t(i)));
            }
        }
        if(page)button("Previous page",[](lv_event_t*){--page;request();});
        if(listing->more)button("Next page",[](lv_event_t*){++page;request();});
    }
    commit_button("Apply collection settings",apply);
}
void poll(lv_timer_t*){
    auto download=map_download_progress();
    if(download.state!=last_download_state){last_download_state=download.state;if(download.state==DownloadState::Complete){pack_changed=true;maps::notify_map_change(map_data_root);maps::invalidate_scope_index();}if(view==View::Download&&lv_screen_active()==screen&&!download_edit)render();}
    search_build_tick();
    if(view==View::SearchIndex&&lv_screen_active()==screen&&!power_screen_off()&&!power_screen_locked()&&!build_discard_confirm){static uint32_t last=0;static SearchBuildPhase phase=SearchBuildPhase::Idle;auto p=search_build_progress();if(p.phase!=phase||(search_build_running()&&millis()-last>=1000)){phase=p.phase;last=millis();render();}}
    if(view==View::Download&&lv_screen_active()==screen&&map_download_busy()){static uint32_t last=0;if(millis()-last>=1000){last=millis();render();}}
    if(!busy||!done.load(std::memory_order_acquire))return;
    busy=false;
    if(cache_clear_busy){cache_clear_busy=false;message=ok&&generation==storage_stats().media_generation?"Downloaded cache cleared.":"Cache clear failed or card changed.";if(lv_screen_active()==screen)render();return;}
    if(pack_busy){
        pack_busy=false;
        bool current=generation==storage_stats().media_generation;
        if(ok&&current&&outcome&&outcome->changed){
            pack_changed=true;maps::invalidate_scope_index();
            if(rules&&operation&&outcome->success){
                rules_dirty=true;
                auto rule=layer_rule(*rules,operation->source);
                LayerRule cleared{};std::snprintf(cleared.path,sizeof(cleared.path),"%s",rule.path);set_layer_rule(*rules,cleared);
                if(operation->action!=PackAction::Delete){std::snprintf(rule.path,sizeof(rule.path),"%s",operation->destination);set_layer_rule(*rules,rule);}
            }
        }
        message=ok&&current&&outcome?outcome->message:"Card changed or operation cancelled.";
        if(lv_screen_active()==screen){
            if(outcome&&outcome->success&&operation->action!=PackAction::Inspect){view=View::Layers;layer_page=0;request();}
            else render();
        }else release_catalog();
        return;
    }
    loaded=ok&&generation==storage_stats().media_generation;
    if(applying_collections){
        applying_collections=false;
        if(lv_screen_active()!=screen){release_index();release_catalog();return;}
        if(!loaded||!index_report||!index_report->active_ready){message="Index preparation failed. Previous collections retained. Retry.";release_index();render();return;}
        finish_apply(true);return;
    }
    if(!loaded&&view==View::Folders)release_listing();
    if(loaded&&view==View::Layers)layer_generation=generation;
    if(view==View::Indexes){if(loaded){pack_changed=true;maps::invalidate_scope_index();}else release_index();}
    message=loaded?(pack_changed?"Map files changed. Apply to save updated file preferences.":""):"Unable to read selected folders. Refresh.";
    if(lv_screen_active()==screen)render();else{release_index();release_catalog();}
}
}
void map_manager_show(){
    if(busy)return;
    release_catalog();
    if(!draft_ptr){auto* mem=storage_allocate(sizeof(Scope));if(!mem)return;draft_ptr=new(mem) Scope{};}
    if(!rules){auto* mem=storage_allocate(sizeof(LayerRules));if(!mem)return;rules=new(mem) LayerRules{};}
    settings_ready=load_map_settings(draft,*rules);
    profile_edit=false;profile_detail=-1;profile_confirm_delete=false;download_edit=online_edit=routing_edit=search_edit=0;online_advanced=cache_clear_confirm=build_discard_confirm=false;pack_edit=false;pack_confirm=false;pack_changed=file_rules_applied=false;inbox=false;dirty=rules_dirty=false;view=View::Home;page=0;message="";
    std::snprintf(folder,sizeof(folder),"%s",map_data_root);
    if(!screen){
        screen=owned_screen_create("tool:gps/map","Map Manager");lv_obj_set_style_bg_color(screen,lv_color_black(),0);
        // Home can bypass Back. A pending read keeps the page until poll() sees completion.
        lv_obj_add_event_cb(screen,[](lv_event_t*){if(!busy)release_listing();},LV_EVENT_SCREEN_UNLOADED,nullptr);
        lv_obj_set_style_pad_all(screen,0,0);lv_obj_clear_flag(screen,LV_OBJ_FLAG_SCROLLABLE);

        lv_timer_create(poll,100,nullptr);
    }
    lv_scr_load(screen);render();
}
bool map_manager_back(){
    if(!screen||lv_screen_active()!=screen)return false;
    if(busy)return true;
    if(view==View::Download){if(download_edit){download_edit=0;}else{view=View::Home;message="";}render();return true;}
    if(view==View::SearchIndex){if(build_discard_confirm){build_discard_confirm=false;render();return true;}view=View::Indexes;index_page=0;request();return true;}
    if(view==View::Indexes){release_index();view=View::Home;render();return true;}
    if(view==View::Pack){if(pack_edit||pack_confirm){pack_edit=false;pack_confirm=false;render();}else pack_back();return true;}
    if(view==View::SearchProvider){if(search_edit){search_edit=0;render();}else{message="";view=View::Providers;render();}return true;}
    if(view==View::Routing){if(routing_edit){routing_edit=0;render();}else{message="";view=View::Providers;render();}return true;}
    if(view==View::Connectivity){if(cache_clear_confirm){cache_clear_confirm=false;render();return true;}if(online_edit){online_edit=0;render();}else if(online_advanced){online_advanced=false;render();}else{message="";view=View::Providers;render();}return true;}
    if(view==View::Providers){message="";view=View::Home;render();return true;}
    if(profile_edit){profile_edit=false;render();return true;}
    if(view==View::Profiles){if(profile_confirm_delete){profile_confirm_delete=false;}else if(profile_detail>=0){profile_detail=-1;}else view=View::Home;render();return true;}
    if(view==View::Folders){
        const char* root=map_folder_root(folder);
        if(root&&std::strcmp(folder,root)){parent(nullptr);return true;}
        release_catalog();view=folders_parent;message="";
        if(view==View::Layers)request();else render();
        return true;
    }
    if(view==View::SelectedCollections){view=View::Collections;message="";render();return true;}
    if(view==View::Layers){release_catalog();view=View::Collections;message="";render();return true;}
    if(view==View::Collections){view=View::Home;render();return true;}
    release_index();if(!busy)release_catalog();std::free(rules);rules=nullptr;map_screen_manager_return(pack_changed||file_rules_applied,pack_changed);return true;
}
