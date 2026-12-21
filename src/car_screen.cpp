#include "screen_owner.h"
#include "gps_manager.h"
#include "tool_policy.h"
#include "car_screen.h"
#include "car_finder.h"
#include "power_manager.h"
#include "pin_lock_screen.h"
#include "storage_manager.h"
#include "vault_manager.h"
#include <cstring>
#include <initializer_list>
#include <atomic>
#include <mutex>
#include <new>
#include <cstdlib>
#include "gps_screen.h"
#include "tools_screen.h"
#include <lvgl.h>
#include <LilyGoLib.h>
#include <math.h>
#include <stdio.h>

// Opens the Meshtastic map centred on a point (added in map_screen.cpp).
#include "map_service.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static lv_obj_t *s_screen   = nullptr;
static lv_obj_t *s_status   = nullptr;   // top line: GPS / mode
static lv_obj_t *s_arrow    = nullptr;   // rotating direction arrow (lv_line)
static lv_obj_t *s_dist     = nullptr;   // big distance number
static lv_obj_t *s_hint     = nullptr;   // "cammina per orientare" / coords
static lv_obj_t *s_save_btn = nullptr;   // SALVA / AGGIORNA
static lv_obj_t *s_save_lbl = nullptr;
static lv_obj_t *s_find_btn = nullptr;
static lv_obj_t *s_map_btn  = nullptr;   // MAPPA (only when saved)
static lv_obj_t *s_clr_btn  = nullptr;   // CANCELLA (only when saved)
static lv_timer_t *s_timer  = nullptr;
static bool      s_active   = false;
static bool      s_guiding  = false;
enum class CarView : uint8_t { Park, Saved, Find, Update };
static CarView s_view=CarView::Park;
static CarView s_layout=static_cast<CarView>(0xff);
static lv_obj_t* history_panel=nullptr;
static unsigned history_offset=0;
static constexpr unsigned history_page_size=8;
static car_history::Entry history_selected;
static uint32_t history_epoch=0,history_media=0,history_rev=0,history_retry=0;
static bool history_requested=false,history_detail=false,history_confirm=false,history_clear_all=false,history_mutating=false;
static const char* history_notice="";
static car_history::Status history_last=car_history::Status::Idle;
// Temporary file picker: UI owns the selection/page, the storage worker
// owns a bounded staging page. Completion publishes only to the matching
// session token, never to LVGL. No extra tasks or timers.
static maps::Scope* file_pick=nullptr;
static lv_obj_t* file_body=nullptr;
static maps::FolderPage *file_page_data=nullptr,*file_staging=nullptr,*file_result=nullptr;
static std::atomic<uint32_t> file_token{1};
static std::mutex file_lock;
static bool file_pending=false,file_ready=false,file_ok=false,file_waiting=false;
static uint32_t file_running=0,file_source=0;
static unsigned file_page=0;
static const char* file_message="";
struct CarFileJob {uint32_t token,epoch,media,revision,source;unsigned page;};
static void render_history();
static void render_file_picker();
static void file_picker_open(maps::Scope* selection=nullptr);
static void file_picker_request();
static void file_picker_tick();
static void file_page_free(maps::FolderPage*& page){if(page){encryption::clear(page,sizeof(*page));std::free(page);page=nullptr;}}
static void file_picker_close(){
    {std::lock_guard<std::mutex> guard(file_lock);++file_token;file_page_free(file_result);file_ready=false;}
    file_page_free(file_page_data);if(file_pick){encryption::clear(file_pick,sizeof(*file_pick));std::free(file_pick);file_pick=nullptr;}
    file_waiting=false;file_message="";file_body=nullptr;
}
static void refresh();
// Leaving explicitly requested guidance also releases only the Car claim.
// Other GPS consumers and the configured Auto warm-retention policy remain
// entirely under GPS Manager ownership.
static void saved_view(){s_view=CarView::Saved;s_guiding=false;gps_manager_release(GpsClient::Car);}
static bool car_awake(){return !power_screen_off()&&!power_screen_locked()&&!pin_lock_active()&&!power_shutting_down();}
static bool car_controls_allowed(){return s_active&&car_screen_is_active()&&!history_panel&&car_awake()&&tool_policy_enabled("tool:gps/car");}
static void close_history(){if(!history_panel)return;file_picker_close();car_history::cancel_view();lv_obj_delete(history_panel);history_panel=nullptr;encryption::clear(&history_selected,sizeof(history_selected));history_requested=history_detail=history_confirm=history_mutating=false;if(s_timer)lv_timer_set_period(s_timer,1000);}
static bool history_valid(){return history_panel&&history_epoch==vault::session_epoch()&&history_media==storage_stats().media_generation&&tool_policy_enabled("tool:gps/car")&&car_awake();}
static void history_reload(){car_history::cancel_view();history_requested=false;history_last=car_history::Status::Idle;history_retry=0;history_detail=history_confirm=false;encryption::clear(&history_selected,sizeof(history_selected));render_history();}
static lv_obj_t* history_button(const char* title,lv_event_cb_t cb,uintptr_t arg=0,lv_obj_t* parent=nullptr,int width=340){auto* b=lv_button_create(parent?parent:history_panel);lv_obj_set_size(b,width,file_pick?52:45);lv_obj_set_style_bg_color(b,lv_color_hex(0x174035),0);auto* l=lv_label_create(b);lv_label_set_text(l,title);lv_obj_set_style_text_color(l,lv_color_white(),0);if(file_pick)lv_obj_set_style_text_font(l,&lv_font_montserrat_16,0);lv_obj_center(l);lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,reinterpret_cast<void*>(arg));return b;}
static void history_label(const char* text,lv_obj_t* parent=nullptr){auto* l=lv_label_create(parent?parent:history_panel);lv_obj_set_width(l,340);lv_label_set_long_mode(l,LV_LABEL_LONG_WRAP);lv_label_set_text(l,text);lv_obj_set_style_text_color(l,lv_color_white(),0);}
static void render_history(){
    if(!history_panel)return;if(file_pick){render_file_picker();return;}lv_obj_add_flag(history_panel,LV_OBJ_FLAG_SCROLLABLE);lv_obj_clean(history_panel);history_label("CAR LOCATION HISTORY");
    if(*history_notice)history_label(history_notice);
    if(history_mutating){history_label("Updating history...");history_button("Back to Car Finder",[](lv_event_t*){close_history();});return;}
    if(history_confirm){history_label(history_clear_all?"Clear all saved car history? Current car location is kept.":"Delete this history entry?");
        history_button("Confirm",[](lv_event_t*){if(!history_valid())return;if(history_clear_all?car_history::clear_all():car_history::erase(history_selected)){history_mutating=true;history_confirm=false;history_notice="";render_history();}else{history_notice="History update unavailable. Check SD or wait for the active save.";history_confirm=false;render_history();}});
        history_button("Cancel",[](lv_event_t*){history_confirm=false;render_history();});return;}
    if(history_detail){char date[40];car_history::format_time(history_selected,date,sizeof(date));history_label(date);
        char text[75];snprintf(text,sizeof(text),"%.5f, %.5f",history_selected.lat,history_selected.lon);history_label(text);
        history_label(history_selected.source==car_history::Source::ExternalGps?"Saved from external GPS":history_selected.source==car_history::Source::Gps?"Saved from GPS":history_selected.source==car_history::Source::MapCenter?"Saved from map center":"Picked on map");
        if(history_selected.accuracy>=0){snprintf(text,sizeof(text),"GPS accuracy: %.1f m",history_selected.accuracy);history_label(text);}if(history_selected.name[0])history_label(history_selected.name);
        history_button("Set as current car location",[](lv_event_t*){if(!history_valid())return;if(car_finder_restore(history_selected.lat,history_selected.lon)){saved_view();close_history();refresh();}else{history_notice="Could not save current location.";render_history();}});
        history_button("Navigate on Maps",[](lv_event_t*){if(!history_valid())return;maps::MapLaunchRequest q;q.intent=maps::MapIntent::Navigate;q.caller=maps::MapCaller::CarFinder;if(maps::route_point(history_selected.lat,history_selected.lon,q.location))maps::maps_open(q);});
        history_button("Delete entry",[](lv_event_t*){history_confirm=true;history_clear_all=false;render_history();});history_button("Back to history",[](lv_event_t*){history_detail=false;render_history();});return;}
    history_button("Back to Car Finder",[](lv_event_t*){close_history();});
    if(!storage_stats().accepting){history_label("SD unavailable. Current car location is still available.");return;}
    history_button("Select files for map",[](lv_event_t*){if(history_valid())file_picker_open();});
    auto* v=car_history::view();
    if(!history_requested||car_history::view_status()==car_history::Status::Pending){history_label("Reading history...");return;}
    if(!v){history_label("Could not read history. Check storage or Vault access.");history_button("Retry",[](lv_event_t*){history_reload();});return;}
    if(v->partial)history_label("Some files could not be read. Check Vault or storage.");
    if(!v->count)history_label("No saved car locations.");
    for(unsigned i=0;i<v->count;++i){char date[40];car_history::format_time(v->entries[i],date,sizeof(date));history_button(date,[](lv_event_t* e){if(!history_valid())return;const auto* view=car_history::view();unsigned i=unsigned(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));if(!view||i>=view->count)return;history_selected=view->entries[i];history_detail=true;history_notice="";render_history();},i);}
    if(history_offset)history_button("Newer locations",[](lv_event_t*){history_offset-=history_page_size;history_reload();});
    if(v->more)history_button("Older locations",[](lv_event_t*){history_offset+=history_page_size;history_reload();});
    history_button("Clear history",[](lv_event_t*){history_confirm=history_clear_all=true;render_history();});
}
static bool file_job_current(void* payload){
    const auto& j=*static_cast<const CarFileJob*>(payload);const auto sd=storage_stats();
    return j.token==file_token.load()&&sd.accepting&&j.media==sd.media_generation&&j.epoch==vault::session_epoch()&&
           j.revision==car_history::revision()&&j.source==maps::map_source_revision()&&tool_policy_enabled("tool:gps/car");
}
static bool file_read_work(const char*,const void* payload,size_t size){
    if(size!=sizeof(CarFileJob)||!file_job_current(const_cast<void*>(payload)))return false;
    auto* mem=storage_allocate(sizeof(maps::FolderPage));if(!mem)return false;
    file_staging=new(mem) maps::FolderPage{};
    const auto& j=*static_cast<const CarFileJob*>(payload);
    return car_history::list_folders(j.page,*file_staging,file_job_current,const_cast<void*>(payload))&&file_job_current(const_cast<void*>(payload));
}
static void file_read_complete(bool ok){
    std::lock_guard<std::mutex> guard(file_lock);file_pending=false;
    if(file_running==file_token.load()){
        file_page_free(file_result);file_ok=ok;file_ready=true;
        if(ok){file_result=file_staging;file_staging=nullptr;}
    }
    file_page_free(file_staging);
}
static void file_picker_submit(){
    if(!file_pick||!file_waiting)return;
    {std::lock_guard<std::mutex> guard(file_lock);if(file_pending)return;}
    if(!history_valid()||!storage_stats().accepting){file_waiting=false;file_message="SD unavailable.";render_file_picker();return;}
    auto* mem=storage_allocate(sizeof(CarFileJob));
    if(!mem){file_waiting=false;file_message="Not enough memory. Refresh to retry.";render_file_picker();return;}
    auto* job=new(mem) CarFileJob{file_token.load(),history_epoch,history_media,history_rev,file_source,file_page};
    {
        std::lock_guard<std::mutex> guard(file_lock);
        if(file_pending){std::free(job);return;}
        file_pending=true;file_running=job->token;
    }
    file_waiting=false;
    if(!storage_submit_owned_completion(maps::car_history_root,job,sizeof(*job),file_read_work,history_media,file_read_complete,StoragePriority::Background)){
        {std::lock_guard<std::mutex> guard(file_lock);file_pending=false;}
        file_message="SD unavailable. Refresh to retry.";render_file_picker();
    }
}
static void file_picker_request(){
    {std::lock_guard<std::mutex> guard(file_lock);++file_token;file_page_free(file_result);file_ready=false;}
    file_page_free(file_page_data);
    file_waiting=true;file_message="Reading history files...";
    if(file_body)lv_obj_scroll_to_y(file_body,0,LV_ANIM_OFF);render_file_picker();file_picker_submit();
}
static lv_obj_t* file_button_row(){
    auto* row=lv_obj_create(history_panel);lv_obj_remove_style_all(row);lv_obj_set_size(row,340,52);
    lv_obj_set_flex_flow(row,LV_FLEX_FLOW_ROW);lv_obj_set_flex_align(row,LV_FLEX_ALIGN_SPACE_BETWEEN,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(row,LV_OBJ_FLAG_SCROLLABLE);return row;
}
static void render_file_picker(){
    if(!history_panel||!file_pick)return;
    const int scroll=file_body?lv_obj_get_scroll_y(file_body):0;
    lv_obj_clean(history_panel);file_body=nullptr;lv_obj_clear_flag(history_panel,LV_OBJ_FLAG_SCROLLABLE);
    history_label("CAR HISTORY FILES");
    char summary[80];snprintf(summary,sizeof(summary),"%u / %u selected  |  Page %u",maps::collection_count(*file_pick),maps::collection_limit,file_page+1);history_label(summary);
    auto* actions=file_button_row();
    history_button("Back to history",[](lv_event_t*){file_picker_close();history_notice="";history_reload();},0,actions,166);
    auto* view=history_button("View on map",[](lv_event_t*){
        if(!history_valid()||!file_pick||!maps::collection_count(*file_pick))return;
        auto status=maps::maps_open_history(maps::MapCaller::CarFinder,*file_pick);
        if(status!=maps::MapServiceStatus::Ready){file_message=maps::map_service_status_name(status);render_file_picker();}
    },0,actions,166);
    if(!maps::collection_count(*file_pick)||!storage_stats().accepting)lv_obj_add_state(view,LV_STATE_DISABLED);
    // Only the file rows scroll; View, Back and pagination remain reachable.
    file_body=lv_obj_create(history_panel);lv_obj_remove_style_all(file_body);lv_obj_set_size(file_body,350,252);
    lv_obj_set_style_pad_row(file_body,6,0);lv_obj_set_flex_flow(file_body,LV_FLEX_FLOW_COLUMN);lv_obj_set_flex_align(file_body,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scroll_dir(file_body,LV_DIR_VER);lv_obj_add_flag(file_body,LV_OBJ_FLAG_SCROLLABLE);lv_obj_clear_flag(file_body,LV_OBJ_FLAG_GESTURE_BUBBLE);
    if(*file_message)history_label(file_message,file_body);
    if(file_page_data){
        if(!file_page_data->count)history_label("No saved history files on this page.",file_body);
        for(unsigned i=0;i<file_page_data->count;++i){
            char path[maps::scope_path_capacity],caption[88];snprintf(path,sizeof(path),"%s/%s",maps::car_history_root,file_page_data->names[i]);
            const bool checked=maps::collection_selected(*file_pick,path);
            snprintf(caption,sizeof(caption),"[%c] %s",checked?'x':' ',file_page_data->names[i]);
            auto* b=history_button(caption,[](lv_event_t* e){
                if(!history_valid()||!file_pick||!file_page_data)return;
                unsigned i=unsigned(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));if(i>=file_page_data->count)return;
                char path[maps::scope_path_capacity];snprintf(path,sizeof(path),"%s/%s",maps::car_history_root,file_page_data->names[i]);
                if(!car_history::valid_path(path)||!maps::set_collection(*file_pick,path,!maps::collection_selected(*file_pick,path)))file_message="Select up to eight files.";
                else file_message="";
                render_file_picker();
            },i,file_body,334);
            lv_obj_set_style_bg_color(b,lv_color_hex(checked?0x20634E:0x172B39),0);
        }
    }
    auto* pages=file_button_row();
    auto* previous=history_button("Previous",[](lv_event_t*){if(file_page){--file_page;file_picker_request();}},0,pages,110);
    history_button("Refresh",[](lv_event_t*){if(history_valid()&&file_pick)file_picker_request();},0,pages,110);
    auto* next=history_button("Next",[](lv_event_t*){if(file_page_data&&file_page_data->more){++file_page;file_picker_request();}},0,pages,110);
    if(!file_page)lv_obj_add_state(previous,LV_STATE_DISABLED);
    if(!file_page_data||!file_page_data->more)lv_obj_add_state(next,LV_STATE_DISABLED);
    lv_obj_update_layout(history_panel);lv_obj_scroll_to_y(file_body,scroll,LV_ANIM_OFF);
}
static void file_picker_open(maps::Scope* selection){
    file_picker_close();
    auto* mem=selection?selection:static_cast<maps::Scope*>(storage_allocate(sizeof(maps::Scope)));
    if(!mem){history_notice="Not enough memory.";render_history();return;}
    file_pick=mem;if(!selection){new(file_pick) maps::Scope{};maps::clear_collections(*file_pick);}
    car_history::cancel_view();history_requested=false;history_detail=history_confirm=false;
    encryption::clear(&history_selected,sizeof(history_selected));history_rev=car_history::revision();file_source=maps::map_source_revision();file_page=0;
    file_picker_request();
}
static void file_picker_tick(){
    if(!storage_stats().accepting){close_history();return;}
    auto revision=car_history::revision(),source=maps::map_source_revision();
    if(history_rev!=revision||file_source!=source){history_rev=revision;file_source=source;file_picker_request();return;}
    bool redraw=false;
    {std::lock_guard<std::mutex> guard(file_lock);if(file_ready){
        file_ready=false;file_page_free(file_page_data);file_page_data=file_result;file_result=nullptr;
        file_message=file_ok?"":"Could not read history files. Refresh to retry.";redraw=true;
    }}
    if(redraw)render_file_picker();
    if(file_waiting)file_picker_submit();
}
static void open_history(lv_event_t*){
    if(history_panel)return;history_panel=lv_obj_create(s_screen);lv_obj_set_size(history_panel,410,502);lv_obj_center(history_panel);lv_obj_set_style_radius(history_panel,0,0);lv_obj_set_style_bg_color(history_panel,lv_color_black(),0);lv_obj_set_style_bg_opa(history_panel,LV_OPA_COVER,0);lv_obj_set_style_pad_all(history_panel,22,0);lv_obj_set_style_pad_row(history_panel,8,0);lv_obj_set_flex_flow(history_panel,LV_FLEX_FLOW_COLUMN);lv_obj_set_flex_align(history_panel,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
    if(s_timer)lv_timer_set_period(s_timer,500);history_epoch=vault::session_epoch();history_media=storage_stats().media_generation;history_rev=car_history::revision();history_offset=0;history_notice="";history_reload();
}
static void history_tick(){
    if(!history_valid()){close_history();return;}
    if(file_pick){file_picker_tick();return;}
    const auto rev=car_history::revision();if(rev!=history_rev){history_rev=rev;if(history_mutating&&history_clear_all&&car_history::mutation_status()==car_history::Status::More){if(car_history::clear_all())return;history_notice="History partially cleared; retry to continue.";history_mutating=false;}if(history_mutating){history_notice=car_history::mutation_status()==car_history::Status::Ready?"History updated.":"History update incomplete. Check SD or Vault access.";history_mutating=false;history_offset=0;}history_reload();}
    if(!history_requested&&storage_stats().accepting&&(!history_retry||int32_t(millis()-history_retry)>=0)){history_requested=car_history::request_view(nullptr,history_offset,history_page_size);history_retry=millis()+1000;}
    if(history_requested&&!history_detail&&!history_confirm&&!history_mutating){auto status=car_history::view_status();if(status!=history_last){history_last=status;render_history();}}
}


// Arrow outline (points "up" = -y), centred at the origin; rotated per refresh.
#define ARROW_CX 205
#define ARROW_CY 183
#define ARROW_N  8
static const lv_point_precise_t arrow_base[ARROW_N] = {
    {0, -72}, {32, -20}, {13, -20}, {13, 60}, {-13, 60}, {-13, -20}, {-32, -20}, {0, -72}
};
static lv_point_precise_t s_arrow_pts[ARROW_N];

static void set_arrow_angle(double deg)
{
    double a = deg * M_PI / 180.0, ca = cos(a), sa = sin(a);
    for (int i = 0; i < ARROW_N; i++) {
        double px = (double)arrow_base[i].x, py = (double)arrow_base[i].y;
        s_arrow_pts[i].x = (lv_value_precise_t)(ARROW_CX + px * ca - py * sa);
        s_arrow_pts[i].y = (lv_value_precise_t)(ARROW_CY + px * sa + py * ca);
    }
    lv_line_set_points(s_arrow, s_arrow_pts, ARROW_N);
}

static void show(lv_obj_t *o, bool v)
{
    if (v) lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
    else   lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

static void layout_view(){
    if(s_layout==s_view)return;
    s_layout=s_view;
    const bool guidance=s_view==CarView::Find;
    const bool capture=s_view==CarView::Park||s_view==CarView::Update;
    lv_obj_align(s_hint,LV_ALIGN_TOP_MID,0,guidance?329:160);
    lv_obj_set_size(s_save_btn,capture?350:344,capture?78:60);
    lv_obj_set_style_text_font(s_save_lbl,capture?&lv_font_montserrat_20:&lv_font_montserrat_18,LV_PART_MAIN);
    if(capture)lv_obj_align(s_save_btn,LV_ALIGN_TOP_MID,0,250);
    else lv_obj_align(s_save_btn,LV_ALIGN_BOTTOM_MID,0,-34);
    // Preserve the original direction display and its bottom controls.
    // The idle view has more room; space the Map/Clear buttons accordingly.
    for(auto* btn:{s_map_btn,s_clr_btn})lv_obj_set_size(btn,guidance?164:172,guidance?52:60);
    const int map_bottom=guidance?-98:s_view==CarView::Update?-50:-112;
    lv_obj_align(s_map_btn,LV_ALIGN_BOTTOM_MID,guidance?-86:-89,map_bottom);
    lv_obj_align(s_clr_btn,LV_ALIGN_BOTTOM_MID,guidance?86:89,map_bottom);
}

static void refresh()
{
    double clat, clon;
    const bool has = car_finder_get(&clat, &clon);
    // Reconcile a location changed by History/Maps without treating its
    // existence as a request for guidance. An explicitly revoked Car claim
    // never restarts GPS automatically.
    if(!has){s_view=CarView::Park;s_guiding=false;}
    else if(s_view==CarView::Park||((s_view==CarView::Find||s_view==CarView::Update)&&!gps_manager_has_owner(GpsClient::Car)))saved_view();
    layout_view();
    show(s_map_btn,has);show(s_clr_btn,has);show(s_find_btn,has&&s_view==CarView::Saved);
    if(s_view==CarView::Saved){
        s_guiding=false;show(s_arrow,false);show(s_dist,false);show(s_hint,true);
        lv_label_set_text(s_save_lbl,LV_SYMBOL_GPS "  Update to current location");
        char hint[64];snprintf(hint,sizeof(hint),"car: %.5f, %.5f",clat,clon);lv_label_set_text(s_hint,hint);
        lv_label_set_text(s_status,"Car location saved");
        lv_obj_set_style_text_color(s_status,lv_color_hex(0x00CC66),LV_PART_MAIN);
        return; // No GPS observations or navigation hold in the saved view.
    }

    const bool owned=gps_manager_has_owner(GpsClient::Car);
    const auto fix=owned?gps_manager_fix():GpsSnapshot{};
    const bool lock=owned&&gps_manager_location_active()&&fix.navigation_ready(millis());

    if (!has) {
        // Nothing parked yet — just the SAVE prompt.
        show(s_arrow, false); show(s_dist, false); show(s_map_btn, false); show(s_clr_btn, false);
        show(s_hint, true);
        lv_label_set_text(s_save_lbl, LV_SYMBOL_GPS "  SAVE CAR LOCATION");
        lv_label_set_text(s_hint, "Parking? Tap to save\nyour car's location here.");
        lv_label_set_text(s_status, lock ? (fix.external?"External GPS ready":"GPS ready") : owned?"Waiting for GPS fix...":"Tap Save to acquire GPS");
        lv_obj_set_style_text_color(s_status,
            lock ? lv_color_make(0x00, 0xCC, 0x66) : lv_color_make(0xFF, 0xCC, 0x00), LV_PART_MAIN);
        return;
    }

    // Updating a saved location needs a fix, but not navigation. Keep the
    // existing saved coordinate until the user explicitly confirms the save.
    if(s_view==CarView::Update){
        s_guiding=false;show(s_arrow,false);show(s_dist,false);show(s_hint,true);
        lv_label_set_text(s_save_lbl,LV_SYMBOL_GPS "  SAVE NEW LOCATION");
        lv_label_set_text(s_hint,"Current car location kept\nuntil you save a new one.");
        lv_label_set_text(s_status,lock?"GPS ready - save new location":"Waiting for GPS fix...");
        lv_obj_set_style_text_color(s_status,lv_color_hex(lock?0x00CC66:0xFFCC00),LV_PART_MAIN);
        return;
    }

    // Only an explicit Find Car request reaches the original guidance UI.
    lv_label_set_text(s_save_lbl, LV_SYMBOL_GPS "  Update to current location");

    char hint[64];
    snprintf(hint, sizeof(hint), "car: %.5f, %.5f", clat, clon);
    lv_label_set_text(s_hint, hint);
    show(s_hint, true);

    if (!lock) {
        s_guiding=true;
        show(s_arrow, false); show(s_dist, true);
        lv_label_set_text(s_dist, "-- m");
        lv_label_set_text(s_status, "Car saved - waiting for GPS fix");
        lv_obj_set_style_text_color(s_status, lv_color_make(0xFF, 0xCC, 0x00), LV_PART_MAIN);
        return;
    }

    double ulat = fix.lat;
    double ulon = fix.lon;
    double dist = geo_distance_m(ulat, ulon, clat, clon);
    s_guiding=dist>=15;
    double brg  = geo_bearing_deg(ulat, ulon, clat, clon);

    char db[24];
    if (dist < 1000.0) snprintf(db, sizeof(db), "%d m", (int)(dist + 0.5));
    else               snprintf(db, sizeof(db), "%.2f km", dist / 1000.0);
    lv_label_set_text(s_dist, db);
    show(s_dist, true);

    // Orient the arrow. With no compass, we can only know which way you FACE
    // from GPS course-over-ground, which is valid only while moving. Standing
    // still → north-up (top of screen = north) and the arrow shows the absolute
    // bearing, with a note to start walking.
    bool moving = fix.speed_valid && fix.speed_kmph > 3.0 && fix.course_valid;
    double ang = moving ? (brg - fix.course_deg) : brg;
    set_arrow_angle(ang);
    show(s_arrow, true);

    if (moving) {
        lv_label_set_text(s_status, fix.external?"External GPS - follow arrow":"Follow the arrow");
    } else {
        lv_label_set_text(s_status, fix.external?"External GPS - north up":LV_SYMBOL_UP " North up - walk to get your heading");
    }
    lv_obj_set_style_text_color(s_status, lv_color_make(0x00, 0xCC, 0x66), LV_PART_MAIN);
}

static void on_save(lv_event_t *)
{
    if(!car_controls_allowed())return;
    if(s_view==CarView::Saved){
        // Update is still available without silently keeping GPS on or
        // overwriting an old location before a new fix is confirmed.
        if(!gps_manager_acquire(GpsClient::Car)){lv_label_set_text(s_status,"GPS unavailable");return;}
        s_view=CarView::Update;refresh();return;
    }
    if(!gps_manager_has_owner(GpsClient::Car)&&!gps_manager_acquire(GpsClient::Car)){
        lv_label_set_text(s_status,"GPS unavailable");return;
    }
    if (!gps_manager_has_fix()) {
        lv_label_set_text(s_status, "No GPS fix: location not saved");
        lv_obj_set_style_text_color(s_status, lv_color_make(0xFF, 0x66, 0x00), LV_PART_MAIN);
        return;
    }
    const auto fix=gps_manager_fix();
    if(!car_finder_save(fix.lat,fix.lon,fix.external?car_history::Source::ExternalGps:car_history::Source::Gps,fix.accuracy_valid?fix.accuracy_m:-1)){lv_label_set_text(s_status,"Could not save car location");return;}
    saved_view();refresh();if(!car_finder_history_queued())lv_label_set_text(s_status,"Car saved; history not queued");
}

static void on_find(lv_event_t *){
    if(!car_controls_allowed()||s_view!=CarView::Saved||!car_finder_has())return;
    if(!gps_manager_acquire(GpsClient::Car)){lv_label_set_text(s_status,"GPS unavailable");return;}
    s_view=CarView::Find;refresh();
}

static void on_clear(lv_event_t *)
{
    if(!car_controls_allowed()||!car_finder_has())return;
    if(!car_finder_clear()){lv_label_set_text(s_status,"Could not remove car location");return;}
    s_view=CarView::Park;s_guiding=false;
    // Clearing a location is not a request to start another GPS session.
    gps_manager_release(GpsClient::Car);
    refresh();
}

static void on_map(lv_event_t *)
{
    if(!car_controls_allowed())return;
    double clat, clon;
    if (car_finder_get(&clat, &clon)){maps::MapLaunchRequest q;q.intent=maps::MapIntent::Navigate;q.caller=maps::MapCaller::CarFinder;if(maps::route_point(clat,clon,q.location))maps::maps_open(q);}
}

static void on_timer(lv_timer_t *) { if (car_screen_is_active()) {if(history_panel)history_tick();else if(car_awake()) {refresh();auto status=car_history::mutation_status();if(status==car_history::Status::Failed)lv_label_set_text(s_status,"Car history update failed");else if(status==car_history::Status::Pending)lv_label_set_text(s_status,"Saving car history...");}} }

static lv_obj_t *make_btn(const char *txt, lv_align_t al, int ox, int oy, int w,
                          lv_color_t border, lv_event_cb_t cb, lv_obj_t **lbl_out)
{
    lv_obj_t *b = lv_obj_create(s_screen);
    lv_obj_set_size(b, w, 52);
    lv_obj_set_style_radius(b, 20, LV_PART_MAIN);
    lv_obj_set_style_bg_color(b, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(b, border, LV_PART_MAIN);
    lv_obj_set_style_border_width(b, 1, LV_PART_MAIN);
    lv_obj_clear_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(b, al, ox, oy);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *l = lv_label_create(b);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_set_style_text_color(l, border, LV_PART_MAIN);
    lv_label_set_text(l, txt);
    lv_obj_center(l);
    lv_obj_add_flag(l, LV_OBJ_FLAG_EVENT_BUBBLE);
    if (lbl_out) *lbl_out = l;
    return b;
}

static void car_screen_create()
{
    s_screen = owned_screen_create("tool:gps/car","car");
    lv_obj_set_style_bg_color(s_screen, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_screen, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_clear_flag(s_screen, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_add_event_cb(s_screen,[](lv_event_t*){car_screen_stop();},LV_EVENT_SCREEN_UNLOAD_START,nullptr);

    lv_obj_t *title = lv_label_create(s_screen);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_28, LV_PART_MAIN);
    lv_obj_set_style_text_color(title, lv_color_make(0x00, 0xCC, 0x66), LV_PART_MAIN);
    lv_label_set_text(title, LV_SYMBOL_GPS "  CAR FINDER");
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 18);

    s_status = lv_label_create(s_screen);
    lv_obj_set_style_text_font(s_status, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_set_style_text_color(s_status, lv_color_make(0x88, 0x88, 0x88), LV_PART_MAIN);
    lv_obj_set_style_text_align(s_status, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_label_set_text(s_status, "Waiting for GPS fix...");
    lv_obj_align(s_status, LV_ALIGN_TOP_MID, 0, 56);

    // Direction arrow (neon outline). Hidden until a car + fix are available.
    s_arrow = lv_line_create(s_screen);
    lv_obj_set_style_line_width(s_arrow, 6, LV_PART_MAIN);
    lv_obj_set_style_line_color(s_arrow, lv_color_make(0x00, 0xFF, 0x88), LV_PART_MAIN);
    lv_obj_set_style_line_rounded(s_arrow, true, LV_PART_MAIN);
    set_arrow_angle(0);
    lv_obj_add_flag(s_arrow, LV_OBJ_FLAG_HIDDEN);

    // Big distance readout under the arrow.
    s_dist = lv_label_create(s_screen);
    lv_obj_set_style_text_font(s_dist, &lv_font_montserrat_48, LV_PART_MAIN);
    lv_obj_set_style_text_color(s_dist, lv_color_white(), LV_PART_MAIN);
    lv_label_set_text(s_dist, "-- m");
    lv_obj_align(s_dist, LV_ALIGN_TOP_MID, 0, 270);
    lv_obj_add_flag(s_dist, LV_OBJ_FLAG_HIDDEN);

    // Hint / coords line.
    s_hint = lv_label_create(s_screen);
    lv_obj_set_style_text_font(s_hint, &lv_font_montserrat_14, LV_PART_MAIN);
    lv_obj_set_style_text_color(s_hint, lv_color_make(0x88, 0x88, 0x88), LV_PART_MAIN);
    lv_obj_set_style_text_align(s_hint, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_label_set_text(s_hint, "");
    lv_obj_align(s_hint, LV_ALIGN_TOP_MID, 0, 329);

    // Buttons (kept in the central band, off the rounded corners).
    s_map_btn = make_btn(LV_SYMBOL_DIRECTORY "  MAP", LV_ALIGN_BOTTOM_MID, -86, -98, 164,
                         lv_color_make(0x00, 0x88, 0xCC), on_map, nullptr);
    s_clr_btn = make_btn(LV_SYMBOL_TRASH "  CLEAR", LV_ALIGN_BOTTOM_MID, 86, -98, 164,
                         lv_color_make(0xCC, 0x44, 0x44), on_clear, nullptr);
    s_save_btn = make_btn("", LV_ALIGN_BOTTOM_MID, 0, -34, 344,
                          lv_color_make(0x00, 0xCC, 0x66), on_save, &s_save_lbl);
    lv_obj_set_height(s_save_btn, 60);
    lv_obj_set_style_text_font(s_save_lbl, &lv_font_montserrat_18, LV_PART_MAIN);
    lv_label_set_text(s_save_lbl, LV_SYMBOL_GPS "  SAVE CAR LOCATION");
    lv_obj_t* find_label=nullptr;
    s_find_btn=make_btn("Find Car",LV_ALIGN_TOP_MID,0,210,350,lv_color_hex(0x00CC66),on_find,&find_label);
    lv_obj_set_height(s_find_btn,78);lv_obj_set_style_text_font(find_label,&lv_font_montserrat_24,LV_PART_MAIN);
    show(s_find_btn,false);

    auto* history=make_btn("History",LV_ALIGN_TOP_MID,0,80,138,lv_color_hex(0x91B5CE),open_history,nullptr);lv_obj_set_height(history,34);
    s_timer = lv_timer_create(on_timer, 1000, NULL);
}

void car_screen_show()
{
    if(!tool_policy_enabled("tool:gps/car"))return;
    if (!s_screen) car_screen_create();
    if(car_finder_has())saved_view();
    else{s_view=CarView::Park;s_guiding=false;if(car_awake())gps_manager_acquire(GpsClient::Car);}
    s_active = true;
    refresh();
    lv_scr_load(s_screen);
}

bool car_screen_guidance_active(){
    return s_view==CarView::Find && s_guiding && s_active && car_screen_is_active() && !history_panel &&
           gps_manager_location_active() && gps_manager_has_owner(GpsClient::Car);
}
bool car_screen_is_active(){return s_screen&&lv_screen_active()==s_screen;}
bool car_screen_history_visible(){return car_screen_is_active()&&history_panel;}
bool car_screen_back(){
    if(car_screen_history_visible()){if(file_pick){file_picker_close();history_notice="";history_reload();}else if(history_confirm){history_confirm=false;render_history();}else if(history_detail){history_detail=false;render_history();}else close_history();return true;}
    if(car_screen_is_active()&&(s_view==CarView::Find||s_view==CarView::Update)&&car_finder_has()){saved_view();refresh();return true;}
    return false;
}
void car_screen_history_return(const maps::Scope& selection){
    // The map owns the incoming selection and frees it on screen unload.
    auto* copy=static_cast<maps::Scope*>(storage_allocate(sizeof(maps::Scope)));
    if(copy)new(copy) maps::Scope(selection);
    car_screen_show();
    if(car_screen_is_active()&&car_awake()){
        open_history(nullptr);
        if(copy){file_picker_open(copy);copy=nullptr;}
        else {history_notice="Not enough memory to restore file selection.";render_history();}
    }
    if(copy){encryption::clear(copy,sizeof(*copy));std::free(copy);}
}
void car_screen_stop(){close_history();s_active=false;s_guiding=false;s_view=CarView::Park;gps_manager_release(GpsClient::Car);}
