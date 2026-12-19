#include "screen_owner.h"
#include "map_saved_places_screen.h"
#include "map_saved_places.h"
#include "map_places_io.h"
#include "map_screen.h"
#include "map_service.h"
#include "gps_screen.h"
#include "gps_manager.h"
#include "storage_manager.h"
#include "keyboard_manager.h"
#include "tool_policy.h"
#include "edge_navigation.h"
#include <lvgl.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <new>
namespace {
using namespace maps;
lv_obj_t *screen=nullptr,*field=nullptr,*keyboard=nullptr,*body=nullptr;
SavedPlaces* db=nullptr;
SavedPlace* draft=nullptr;
enum class View:uint8_t{List,Detail,Edit,Field,Confirm,Transfer};
enum class Action:uint8_t{Load,Save,Delete,Import,Export};
View view=View::List;
bool from_map=false,from_search=false,direct_save=false,busy=false,loaded=false,seeded=false;
double seed_lat=0,seed_lon=0;
uint32_t generation=0,selected=0;
unsigned page=0,editing=0;PlacesFormat transfer_format=PlacesFormat::CSV;
char query[64]{};
const char* message="";
std::atomic<bool> done{false};
PlacesStatus outcome=PlacesStatus::Unavailable;
struct Job{Action action;uint32_t revision,id;SavedPlace place;PlacesFormat format;};
void render();
void release(){std::free(db);db=nullptr;std::free(draft);draft=nullptr;loaded=false;}
bool work(const char*,const void* data,size_t n){
    if(n!=sizeof(Job)||!db)return false;
    StorageAccess access;if(!access)return false;
    auto& j=*static_cast<const Job*>(data);
    outcome=load_saved_places(*db);
    if(j.action==Action::Load)return true;
    if(outcome!=PlacesStatus::Ready&&outcome!=PlacesStatus::Empty&&outcome!=PlacesStatus::Recovered)return true;
    if(db->revision!=j.revision){outcome=PlacesStatus::Conflict;return true;}
    if(j.action==Action::Import){unsigned added=0;outcome=import_saved_places(*db,j.format,added);return true;}
    if(j.action==Action::Export){outcome=export_saved_places(*db,j.format);return true;}
    if(j.action==Action::Delete){if(!remove_saved_place(*db,j.id)){outcome=PlacesStatus::Invalid;return true;}}
    else{auto p=j.place;outcome=put_saved_place(*db,p);if(outcome!=PlacesStatus::Ready)return true;}
    outcome=save_saved_places(*db);return true;
}
void complete(bool ok){if(!ok)outcome=PlacesStatus::Unavailable;done.store(true,std::memory_order_release);}
void submit(Action a){
    if(busy||!db)return;
    auto* mem=storage_allocate(1024);if(!mem){message="Not enough memory.";render();return;}
    auto* j=new(mem) Job{};j->action=a;j->format=transfer_format;j->revision=db->revision;j->id=selected;if(draft)j->place=*draft;
    generation=storage_stats().media_generation;done.store(false);busy=true;loaded=false;
    if(!storage_submit_owned_completion(saved_places_root,j,sizeof(Job),work,generation,complete)){busy=false;message="SD unavailable. Refresh.";render();return;}
    render();
}
void label(const char* t){if(!t||!*t)return;auto* l=lv_label_create(body);lv_obj_set_width(l,318);lv_label_set_long_mode(l,LV_LABEL_LONG_WRAP);lv_label_set_text(l,t);lv_obj_set_style_text_color(l,lv_color_hex(0xB5DCE8),0);}
void button(const char* t,lv_event_cb_t cb,uintptr_t value=0){auto* b=lv_button_create(body);lv_obj_set_width(b,326);lv_obj_set_height(b,LV_SIZE_CONTENT);lv_obj_set_style_min_height(b,46,0);lv_obj_set_style_radius(b,10,0);lv_obj_set_style_bg_color(b,lv_color_hex(0x172B39),0);lv_obj_set_style_shadow_width(b,0,0);lv_obj_set_style_pad_ver(b,10,0);auto* l=lv_label_create(b);lv_obj_set_width(l,270);lv_label_set_long_mode(l,LV_LABEL_LONG_WRAP);lv_label_set_text(l,t);lv_obj_align(l,LV_ALIGN_LEFT_MID,0,0);auto* arrow=lv_label_create(b);lv_label_set_text(arrow,LV_SYMBOL_RIGHT);lv_obj_align(arrow,LV_ALIGN_RIGHT_MID,0,0);lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,reinterpret_cast<void*>(value));}
void header_button(const char* t,int x,lv_event_cb_t cb,bool disabled){auto* b=lv_button_create(screen);lv_obj_set_size(b,112,37);lv_obj_align(b,LV_ALIGN_TOP_MID,x,57);lv_obj_set_style_bg_color(b,lv_color_hex(0x254354),0);lv_obj_set_style_radius(b,10,0);lv_obj_set_style_shadow_width(b,0,0);auto* l=lv_label_create(b);lv_label_set_text(l,t);lv_obj_center(l);lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,nullptr);lv_obj_set_state(b,LV_STATE_DISABLED,disabled);}
void edit_new(){
    if(!loaded)return;if(!draft){draft=static_cast<SavedPlace*>(storage_allocate(1024));if(!draft)return;}
    new(draft) SavedPlace{};view=View::Edit;selected=0;direct_save=seeded;
    if(seeded){RoutePoint p;if(route_point(seed_lat,seed_lon,p)){draft->lat_e7=p.lat_e7;draft->lon_e7=p.lon_e7;}seeded=false;}else{draft->lat_e7=INT32_MAX;draft->lon_e7=INT32_MAX;}
    render();
}
void render(){
    if(!screen||lv_screen_active()!=screen)return;
    lv_obj_clean(screen);field=keyboard=nullptr;
    auto* title=lv_label_create(screen);lv_label_set_text(title,view==View::List?"SAVED PLACES":view==View::Edit?"EDIT PLACE":view==View::Detail?"PLACE DETAILS":view==View::Transfer?"IMPORT / EXPORT":view==View::Confirm?"DELETE PLACE":"ENTER DETAILS");lv_obj_set_style_text_color(title,lv_color_hex(0xB5DCE8),0);lv_obj_set_style_text_font(title,&lv_font_montserrat_16,0);lv_obj_align(title,LV_ALIGN_TOP_MID,0,30);
    header_button("Back",-108,[](lv_event_t*){saved_places_back();},busy);
    header_button("Refresh",108,[](lv_event_t*){if(!db)db=allocate_saved_places();if(db)submit(Action::Load);else{message="Not enough memory.";render();}},busy||view!=View::List);
    body=lv_obj_create(screen);lv_obj_remove_style_all(body);lv_obj_set_size(body,348,350);lv_obj_align(body,LV_ALIGN_TOP_MID,0,105);lv_obj_set_flex_flow(body,LV_FLEX_FLOW_COLUMN);lv_obj_set_flex_align(body,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);lv_obj_set_style_pad_row(body,8,0);lv_obj_set_scroll_dir(body,LV_DIR_VER);lv_obj_add_flag(body,LV_OBJ_FLAG_SCROLLABLE);
    if(*message)label(message);
    if(busy){label("Working with SD card...");return;}
    if(view==View::Field){
        char temp[64]{};const char* text="";unsigned limit=63;
        if(editing==0)text=query;
        else if(editing==1)text=draft->name;
        else if(editing==2){text=draft->address;limit=159;}
        else if(editing==3){text=draft->category;limit=31;}
        else if(editing==4){text=draft->tags;limit=95;}
        else if(editing==5){text=draft->notes;limit=191;}
        else{if(draft->lat_e7!=INT32_MAX&&draft->lon_e7!=INT32_MAX)std::snprintf(temp,sizeof(temp),"%.7f,%.7f",draft->lat_e7/1e7,draft->lon_e7/1e7);text=temp;}
        field=lv_textarea_create(body);lv_obj_set_width(field,340);lv_textarea_set_one_line(field,true);lv_textarea_set_max_length(field,limit);lv_textarea_set_text(field,text);
        if(editing==6)lv_textarea_set_placeholder_text(field,"Latitude,longitude");
        keyboard=watch_keyboard_create(screen,KeyboardProfile::Standard);
        lv_obj_add_event_cb(keyboard,[](lv_event_t*){auto* t=lv_textarea_get_text(field);message="";
            if(editing==0){std::snprintf(query,sizeof(query),"%s",t);page=0;view=View::List;}
            else{if(editing==1)std::snprintf(draft->name,sizeof(draft->name),"%s",t);
                if(editing==2)std::snprintf(draft->address,sizeof(draft->address),"%s",t);
                if(editing==3)std::snprintf(draft->category,sizeof(draft->category),"%s",t);
                if(editing==4)std::snprintf(draft->tags,sizeof(draft->tags),"%s",t);
                if(editing==5)std::snprintf(draft->notes,sizeof(draft->notes),"%s",t);
                if(editing==6){double lat,lon;char extra;RoutePoint p;if(std::sscanf(t,"%lf , %lf %c",&lat,&lon,&extra)!=2||!route_point(lat,lon,p)){message="Invalid coordinates.";render();return;}draft->lat_e7=p.lat_e7;draft->lon_e7=p.lon_e7;}
                view=View::Edit;}render();
        },LV_EVENT_READY,nullptr);
        lv_obj_add_event_cb(keyboard,[](lv_event_t*){view=editing?View::Edit:View::List;render();},LV_EVENT_CANCEL,nullptr);watch_keyboard_show(keyboard,field);return;
    }
    if(!loaded){label("Refresh to load saved places.");return;}
    if(view==View::Edit&&draft){
        const char* names[]={"Name","Address","Category","Tags","Notes","Coordinates"};const char* values[]={draft->name,draft->address,draft->category,draft->tags,draft->notes};char line[240];
        for(unsigned i=0;i<6;++i){if(i<5)std::snprintf(line,sizeof(line),"%s: %s",names[i],values[i]);else if(draft->lat_e7==INT32_MAX)std::snprintf(line,sizeof(line),"Coordinates: required");else std::snprintf(line,sizeof(line),"Coordinates: %.7f, %.7f",draft->lat_e7/1e7,draft->lon_e7/1e7);button(line,[](lv_event_t* e){editing=unsigned(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));view=View::Field;render();},i+1);}
        button(draft->favorite?"Favorite: yes":"Favorite: no",[](lv_event_t*){draft->favorite=!draft->favorite;render();});
        button("Use current GPS fix",[](lv_event_t*){auto f=gps_manager_fix();RoutePoint p;if(!gps_manager_has_fix()||!route_point(f.lat,f.lon,p)){message="No fresh GPS fix. Enable GPS first.";render();return;}draft->lat_e7=p.lat_e7;draft->lon_e7=p.lon_e7;draft->has_altitude=f.altitude_valid;if(f.altitude_valid&&std::isfinite(f.altitude_m)&&std::fabs(f.altitude_m)<100000)draft->altitude_cm=int32_t(f.altitude_m*100);message="";render();});
        button("Save place",[](lv_event_t*){auto p=*draft;if(!p.id)p.id=1;if(!valid_saved_place(p)){message="Name and valid coordinates required.";render();return;}submit(Action::Save);});
        button("Cancel",[](lv_event_t*){saved_places_back();});return;
    }
    if(view==View::Transfer){
        label("Copy places.<format> into /maps/savedplaces/import. Exports are written to /maps/savedplaces/export. Existing exports are not overwritten.");
        button(places_format_name(transfer_format),[](lv_event_t*){transfer_format=PlacesFormat((unsigned(transfer_format)+1)%5);render();});
        button("Import (append unique places)",[](lv_event_t*){submit(Action::Import);});
        button("Export all saved places",[](lv_event_t*){submit(Action::Export);});
        return;
    }
    if(view==View::Confirm){label("Delete this saved place?");button("Confirm delete",[](lv_event_t*){submit(Action::Delete);});button("Cancel",[](lv_event_t*){view=View::Detail;render();});return;}
    if(view==View::Detail){auto* p=find_saved_place(*db,selected);if(p){label(p->name);label(p->address);label(p->category);label(p->tags);label(p->notes);char line[80];std::snprintf(line,sizeof(line),"%.7f, %.7f",p->lat_e7/1e7,p->lon_e7/1e7);label(line);
        button("Show map / navigate",[](lv_event_t*){auto* p=find_saved_place(*db,selected);if(p&&tool_policy_enabled("tool:gps/map")){double lat=p->lat_e7/1e7,lon=p->lon_e7/1e7;if(from_map)map_screen_focus(lat,lon);else{maps::MapLaunchRequest q;q.intent=maps::MapIntent::Navigate;q.caller=maps::MapCaller::SavedPlaces;if(maps::route_point(lat,lon,q.location))maps::maps_open(q);}}});
        button("Edit",[](lv_event_t*){auto* p=find_saved_place(*db,selected);if(!p)return;if(!draft)draft=static_cast<SavedPlace*>(storage_allocate(1024));if(!draft)return;new(draft) SavedPlace(*p);view=View::Edit;render();});
        button("Delete",[](lv_event_t*){view=View::Confirm;render();});return;}view=View::List;}
    char line[100];std::snprintf(line,sizeof(line),"Search: %s",query[0]?query:"All places");button(line,[](lv_event_t*){editing=0;view=View::Field;render();});
    button("Add saved place",[](lv_event_t*){edit_new();});
    button("Import / Export",[](lv_event_t*){view=View::Transfer;render();});
    auto* ids=static_cast<uint32_t*>(storage_allocate(saved_place_limit*sizeof(uint32_t)));if(!ids){label("Not enough memory.");return;}
    unsigned n=search_saved_places(*db,query,ids,saved_place_limit);if(page*8>=n)page=0;
    std::snprintf(line,sizeof(line),"%u matches / %u places",n,db->count);label(line);if(!n)label(query[0]?"No matching places.":"No saved places yet.");
    for(unsigned i=page*8;i<n&&i<(page+1)*8;++i){auto* p=find_saved_place(*db,ids[i]);if(!p)continue;std::snprintf(line,sizeof(line),"%s%s%s%s",p->favorite?"* ":"",p->name,p->category[0]?"\n":"",p->category);button(line,[](lv_event_t* e){selected=uint32_t(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));view=View::Detail;render();},p->id);}
    std::free(ids);if(page)button("Previous page",[](lv_event_t*){--page;render();});if((page+1)*8<n)button("Next page",[](lv_event_t*){++page;render();});

}
void poll(lv_timer_t*){
    if(busy&&done.load(std::memory_order_acquire)){
        busy=false;loaded=generation==storage_stats().media_generation&&(outcome==PlacesStatus::Ready||outcome==PlacesStatus::Empty||outcome==PlacesStatus::Recovered);
        message=loaded?(outcome==PlacesStatus::Recovered?"Recovered previous database.":""):"Unable to load/save. Refresh; existing data retained.";
        if(lv_screen_active()!=screen){release();return;}view=View::List;if(loaded&&seeded){edit_new();return;}direct_save=false;render();
    }
    if(screen&&lv_screen_active()==screen&&!busy&&loaded&&generation!=storage_stats().media_generation){loaded=false;view=View::List;message="SD card changed. Refresh.";render();}
}
void show(bool map,bool seed,double lat,double lon,bool search=false){
    if(busy||!tool_policy_enabled("tool:gps/savedplaces"))return;
    if(!screen){screen=owned_screen_create("tool:gps/savedplaces","map saved places");lv_obj_set_style_bg_color(screen,lv_color_black(),0);lv_obj_clear_flag(screen,LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_event_cb(screen,[](lv_event_t*){if(!busy)release();},LV_EVENT_SCREEN_UNLOAD_START,nullptr);
        lv_timer_create(poll,100,nullptr);}
    if(!db)db=allocate_saved_places();from_map=map;from_search=search;direct_save=seed;seeded=seed;seed_lat=lat;seed_lon=lon;page=0;query[0]=0;view=View::List;message="";loaded=false;
    screen_owner_set(screen,from_map?"tool:gps/map":"tool:gps/savedplaces","Saved Places");lv_scr_load(screen);if(db)submit(Action::Load);else{message="Not enough memory.";render();}
}
}
void saved_places_show(){show(false,false,0,0);}
void saved_places_show_from_map(){show(true,false,0,0);}
void saved_places_show_from_search(){show(true,false,0,0,true);}
void saved_places_save_coordinate(double lat,double lon){show(true,true,lat,lon);}
bool saved_places_back(){if(!screen||lv_screen_active()!=screen)return false;if(busy)return true;if(view==View::Field){view=editing?View::Edit:View::List;render();return true;}if(view!=View::List&&!(view==View::Edit&&direct_save)){view=View::List;render();return true;}if(from_search)map_screen_secondary_return_to_search();else if(from_map)map_screen_manager_return(false);else gps_tools_return();return true;}
