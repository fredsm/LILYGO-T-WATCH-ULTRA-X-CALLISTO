#include "diagnostic_log.h"
#include "crash_history.h"
#include "fault_recovery.h"
#include "screen_owner.h"
#include "threat_radar_screen.h"
#include "gps_manager.h"
#include "gps_display_motion.h"
#include "location_manager.h"
#include "gps_screen.h"
#include "tool_policy.h"
#include "edge_navigation.h"
#include "power_manager.h"
#include <cstring>
#include <algorithm>
#include <atomic>
#include <new>
#include <cstdlib>
#include <new>
#include "map_screen.h"
#include "map_menu_art.h"
#include "map_menu_navigation.h"
#include "map_service.h"
#include "map_service_data.h"
#ifdef TWATCH_ADDON_SDK
#include "../sdk/firmware/platform_hooks.h"
#endif
#include "car_screen.h"
#include "gps_navigation_screen.h"
#include "track_logger.h"
#include "map_saved_places_screen.h"
#include "map_search_screen.h"
#include "map_manager_screen.h"
#include "map_scope.h"
#include "map_profile_config.h"
#include "map_overlay_loader.h"
#include "map_overlay_view.h"
#include "map_playback.h"
#include <ctime>
#include "map_guidance.h"
#include "map_route_job.h"
#include "map_calculated_guidance.h"
#include "map_routing_graph.h"
#include "keyboard_manager.h"
#include "map_geometry.h"
#include "map_provider.h"
#include "map_pmtiles_provider.h"
#include "map_tile_loader.h"
#include "map_vector_renderer.h"
#include "map_source_loader.h"
#include "vault_manager.h"
#include "network_access.h"
#include "radio_manager.h"
#include "map_png_decoder.h"
#include "map_tile_cache_policy.h"
#include <src/misc/cache/instance/lv_image_cache.h>
#include <src/misc/cache/instance/lv_image_header_cache.h>
#include "meshtastic.h"
#include "car_finder.h"
#include <LilyGoLib.h>
#include <SD.h>
#include <Preferences.h>
#include "storage_manager.h"
#include "memory_manager.h"
#include <math.h>
#include <stdio.h>

// Defined in main.cpp
void main_loop_request_lvgl_priority(int cycles);

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define MAP_W   410
#define MAP_H   502
#define TILE_PX 256

// 3x3 grid of tiles covers any sub-tile centring on a 410x502 screen
#define TILES   9

static lv_obj_t *map_screen;
static lv_obj_t *tile_imgs[TILES];
static lv_obj_t *marker,*marker_age,*motion_heading;
static gps_display::MarkerStyle drawn_marker_style=gps_display::MarkerStyle::Hidden;
static gps_display::MotionFilter display_motion;
static bool smooth_gps_movement=true;
static uint32_t motion_frame_at=0,motion_camera_at=0;
static int motion_angle=-1;
static lv_point_precise_t motion_heading_points[3];
static lv_obj_t *info_badge;
static lv_obj_t *info_label;
static lv_obj_t *gps_info_label;
static lv_obj_t *status_label;
static lv_obj_t *credit_label;
static lv_obj_t *zoom_in_btn, *zoom_out_btn, *recentre_btn;
static lv_obj_t *pin_dot,*pin_label,*route_line,*nav_badge,*nav_label,*crosshair,*nav_arrow;
static lv_obj_t *menu_btn,*destination_btn,*layers_btn,*history_selection_badge,*cancel_nav_btn,*route_nav_btn,*recalc_btn,*zoom_slider,*map_modal=nullptr,*modal_guard=nullptr;
static bool show_zoom=false,show_coords=false,show_zoom_level=false,show_search=true,show_destination=true,show_recenter=true,double_tap=true,follow_on_open=true;
static uint32_t last_map_tap=0;static bool tap_pending=false;
static lv_point_t last_tap_point{};
static lv_obj_t* modal_shell=nullptr;
static maps::MenuTrail menu_trail,secondary_menu,action_menu;
static map_geometry::Coordinate location_action_point{};
static void modal_back();
static void restore_menu(maps::MenuTrail trail);
static void cancel_route_to_menu();
static lv_obj_t* modal_header=nullptr;
static lv_obj_t* live_track_choice=nullptr;
static bool show_live_track=true,live_track_draft=true;
static bool show_car_history=true,car_history_draft=true,show_live_car=true,live_car_draft=true;
// Shared colors for map geometry and the layer legend.
static constexpr uint32_t live_track_color=0x00F5FF,saved_track_color=0x497DFF,
    live_waypoint_color=0xFFDA45,saved_waypoint_color=0xC7A4FF,
    live_car_color=0x9FEA43,car_history_color=0xFF766A;
static bool history_owned=false,history_checked=false,history_drawn=false;
static bool history_modal=false,history_save_pending=false,history_sensitive=false,history_load_failed=false;
static unsigned history_attempts=0;
static map_geometry::Coordinate history_selected_point{};
static uint32_t history_selected_epoch=0,history_selected_media=0;
static uint32_t history_media=0,history_epoch=0,history_revision=0,history_source_revision=0,history_retry=0;
static void clear_history_layer();
static void update_history_layer();
static bool tap_history_point(int x,int y);
static void open_history_point(const car_history::Entry&);
static bool show_waypoints=true,waypoints_draft=true;
static bool show_live_waypoints=true,live_waypoints_draft=true,show_tracks=true,tracks_draft=true;
struct WaypointRender {maps::sampling::Point point;char name[25];bool live;};
struct WpSampleAccess {
    bool read(const WaypointRender& p,maps::sampling::Point& out)const{out=p.point;return out.valid();}
    void update(WaypointRender& p,uint8_t flags,uint8_t importance)const{p.point.flags=flags;p.point.importance=importance;}
};
static WaypointRender* waypoint_overlay=nullptr;
static uint32_t waypoint_source_revision=0;
static unsigned waypoint_count=0;
static bool waypoint_loaded=false;
static uint32_t waypoint_epoch=0,waypoint_media=0,waypoint_revision=0;
struct WaypointLoadJob {maps::Scope scope;char active[waypoint_group_name_capacity]{};uint32_t token,epoch,media,revision,source;bool saved,live,history=false;};
static std::atomic<uint32_t> waypoint_token{1};
static std::atomic<bool> waypoint_done{false};
static bool waypoint_pending=false,waypoint_ok=false;
static uint32_t waypoint_submitted=0,waypoint_retry_at=0;
static uint32_t waypoint_worker_token=0;
static WaypointRender* waypoint_staging=nullptr;
static unsigned waypoint_staging_count=0,waypoint_staging_groups=0,waypoint_history_groups=0;
static bool waypoint_staging_limited=false,waypoint_limited=false;
static void update_waypoint_layer();
static void clear_waypoint_layer();
static void discard_waypoint_result();
static uint32_t seen_live_revision=0;
static void update_live_track();
static void modal_destroy(){history_modal=false;history_selected_point={};history_selected_epoch=history_selected_media=0;live_track_choice=nullptr;if(modal_shell){lv_obj_delete(modal_shell);modal_shell=nullptr;map_modal=nullptr;modal_header=nullptr;}if(modal_guard){lv_obj_delete(modal_guard);modal_guard=nullptr;}}
static void map_modal_close(){modal_destroy();menu_trail.clear();}
static void open_map_menu();static void open_destination();static void open_map_settings();
static void open_saved_routes();static void on_calculate(lv_event_t*);
static void open_location_actions(map_geometry::Coordinate);
static void save_car_at(map_geometry::Coordinate,car_history::Source source=car_history::Source::MapPick,float accuracy=-1);
static void open_car_actions();
static void open_car_error(const char*);
enum class PickPurpose:uint8_t {Destination,Car};
static PickPurpose pick_purpose=PickPurpose::Destination;
static lv_point_precise_t line_points[2],arrow_points[5];
static lv_point_precise_t maneuver_points[7];
static const lv_point_precise_t crosshair_points[]={{12,2},{12,22},{12,12},{2,12},{22,12}};
static int drag_distance=0;
static int drag_dx=0,drag_dy=0;
static uint32_t pan_refresh_at=0;
static bool pan_dirty=false;
static uint32_t zoom_hint_until=0;
static bool zoom_hint(){return zoom_hint_until&&int32_t(zoom_hint_until-millis())>0;}
static bool observation_origin=false;
static map_geometry::Coordinate observation_point{};
static bool map_gps_requested=false;
static bool gps_origin=false,has_target=false,picking=false,dragged=false,has_region=false;
static bool history_origin=false;
static bool service_session=false,service_view_only=false;
static maps::MapCaller service_caller=maps::MapCaller::GpsTools;
static uint32_t service_epoch=0;
static maps::MapServiceMarker* service_markers=nullptr;
static maps::RoutePoint* service_line=nullptr;
static unsigned service_marker_count=0,service_line_count=0;
static maps::Scope* history_selection=nullptr;
static uint32_t history_selection_media=0;
static bool history_fit_pending=false;
static bool history_tracks(){return history_selection&&service_caller==maps::MapCaller::TrackLogger;}
static bool history_waypoints(){return history_selection&&service_caller==maps::MapCaller::Waypoints;}
static bool history_cars(){return history_selection&&service_caller==maps::MapCaller::CarFinder;}
static bool car_history_visible_layer(){return history_cars()||(!history_selection&&show_car_history);}
static const char* history_tool(maps::MapCaller caller){
    return caller==maps::MapCaller::TrackLogger?"tool:gps/track":caller==maps::MapCaller::CarFinder?"tool:gps/car":"tool:gps/waypoints";
}
static void service_clear(){
    if(history_selection){encryption::clear(history_selection,sizeof(*history_selection));std::free(history_selection);history_selection=nullptr;history_fit_pending=false;}
    std::free(service_markers);std::free(service_line);
    service_markers=nullptr;service_line=nullptr;service_marker_count=service_line_count=0;
}
static map_geometry::Coordinate target{},region{};
static uint32_t zoom_levels=0,remote_zoom_levels=0,media_generation=0;
static bool media_available=false;
static uint32_t map_vault_epoch=0;
static bool map_auth_configured=false;
static bool source_available=false,online_configured=false,online_policy_ready=false;
static bool scoped_metadata_wait=false,scoped_metadata_error=false;
static unsigned loaded_tiles=0;
static lv_obj_t* overlay_layer=nullptr;
static bool overlay_requested=false,overlay_sample_saved=false;
static bool opening_map=false;
static uint32_t overlay_generation=0,overlay_source_revision=0;
static int selected_route=-1;
static bool reverse_route=false;
static float* route_cumulative=nullptr;
static maps::Guidance* guidance=nullptr;
static lv_obj_t* search_btn=nullptr;
static lv_obj_t* route_picker=nullptr;
static bool trails_from_route=false;
static uint32_t last_guidance_ms=0;
static uint32_t overlay_retry_at=0;
static lv_obj_t *calculate_panel=nullptr,*graph_field=nullptr,*graph_keyboard=nullptr;
static bool routing_settings=false,direct_suspended=false;
static bool direct_arrived=false;
static lv_obj_t* secondary_screen=nullptr;
static uint32_t secondary_epoch=0,secondary_media=0;
static bool secondary_launch=false;
static bool secondary_valid(){
    return secondary_screen&&lv_screen_active()==secondary_screen&&
        secondary_epoch==vault::session_epoch()&&secondary_media==storage_stats().media_generation&&
        !power_screen_off()&&!power_screen_locked()&&!power_shutting_down()&&tool_policy_enabled("tool:gps/map");
}
static void secondary_begin(){
    secondary_menu=menu_trail;map_modal_close();secondary_launch=true;secondary_epoch=vault::session_epoch();secondary_media=storage_stats().media_generation;
}
static void secondary_end(){
    secondary_launch=false;secondary_screen=lv_screen_active()!=map_screen?lv_screen_active():nullptr;
    if(!secondary_screen){auto trail=secondary_menu;secondary_menu.clear();restore_menu(trail);}
}
static void secondary_open(void(*show)()){
    secondary_begin();show();secondary_end();
}
static void secondary_save(double lat,double lon){
    secondary_begin();saved_places_save_coordinate(lat,lon);secondary_end();
}
static maps::CalculatedRoute* calculated=nullptr;
static float* calculated_cumulative=nullptr;
static maps::CalculatedGuidance calculated_guidance{};
static bool calculated_active=false,recalculate_pending=false;
static bool auto_recalculate=false,auto_recalculate_loaded=false;
static maps::AutoRecalculateGate auto_recalculate_gate{};
static bool start_manual_recalculate(bool automatic=false);
static void load_auto_recalculate(){
    if(auto_recalculate_loaded)return;
    auto_recalculate_loaded=true;Preferences p;
    if(p.begin("map-routing",true)){auto_recalculate=p.getBool("auto-recalc",false);p.end();}
}
static bool save_auto_recalculate(bool enabled){
    auto config=maps::map_config_scratch<maps::MapProfileConfig>();if(!config)return false;if(maps::load_active_profile_config(*config)){config->auto_recalc=enabled;if(!maps::save_active_profile_config(*config))return false;auto_recalculate=enabled;return true;}
    Preferences p;if(!p.begin("map-routing",false))return false;
    bool ok=p.putBool("auto-recalc",enabled)==1;p.end();
    if(ok)auto_recalculate=enabled;return ok;
}
static bool active_avoid=false,active_trails=true;
static bool pending_avoid=false,pending_trails=true;
static const char* recalculate_notice="";
static uint32_t calculated_tick=0,calculated_epoch=0,calculated_media=0;
static void refresh(bool force,bool animation=false);
static lv_obj_t *playback_btn=nullptr,*playback_live_btn=nullptr,*playback_panel=nullptr,*playback_marker=nullptr,*playback_footer=nullptr,*playback_close=nullptr,*playback_slider=nullptr;
static bool playback_scrubbing=false,playback_resume_after_scrub=false,playback_slider_sync=false;
static lv_obj_t *playback_time=nullptr,*playback_status=nullptr,*playback_pause=nullptr,*playback_speed=nullptr;
static maps::playback::Timeline* playback_timeline=nullptr;
static maps::playback::LiveSnapshot* playback_live=nullptr;
static maps::playback::Clock playback_clock;
static maps::sampling::Point playback_point{};
static bool playback_active(){return playback_clock.state()!=maps::playback::State::Idle;}
static bool playback_dim(){return playback_active()&&playback_clock.state()!=maps::playback::State::Finished;}
static uint32_t playback_color(uint32_t color){return playback_dim()?((color&0xFEFEFEu)>>1):color;}
static void playback_stop();
static void playback_tick();
static void playback_render_marker();
static void playback_validate();
static void playback_start();
static void playback_start_live();
static void route_reset();
static char loaded_name[maps::named_route_name_max+1]{};
static void calculated_clear(){
    loaded_name[0]=0;
    std::free(calculated);calculated=nullptr;
    std::free(calculated_cumulative);calculated_cumulative=nullptr;
    calculated_active=false;recalculate_pending=false;recalculate_notice="";calculated_tick=0;calculated_guidance=maps::CalculatedGuidance{};
    if(overlay_layer)lv_obj_invalidate(overlay_layer);
}
static maps::TravelProfile calculate_profile=maps::TravelProfile::Hiking;
static unsigned calculate_engine=0; // Auto, native, delegated
static bool calculate_fallback=false,calculate_avoid=false,calculate_trails=true,calculate_edit=false;
static int calculate_store=-1;
static bool named_manager=false,named_job=false;
static uint32_t named_epoch=0,named_media=0;
static bool discard_calculation=false;
static maps::NamedRouteList* named_list=nullptr;
static unsigned named_page=0;
static char named_selected[maps::named_route_name_max+1]{},named_draft[maps::named_route_name_max+1]{};
enum class NamedEdit:uint8_t {None,Save,Rename,Replace,Delete};
static NamedEdit named_edit=NamedEdit::None;
static void named_clear(){
    std::free(named_list);named_list=nullptr;named_manager=false;named_page=0;named_edit=NamedEdit::None;
    named_selected[0]=named_draft[0]=0;
}
static bool named_submit(maps::RouteStoreAction action,const char* name=nullptr,const char* new_name=nullptr,bool replace=false){
    if(!maps::route_job_start_named(action,name,action==maps::RouteStoreAction::Save?calculated:nullptr,new_name,replace))return false;
    named_job=true;discard_calculation=false;calculate_store=int(action);return true;
}
static char calculate_graph[192]="/maps/index/routing/region.rg2";
static const char* calculate_message="";
static uint32_t calculate_id=0;
static bool service_calculate_pending=false;
static uint32_t service_calculate_started=0;
static void calculate_render();
static void calculate_close(){action_menu.clear();if(named_job){maps::route_job_cancel();discard_calculation=true;}named_clear();if(calculate_panel){lv_obj_delete(calculate_panel);calculate_panel=nullptr;}graph_field=graph_keyboard=nullptr;calculate_edit=false;routing_settings=false;}
static void calculate_reset(){service_calculate_pending=false;if(maps::route_job_pending())discard_calculation=true;maps::route_job_cancel();calculated_clear();calculate_close();calculate_message="";calculate_store=-1;loaded_name[0]=0;}
static void calculate_poll(bool active){
    if(!active){calculate_reset();}
    else if(!gps_manager_location_active()&&calculate_store<0&&!named_job){
        if(maps::route_job_pending())maps::route_job_cancel();
        // GPS loss suspends guidance, not the saved geometry. Keep the
        // original route available for resumption when GPS returns.
        calculated_guidance=maps::CalculatedGuidance{};calculated_tick=0;
    }
    if(named_manager&&(named_epoch!=vault::session_epoch()||named_media!=storage_stats().media_generation)){
        calculate_close();calculate_message="Saved routes access changed.";
    }
    if(calculated&&(calculated_epoch!=vault::session_epoch()||(calculated->engine==maps::RouteEngine::Native&&calculated_media!=storage_stats().media_generation))){
        if(recalculate_pending)maps::route_job_cancel();
        calculated_clear();calculate_message="Route invalidated by access or storage change.";if(calculate_panel)calculate_render();
    }
    maps::RoutingStatus status;maps::CalculatedRoute* result=nullptr;
    maps::NamedRouteList* list=nullptr;
    if(!maps::route_job_poll(status,result,list))return;
    if(!active||discard_calculation){std::free(result);std::free(list);named_job=false;discard_calculation=false;calculate_store=-1;recalculate_pending=false;if(active&&calculate_panel)calculate_render();return;}
    if(named_job){
        named_job=false;int action=calculate_store;calculate_store=-1;
        if(!named_manager||!calculate_panel){std::free(result);std::free(list);return;}
        if(action==int(maps::RouteStoreAction::List)){
            if(status==maps::RoutingStatus::Ready&&list){std::free(named_list);named_list=list;list=nullptr;if(named_page*6>=named_list->count)named_page=0;}
            else calculate_message=maps::routing_status_name(status);
        }else if(action==int(maps::RouteStoreAction::Load)){
            float* cumulative=nullptr;
            if(status==maps::RoutingStatus::Ready&&result)
                cumulative=static_cast<float*>(storage_allocate(result->count*sizeof(float)<1024?1024:result->count*sizeof(float)));
            if(cumulative&&maps::prepare_calculated_guidance(*result,cumulative)){
                calculated_clear();route_reset();calculated=result;result=nullptr;calculated_cumulative=cumulative;
                calculated_epoch=vault::session_epoch();calculated_media=storage_stats().media_generation;
                active_avoid=false;active_trails=true;
                target=maps::route_coordinate(calculated->points[calculated->count-1]);has_target=true;picking=false;
                std::strcpy(loaded_name,named_selected);
                calculate_message="Route loaded. Preview or start guidance.";
                if(overlay_layer)lv_obj_invalidate(overlay_layer);
            }else{std::free(cumulative);calculate_message="Load failed; current route retained.";}
        }else{
            if(status==maps::RoutingStatus::Ready){
                if(action==int(maps::RouteStoreAction::Save)){
                    std::strcpy(loaded_name,named_draft);std::strcpy(named_selected,named_draft);
                }else if(action==int(maps::RouteStoreAction::Rename)){
                    if(!std::strcmp(loaded_name,named_selected))std::strcpy(loaded_name,named_draft);
                    std::strcpy(named_selected,named_draft);
                }else if(action==int(maps::RouteStoreAction::Delete)){
                    if(!std::strcmp(loaded_name,named_selected))loaded_name[0]=0;
                    named_selected[0]=0;
                }
                calculate_message="Saved routes updated.";
                std::free(named_list);named_list=nullptr;named_page=0;
                if(!named_submit(maps::RouteStoreAction::List))calculate_message="Updated; refresh list manually.";
            }else if(action==int(maps::RouteStoreAction::Save)&&status==maps::RoutingStatus::Denied){
                named_edit=NamedEdit::Replace;calculate_message="Name exists. Confirm replacement.";
            }else calculate_message=maps::routing_status_name(status);
        }
        std::free(result);std::free(list);calculate_render();return;
    }
    std::free(list);
    if(recalculate_pending){
        recalculate_pending=false;
        // Transactional replacement: keep the previous route and progress
        // until the new geometry and its cumulative distance buffer validate.
        float* cumulative=nullptr;
        if(status==maps::RoutingStatus::Ready&&result&&calculated&&calculated_active&&
           calculated_epoch==vault::session_epoch()&&
           (calculated->engine!=maps::RouteEngine::Native||calculated_media==storage_stats().media_generation))
            cumulative=static_cast<float*>(storage_allocate(result->count*sizeof(float)<1024?1024:result->count*sizeof(float)));
        if(cumulative&&maps::prepare_calculated_guidance(*result,cumulative)){
            std::free(calculated);std::free(calculated_cumulative);
            calculated=result;calculated_cumulative=cumulative;
            calculated_guidance=maps::CalculatedGuidance{};calculated_tick=0;
            calculated_epoch=vault::session_epoch();calculated_media=storage_stats().media_generation;
            recalculate_notice="Route updated";calculate_message="Route updated";
        }else{
            std::free(cumulative);std::free(result);
            recalculate_notice="Recalc failed - route kept";calculate_message=recalculate_notice;
        }
        if(overlay_layer)lv_obj_invalidate(overlay_layer);
        if(calculate_panel)calculate_render();return;
    }
    int action=calculate_store;calculate_store=-1;
    if(action==int(maps::RouteStoreAction::Load)&&status!=maps::RoutingStatus::Ready){std::free(result);calculate_message="Load failed; current route retained.";if(calculate_panel)calculate_render();return;}
    if(action>=0&&action!=int(maps::RouteStoreAction::Load)){
        std::free(result);calculate_message=status==maps::RoutingStatus::Ready?(action==int(maps::RouteStoreAction::Save)?"Route saved locally.":"Saved route deleted."):maps::routing_status_name(status);
        if(calculate_panel)calculate_render();return;
    }
    calculated_clear();loaded_name[0]=0;calculated=result;calculate_message=maps::routing_status_name(status);
    if(!calculated&&status==maps::RoutingStatus::Unavailable&&calculate_engine!=2)
        calculate_message="No RG2 graph available. Check the SD card and Routing Settings.";
    if(!calculated&&calculate_engine==1&&status==maps::RoutingStatus::Limit)
        calculate_message="Offline route limit reached. Try a shorter route.";
    if(action==int(maps::RouteStoreAction::Load)&&calculated){route_reset();target=maps::route_coordinate(calculated->points[calculated->count-1]);has_target=true;picking=false;}
    calculated_epoch=vault::session_epoch();calculated_media=storage_stats().media_generation;
    if(calculated){
        active_avoid=action==int(maps::RouteStoreAction::Load)?false:pending_avoid;
        active_trails=action==int(maps::RouteStoreAction::Load)?true:pending_trails;
        calculated_cumulative=static_cast<float*>(storage_allocate(calculated->count*sizeof(float)<1024?1024:calculated->count*sizeof(float)));
        if(!maps::prepare_calculated_guidance(*calculated,calculated_cumulative)){calculated_clear();calculate_message="Route geometry unavailable or memory limit.";}
    }
    if(overlay_layer)lv_obj_invalidate(overlay_layer);
    if(calculate_panel)calculate_render();
}


// Peer-node markers - one dot + short_name label per node slot. Pool
// is sized to MESH_MAX_NODES (20) and lives for the lifetime of the
// screen; refresh() hides/shows individual entries based on which
// nodes currently have a known position + fall within the view.
static lv_obj_t *node_dots[MESH_MAX_NODES];
static lv_obj_t *node_labels[MESH_MAX_NODES];

// Parked-car marker (find-my-car). Cyan pin + "AUTO" label, shown wherever the
// saved car position falls in the current view.
static lv_obj_t *car_dot;
static lv_obj_t *car_label;

// UI-owned cache descriptors never move while LVGL references them.
constexpr unsigned CACHE_TILES=12;
struct CacheTile {
    maps::CacheRecord record{};
    maps::TileKey key{};
    lv_image_dsc_t image{};
    uint16_t* pixels=nullptr;
    maps::TileStatus status=maps::TileStatus::Missing;
    uint32_t retry_at=0;
    maps::GapRecovery gap{};
    char* attribution=nullptr;
};
struct ViewTile {maps::TileKey key{};bool valid=false;int x=0,y=0,cache=-1;};
// Allocate with the map, keeping the internal radio heap free. Drop LVGL
// references and cached pixels before releasing this block in hide_tiles().
struct TileState {
    CacheTile cache[CACHE_TILES];
    ViewTile view[TILES];
    unsigned visible=0;
};
static TileState* tiles=nullptr;
static bool has_visible_tiles(){
    if(tiles)for(const auto& v:tiles->view)if(v.valid)return true;
    return false;
}
static uint32_t use_clock=0;
static uint32_t submit_retry_at=0;
static bool prefetch_valid=false;
static maps::TileKey prefetch_key{};
static int prefetch_dx=0,prefetch_dy=0;
static bool prefetch_center_valid=false;
static map_geometry::Point prefetch_center{};
static int prefetch_zoom=-1;
static uint32_t prefetch_until=0;
static bool waiting_tiles=false;
static bool retry_waiting=false,credits_dirty=true;
static unsigned invalid_tiles=0;
static bool before_deadline(uint32_t now,uint32_t deadline){return int32_t(now-deadline)<0;}
static void detach(unsigned i){
    if(tiles->view[i].cache>=0){
        auto& entry=tiles->cache[tiles->view[i].cache];if(entry.record.pins)--entry.record.pins;credits_dirty=true;
    }
    tiles->view[i].cache=-1;
    if(tile_imgs[i]){if(!lv_obj_has_flag(tile_imgs[i],LV_OBJ_FLAG_HIDDEN))lv_obj_add_flag(tile_imgs[i],LV_OBJ_FLAG_HIDDEN);if(lv_image_get_src(tile_imgs[i]))lv_image_set_src(tile_imgs[i],nullptr);}
}
static void erase_cache(unsigned i){
    auto& e=tiles->cache[i];
    if(e.pixels){
        lv_image_cache_drop(&e.image);
        lv_image_header_cache_drop(&e.image);
        free(e.pixels);
    }
    free(e.attribution);e=CacheTile{};
}
static void trim_tile_cache(){
#ifndef TWATCH_SIMULATOR
    // Leave headroom for a decoded tile plus compositor and decoder scratch.
    constexpr size_t reserve=3*maps::tile_bytes;
    for(unsigned n=0;n<CACHE_TILES;++n){
        if(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT)>=reserve)break;
        maps::CacheRecord records[CACHE_TILES];
        for(unsigned i=0;i<CACHE_TILES;++i)records[i]=tiles->cache[i].record;
        // Negative entries own no pixel buffer. Keep their retry budget intact.
        for(unsigned i=0;i<CACHE_TILES;++i)if(!tiles->cache[i].pixels)records[i].used=false;
        int victim=maps::pressure_candidate(records,CACHE_TILES,use_clock);
        if(victim<0)break;
        erase_cache(unsigned(victim));
    }
#endif
}
static int find_tile(maps::TileKey key){
    for(unsigned i=0;i<CACHE_TILES;++i)if(tiles->cache[i].record.used&&tiles->cache[i].key==key)return int(i);
    return -1;
}
static bool wanted(maps::TileKey key){
    for(auto& v:tiles->view)if(v.valid&&v.key==key)return true;
    return false;
}
static void accept_tile(maps::TileResult& result){
    if(result.generation!=media_generation||!source_available||(!wanted(result.key)&&!(prefetch_valid&&result.key==prefetch_key&&result.status==maps::TileStatus::Ready))||result.status==maps::TileStatus::Cancelled){
        free(result.pixels);return;
    }
    int index=find_tile(result.key);
    maps::GapRecovery gap{};
    if(index>=0){
        // A recheck replaces only an unpinned negative entry, never an LVGL image.
        const auto& old=tiles->cache[index];
        if(old.record.pins||old.status==maps::TileStatus::Ready){free(result.pixels);return;}
        gap=old.gap;
    }else{
        maps::CacheRecord records[CACHE_TILES];
        for(unsigned i=0;i<CACHE_TILES;++i){
            records[i]=tiles->cache[i].record;
            // Visible misses retain their bounded recovery state just like
            // visible images retain their pixel pins.
            if(records[i].used&&wanted(tiles->cache[i].key))++records[i].pins;
        }
        index=maps::eviction_candidate(records,CACHE_TILES,use_clock);
        if(index<0){free(result.pixels);return;}
    }
    erase_cache(unsigned(index));
    auto& e=tiles->cache[index];e.record.used=true;e.record.last_used=++use_clock;
    e.key=result.key;e.status=result.status;e.pixels=result.pixels;
    if(result.attribution[0]){size_t n=std::strlen(result.attribution)+1;e.attribution=static_cast<char*>(storage_allocate(n));if(e.attribution)std::memcpy(e.attribution,result.attribution,n);}
    if(e.status==maps::TileStatus::Ready&&e.pixels){
        e.image.header.magic=LV_IMAGE_HEADER_MAGIC;
        e.image.header.cf=LV_COLOR_FORMAT_RGB565;
        e.image.header.w=TILE_PX;e.image.header.h=TILE_PX;
        e.image.header.stride=TILE_PX*2;
        e.image.data_size=maps::tile_bytes;
        e.image.data=reinterpret_cast<const uint8_t*>(e.pixels);
    }else if(e.status==maps::TileStatus::Ready)e.status=maps::TileStatus::Retry;
    if(e.status!=maps::TileStatus::Ready){
        e.gap=gap;e.gap.failed_at=millis();
        if(e.status==maps::TileStatus::Retry)e.retry_at=e.gap.failed_at+2000;
    }
}
static char* credit_scratch=nullptr;
static void update_visible_credits(){
    if(!credit_label||!credits_dirty)return;
    // Offline tiles normally carry no attribution; avoid allocating the
    // formatting buffer until at least one visible tile needs it.
    bool any=false;
    for(const auto& v:tiles->view)if(v.cache>=0&&tiles->cache[v.cache].attribution){any=true;break;}
    if(!any){std::free(credit_scratch);credit_scratch=nullptr;credits_dirty=false;if(*lv_label_get_text(credit_label))lv_label_set_text(credit_label,"");lv_obj_add_flag(credit_label,LV_OBJ_FLAG_HIDDEN);return;}
    constexpr size_t capacity=9*384+32;
    if(!credit_scratch)credit_scratch=static_cast<char*>(storage_allocate(capacity));if(!credit_scratch)return;credits_dirty=false;char* combined=credit_scratch;combined[0]=0;size_t used=0;
    const char* seen[TILES]{};unsigned count=0;
    for(const auto& v:tiles->view){
        if(v.cache<0)continue;const auto& e=tiles->cache[v.cache];if(!e.attribution||!e.attribution[0])continue;
        bool duplicate=false;for(unsigned j=0;j<count;++j)if(!std::strcmp(seen[j],e.attribution))duplicate=true;
        if(duplicate)continue;seen[count++]=e.attribution;
        int n=std::snprintf(combined+used,capacity-used,"%s%s",used?" | ":"",e.attribution);
        if(n<0||size_t(n)>=capacity-used)break;used+=size_t(n);
    }
    if(std::strcmp(lv_label_get_text(credit_label),combined))lv_label_set_text(credit_label,combined);
    if(used)lv_obj_clear_flag(credit_label,LV_OBJ_FLAG_HIDDEN);else lv_obj_add_flag(credit_label,LV_OBJ_FLAG_HIDDEN);
}
static uint32_t viewport_started=0;
static bool measure_first=false,measure_fill=false;
static void update_tiles(bool view_changed=false){
    maps::TileResult result;
    const bool received=maps::source_poll(result);
    if(received){
        if(tiles)accept_tile(result);
        else free(result.pixels);
    }
    if(!tiles)return;
    const uint32_t now=millis();
    // A complete stationary viewport needs no repeated LRU touches or
    // image/credit updates. Still poll to drain accepted worker results.
    if(!view_changed&&!received&&source_available&&tiles->visible&&
       unsigned(loaded_tiles)==tiles->visible&&!credits_dirty&&
       !(prefetch_valid&&before_deadline(now,prefetch_until)))return;
    loaded_tiles=0;waiting_tiles=false;retry_waiting=false;invalid_tiles=0;
    if(!source_available)return;
    unsigned visible=0;
    int next=-1,second=-1,recheck=-1;int best_distance=0,second_distance=0;
    for(unsigned i=0;i<TILES;++i){
        auto& v=tiles->view[i];if(!v.valid)continue;
        ++visible;
        int index=find_tile(v.key);
        if(index>=0&&tiles->cache[index].status==maps::TileStatus::Retry&&!before_deadline(now,tiles->cache[index].retry_at)){
            // Preserve the gap budget across temporary SD/allocator failures.
            index=-1;
        }
        if(index>=0){
            auto& e=tiles->cache[index];e.record.last_used=++use_clock;
            if(e.status==maps::TileStatus::Ready&&e.pixels){
                if(v.cache!=index){detach(i);v.cache=index;++e.record.pins;lv_image_set_src(tile_imgs[i],&e.image);lv_obj_set_pos(tile_imgs[i],v.x,v.y);credits_dirty=true;}
                if(lv_obj_has_flag(tile_imgs[i],LV_OBJ_FLAG_HIDDEN))lv_obj_clear_flag(tile_imgs[i],LV_OBJ_FLAG_HIDDEN);++loaded_tiles;
            }else if(e.status==maps::TileStatus::Retry)retry_waiting=true;
            else {
                if(e.status==maps::TileStatus::Invalid)++invalid_tiles;
                if(recheck<0&&e.gap.due(now))recheck=index;
            }
        }else{
            waiting_tiles=true;
            const int dx=v.x+TILE_PX/2-MAP_W/2,dy=v.y+TILE_PX/2-MAP_H/2;
            const int distance=dx*dx+dy*dy;
            if(next<0||distance<best_distance){
                second=next;second_distance=best_distance;next=int(i);best_distance=distance;
            }else if(second<0||distance<second_distance){second=int(i);second_distance=distance;}
        }
    }
    if(measure_first&&loaded_tiles){
        measure_first=false;CALLISTO_LOG(ToolId::Map,Debug,MapFirstVisible,now-viewport_started);
    }
    if(measure_fill&&visible&&unsigned(loaded_tiles)==visible){
        measure_fill=false;CALLISTO_LOG(ToolId::Map,Debug,MapViewport,now-viewport_started);
    }
    update_visible_credits();
    if(next>=0&&!maps::source_pending()&&(!submit_retry_at||!before_deadline(now,submit_retry_at))){
        trim_tile_cache();
        if(maps::source_request(tiles->view[next].key,media_generation,media_available&&!scoped_metadata_wait,second>=0?&tiles->view[second].key:nullptr))submit_retry_at=0;
        else submit_retry_at=now+250;
    }else if(next<0&&recheck>=0&&media_available&&!scoped_metadata_wait&&
             maps::source_can_prefetch_local()&&!maps::source_pending()&&
             (!submit_retry_at||!before_deadline(now,submit_retry_at))){
        auto& entry=tiles->cache[recheck];trim_tile_cache();
        if(maps::source_request(entry.key,media_generation,true)){
            ++entry.gap.attempts;
            entry.gap.failed_at=now;
            submit_retry_at=0;
            CALLISTO_LOG(ToolId::Map,Debug,MapGapRecheck,0,entry.key.z+1);
        }else submit_retry_at=now+250;
    }else if(next<0&&!retry_waiting&&loaded_tiles&&prefetch_valid&&!maps::source_pending()&&media_available&&!scoped_metadata_wait&&maps::source_can_prefetch_local()&&before_deadline(now,prefetch_until)){
        const auto st=storage_stats();
        bool memory_ok=true;
#ifndef TWATCH_SIMULATOR
        memory_ok=heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT)>=4*maps::tile_bytes;
#endif
        // One prediction per movement, and only when the storage worker is idle.
        if(memory_ok&&!st.pending&&!st.active&&!st.upload_reserved&&!st.usb_handover_pending&&st.accepting&&find_tile(prefetch_key)<0){
            if(maps::source_request(prefetch_key,media_generation,true))prefetch_until=now;
        }
    }
}

static int    s_zoom        = 6;
static int    s_zoom_min    = 1;
static int    s_zoom_max    = 6;
static double s_last_lat    = 1000;   // sentinel: forces first render
static double s_last_lon    = 1000;
static int    s_last_zoom   = -1;

// Drag-to-pan state. While s_manual_pan is true, refresh() centres the
// map on (s_view_lat, s_view_lon) instead of the GPS fix, and the red
// marker is offset from screen centre to reflect where the GPS actually
// is. Cleared by the recentre button OR by the swipe-nav handler (since
// a swipe shouldn't leave the map permanently pinned away from GPS).
static bool   s_manual_pan = false;
static double s_view_lat   = 0;
static double s_view_lon   = 0;

// Last-known GPS fix is provided by the central GPS history service.
// Files use standard XYZ (north-origin) Web Mercator tile coordinates.
static void hide_tiles(bool close_sources=true){
    maps::source_cancel(close_sources);pan_dirty=false;
    prefetch_valid=false;prefetch_center_valid=false;prefetch_until=0;
    free(credit_scratch);credit_scratch=nullptr;
    if(credit_label){lv_label_set_text(credit_label,"");lv_obj_add_flag(credit_label,LV_OBJ_FLAG_HIDDEN);}
    if(tiles){
        for(unsigned i=0;i<TILES;++i)detach(i);
        for(unsigned i=0;i<CACHE_TILES;++i)erase_cache(i);
        tiles->~TileState();
        free(tiles);
        tiles=nullptr;
    }
    loaded_tiles=0;waiting_tiles=false;retry_waiting=false;invalid_tiles=0;credits_dirty=true;submit_retry_at=0;
}
static void configure_sources(){
    maps::OnlineConfig online,second;maps::load_online_config(online);second.selected=0;maps::Scope scope;maps::load_scope(scope);
    map_auth_configured=(online.selected&&maps::map_auth_active(online.auth))||(second.selected&&maps::map_auth_active(second.auth));map_vault_epoch=vault::session_epoch();
    maps::source_configure_providers(online,second,scope.basemap!=maps::BasemapPreference::VectorOnly&&scope.basemap!=maps::BasemapPreference::None,scope.basemap!=maps::BasemapPreference::RasterOnly&&scope.basemap!=maps::BasemapPreference::None,scope.basemap==maps::BasemapPreference::Hybrid);
}
static bool online_allowed_now(){return network_access_enabled()&&radio_mode_allows(RadioKind::Wifi)&&!radio_manager_stats().suspended;}
static bool detect_zooms(){
    if(maps::consume_map_change()|maps::consume_missing_scope_source())maps::invalidate_scope_index();
    StorageAccess access;
    media_available=bool(access)&&instance.isCardReady()&&!crash_maps_blocked();
    maps::Metadata meta;
    maps::Scope scope;
    const bool selected=maps::load_scope(scope)&&maps::collection_count(scope);
    scoped_metadata_wait=false;scoped_metadata_error=false;
    if(media_available&&selected&&recovery_operation_allowed(RecoveryOperation::MapIndex)&&!maps::scope_index_paused()&&!maps::scope_index_metadata(meta,media_generation)){
        scoped_metadata_error=maps::scope_index_failed(media_generation);
        if(!scoped_metadata_error){if(!opening_map)maps::request_scope_index(media_generation);scoped_metadata_wait=!maps::scope_index_metadata(meta,media_generation);scoped_metadata_error=maps::scope_index_failed(media_generation);if(scoped_metadata_error)scoped_metadata_wait=false;}
    }
    maps::OnlineConfig online,second;maps::load_online_config(online);second.selected=0;
    maps::load_scope(scope);bool raster=scope.basemap!=maps::BasemapPreference::VectorOnly&&scope.basemap!=maps::BasemapPreference::None;
    uint32_t remote=maps::providers_zoom_mask(online,second,raster,scope.basemap!=maps::BasemapPreference::RasterOnly&&scope.basemap!=maps::BasemapPreference::None);
    online_configured=remote!=0;
    if(media_available&&raster&&online.cache_enabled&&online.url[0]){for(unsigned z=online.min_zoom;z<=online.max_zoom;++z)remote|=1u<<z;}
    remote_zoom_levels=remote;
    online_policy_ready=online_allowed_now();
    source_available=media_available||online_configured;
    zoom_levels=meta.zoom_levels|remote;has_region=meta.has_region;region=meta.region;
    s_zoom_min=meta.min_zoom;s_zoom_max=meta.max_zoom;
    if(!zoom_levels){s_zoom_min=0;s_zoom_max=maps::max_zoom;}
    if(zoom_levels){for(int z=0;z<=maps::max_zoom;++z)if(zoom_levels&(1u<<z)){s_zoom_min=z;break;}for(int z=maps::max_zoom;z>=0;--z)if(zoom_levels&(1u<<z)){s_zoom_max=z;break;}}
    if(zoom_levels&&!(zoom_levels&(1u<<s_zoom))){
        int best=s_zoom_min;
        for(int z=s_zoom_min;z<=s_zoom_max;z++)if((zoom_levels&(1u<<z))&&abs(z-s_zoom)<abs(best-s_zoom))best=z;
        s_zoom=best;
    }
    return zoom_levels!=0;
}
static void rebuild_tiles(double lat,double lon,int z){
    if(!source_available||!(zoom_levels&(1u<<z))){
        if(tiles){tiles->visible=0;for(unsigned i=0;i<TILES;++i){detach(i);tiles->view[i]=ViewTile{};}update_visible_credits();}
        loaded_tiles=0;waiting_tiles=retry_waiting=false;invalid_tiles=0;return;
    }
    if(!tiles){
        const uint32_t now=millis();
        if(submit_retry_at&&before_deadline(now,submit_retry_at))return;
        void* mem=storage_allocate(sizeof(TileState));
        if(!mem){submit_retry_at=now+1000;return;}
        submit_retry_at=0;
        tiles=new(mem) TileState{};
    }
    const auto p=map_geometry::project({lat,lon},z);
    const int n=1<<z,cx=int(floor(p.x/TILE_PX)),cy=int(floor(p.y/TILE_PX));
    const int px=int(p.x-cx*TILE_PX),py=int(p.y-cy*TILE_PX);
    if(prefetch_center_valid&&prefetch_zoom==z){
        double dx=p.x-prefetch_center.x,dy=p.y-prefetch_center.y;const double w=map_geometry::world_size(z);
        if(dx>w/2)dx-=w;else if(dx< -w/2)dx+=w;
        if(std::abs(dx)>=1||std::abs(dy)>=1){prefetch_dx=std::abs(dx)>=std::abs(dy)?(dx>0?1:-1):0;prefetch_dy=prefetch_dx?0:(dy>0?1:-1);prefetch_until=millis()+750;}
    }else{prefetch_dx=prefetch_dy=0;prefetch_until=0;}
    prefetch_center=p;prefetch_center_valid=true;prefetch_zoom=z;
    bool changed=false;
    ViewTile target[TILES]{};unsigned idx=0;
    for(int dy=-1;dy<=1;++dy)for(int dx=-1;dx<=1;++dx,++idx){
        const maps::TileKey key{z,(cx+dx+n)%n,cy+dy};
        const int sx=MAP_W/2-px+dx*TILE_PX,sy=MAP_H/2-py+dy*TILE_PX;
        const bool valid=key.y>=0&&key.y<n&&sx<MAP_W&&sx+TILE_PX>0&&sy<MAP_H&&sy+TILE_PX>0;
        target[idx]={key,valid,sx,sy,-1};
    }
    tiles->visible=0;for(const auto& v:target)if(v.valid)++tiles->visible;
    unsigned slot[TILES];maps::retain_view_slots(tiles->view,target,slot);
    for(unsigned i=0;i<TILES;++i){
        auto& v=tiles->view[slot[i]];const auto& next=target[i];
        const bool same=v.valid&&next.valid&&v.key==next.key;
        if(v.valid!=next.valid||(next.valid&&!same))changed=true;
        if(!same)detach(slot[i]);
        else if(v.cache>=0&&(v.x!=next.x||v.y!=next.y))lv_obj_set_pos(tile_imgs[slot[i]],next.x,next.y);
        v.valid=next.valid;v.key=next.key;v.x=next.x;v.y=next.y;
    }
    if(changed){
        viewport_started=millis();measure_first=measure_fill=true;
        // Do not carry a failed read into a later visit. Keep misses cached
        // while visible so a sparse archive cannot cause a continuous retry.
        for(unsigned i=0;i<CACHE_TILES;++i){
            const auto& e=tiles->cache[i];
            if(e.record.used&&!e.record.pins&&e.status!=maps::TileStatus::Ready&&!wanted(e.key))
                erase_cache(i);
        }
    }
    prefetch_valid=false;
    if(prefetch_dx||prefetch_dy){
        // Choose the first tile outside the currently visible footprint along the direction of travel.
        for(int distance=1;distance<=2;++distance){
            maps::TileKey k{z,(cx+prefetch_dx*distance+n*2)%n,cy+prefetch_dy*distance};
            if(k.y>=0&&k.y<n&&!wanted(k)){prefetch_key=k;prefetch_valid=true;break;}
        }
    }
    maps::TileKey pending_key;
    if(maps::source_pending_key(pending_key)&&!wanted(pending_key)&&!(prefetch_valid&&pending_key==prefetch_key))maps::source_cancel(false);
    update_tiles(true);
}
static void update_tile_status(){
    const char* message=nullptr;
    if(crash_maps_blocked())message="Map SD recovery paused\nDiagnostics / Map Manager";
    else if(!source_available)message="SD unavailable";
    else if(online_configured&&!media_available&&!online_policy_ready)message="Online blocked by radio / Internet policy";
    else if(scoped_metadata_wait&&!zoom_levels)message="Indexing selected maps...";
    else if(!zoom_levels&&maps::overlay_scene()&&maps::overlay_scene()->files)message=nullptr;
    else if(!zoom_levels&&maps::scope_index_paused())message="Map indexing stopped\nReopen Maps to resume";
    else if(!zoom_levels&&scoped_metadata_error)message="Map SD scan failed\nCheck card; reopen Maps to retry";
    else if(!zoom_levels)message="No maps on SD\nAdd files to /maps/mapsdata";
    else if(!tiles)message="Map memory unavailable";
    else if(waiting_tiles)message="Loading map tiles...";
    else if(retry_waiting)message="Map tile unavailable\nRetrying...";
    else if(!loaded_tiles&&invalid_tiles)message="Map tiles unreadable\nCheck archive in Index Manager";
    else if(!loaded_tiles)message="No tiles for this view\nPan, zoom, or open Region";
    if(message&&strcmp(lv_label_get_text(status_label),message))lv_label_set_text(status_label,message);
    if(loaded_tiles||(maps::overlay_scene()&&maps::overlay_scene()->files))lv_obj_add_flag(status_label,LV_OBJ_FLAG_HIDDEN);
    else lv_obj_clear_flag(status_label,LV_OBJ_FLAG_HIDDEN);
}

// Project each known peer node's lat/lon onto the screen and either
// position+show its dot+label or hide it (off-screen / no position /
// is-our-own-node). view_lat/view_lon is the current map centre.
static void render_peer_nodes(double view_lat, double view_lon)
{
    uint32_t self_id = meshtastic_get_node_id();
    int n = meshtastic_get_node_count();
    int slot = 0;
    for (int i = 0; i < n && slot < MESH_MAX_NODES; i++) {
        const MeshNode *node = meshtastic_get_node(i);
        if (!node) continue;
        if (!node->has_position) continue;
        if (node->node_id == self_id) continue;   // our own GPS marker

        double node_lat = node->latitude_i / 1e7;
        double node_lon = node->longitude_i / 1e7;
        auto p=map_geometry::screen_point({node_lat,node_lon},{view_lat,view_lon},s_zoom,MAP_W,MAP_H);
        int sx=int(p.x),sy=int(p.y);

        // Cull off-screen dots; leave a small margin so a half-on-edge
        // marker still appears clipped rather than vanishing entirely.
        if (sx < -10 || sx >= MAP_W + 10 || sy < -10 || sy >= MAP_H + 10) {
            lv_obj_add_flag(node_dots[slot],   LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(node_labels[slot], LV_OBJ_FLAG_HIDDEN);
            slot++;
            continue;
        }

        lv_obj_align(node_dots[slot], LV_ALIGN_TOP_LEFT, sx - 5, sy - 5);
        lv_obj_clear_flag(node_dots[slot], LV_OBJ_FLAG_HIDDEN);

        // Label: short_name if the node sent one, else first 4 hex
        // chars of the node ID so they're at least somewhat
        // identifiable. Positioned 8 px below the dot.
        char lbl[12];
        if (node->short_name[0]) {
            snprintf(lbl, sizeof(lbl), "%s", node->short_name);
        } else {
            snprintf(lbl, sizeof(lbl), "%04lx",
                     (unsigned long)(node->node_id & 0xFFFF));
        }
        if(std::strcmp(lv_label_get_text(node_labels[slot]),lbl))lv_label_set_text(node_labels[slot], lbl);
        lv_obj_align(node_labels[slot], LV_ALIGN_TOP_LEFT, sx - 14, sy + 8);
        lv_obj_clear_flag(node_labels[slot], LV_OBJ_FLAG_HIDDEN);
        slot++;
    }
    // Hide any slots we didn't use (node went away, lost position, etc).
    for (int j = slot; j < MESH_MAX_NODES; j++) {
        lv_obj_add_flag(node_dots[j],   LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(node_labels[j], LV_OBJ_FLAG_HIDDEN);
    }
}

// Hide every peer dot/label at once - used when we don't have a GPS
// fix and the tiles + markers are all hidden.
static void hide_peer_nodes()
{
    for (int i = 0; i < MESH_MAX_NODES; i++) {
        lv_obj_add_flag(node_dots[i],   LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(node_labels[i], LV_OBJ_FLAG_HIDDEN);
    }
}

// Project the saved parking spot onto the current view and show/hide its marker.
static void render_car(double view_lat, double view_lon)
{
    double clat, clon;
    if (history_selection||!show_live_car||!tool_policy_enabled("tool:gps/car")||!car_finder_get(&clat, &clon)) {
        lv_obj_add_flag(car_dot,   LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(car_label, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    auto p=map_geometry::screen_point({clat,clon},{view_lat,view_lon},s_zoom,MAP_W,MAP_H);
    int sx=int(p.x),sy=int(p.y);
    if (sx < -10 || sx >= MAP_W + 10 || sy < -10 || sy >= MAP_H + 20) {
        lv_obj_add_flag(car_dot,   LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(car_label, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_align(car_dot,   LV_ALIGN_TOP_LEFT, sx - 7, sy - 7);
    lv_obj_align(car_label, LV_ALIGN_TOP_LEFT, sx - 16, sy + 9);
    lv_obj_clear_flag(car_dot,   LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(car_label, LV_OBJ_FLAG_HIDDEN);
}

static void show_obj(lv_obj_t* o,bool visible){
    if(lv_obj_has_flag(o,LV_OBJ_FLAG_HIDDEN)==!visible)return;
    if(visible)lv_obj_clear_flag(o,LV_OBJ_FLAG_HIDDEN);else lv_obj_add_flag(o,LV_OBJ_FLAG_HIDDEN);
}
// Relative maneuver diagram, not compass heading. Reuses the existing LVGL
// arrow object and owns its point buffer for the entire screen lifetime.
static void render_maneuver_arrow(maps::ManeuverType t){
    using T=maps::ManeuverType;
    const lv_point_precise_t straight[]={{25,43},{25,9},{15,19},{25,9},{35,19}};
    const lv_point_precise_t turn[]={{12,43},{12,19},{38,19},{28,9},{38,19},{28,29}};
    const lv_point_precise_t slight[]={{12,43},{12,29},{37,9},{23,9},{37,9},{37,23}};
    const lv_point_precise_t reverse[]={{10,43},{10,12},{39,12},{39,40},{29,30},{39,40},{48,30}};
    const lv_point_precise_t* shape=straight;unsigned n=5;bool mirror=false;
    switch(t){
        case T::Left:case T::Right:shape=turn;n=6;mirror=t==T::Left;break;
        case T::SlightLeft:case T::SlightRight:shape=slight;n=6;mirror=t==T::SlightLeft;break;
        case T::UTurn:shape=reverse;n=7;break;
        case T::Start:case T::Continue:break;
        default:show_obj(nav_arrow,false);return;
    }
    for(unsigned i=0;i<n;++i){maneuver_points[i]=shape[i];if(mirror)maneuver_points[i].x=50-shape[i].x;}
    lv_line_set_points(nav_arrow,maneuver_points,n);lv_obj_invalidate(nav_arrow);show_obj(nav_arrow,true);
}

static void render_navigation(map_geometry::Coordinate center,const GpsSnapshot& fix,bool live){
    const bool guidance_visible=gps_origin&&((has_target&&!direct_suspended)||calculated_active||selected_route>=0||picking);
    show_obj(nav_badge,guidance_visible||observation_origin);
    const bool navigating=guidance_visible&&!picking&&!observation_origin&&!service_view_only&&!calculate_panel&&!route_picker;
    show_obj(cancel_nav_btn,navigating);
    show_obj(route_nav_btn,navigating&&has_target&&!calculated_active&&selected_route<0);
    show_obj(search_btn,!playback_active()&&gps_origin&&show_search&&!guidance_visible&&!calculate_panel&&!route_picker);
    show_obj(destination_btn,!playback_active()&&gps_origin&&show_destination&&!guidance_visible&&!calculate_panel&&!route_picker);
    show_obj(menu_btn,!playback_active()&&!picking&&!calculate_panel&&!route_picker);
    show_obj(layers_btn,!playback_active()&&!picking&&!calculate_panel&&!route_picker);
    show_obj(history_selection_badge,!playback_active()&&history_selection&&!guidance_visible&&!calculate_panel&&!route_picker);
    if(history_selection){char line[100];const unsigned wanted=maps::collection_count(*history_selection);
        if(crash_maps_blocked()||(history_tracks()?(!recovery_operation_allowed(RecoveryOperation::MapOverlays)||maps::overlay_recovery_paused()):!recovery_operation_allowed(history_cars()?RecoveryOperation::MapCarHistory:RecoveryOperation::MapWaypoints)))snprintf(line,sizeof(line),"History loading paused in Recovery");
        else if(history_tracks()){const auto* scene=maps::overlay_scene();if(!overlay_requested||maps::overlay_pending())snprintf(line,sizeof(line),"Loading %u selected tracks...",wanted);
            else snprintf(line,sizeof(line),"Tracks: %u / %u%s",scene?scene->files:0u,wanted,scene&&scene->truncated?" (limited)":scene&&scene->sampled?" (sampled)":"");}
        else if(history_cars()){
            auto* v=history_owned&&history_drawn?car_history::view():nullptr;
            if(history_load_failed||(history_owned&&car_history::view_status()==car_history::Status::Failed))snprintf(line,sizeof(line),"Could not read selected car history");
            else if(!v)snprintf(line,sizeof(line),"Loading %u car history files...",wanted);
            else snprintf(line,sizeof(line),"Car files: %u / %u | %u locations%s",v->files_loaded,wanted,v->count,v->partial?" (partial)":v->more?" (sampled)":"");
        }
        else if(!waypoint_loaded)snprintf(line,sizeof(line),"Loading %u waypoint groups...",wanted);
        else snprintf(line,sizeof(line),"Groups: %u / %u | %u points%s",waypoint_history_groups,wanted,waypoint_count,waypoint_limited?" (sampled/limited)":"");
        if(strcmp(lv_label_get_text(history_selection_badge),line))lv_label_set_text(history_selection_badge,line);
    }
    show_obj(recentre_btn,!playback_active()&&show_recenter&&!picking&&!observation_origin&&!calculate_panel&&!route_picker);
    show_obj(zoom_in_btn,show_zoom&&!picking&&!calculate_panel&&!route_picker);show_obj(zoom_out_btn,show_zoom&&!picking&&!calculate_panel&&!route_picker);show_obj(zoom_slider,show_zoom&&!picking&&!calculate_panel&&!route_picker);
    show_obj(info_badge,!playback_active()&&(show_coords||show_zoom_level||zoom_hint())&&!guidance_visible&&!observation_origin);
    const bool gps_info_visible=!playback_active()&&!guidance_visible&&!observation_origin&&*lv_label_get_text(gps_info_label);
    show_obj(gps_info_label,gps_info_visible);
    if(history_selection)lv_obj_set_y(history_selection_badge,gps_info_visible?152:132);
    show_obj(crosshair,picking);show_obj(recalc_btn,false);
    show_obj(pin_dot,false);show_obj(pin_label,false);show_obj(route_line,false);show_obj(nav_arrow,false);
    lv_obj_set_width(nav_label,320);lv_obj_center(nav_label);
    if(observation_origin){
        lv_label_set_text(nav_label,service_view_only?"Supplied location":"Receiver location (not transmitter)");
        lv_label_set_text(pin_label,service_view_only?"LOCATION":"OBSERVED");
        auto point=map_geometry::screen_point(observation_point,center,s_zoom,MAP_W,MAP_H);
        if(point.x>=0&&point.x<MAP_W&&point.y>=0&&point.y<MAP_H){
            lv_obj_set_pos(pin_dot,int(point.x)-8,int(point.y)-8);lv_obj_set_pos(pin_label,int(point.x)-28,int(point.y)+10);
            show_obj(pin_dot,true);show_obj(pin_label,true);
        }
        return;
    }
    lv_label_set_text(pin_label,"TARGET");
    if(!gps_origin)return;
    char buf[110];
    if(picking){lv_label_set_text(nav_label,pick_purpose==PickPurpose::Car?"Tap car location • Back cancels":"Tap destination • Back cancels");return;}
    if(!has_target)return;
    auto dest=map_geometry::screen_point(target,center,s_zoom,MAP_W,MAP_H);
    if(dest.x>=0&&dest.x<MAP_W&&dest.y>=0&&dest.y<MAP_H){
        lv_obj_set_pos(pin_dot,int(dest.x)-8,int(dest.y)-8);
        lv_obj_set_pos(pin_label,int(dest.x)-23,int(dest.y)+10);
        show_obj(pin_dot,true);show_obj(pin_label,true);
    }
    if(direct_suspended||calculated_active||selected_route>=0)return;
    if(calculated){
        lv_label_set_text(nav_label,"Route ready\nTap Route to start guidance");
        return;
    }
    if(!live){lv_label_set_text(nav_label,"Direct bearing • Waiting for GPS fix");return;}
    auto start=map_geometry::screen_point({fix.lat,fix.lon},center,s_zoom,MAP_W,MAP_H);
    if(map_geometry::clip_wrapped(start,dest,s_zoom,MAP_W,MAP_H)){
        line_points[0]={lv_value_precise_t(start.x),lv_value_precise_t(start.y)};
        line_points[1]={lv_value_precise_t(dest.x),lv_value_precise_t(dest.y)};
        lv_line_set_points(route_line,line_points,2);lv_obj_invalidate(route_line);show_obj(route_line,true);
    }
    double distance=geo_distance_m(fix.lat,fix.lon,target.lat,target.lon);
    double bearing=geo_bearing_deg(fix.lat,fix.lon,target.lat,target.lon);
    char d[24];
    if(distance<1000)snprintf(d,sizeof(d),"%.0f m",distance);else snprintf(d,sizeof(d),"%.2f km",distance/1000);
    direct_arrived=distance<15;
    if(distance<15){snprintf(buf,sizeof(buf),"%s • Direct: near target",d);}
    else if(fix.speed_valid&&fix.course_valid&&fix.speed_kmph>3&&isfinite(fix.course_deg)){
        double turn=map_geometry::wrap_lon(bearing-fix.course_deg);
        if(fabs(turn)<15)snprintf(buf,sizeof(buf),"%s | %03d° %s\nAhead (direct)",d,int(lround(bearing))%360,map_geometry::cardinal(bearing));
        else snprintf(buf,sizeof(buf),"%s | %03d° %s\n%s %.0f° (direct)",d,int(lround(bearing))%360,map_geometry::cardinal(bearing),turn<0?"Left":"Right",fabs(turn));
    }else snprintf(buf,sizeof(buf),"%s | %03d° %s\nDirect • North up",d,int(lround(bearing))%360,map_geometry::cardinal(bearing));
    lv_label_set_text(nav_label,buf);
    if(distance>=15){
        double angle=bearing*map_geometry::pi/180.0;
        const double sn=sin(angle),cs=cos(angle);
        // Draw a north-up arrow; turn text above uses course only while moving.
        const map_geometry::Point shape[]={{0,21},{0,-20},{-10,-5},{0,-20},{10,-5}};
        for(int i=0;i<5;i++)arrow_points[i]={lv_value_precise_t(25+shape[i].x*cs-shape[i].y*sn),lv_value_precise_t(25+shape[i].x*sn+shape[i].y*cs)};
        lv_line_set_points(nav_arrow,arrow_points,5);lv_obj_invalidate(nav_arrow);show_obj(nav_arrow,true);
        lv_obj_set_width(nav_label,264);lv_obj_align(nav_label,LV_ALIGN_RIGHT_MID,0,0);
    }
}

static void gps_layer_dot(lv_layer_t* layer,map_geometry::Point p,uint32_t color,int radius){
    lv_draw_rect_dsc_t d;lv_draw_rect_dsc_init(&d);d.bg_color=lv_color_hex(color);d.bg_opa=LV_OPA_COVER;d.radius=LV_RADIUS_CIRCLE;
    d.border_color=lv_color_black();d.border_width=1;d.border_opa=LV_OPA_COVER;
    const int x=int(p.x),y=int(p.y);lv_area_t a{x-radius,y-radius,x+radius,y+radius};lv_draw_rect(layer,&d,&a);
}
// LVGL may draw a viewport in multiple partial areas. Generate track line
// and dot commands once per *view*, not once per draw callback. Coordinates
// are clipped and the cache is UI-owned, optional and released on exit.
struct CachedTrackLine {float ax,ay,bx,by;uint8_t line,flags;};
struct CachedTrackDot {int16_t x,y;};
struct TrackFrame {
    double saved_lat=0,saved_lon=0,live_lat=0,live_lon=0;
    int saved_zoom=-1,live_zoom=-1,route=-2;uint32_t scene_revision=0,live_revision=0;
    bool tracks=false;unsigned lines=0,dots=0;
    CachedTrackLine saved[2048];CachedTrackDot live[512];
};
static TrackFrame* track_frame=nullptr;static uint32_t track_frame_retry=0;
static void release_track_frame(){std::free(track_frame);track_frame=nullptr;track_frame_retry=0;}
static TrackFrame* ensure_track_frame(){
    if(!track_frame&&(!track_frame_retry||int32_t(millis()-track_frame_retry)>=0)){
        auto* mem=storage_allocate(sizeof(TrackFrame));if(mem)track_frame=new(mem) TrackFrame;else track_frame_retry=millis()+5000;
    }return track_frame;
}
static bool track_clip(lv_layer_t* layer,double ax,double ay,double bx,double by,int margin){const auto& c=layer->_clip_area;return std::max(ax,bx)+margin>=c.x1&&std::min(ax,bx)-margin<=c.x2&&std::max(ay,by)+margin>=c.y1&&std::min(ay,by)-margin<=c.y2;}
static void draw_overlay_segment(const maps::OverlaySegment& seg,void* context){
    auto* layer=static_cast<lv_layer_t*>(context);if(seg.recorded&&!track_clip(layer,seg.a.x,seg.a.y,seg.b.x,seg.b.y,4))return;
    lv_draw_line_dsc_t d;lv_draw_line_dsc_init(&d);d.width=int(seg.line)==selected_route?5:seg.boundary?2:3;d.color=lv_color_hex(int(seg.line)==selected_route?0xFFDA45:seg.boundary?0x66DD88:seg.recorded?playback_color(saved_track_color):0x55DDFF);
    d.p1={float(seg.a.x),float(seg.a.y)};d.p2={float(seg.b.x),float(seg.b.y)};lv_draw_line(layer,&d);
}
static void overlay_draw(lv_event_t* e){
    const auto* scene=maps::overlay_scene();
    auto* layer=lv_event_get_layer(e);if(!layer)return;
    if(scene){
        const bool tracks=history_tracks()||show_tracks;bool has_tracks=false;
        for(unsigned i=0;i<scene->line_count;++i)if(scene->lines[i].recorded&&(tracks||int(i)==selected_route)){has_tracks=true;break;}
        auto* frame=has_tracks?ensure_track_frame():nullptr;
        if(frame){auto revision=maps::overlay_scene_revision();
            if(frame->saved_zoom!=s_zoom||frame->saved_lat!=s_last_lat||frame->saved_lon!=s_last_lon||frame->scene_revision!=revision||frame->route!=selected_route||frame->tracks!=tracks){
                frame->lines=0;maps::overlay_segments(*scene,{s_last_lat,s_last_lon},s_zoom,MAP_W,MAP_H,2048,[](const maps::OverlaySegment& seg,void* ctx){auto& f=*static_cast<TrackFrame*>(ctx);if(f.lines<2048)f.saved[f.lines++]={float(seg.a.x),float(seg.a.y),float(seg.b.x),float(seg.b.y),uint8_t(seg.line),uint8_t((seg.boundary?1:0)|(seg.recorded?2:0))};},frame,selected_route,tracks);
                frame->saved_zoom=s_zoom;frame->saved_lat=s_last_lat;frame->saved_lon=s_last_lon;frame->scene_revision=revision;frame->route=selected_route;frame->tracks=tracks;
            }
            for(unsigned i=0;i<frame->lines;++i){const auto& l=frame->saved[i];draw_overlay_segment({{l.ax,l.ay},{l.bx,l.by},bool(l.flags&1),l.line,bool(l.flags&2)},layer);}
        }else maps::overlay_segments(*scene,{s_last_lat,s_last_lon},s_zoom,MAP_W,MAP_H,2048,draw_overlay_segment,layer,selected_route,tracks);
    for(unsigned i=0;i<scene->waypoint_count;++i){
        auto p=map_geometry::screen_point(maps::route_coordinate(scene->waypoints[i].point),{s_last_lat,s_last_lon},s_zoom,MAP_W,MAP_H);
        if(p.x<4||p.y<4||p.x>=MAP_W-4||p.y>=MAP_H-4)continue;
        lv_draw_rect_dsc_t d;lv_draw_rect_dsc_init(&d);d.bg_color=lv_color_hex(0xFFDA45);d.bg_opa=LV_OPA_COVER;d.radius=LV_RADIUS_CIRCLE;
        lv_area_t a{int(p.x)-4,int(p.y)-4,int(p.x)+4,int(p.y)+4};lv_draw_rect(layer,&d,&a);
    }
    }
    // Draw the recording beneath waypoint pins so marking a location does
    // not obscure the recorded waypoint with the live trail.
    if(playback_live&&playback_active()&&!power_screen_locked()&&!power_screen_off()){
        // Draw only the frozen part while replaying; the recorder may have
        // advanced or rotated into a different file in the meantime.
        auto visit=[](auto emit){
            maps::TrackViewport viewport({s_last_lat,s_last_lon},s_zoom,MAP_W,MAP_H);
            for(unsigned i=0;i<playback_live->count();++i){
                maps::sampling::Point p{};if(!playback_live->point(i,p))continue;
                auto screen=viewport.screen(p);
                if(screen.x>=-3&&screen.x<MAP_W+3&&screen.y>=-3&&screen.y<MAP_H+3)emit(screen);
            }
        };
        const auto color=playback_color(live_track_color);
        auto draw=[&](map_geometry::Point p){if(track_clip(layer,p.x,p.y,p.x,p.y,3))gps_layer_dot(layer,p,color,2);};
        // Reuse the normal live dot frame if available; no new render
        // buffer. Project again only when the viewport actually changes.
        if(auto* frame=track_frame){
            if(frame->live_zoom!=s_zoom||frame->live_lat!=s_last_lat||frame->live_lon!=s_last_lon){
                frame->dots=0;visit([&](map_geometry::Point p){frame->live[frame->dots++]={int16_t(p.x),int16_t(p.y)};});
                frame->live_zoom=s_zoom;frame->live_lat=s_last_lat;frame->live_lon=s_last_lon;
            }
            for(unsigned i=0;i<frame->dots;++i){const auto& p=frame->live[i];draw({double(p.x),double(p.y)});}
        }else visit(draw);
    }else if(!history_selection&&show_live_track&&!power_screen_locked()&&!power_screen_off()){
        const auto live=track_logger_live_view();
        if(live.active&&live.points){
            auto* frame=ensure_track_frame();
            if(frame){
                if(frame->live_zoom!=s_zoom||frame->live_lat!=s_last_lat||frame->live_lon!=s_last_lon||frame->live_revision!=live.revision){
                    frame->dots=0;maps::live_track_dots(live.points,live.count,{s_last_lat,s_last_lon},s_zoom,MAP_W,MAP_H,512,7,[](map_geometry::Point p,void* ctx){auto& f=*static_cast<TrackFrame*>(ctx);if(f.dots<512)f.live[f.dots++]={int16_t(p.x),int16_t(p.y)};},frame,live.projected,live.bounds);
                    frame->live_zoom=s_zoom;frame->live_lat=s_last_lat;frame->live_lon=s_last_lon;frame->live_revision=live.revision;
                }
                for(unsigned i=0;i<frame->dots;++i){auto& p=frame->live[i];if(track_clip(layer,p.x,p.y,p.x,p.y,3))gps_layer_dot(layer,{double(p.x),double(p.y)},live_track_color,2);}
            }else maps::live_track_dots(live.points,live.count,{s_last_lat,s_last_lon},s_zoom,MAP_W,MAP_H,512,7,
                [](map_geometry::Point p,void* context){auto* l=static_cast<lv_layer_t*>(context);if(track_clip(l,p.x,p.y,p.x,p.y,3))gps_layer_dot(l,p,live_track_color,2);},layer,live.projected,live.bounds);
            // Mark the first/latest point even when there is no visible segment.
            if(live.count){
                auto p=map_geometry::screen_point(maps::route_coordinate(live.points[live.count-1]),{s_last_lat,s_last_lon},s_zoom,MAP_W,MAP_H);
                if(p.x>=4&&p.y>=4&&p.x<MAP_W-4&&p.y<MAP_H-4){
                    gps_layer_dot(layer,p,live_track_color,4);
                }
            }
        }
    }
    const auto waypoint_sd=storage_stats();
    if((history_waypoints()||(!history_selection&&(show_waypoints||show_live_waypoints)))&&waypoint_loaded&&waypoint_sd.accepting&&waypoint_epoch==vault::session_epoch()&&
       !power_screen_locked()&&!power_screen_off()&&tool_policy_enabled("tool:gps/waypoints")&&waypoint_media==waypoint_sd.media_generation){
        const auto center=map_geometry::project({s_last_lat,s_last_lon},s_zoom);const double world=map_geometry::world_size(s_zoom),scale=std::ldexp(1.0,s_zoom);
        auto screen=[&](const WaypointRender& wp){auto p=wp.point.world();double dx=p.x*scale-center.x;if(dx>world/2)dx-=world;else if(dx<-world/2)dx+=world;return map_geometry::Point{MAP_W/2.+dx,MAP_H/2.+p.y*scale-center.y};};
        // Waypoints are independent locations, never a path.
        // A small label occupancy grid. Dots remain visible when labels collide.
        bool occupied[MAP_H/20+2][MAP_W/32+2]{};
        for(unsigned i=0;i<waypoint_count;++i){const auto& wp=waypoint_overlay[i];
            if(!history_selection&&(wp.live?!show_live_waypoints:!show_waypoints))continue;
            const auto p=screen(wp);double px=p.x,py=p.y;
            if(px<4||py<4||px>=MAP_W-4||py>=MAP_H-4)continue;int x=int(px),y=int(py);
            gps_layer_dot(layer,p,wp.live?live_waypoint_color:playback_color(saved_waypoint_color),4);
            int left=x>MAP_W-156?x-150:x+7;unsigned row=unsigned(y/20),first=unsigned(std::max(0,left)/32),last=unsigned(std::min(MAP_W-1,left+145)/32);
            bool collision=false;for(unsigned col=first;col<=last;++col){if(occupied[row][col]||(row&&occupied[row-1][col])||occupied[row+1][col])collision=true;}
            if(collision)continue;for(unsigned col=first;col<=last;++col)occupied[row][col]=true;
            lv_draw_label_dsc_t label;lv_draw_label_dsc_init(&label);label.text=wp.name;label.text_local=1;label.font=&lv_font_montserrat_14;label.color=lv_color_hex(wp.live?live_waypoint_color:playback_color(saved_waypoint_color));
            lv_area_t area{left,y-8,left+145,y+9};lv_draw_label(layer,&label,&area);
        }
    }
    if(car_history_visible_layer()&&history_owned&&history_drawn&&!power_screen_locked()&&!power_screen_off()){
        const auto* records=car_history::view();
        const auto center=map_geometry::project({s_last_lat,s_last_lon},s_zoom);const double world=map_geometry::world_size(s_zoom),scale=std::ldexp(1.0,s_zoom);
        uint16_t date_rows[MAP_H/13+2]{}; // occupancy: newest history dates win collisions
        if(records)for(unsigned i=0;i<records->count;++i){const auto& e=records->entries[i];
            auto p=e.map_point.world();double dx=p.x*scale-center.x;if(dx>world/2)dx-=world;else if(dx<-world/2)dx+=world;
            double px=MAP_W/2.+dx,py=MAP_H/2.+p.y*scale-center.y;
            if(px<6||py<6||px>=MAP_W-6||py>=MAP_H-6)continue;
            int x=int(px),y=int(py);gps_layer_dot(layer,{px,py},playback_color(car_history_color),5);
            if(e.date[0]){
                int left=std::max(0,std::min(MAP_W-54,x-27)),top=y<21?y+7:y-18;
                const unsigned row=unsigned(top/13),first=unsigned(left/54),last=unsigned((left+53)/54);
                const uint16_t mask=uint16_t((1u<<first)|(1u<<last));
                if((date_rows[row]|date_rows[row+1])&mask)continue;
                date_rows[row]|=mask;date_rows[row+1]|=mask;
                lv_draw_rect_dsc_t bg;lv_draw_rect_dsc_init(&bg);bg.bg_color=lv_color_black();bg.bg_opa=LV_OPA_70;bg.radius=2;
                lv_area_t b{left,top,left+53,top+12};lv_draw_rect(layer,&bg,&b);
                lv_draw_label_dsc_t t;lv_draw_label_dsc_init(&t);t.text=e.date;t.text_local=1;t.font=&lv_font_montserrat_10;t.color=lv_color_hex(playback_color(car_history_color));t.align=LV_TEXT_ALIGN_CENTER;lv_draw_label(layer,&t,&b);
            }
        }
    }
    if(service_session&&service_epoch==vault::session_epoch()){
        for(unsigned i=1;i<service_line_count;++i){
            if(service_line[i].starts_segment)continue;
            auto a=map_geometry::screen_point(maps::route_coordinate(service_line[i-1]),{s_last_lat,s_last_lon},s_zoom,MAP_W,MAP_H);
            auto b=map_geometry::screen_point(maps::route_coordinate(service_line[i]),{s_last_lat,s_last_lon},s_zoom,MAP_W,MAP_H);
            if(!map_geometry::clip_wrapped(a,b,s_zoom,MAP_W,MAP_H))continue;
            lv_draw_line_dsc_t d;lv_draw_line_dsc_init(&d);d.width=3;d.color=lv_color_hex(0x76E6B2);
            d.p1={float(a.x),float(a.y)};d.p2={float(b.x),float(b.y)};lv_draw_line(layer,&d);
        }
        for(unsigned i=0;i<service_marker_count;++i){
            auto p=map_geometry::screen_point(maps::route_coordinate(service_markers[i].point),{s_last_lat,s_last_lon},s_zoom,MAP_W,MAP_H);
            if(p.x<5||p.y<5||p.x>=MAP_W-5||p.y>=MAP_H-5)continue;
            lv_draw_rect_dsc_t d;lv_draw_rect_dsc_init(&d);d.bg_color=lv_color_hex(0x76E6B2);d.bg_opa=LV_OPA_COVER;d.radius=LV_RADIUS_CIRCLE;
            lv_area_t a{int(p.x)-5,int(p.y)-5,int(p.x)+5,int(p.y)+5};lv_draw_rect(layer,&d,&a);
        }
    }
    if(calculated&&gps_origin){
        // Calculated geometry is independent of the imported overlay scene.
        for(unsigned i=1;i<calculated->count;++i){
            auto a=map_geometry::screen_point(maps::route_coordinate(calculated->points[i-1]),{s_last_lat,s_last_lon},s_zoom,MAP_W,MAP_H);
            auto b=map_geometry::screen_point(maps::route_coordinate(calculated->points[i]),{s_last_lat,s_last_lon},s_zoom,MAP_W,MAP_H);
            if(!map_geometry::clip_wrapped(a,b,s_zoom,MAP_W,MAP_H))continue;
            lv_draw_line_dsc_t d;lv_draw_line_dsc_init(&d);d.width=calculated_active?5:3;d.color=lv_color_hex(calculated_active?0xFF9F43:0xB788FF);
            d.p1={float(a.x),float(a.y)};d.p2={float(b.x),float(b.y)};lv_draw_line(layer,&d);
        }
    }
}
static void route_reset(){
    selected_route=-1;reverse_route=false;free(route_cumulative);route_cumulative=nullptr;
    free(guidance);guidance=nullptr;last_guidance_ms=0;
    if(route_picker){lv_obj_delete(route_picker);route_picker=nullptr;}
    trails_from_route=false;
}
static bool route_select(unsigned index){
    const auto* scene=maps::overlay_scene();if(!scene||index>=scene->line_count)return false;
    const auto& l=scene->lines[index];if(l.boundary||l.simplified||l.count<2||l.count>maps::route_point_limit)return false;
    route_reset();
    route_cumulative=static_cast<float*>(storage_allocate(l.count*sizeof(float)<1024?1024:l.count*sizeof(float)));
    guidance=static_cast<maps::Guidance*>(storage_allocate(sizeof(maps::Guidance)));
    if(!route_cumulative||!guidance||!maps::route_distances(scene->points+l.first,l.count,route_cumulative)){route_reset();return false;}
    new(guidance) maps::Guidance{};selected_route=int(index);return true;
}
static void overlay_tick(){
    if(maps::overlay_pending()){
        bool ready=maps::overlay_poll();
        if(ready&&overlay_layer)lv_obj_invalidate(overlay_layer);
        if(!ready&&!maps::overlay_pending()){overlay_requested=false;overlay_retry_at=millis()+2000;}
    }
    auto stats=storage_stats();
    if(overlay_generation!=stats.media_generation||(!stats.accepting&&overlay_requested)){
        route_reset();maps::overlay_cancel();overlay_requested=false;overlay_generation=stats.media_generation;if(overlay_layer)lv_obj_invalidate(overlay_layer);
    }
    // A finalized track or deleted collection should refresh the saved scene
    // without reopening the map. Retain an in-use route until guidance ends;
    // defer while a map modal is open to avoid changing its underlying scene.
    const auto source=maps::map_source_revision();
    const bool want_samples=history_tracks()||show_tracks;
    if(overlay_requested&&!maps::overlay_pending()&&overlay_source_revision==source&&overlay_sample_saved!=want_samples&&selected_route<0&&!map_modal&&!route_picker){
        bool recorded=false;if(const auto* scene=maps::overlay_scene())for(unsigned i=0;i<scene->line_count;++i)recorded|=scene->lines[i].recorded;
        if(!want_samples){maps::overlay_drop_track_samples();overlay_sample_saved=false;if(overlay_layer)lv_obj_invalidate(overlay_layer);}
        else if(!recorded)overlay_sample_saved=true;
    }
    if(overlay_requested&&(overlay_source_revision!=source||overlay_sample_saved!=want_samples)&&selected_route<0&&!map_modal&&!route_picker){
        maps::overlay_cancel();overlay_requested=false;overlay_retry_at=0;if(overlay_layer)lv_obj_invalidate(overlay_layer);
    }
    if((!history_selection||history_tracks())&&!opening_map&&!crash_maps_blocked()&&recovery_operation_allowed(RecoveryOperation::MapOverlays)&&!maps::overlay_recovery_paused()&&!overlay_requested&&!maps::overlay_pending()&&stats.accepting&&media_available&&!scoped_metadata_wait&&(!overlay_retry_at||int32_t(millis()-overlay_retry_at)>=0)){
        overlay_generation=stats.media_generation;overlay_source_revision=source;overlay_sample_saved=want_samples;overlay_requested=maps::overlay_request(overlay_generation,history_tracks()?history_selection:nullptr,want_samples);if(!overlay_requested)overlay_retry_at=millis()+2000;
    }
}
static void render_motion_marker(const gps_display::Frame& frame,gps_display::MarkerStyle style,uint64_t age=gps_display::unknown_age){
    using gps_display::MarkerStyle;
    if(playback_active()||!frame.valid||s_last_zoom<0){
        show_obj(marker,false);show_obj(marker_age,false);show_obj(motion_heading,false);return;
    }
    const auto p=map_geometry::screen_point(frame.point,{s_last_lat,s_last_lon},s_last_zoom,MAP_W,MAP_H);
    if(p.x< -7||p.x>=MAP_W+7||p.y< -7||p.y>=MAP_H+7){
        show_obj(marker,false);show_obj(marker_age,false);show_obj(motion_heading,false);return;
    }
    const int x=int(p.x),y=int(p.y);
    if(style!=drawn_marker_style){
        drawn_marker_style=style;
        const bool solid=style==MarkerStyle::SolidRed;
        lv_obj_set_style_bg_opa(marker,solid?LV_OPA_COVER:LV_OPA_TRANSP,LV_PART_MAIN);
        lv_obj_set_style_border_color(marker,lv_color_hex(solid?0x401010:style==MarkerStyle::HollowGrey?0xAAAAAA:0xFF3333),LV_PART_MAIN);
        lv_obj_set_style_border_width(marker,solid?1:3,LV_PART_MAIN);
    }
    lv_obj_set_pos(marker,x-7,y-7);show_obj(marker,true);
    char age_text[32];
    if(gps_display::marker_age_label(style,age,age_text,sizeof(age_text))){
        if(std::strcmp(lv_label_get_text(marker_age),age_text))lv_label_set_text(marker_age,age_text);
        const bool right=x+10+110<=MAP_W;
        lv_obj_set_style_text_align(marker_age,right?LV_TEXT_ALIGN_LEFT:LV_TEXT_ALIGN_RIGHT,LV_PART_MAIN);
        lv_obj_set_pos(marker_age,std::max(0,right?x+10:x-120),std::max(0,std::min(MAP_H-16,y-7)));
        show_obj(marker_age,true);
    }else show_obj(marker_age,false);
    if(style==MarkerStyle::SolidRed&&frame.heading_valid){
        // Quantize the visual chevron to avoid needless trigonometry and
        // invalidation for subpixel heading changes. North is up.
        const int angle=(int(frame.heading+2.5)/5*5)%360;
        if(angle!=motion_angle){
            motion_angle=angle;
            const double r=angle*map_geometry::pi/180.0;
            const double sn=sin(r),cs=cos(r);
            const map_geometry::Point shape[]={{-5,-9},{0,-15},{5,-9}};
            for(unsigned i=0;i<3;++i)motion_heading_points[i]={
                lv_value_precise_t(16+shape[i].x*cs-shape[i].y*sn),
                lv_value_precise_t(16+shape[i].x*sn+shape[i].y*cs)};
            lv_line_set_points(motion_heading,motion_heading_points,3);lv_obj_invalidate(motion_heading);
        }
        lv_obj_set_pos(motion_heading,x-16,y-16);show_obj(motion_heading,true);
    }else show_obj(motion_heading,false);
}

static void fit_history_selection(){
    if(!history_fit_pending||scoped_metadata_wait)return;
    const bool track=history_tracks();const auto* scene=maps::overlay_scene();
    if(history_cars()){if(!history_owned||!history_drawn)return;}
    else if(track?(!overlay_requested||maps::overlay_pending()):!waypoint_loaded)return;
    history_fit_pending=false;map_geometry::FitBounds bounds;
    if(track){if(scene){bounds=scene->track_bounds;if(!bounds.count)for(unsigned i=0;i<scene->count;++i)bounds.add(map_geometry::project(maps::route_coordinate(scene->points[i]),0));}}
    else if(history_cars()){if(auto* v=car_history::view())for(unsigned i=0;i<v->count;++i)bounds.add(v->entries[i].map_point.world());}
    else for(unsigned i=0;i<waypoint_count;++i)bounds.add(waypoint_overlay[i].point.world());
    if(!bounds.count)return;
    auto center=bounds.center();s_manual_pan=true;s_view_lat=center.lat;s_view_lon=center.lon;
    s_zoom=bounds.zoom(s_zoom_min,s_zoom_max,zoom_levels,MAP_W-100,MAP_H-130);
}
static void refresh(bool force,bool animation)
{
    pan_dirty=false;
    // Three-source fallback chain for the map centre:
    //   1) fresh live GPS fix
    //   2) cached snapshot or persistent GPS history
    //   3) installed region centre, otherwise (0,0).
    // Manual-pan always wins regardless of which source seeded the
    // pre-pan centre.
    if(!animation){
        auto stats=storage_stats();
        bool ready=stats.accepting&&stats.media&&!stats.usb_owned&&instance.isCardReady()&&!crash_maps_blocked();
        if(stats.media_generation!=media_generation||ready!=media_available||(online_configured&&online_policy_ready!=online_allowed_now())){
            media_generation=stats.media_generation;hide_tiles();detect_zooms();force=true;
        }
        if(opening_map)crash_stage(CrashLane::UI,"Initialize map layers");
        overlay_tick();
        update_live_track();update_waypoint_layer();update_history_layer();
        fit_history_selection();
    }
    playback_validate();
    if(opening_map)crash_stage(CrashLane::UI,"Resolve map position");
    const auto fix=gps_manager_fix();
    const uint32_t now=millis();
    location::MapMarker gps_marker;
    const auto position=location::for_map(fix,now,(gps_origin||map_gps_requested) &&
        !s_manual_pan && !service_session && !observation_origin && !history_origin,&gps_marker);
    const bool display_current=position.source==location::Source::Watch||position.source==location::Source::External;
    // Keep the original strict navigation eligibility independent of the map marker.
    const bool has_live=gps_manager_location_active()&&fix.navigation_ready(now);
    gps_display::Frame frame;
    if(smooth_gps_movement&&display_current){
        display_motion.sample(fix,gps_display::motion_sample(fix,now),now);
        frame=display_motion.frame(now);
    }else display_motion.reset();
    // Without a fresh motion sample draw the actual last accepted location,
    // never a predicted coordinate or a companion phone hint.
    if(!frame.valid&&gps_marker.style!=gps_display::MarkerStyle::Hidden){
        frame.point={gps_marker.position.lat,gps_marker.position.lon};frame.valid=true;
    }
    const double gps_lat=display_current&&frame.valid?frame.point.lat:position.lat,gps_lon=display_current&&frame.valid?frame.point.lon:position.lon;

    double lat, lon;
    if (s_manual_pan) {
        lat = s_view_lat;
        lon = s_view_lon;
    } else if (position.source!=location::Source::None) {
        lat = gps_lat;
        lon = gps_lon;
    } else {
        // Cold start. Drop to the lowest available zoom so the world
        // view actually renders something; user can drag from there.
        lat=has_region?region.lat:0.0;
        lon=has_region?region.lon:0.0;

    }

    if(opening_map)crash_stage(CrashLane::UI,"Initialize map viewport");
    lat=map_geometry::clamp_lat(lat);lon=map_geometry::wrap_lon(lon);
    if (force || s_zoom != s_last_zoom || !map_geometry::same_view_pixel(map_geometry::project({lat,lon},s_zoom),map_geometry::project({s_last_lat,s_last_lon},s_zoom))) {
        motion_camera_at=now;
        s_last_lat  = lat;
        s_last_lon  = lon;
        s_last_zoom = s_zoom;
        rebuild_tiles(lat, lon, s_zoom);
        if(overlay_layer)lv_obj_invalidate(overlay_layer);
    }
    update_tile_status();

    // Only a fresh, selected GPS source can drive the display filter.
    render_motion_marker(frame,gps_marker.style,gps_marker.position.age_ms);

    // Coordinate and GPS provenance badges. Pre-format with snprintf and
    // pass to lv_label_set_text (rather than lv_label_set_text_fmt)
    // to dodge LVGL's builtin vsnprintf, which has trouble with %s
    // args trailing %.4f doubles on RV32 soft-float (same bug we hit
    // on the P4).
    char info[96];
    if(zoom_hint())snprintf(info,sizeof(info),"Zoom %d%s",s_zoom,s_zoom==s_zoom_max?" (max)":s_zoom==s_zoom_min?" (min)":"");
    else if(show_coords&&show_zoom_level)snprintf(info,sizeof(info),"z%d  %.4f, %.4f",s_zoom,lat,lon);
    else if(show_coords)snprintf(info,sizeof(info),"%.4f, %.4f",lat,lon);
    else snprintf(info,sizeof(info),"z%d",s_zoom);
    if(std::strcmp(lv_label_get_text(info_label),info))lv_label_set_text(info_label,info);
    char gps_info[96]{};
    if((gps_origin||map_gps_requested)&&!has_live&&!observation_origin){
        const char* state=!radio_mode_allows(RadioKind::Gps)?"GPS disabled":gps_manager_location_active()?"GPS acquiring":"GPS unavailable";
        if(position.phone()){
            std::snprintf(gps_info,sizeof(gps_info),"%s | %s %lum %lus",state,
                position.source==location::Source::Ble?"BLE":"Panel",
                (unsigned long)position.accuracy_m,(unsigned long)(position.age_ms/1000));
        }else if(position.source!=location::Source::None && position.age_ms!=gps_display::unknown_age){
            std::snprintf(gps_info,sizeof(gps_info),"%s | Last known %lu %s",state,(unsigned long)(position.age_ms<60000?position.age_ms/1000:position.age_ms/60000),position.age_ms<60000?"s":"min");
        }else std::snprintf(gps_info,sizeof(gps_info),"%s%s",state,position.source==location::Source::None?"":" | Last known");
    }
    if(position.source==location::Source::External){const size_t n=std::strlen(gps_info);std::snprintf(gps_info+n,sizeof(gps_info)-n,"%sExternal GPS",n?"\n":"");}
    if(std::strcmp(lv_label_get_text(gps_info_label),gps_info))lv_label_set_text(gps_info_label,gps_info);
    if(zoom_slider){const int upper=s_zoom_max>s_zoom_min?s_zoom_max:s_zoom_min+1;if(lv_slider_get_min_value(zoom_slider)!=s_zoom_min||lv_slider_get_max_value(zoom_slider)!=upper)lv_slider_set_range(zoom_slider,s_zoom_min,upper);if(lv_slider_get_value(zoom_slider)!=s_zoom)lv_slider_set_value(zoom_slider,s_zoom,LV_ANIM_OFF);}

    // Plot every other node we've heard a position from. Always uses
    // the current view centre (lat/lon, which is GPS or manual-pan
    // depending on s_manual_pan), so peer dots track pan and zoom
    // without any extra work.
    if(opening_map)crash_stage(CrashLane::UI,"Initialize map markers");
    render_peer_nodes(lat, lon);
    render_car(lat, lon);
    render_navigation({lat,lon},fix,has_live);
    playback_render_marker();
    if(picking)return;
    if(calculated&&calculated_active&&calculated_cumulative&&gps_origin){
        show_obj(nav_badge,true);show_obj(nav_arrow,false);show_obj(route_line,false);
        lv_obj_set_width(nav_label,320);lv_obj_center(nav_label);
        if(!has_live){calculated_tick=0;calculated_guidance=maps::CalculatedGuidance{};lv_label_set_text(nav_label,"Route active | Waiting for fresh GPS");}
        else{
            uint32_t now=millis();
            if(!calculated_tick||uint32_t(now-calculated_tick)>=1000){
                maps::update_calculated_guidance(calculated_guidance,*calculated,calculated_cumulative,{fix.lat,fix.lon});
                maps::update_recalculate_offer(calculated_guidance,fix.fix_ms,true);calculated_tick=now;
                if(map_screen_is_active()&&!calculate_panel&&!route_picker&&!map_modal&&
                   maps::auto_recalculate_eligible(calculated_guidance,auto_recalculate_gate,now,
                       auto_recalculate,calculated->engine==maps::RouteEngine::Native,has_live,
                       recalculate_pending||maps::route_job_pending())){
                    start_manual_recalculate(true);
                }
            }
            const auto& g=calculated_guidance;const auto& p=g.guidance.progress;
            if(p.valid){
                char buf[180],distance[24]{};
                const char* instruction=g.guidance.arrived?"Arrived":recalculate_pending?"Recalculating - route kept":g.guidance.off_route?(g.recalculate_available?"Off route - tap Recalc":"Off route - return to route"):"Follow route";
                if(!recalculate_pending&&g.guidance.off_route&&*recalculate_notice)instruction=recalculate_notice;
                const unsigned long minutes=(unsigned long)((uint64_t(g.remaining_s)+59)/60);
                if(!recalculate_pending&&!g.guidance.arrived&&!g.guidance.off_route&&g.next_maneuver>=0){
                    auto& m=calculated->maneuvers[g.next_maneuver];
                    if(m.instruction[0])instruction=m.instruction;
                    if(g.next_maneuver_m<1000)std::snprintf(distance,sizeof(distance),"%.0f m",g.next_maneuver_m);
                    else std::snprintf(distance,sizeof(distance),"%.1f km",g.next_maneuver_m/1000.0);
                    // Keep the maneuver line concise; provider text may be long.
                    if(m.type!=maps::ManeuverType::Arrive&&m.type!=maps::ManeuverType::Roundabout){
                        render_maneuver_arrow(m.type);lv_obj_set_width(nav_label,264);lv_obj_align(nav_label,LV_ALIGN_RIGHT_MID,0,0);
                    }
                    std::snprintf(buf,sizeof(buf),"%s | %.32s\n%.2f km left | %lu min",distance,instruction,g.remaining_m/1000.0,minutes);
                }else{
                    std::snprintf(buf,sizeof(buf),"%.2f km left | %lu min\n%s",g.remaining_m/1000.0,minutes,instruction);
                }
                lv_label_set_text(nav_label,buf);
                if(!g.guidance.arrived){
                    auto a=map_geometry::screen_point({fix.lat,fix.lon},{lat,lon},s_zoom,MAP_W,MAP_H);
                    auto b=map_geometry::screen_point(p.ahead,{lat,lon},s_zoom,MAP_W,MAP_H);
                    if(map_geometry::clip_wrapped(a,b,s_zoom,MAP_W,MAP_H)){
                        line_points[0]={lv_value_precise_t(a.x),lv_value_precise_t(a.y)};line_points[1]={lv_value_precise_t(b.x),lv_value_precise_t(b.y)};
                        lv_line_set_points(route_line,line_points,2);show_obj(route_line,true);
                    }
                }
            }else lv_label_set_text(nav_label,"Route active | Progress unavailable");
        }
        show_obj(recalc_btn,!picking&&!calculate_panel&&!route_picker&&(recalculate_pending||calculated_guidance.recalculate_available));
        auto* l=lv_obj_get_child(recalc_btn,0);const char* text=recalculate_pending?"Stop recalc":"Recalc";
        if(std::strcmp(lv_label_get_text(l),text))lv_label_set_text(l,text);
        return;
    }
    const auto* scene=maps::overlay_scene();
    if(selected_route>=0&&scene&&guidance&&route_cumulative&&gps_origin){
        const auto& l=scene->lines[selected_route];
        show_obj(nav_badge,true);show_obj(nav_arrow,false);
        if(!has_live){last_guidance_ms=0;guidance->off_samples=guidance->on_samples=0;lv_label_set_text(nav_label,"Route selected | Waiting for fresh GPS");}
        else{
            uint32_t now=millis();
            if(!last_guidance_ms||uint32_t(now-last_guidance_ms)>=1000){
                maps::update_guidance(*guidance,scene->points+l.first,route_cumulative,l.count,{fix.lat,fix.lon},reverse_route);last_guidance_ms=now;
            }
            const auto& g=*guidance;const auto& p=g.progress;
            if(p.valid){
                char buf[160];std::snprintf(buf,sizeof(buf),"%s%s | %.2f km left\n%s %.0f m | %03u deg %s",
                    reverse_route?"Reverse: ":"",l.name[0]?l.name:"Trail",p.remaining_m/1000,
                    g.arrived?"Arrived":g.off_route?"Off trail":g.disconnected?"Segmented":"On route",p.off_route_m,unsigned(p.bearing)%360,map_geometry::cardinal(p.bearing));
                lv_label_set_text(nav_label,buf);
                auto a=map_geometry::screen_point({fix.lat,fix.lon},{lat,lon},s_zoom,MAP_W,MAP_H);
                auto b=map_geometry::screen_point(p.ahead,{lat,lon},s_zoom,MAP_W,MAP_H);
                if(map_geometry::clip_wrapped(a,b,s_zoom,MAP_W,MAP_H)){
                    line_points[0]={lv_value_precise_t(a.x),lv_value_precise_t(a.y)};line_points[1]={lv_value_precise_t(b.x),lv_value_precise_t(b.y)};
                    lv_line_set_points(route_line,line_points,2);show_obj(route_line,true);
                }
            }
        }
    }
}

// ---- events ----------------------------------------------------------------

static int next_zoom(int step){
    if(step)for(int z=s_zoom+step;z>=s_zoom_min&&z<=s_zoom_max;z+=step)
        if(!zoom_levels||(zoom_levels&(1u<<z)))return z;
    return s_zoom;
}
static void zoom_step(int step,const lv_point_t* anchor=nullptr){
    if(pan_dirty)refresh(false);
    zoom_hint_until=millis()+1400;
    const int z=next_zoom(step);
    if(anchor&&s_last_zoom==s_zoom&&z!=s_zoom){
        const auto center=map_geometry::zoom_center({s_last_lat,s_last_lon},
            {double(anchor->x),double(anchor->y)},s_zoom,z,MAP_W,MAP_H);
        s_manual_pan=true;s_view_lat=center.lat;s_view_lon=center.lon;
    }
    s_zoom=z;refresh(false);
}
static void on_zoom_in(lv_event_t *){zoom_step(1);}
static void on_zoom_out(lv_event_t *){zoom_step(-1);}

bool map_screen_pinch(bool two,lv_point_t a,lv_point_t b){
    static map_geometry::Pinch pinch;
    if(!two||!map_screen||!map_screen_is_active()||map_modal||calculate_panel||route_picker||
       power_screen_off()||power_screen_locked()||power_shutting_down()){
        pinch={};return false;
    }
    tap_pending=false;dragged=true;drag_dx=drag_dy=0;
    if(a.x<0||a.y<0||a.x>=MAP_W||a.y>=MAP_H||b.x<0||b.y<0||b.x>=MAP_W||b.y>=MAP_H||
       (!b.x&&!b.y)){pinch={};return true;}
    // Finish any single-contact motion before establishing the gesture anchor.
    if(pan_dirty)refresh(false);
    const bool tracking=pinch.baseline!=0;
    const auto before=pinch.midpoint;
    const int step=pinch.sample({double(a.x),double(a.y)},{double(b.x),double(b.y)});
    if(tracking&&pinch.baseline&&(step||before.x!=pinch.midpoint.x||before.y!=pinch.midpoint.y)){
        const int z=next_zoom(step);
        if(s_last_zoom==s_zoom){
            const auto center=map_geometry::move_anchor({s_last_lat,s_last_lon},
                before,pinch.midpoint,s_zoom,z,MAP_W,MAP_H);
            s_manual_pan=true;s_view_lat=center.lat;s_view_lon=center.lon;
        }
        if(step)zoom_hint_until=millis()+1400;
        s_zoom=z;refresh(false);
    }
    return true;
}

static void on_gesture(lv_event_t *e)
{
    // Horizontal movement belongs to the map in every launch context.
    edge_navigation_consume_gesture(e);
}

// Press-and-drag panning. Fires for every LVGL frame while the finger
// is moving on the map. lv_indev_get_vect returns the pixel delta since
// the previous event, which we convert to lat/lon shifts at the current
// zoom and apply to the view centre. First non-zero delta promotes us
// out of GPS-follow mode into s_manual_pan; the recentre button or a
// swipe-nav clears that flag.
static void on_pan(lv_event_t *e)
{
    lv_indev_t *indev = lv_event_get_indev(e);
    // Do not drop GPS follow or redraw tiles during the first samples of
    // a possible system swipe. A sideways drag releases this reservation.
    if (!indev||edge_navigation_candidate()||map_modal||calculate_panel||route_picker) return;
    lv_point_t v;
    lv_indev_get_vect(indev, &v);
    if (v.x == 0 && v.y == 0) return;
    drag_distance+=abs(v.x)+abs(v.y);drag_dx+=v.x;drag_dy+=v.y;
    if(drag_distance<5)return;dragged=true;tap_pending=false;

    if (!s_manual_pan) {
        // Start from the actual displayed centre, not a newer GPS sample
        // or fallback which would cause a jump at the start of a drag.
        s_view_lat=s_last_zoom>=0?s_last_lat:0.0;
        s_view_lon=s_last_zoom>=0?s_last_lon:0.0;
        s_manual_pan=true;
    }
    const auto center=map_geometry::at_screen({MAP_W/2.0-drag_dx,MAP_H/2.0-drag_dy},
        {s_view_lat,s_view_lon},s_zoom,MAP_W,MAP_H);
    drag_dx=drag_dy=0;
    s_view_lat=center.lat;s_view_lon=center.lon;pan_dirty=true;
    const auto now=millis();
    if(uint32_t(now-pan_refresh_at)>=20){pan_refresh_at=now;refresh(false);}
}

static void on_recentre(lv_event_t *)
{
    // Determine whether the existing viewport already centres the effective
    // live/last-known fix. The displayed (smoothed) position is used only
    // for this pixel comparison; coverage uses the actual location.
    const auto fix=gps_manager_fix();
    const auto position=location::for_map(fix,millis(),true);
    const bool known=position.source!=location::Source::None&&!position.phone();
    map_geometry::Coordinate point{position.lat,position.lon};
    auto display=display_motion.frame(millis());
    if(smooth_gps_movement&&display.valid&&display_motion.external()==(position.source==location::Source::External)&&(position.source==location::Source::Watch||position.source==location::Source::External))
        point=display.point;
    bool centered=false;
    if(known&&s_last_zoom==s_zoom){
        const auto p=map_geometry::screen_point(point,{s_last_lat,s_last_lon},s_zoom,MAP_W,MAP_H);
        centered=std::abs(p.x-MAP_W/2)<=4&&std::abs(p.y-MAP_H/2)<=4;
    }
    s_manual_pan=false;map_gps_requested=true;gps_manager_acquire(GpsClient::Map);
    if(centered){
        uint32_t mask=zoom_levels,local=0;
        if(maps::scope_index_zoom_at({position.lat,position.lon},media_generation,local))
            mask=local|remote_zoom_levels;
        for(int z=s_zoom_max;z>s_zoom;--z)if(mask&(1u<<z)){s_zoom=z;break;}
    }
    refresh(true);
}

static bool motion_tick(){
    if(playback_active()||!smooth_gps_movement||!display_motion.active()||s_last_zoom<0||power_shutting_down())return false;
    const uint32_t now=millis();
    if(!display_motion.animating(now)||uint32_t(now-motion_frame_at)<gps_display::frame_ms)return false;
    motion_frame_at=now;
    // Snapshot reads are RAM-only; this does not request another GPS fix
    // or external-provider poll. The one-second refresh discovers new fixes
    // when the display filter is inactive.
    const auto fix=gps_manager_fix();
    const auto sample_now=millis();
    const bool live=gps_manager_location_active()&&gps_display::motion_sample(fix,sample_now);
    const bool changed_source=display_motion.external()!=fix.external;
    display_motion.sample(fix,live,sample_now);
    if(!live||changed_source){refresh(false);return true;}
    const auto frame=display_motion.frame(sample_now);
    if(!s_manual_pan&&!picking&&!map_modal&&!calculate_panel&&!route_picker&&
       uint32_t(now-motion_camera_at)>=gps_display::camera_ms){
        const auto p=map_geometry::screen_point(frame.point,{s_last_lat,s_last_lon},s_last_zoom,MAP_W,MAP_H);
        if(std::abs(p.x-MAP_W/2)>=2||std::abs(p.y-MAP_H/2)>=2){
            // Reuse the viewport's retained tile slots, and reposition all
            // geographic overlays together. No housekeeping on animation.
            refresh(false,true);return true;
        }
    }
    render_motion_marker(frame,gps_display::MarkerStyle::SolidRed);return false;
}

static void on_tile_timer(lv_timer_t *timer)
{
    // Keep one request in flight. Collect visible results promptly, then
    // return to the regular background cadence as soon as the view fills.
    const bool filling=map_screen_is_active()&&!power_screen_off()&&!power_screen_locked()&&(maps::source_pending()||pan_dirty);
    lv_timer_set_period(timer,filling?16:playback_clock.poll_ms());
    maps::maps_query_tick();maps::scope_index_maintenance();
    if(playback_active()&&(!map_screen_is_active()||power_screen_off()||power_screen_locked()||power_shutting_down()))playback_stop();
    if(!map_screen_is_active()&&(waypoint_pending||waypoint_loaded))clear_waypoint_layer();
    if(!map_screen_is_active()&&history_owned)clear_history_layer();
    if(service_session&&(service_epoch!=vault::session_epoch()||power_screen_locked()||!tool_policy_enabled("tool:gps/map")||(history_selection&&(history_selection_media!=storage_stats().media_generation||power_screen_off()||!tool_policy_enabled(history_tool(service_caller)))))){
        service_session=service_view_only=false;has_target=false;observation_origin=false;history_origin=false;
        service_clear();
        if(map_screen_is_active()){map_screen_stop();if(!power_screen_locked()&&!power_screen_off())gps_tools_return();return;}
    }
    if(power_screen_locked()||power_screen_off()){trails_from_route=false;secondary_menu.clear();action_menu.clear();clear_history_layer();clear_waypoint_layer();map_modal_close();tap_pending=false;picking=false;pan_dirty=false;}
    if(power_screen_locked()||power_screen_off()||(!map_screen_is_active()&&!secondary_valid())){if(service_marker_count||service_line_count){service_clear();if(overlay_layer)lv_obj_invalidate(overlay_layer);}}
    if(service_calculate_pending){
        if(!map_screen_is_active()||power_screen_locked()||power_screen_off()||!service_session||service_epoch!=vault::session_epoch()||!tool_policy_enabled("tool:gps/map")){
            service_calculate_pending=false;
        }else{
            auto f=gps_manager_fix();
            if(gps_manager_location_active()&&f.navigation_ready(millis())&&!maps::route_job_pending()){
                maps::RoutingRequest q;if(!++calculate_id)++calculate_id;q.id=calculate_id;q.profile=calculate_profile;q.avoid_highways=calculate_avoid;q.prefer_trails=calculate_trails;
                bool valid=maps::route_point(f.lat,f.lon,q.origin.point)&&maps::route_point(target.lat,target.lon,q.destination.point);
                service_calculate_pending=false;
                pending_avoid=q.avoid_highways;pending_trails=q.prefer_trails;
                bool ok=valid&&maps::route_job_start_auto(q,false);
                calculate_message=ok?"Calculating offline route...":"Offline calculation unavailable; direct guidance remains.";
                if(calculate_panel)calculate_render();
            }else if(uint32_t(millis()-service_calculate_started)>=120000){
                service_calculate_pending=false;calculate_message="GPS wait expired; direct guidance remains.";
                if(calculate_panel)calculate_render();
            }
        }
    }
    if(secondary_screen&&!secondary_valid()){secondary_screen=nullptr;map_screen_stop();}
    bool suspended=secondary_valid();
    if(suspended){
        maps::RoutingStatus status;maps::CalculatedRoute* r=nullptr;maps::NamedRouteList* list=nullptr;
        if(maps::route_job_poll(status,r,list)){std::free(r);std::free(list);named_job=false;discard_calculation=false;calculate_store=-1;recalculate_pending=false;}
    }else calculate_poll(lv_screen_active()==map_screen&&!power_screen_off()&&!power_screen_locked()&&!power_shutting_down()&&tool_policy_enabled("tool:gps/map")&&gps_origin);
    if(map_auth_configured&&map_vault_epoch!=vault::session_epoch()){
        hide_tiles();map_vault_epoch=vault::session_epoch();
        // A Vault epoch change must not reopen the SD index after Maps has
        // exited, nor admit map reads while the display is locked/off.
        if(map_screen_is_active()&&!power_screen_off()&&!power_screen_locked()){
            detect_zooms();refresh(true);return;
        }
    }
    if(lv_screen_active()!=map_screen||power_screen_off()||power_screen_locked()){
        release_track_frame();display_motion.reset();
        if(tiles||loaded_tiles||waiting_tiles||retry_waiting||maps::source_pending())hide_tiles();
        maps::TileResult discard;if(maps::source_poll(discard))free(discard.pixels);
        if(!suspended&&overlay_requested){route_reset();maps::overlay_cancel();overlay_requested=false;}if(!suspended)maps::overlay_poll();
        return;
    }
    update_live_track();update_waypoint_layer();update_history_layer();
    if(history_save_pending&&!map_modal&&!calculate_panel&&!route_picker&&car_history::mutation_status()!=car_history::Status::Pending){history_save_pending=false;if(car_history::mutation_status()==car_history::Status::Failed)open_car_error("Car location saved. History write failed; check SD or Vault access.");}
    if(playback_live)playback_tick();
    if(maps::consume_map_change()|maps::consume_missing_scope_source()){
        hide_tiles();maps::invalidate_scope_index();detect_zooms();refresh(true);return;
    }
    auto stats=storage_stats();
    if(stats.media_generation!=media_generation||(media_available&&(!stats.accepting||!instance.isCardReady()))||(online_configured&&online_policy_ready!=online_allowed_now())){
        refresh(true);return;
    }
    if(scoped_metadata_wait){
        maps::TileResult discard;if(maps::source_poll(discard))free(discard.pixels);
        maps::Metadata meta;
        if(maps::scope_index_metadata(meta,media_generation)||maps::scope_index_failed(media_generation)){
            detect_zooms();refresh(true);
        }else if(!maps::scope_index_pending()&&!maps::scope_index_paused()&&
                 (!submit_retry_at||!before_deadline(millis(),submit_retry_at))){
            // Collect any draining previous session promptly instead of
            // waiting up to a whole second for the slow GPS refresh.
            submit_retry_at=maps::request_scope_index(media_generation)?0:millis()+250;
        }
        return;
    }
    if(!playback_live)playback_tick();
    if(pan_dirty){pan_refresh_at=millis();refresh(false);return;}
    if(s_last_zoom<0)return;
    if(motion_tick())return;
    // Screen-off may have cleared the cache while the viewport is unchanged.
    if(zoom_levels&&!has_visible_tiles()){rebuild_tiles(s_last_lat,s_last_lon,s_zoom);}
    else update_tiles();
    if(!loaded_tiles)update_tile_status();else lv_obj_add_flag(status_label,LV_OBJ_FLAG_HIDDEN);
}
static void on_timer(lv_timer_t *)
{
    if (lv_screen_active() != map_screen||power_screen_off()||power_screen_locked()) return;
    if(scoped_metadata_wait){detect_zooms();refresh(true);}else refresh(false);
}

// ---- layout ----------------------------------------------------------------

static void cancel_navigation(){
    // Discard late route results and any pending tap without leaving Maps.
    // Stored places, imported tracks and saved routes stay on disk.
    tap_pending=false;
    calculate_reset();
    route_reset();
    has_target=picking=direct_suspended=false;
    refresh(true);
}
static void set_target(map_geometry::Coordinate c){action_menu.clear();
    calculate_reset();route_reset();direct_suspended=false;direct_arrived=false;target=c;has_target=true;picking=false;refresh(false);
}
static void close_trails_to_parent(){
    if(route_picker){lv_obj_delete(route_picker);route_picker=nullptr;}
    const bool parent=trails_from_route;trails_from_route=false;
    if(parent)on_calculate(nullptr);
}
static void on_trails(lv_event_t*){
    if(route_picker){close_trails_to_parent();return;}
    route_picker=lv_obj_create(map_screen);lv_obj_set_size(route_picker,350,330);lv_obj_center(route_picker);
    lv_obj_set_style_bg_color(route_picker,lv_color_black(),0);lv_obj_set_style_bg_opa(route_picker,LV_OPA_COVER,0);
    lv_obj_set_flex_flow(route_picker,LV_FLEX_FLOW_COLUMN);
    auto button=[](const char* label,lv_event_cb_t cb,void* data){
        auto* b=lv_button_create(route_picker);lv_obj_set_width(b,300);auto* l=lv_label_create(b);lv_label_set_text(l,label);lv_label_set_long_mode(l,LV_LABEL_LONG_WRAP);lv_obj_set_width(l,280);lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,data);
    };
    auto* title=lv_label_create(route_picker);lv_label_set_text(title,"TRAILS");
    button("Back",[](lv_event_t*){close_trails_to_parent();},nullptr);
    if(selected_route>=0){
        button(reverse_route?"Follow forward":"Follow reverse",[](lv_event_t*){reverse_route=!reverse_route;*guidance=maps::Guidance{};last_guidance_ms=0;lv_obj_delete(route_picker);route_picker=nullptr;trails_from_route=false;action_menu.clear();refresh(true);},nullptr);
        button("Stop route",[](lv_event_t*){route_reset();refresh(true);},nullptr);
    }
    auto* scene=maps::overlay_scene();
    if(!scene){auto* l=lv_label_create(route_picker);lv_label_set_text(l,"No loaded overlays yet");return;}
    for(unsigned i=0;i<scene->line_count;++i){
        const auto& line=scene->lines[i];if(line.boundary||line.simplified||line.count<2)continue;
        char title[96];std::snprintf(title,sizeof(title),"%u. %s (%u points)",i+1,line.name[0]?line.name:"Unnamed route",line.count);
        button(title,[](lv_event_t* e){
            unsigned i=unsigned(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));
            if(!route_select(i))return;
            trails_from_route=false;action_menu.clear();calculated_clear();
            auto* scene=maps::overlay_scene();auto c=maps::route_coordinate(scene->points[scene->lines[i].first]);
            has_target=false;picking=false;s_manual_pan=true;s_view_lat=c.lat;s_view_lon=c.lon;s_zoom=s_zoom_max<14?s_zoom_max:14;refresh(true);
        },reinterpret_cast<void*>(uintptr_t(i)));
    }
    if(scene->truncated||scene->failed){auto* l=lv_label_create(route_picker);lv_label_set_text(l,"Some overlays unavailable or over budget");}
}
static bool normalize_route_name(const char* input,char* out){
    unsigned n=0;
    for(;input&&*input;++input){
        char c=*input;if(c>='A'&&c<='Z')c=char(c-'A'+'a');if(c==' ')c='-';
        if(n>=maps::named_route_name_max)return false;
        out[n++]=c;
    }
    out[n]=0;return maps::valid_named_route(out);
}
static void named_render(){
    auto label=[](const char* t){auto* l=lv_label_create(calculate_panel);lv_obj_set_width(l,300);lv_label_set_long_mode(l,LV_LABEL_LONG_WRAP);lv_label_set_text(l,t);};
    auto button=[](const char* t,lv_event_cb_t cb,void* data=nullptr){auto* b=lv_button_create(calculate_panel);lv_obj_set_width(b,300);auto* l=lv_label_create(b);lv_obj_set_width(l,280);lv_label_set_long_mode(l,LV_LABEL_LONG_WRAP);lv_label_set_text(l,t);lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,data);};
    label("SAVED ROUTES");
    if(*calculate_message)label(calculate_message);
    if(maps::route_job_pending()){
        label("Storage operation...");button("Cancel",[](lv_event_t*){maps::route_job_cancel();});return;
    }
    if(named_edit==NamedEdit::Save||named_edit==NamedEdit::Rename){
        label("Name: letters, digits, hyphens. Spaces become hyphens.");
        graph_field=lv_textarea_create(calculate_panel);lv_obj_set_width(graph_field,300);lv_textarea_set_one_line(graph_field,true);
        lv_textarea_set_max_length(graph_field,maps::named_route_name_max);lv_textarea_set_text(graph_field,named_draft);
        graph_keyboard=watch_keyboard_create(calculate_panel,KeyboardProfile::Standard);
        lv_obj_add_event_cb(graph_keyboard,[](lv_event_t*){
            if(!normalize_route_name(lv_textarea_get_text(graph_field),named_draft)){calculate_message="Invalid route name.";calculate_render();return;}
            bool save=named_edit==NamedEdit::Save;named_edit=NamedEdit::None;
            if(!named_submit(save?maps::RouteStoreAction::Save:maps::RouteStoreAction::Rename,save?named_draft:named_selected,save?nullptr:named_draft))calculate_message="Storage unavailable or busy.";
            else calculate_message="";calculate_render();
        },LV_EVENT_READY,nullptr);
        lv_obj_add_event_cb(graph_keyboard,[](lv_event_t*){named_edit=NamedEdit::None;calculate_message="";calculate_render();},LV_EVENT_CANCEL,nullptr);
        watch_keyboard_show(graph_keyboard,graph_field);return;
    }
    if(named_edit==NamedEdit::Delete||named_edit==NamedEdit::Replace){
        label(named_edit==NamedEdit::Delete?named_selected:named_draft);
        button(named_edit==NamedEdit::Delete?"Confirm delete":"Confirm replace",[](lv_event_t*){
            bool del=named_edit==NamedEdit::Delete;named_edit=NamedEdit::None;
            if(!named_submit(del?maps::RouteStoreAction::Delete:maps::RouteStoreAction::Save,del?named_selected:named_draft,nullptr,!del))calculate_message="Storage unavailable or busy.";
            else calculate_message="";calculate_render();
        });
        button("Cancel",[](lv_event_t*){named_edit=NamedEdit::None;calculate_message="";calculate_render();});return;
    }
    button("Back to Route",[](lv_event_t*){named_clear();calculate_message="";calculate_render();});
    if(calculated){
        button("Save current route as...",[](lv_event_t*){named_edit=NamedEdit::Save;named_draft[0]=0;calculate_message="";calculate_render();});
        if(loaded_name[0]){
            char info[150];std::snprintf(info,sizeof(info),"%s | %s\n%.2f km | %lu min",loaded_name,maps::travel_profile_name(calculated->profile),calculated->distance_m/1000.0,(unsigned long)((uint64_t(calculated->duration_s)+59)/60));label(info);
            button("Preview loaded route",[](lv_event_t*){calculated_active=false;direct_suspended=true;calculated_tick=0;s_manual_pan=true;auto c=maps::route_coordinate(calculated->points[0]);s_view_lat=c.lat;s_view_lon=c.lon;calculate_close();refresh(true);});
            button("Start guidance",[](lv_event_t*){target=maps::route_coordinate(calculated->points[calculated->count-1]);has_target=true;direct_suspended=false;route_reset();calculated_guidance=maps::CalculatedGuidance{};calculated_tick=0;calculated_active=true;s_manual_pan=false;calculate_close();refresh(true);});
        }
    }
    if(named_selected[0]){
        label(named_selected);
        button("Load / details",[](lv_event_t*){if(!named_submit(maps::RouteStoreAction::Load,named_selected))calculate_message="Load unavailable.";else calculate_message="";calculate_render();});
        button("Rename",[](lv_event_t*){std::strcpy(named_draft,named_selected);named_edit=NamedEdit::Rename;calculate_message="";calculate_render();});
        button("Delete",[](lv_event_t*){named_edit=NamedEdit::Delete;calculate_message="Delete this saved route?";calculate_render();});
        button("Return to list",[](lv_event_t*){named_selected[0]=0;calculate_message="";calculate_render();});return;
    }
    button("Refresh list",[](lv_event_t*){if(!named_submit(maps::RouteStoreAction::List))calculate_message="List unavailable.";else calculate_message="";calculate_render();});
    if(!named_list){label("No list loaded.");return;}
    if(!named_list->count){label("No named routes saved.");return;}
    if(named_list->truncated)label("List limited; some entries omitted.");
    constexpr unsigned per_page=6;unsigned first=named_page*per_page;
    for(unsigned i=first;i<named_list->count&&i<first+per_page;++i)
        button(named_list->entries[i].name,[](lv_event_t* e){
            unsigned index=unsigned(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));
            if(!named_list||index>=named_list->count)return;
            std::strcpy(named_selected,named_list->entries[index].name);calculate_message="";calculate_render();
        },reinterpret_cast<void*>(uintptr_t(i)));
    if(named_page)button("Previous page",[](lv_event_t*){--named_page;calculate_render();});
    if(first+per_page<named_list->count)button("Next page",[](lv_event_t*){++named_page;calculate_render();});
    label("Routes are stored unencrypted on SD.");
}
static void calculate_render(){
    if(!calculate_panel)return;
    lv_obj_clean(calculate_panel);graph_field=graph_keyboard=nullptr;
    if(named_manager){named_render();return;}
    auto label=[](const char* t){auto* l=lv_label_create(calculate_panel);lv_obj_set_width(l,300);lv_label_set_long_mode(l,LV_LABEL_LONG_WRAP);lv_label_set_text(l,t);};
    auto button=[](const char* t,lv_event_cb_t cb){auto* b=lv_button_create(calculate_panel);lv_obj_set_width(b,300);auto* l=lv_label_create(b);lv_obj_set_width(l,280);lv_label_set_long_mode(l,LV_LABEL_LONG_WRAP);lv_label_set_text(l,t);lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,nullptr);};
    label(routing_settings?"ROUTING SETTINGS":"ROUTE");
    load_auto_recalculate();
    if(calculate_edit){
        graph_field=lv_textarea_create(calculate_panel);lv_obj_set_width(graph_field,300);lv_textarea_set_one_line(graph_field,true);lv_textarea_set_max_length(graph_field,191);lv_textarea_set_text(graph_field,calculate_graph);
        graph_keyboard=watch_keyboard_create(calculate_panel,KeyboardProfile::Standard);
        lv_obj_add_event_cb(graph_keyboard,[](lv_event_t*){std::snprintf(calculate_graph,sizeof(calculate_graph),"%s",lv_textarea_get_text(graph_field));calculate_edit=false;calculate_render();},LV_EVENT_READY,nullptr);
        lv_obj_add_event_cb(graph_keyboard,[](lv_event_t*){calculate_edit=false;calculate_render();},LV_EVENT_CANCEL,nullptr);
        watch_keyboard_show(graph_keyboard,graph_field);return;
    }
    if(service_calculate_pending){
        label("Waiting for fresh GPS to calculate offline route.");button("Cancel",[](lv_event_t*){service_calculate_pending=false;calculate_message="Cancelled";calculate_render();});return;
    }
    if(maps::route_job_pending()){
        label(calculate_store>=0?"Storage operation...":"Calculating...");button("Cancel",[](lv_event_t*){maps::route_job_cancel();});return;
    }
    if(*calculate_message)label(calculate_message);
    if(!routing_settings){
        if(has_target&&!calculated&&calculate_engine!=2){
            label("Offline routes need a road graph (.rg2) in /maps/index/routing. PMTiles display the map.");
        }
        if(calculated){
            char summary[120];std::snprintf(summary,sizeof(summary),"%s | %.2f km | %lu min",maps::travel_profile_name(calculated->profile),calculated->distance_m/1000.0,(unsigned long)((uint64_t(calculated->duration_s)+59)/60));label(summary);
            button(calculated_active?"Stop guidance":"Start guidance",[](lv_event_t*){
                if(!calculated||!calculated_cumulative)return;
                if(calculated_active){calculated_active=false;calculated_tick=0;direct_suspended=true;}
                else{route_reset();target=maps::route_coordinate(calculated->points[calculated->count-1]);has_target=true;direct_suspended=false;calculated_guidance=maps::CalculatedGuidance{};calculated_tick=0;calculated_active=true;s_manual_pan=false;}
                calculate_close();refresh(true);
            });
            button("Preview route",[](lv_event_t*){calculated_active=false;direct_suspended=true;calculated_tick=0;auto c=maps::route_coordinate(calculated->points[0]);s_manual_pan=true;s_view_lat=c.lat;s_view_lon=c.lon;calculate_close();refresh(true);});
            if(calculated_active&&calculated_guidance.recalculate_available)button("Recalculate",[](lv_event_t*){calculate_close();start_manual_recalculate();refresh(true);});
            button("Save route",[](lv_event_t*){open_saved_routes();});
            button("Clear calculated route",[](lv_event_t*){calculated_clear();has_target=false;calculate_message="";calculate_close();refresh(true);});
        }
        if(!has_target)label("Select a destination before calculating.");
        else button("Calculate from GPS",[](lv_event_t*){
            auto fix=gps_manager_fix();
            if(!has_target||!gps_manager_location_active()||!fix.navigation_ready(millis())){calculate_message="Waiting for destination and fresh GPS.";calculate_render();return;}
            maps::RoutingRequest q;if(!++calculate_id)++calculate_id;q.id=calculate_id;q.profile=calculate_profile;q.avoid_highways=calculate_avoid;q.prefer_trails=calculate_trails;
            if(!maps::route_point(fix.lat,fix.lon,q.origin.point)||!maps::route_point(target.lat,target.lon,q.destination.point)){calculate_message="Invalid coordinates.";calculate_render();return;}
            calculated_clear();route_reset();pending_avoid=q.avoid_highways;pending_trails=q.prefer_trails;
            bool ok=calculate_engine==0?maps::route_job_start_auto(q,calculate_fallback):calculate_engine==1?maps::route_job_start_native(calculate_graph,q):maps::route_job_start_delegated(q);
            calculate_message=ok?"":"Routing unavailable. Check graph, provider, storage or radio policy.";calculate_render();
        });
        button("Routing Settings",[](lv_event_t*){routing_settings=true;calculate_message="";calculate_render();});
        button("Saved Routes",[](lv_event_t*){open_saved_routes();});
        if(gps_origin)button("Trails",[](lv_event_t*){auto trail=action_menu;calculate_close();action_menu=trail;trails_from_route=true;on_trails(nullptr);});
        button("Back",[](lv_event_t*){cancel_route_to_menu();});
        return;
    }
    button("Back to Route",[](lv_event_t*){routing_settings=false;calculate_message="";calculate_render();});
    if(calculated)button("Save last route (legacy)",[](lv_event_t*){if(maps::route_job_start_store(maps::RouteStoreAction::Save,calculated))calculate_store=int(maps::RouteStoreAction::Save);else calculate_message="Save unavailable.";calculate_render();});
    button(auto_recalculate?"Auto Recalc: ON":"Auto Recalc: OFF",[](lv_event_t*){
        if(!save_auto_recalculate(!auto_recalculate))calculate_message="Could not save Auto Recalc preference.";
        else calculate_message=auto_recalculate?"Auto Recalc enabled (offline only).":"Auto Recalc disabled.";
        calculate_render();
    });
    label("Auto Recalc: native routes only; 50 m for 10 s; 60 s cooldown.");
    button("Close",[](lv_event_t*){routing_settings=false;calculate_render();});
    button("Load last route (legacy)",[](lv_event_t*){
        if(maps::route_job_start_store(maps::RouteStoreAction::Load))calculate_store=int(maps::RouteStoreAction::Load);
        else calculate_message="Load unavailable.";calculate_render();
    });
    button("Delete last route (legacy)",[](lv_event_t*){
        calculate_message="Delete stored route? Press Confirm delete.";calculate_render();
    });
    if(!std::strcmp(calculate_message,"Delete stored route? Press Confirm delete."))button("Confirm delete",[](lv_event_t*){
        if(maps::route_job_start_store(maps::RouteStoreAction::Delete))calculate_store=int(maps::RouteStoreAction::Delete);
        else calculate_message="Delete unavailable.";calculate_render();
    });
    const char* engines[]={"Engine: Auto","Engine: Offline native","Engine: Delegated"};
    button(engines[calculate_engine],[](lv_event_t*){calculate_engine=(calculate_engine+1)%3;calculate_message="";calculate_render();});
    char profile[64];std::snprintf(profile,sizeof(profile),"Profile: %s",maps::travel_profile_name(calculate_profile));
    button(profile,[](lv_event_t*){calculate_profile=maps::TravelProfile((unsigned(calculate_profile)+1)%4);calculate_render();});
    button(calculate_avoid?"Avoid highways: Yes":"Avoid highways: No",[](lv_event_t*){calculate_avoid=!calculate_avoid;calculate_render();});
    button(calculate_trails?"Prefer trails: Yes":"Prefer trails: No",[](lv_event_t*){calculate_trails=!calculate_trails;calculate_render();});
    if(calculate_engine==1){label(calculate_graph);button("Edit graph path",[](lv_event_t*){calculate_edit=true;calculate_render();});}
    else if(calculate_engine==0){
        label("Auto searches offline graphs first.");
        button(calculate_fallback?"Remote fallback: ON":"Remote fallback: OFF",[](lv_event_t*){calculate_fallback=!calculate_fallback;calculate_render();});
        if(calculate_fallback)label("Calculate may send GPS and destination to your configured provider.");
    }else label("Coordinates sent to configured routing provider only on Calculate.");

}
static bool start_manual_recalculate(bool automatic){
    if(recalculate_pending||maps::route_job_pending()||!calculated||!calculated_active||!calculated_guidance.recalculate_available||!has_target||
       !map_screen_is_active()||power_screen_locked()||power_screen_off()||power_shutting_down()||!tool_policy_enabled("tool:gps/map"))return false;
    auto fix=gps_manager_fix();
    if(!gps_manager_location_active()||!fix.navigation_ready(millis()))return false;
    if(calculated_epoch!=vault::session_epoch()||(calculated->engine==maps::RouteEngine::Native&&calculated_media!=storage_stats().media_generation))return false;
    if(automatic&&!maps::auto_recalculate_eligible(calculated_guidance,auto_recalculate_gate,millis(),
        auto_recalculate,calculated->engine==maps::RouteEngine::Native,true,maps::route_job_pending()))return false;
    maps::RoutingRequest q;if(!++calculate_id)++calculate_id;q.id=calculate_id;q.profile=calculated->profile;q.avoid_highways=active_avoid;q.prefer_trails=active_trails;
    if(!maps::route_point(fix.lat,fix.lon,q.origin.point)||!maps::route_point(target.lat,target.lon,q.destination.point))return false;
    // Explicit user action only; never introduce remote fallback here.
    // Reuse the actual successful engine, with offline discovery for native.
    // Rate-limit automatic attempts after either manual or automatic requests.
    // Record even an admission failure, preventing per-refresh retry storms.
    auto_recalculate_gate.record(millis());
    bool ok=calculated->engine==maps::RouteEngine::Native?maps::route_job_start_auto(q,false):
        calculated->engine==maps::RouteEngine::Delegated?maps::route_job_start_delegated(q):false;
    if(ok){recalculate_pending=true;recalculate_notice="";calculate_message="Recalculating; current route retained.";}
    else{recalculate_notice="Recalc unavailable - route kept";calculate_message=recalculate_notice;}
    return ok;
}
static void on_calculate(lv_event_t*){
    if(calculate_panel){if(maps::route_job_pending())discard_calculation=true;maps::route_job_cancel();calculate_close();return;}
    if(route_picker){lv_obj_delete(route_picker);route_picker=nullptr;}
    calculate_panel=lv_obj_create(map_screen);lv_obj_set_size(calculate_panel,340,408);lv_obj_center(calculate_panel);
    lv_obj_set_style_radius(calculate_panel,18,0);lv_obj_set_style_pad_all(calculate_panel,14,0);lv_obj_set_style_pad_row(calculate_panel,8,0);lv_obj_clear_flag(calculate_panel,LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(calculate_panel,lv_color_hex(0x09141E),0);lv_obj_set_style_bg_opa(calculate_panel,LV_OPA_COVER,0);
    show_obj(cancel_nav_btn,false);show_obj(route_nav_btn,false);
    lv_obj_set_flex_flow(calculate_panel,LV_FLEX_FLOW_COLUMN);calculate_render();
}
static void on_region(lv_event_t*){
    if(!has_region)return;s_manual_pan=true;s_view_lat=region.lat;s_view_lon=region.lon;refresh(true);
}
static void on_map_tap(lv_event_t* e){
    if(dragged||map_modal||calculate_panel||route_picker)return;
    auto* indev=lv_event_get_indev(e);if(!indev)return;
    lv_point_t p;lv_indev_get_point(indev,&p);
    if(gps_origin&&picking){
        tap_pending=false;auto location=map_geometry::at_screen({double(p.x),double(p.y)},{s_last_lat,s_last_lon},s_zoom,MAP_W,MAP_H);
        const auto purpose=pick_purpose;picking=false;pick_purpose=PickPurpose::Destination;
        if(purpose==PickPurpose::Car)save_car_at(location);else set_target(location_action_point);return;
    }
    if(!playback_active()&&tap_history_point(p.x,p.y)){tap_pending=false;return;}
    if(!double_tap)return;
    uint32_t now=millis();
    if(tap_pending&&uint32_t(now-last_map_tap)<=350&&abs(p.x-last_tap_point.x)<24&&abs(p.y-last_tap_point.y)<24){tap_pending=false;zoom_step(1,&p);}
    else{tap_pending=true;last_map_tap=now;last_tap_point=p;}
}
// Small purpose-built line icons, no new bitmap buffers or font assets.
enum class MapIcon:uint8_t {Search,Destination,Recenter,Menu,Layers,Plus,Minus};
static lv_obj_t* icon_line(lv_obj_t* parent,const lv_point_precise_t* points,unsigned count){
    auto* l=lv_line_create(parent);lv_line_set_points(l,points,count);
    lv_obj_set_style_line_width(l,2,0);lv_obj_set_style_line_rounded(l,true,0);
    lv_obj_set_style_line_color(l,lv_color_white(),0);lv_obj_clear_flag(l,LV_OBJ_FLAG_CLICKABLE);lv_obj_set_pos(l,0,0);return l;
}
static void icon_art(lv_obj_t* b,MapIcon icon,bool search_text=false){
    static const lv_point_precise_t lens[]={{4,10},{6,5},{11,3},{16,5},{18,10},{16,15},{11,17},{6,15},{4,10}};
    static const lv_point_precise_t handle[]={{16,15},{22,22}};
    static const lv_point_precise_t pin[]={{12,23},{4,12},{4,7},{8,3},{16,3},{20,7},{20,12},{12,23}};
    static const lv_point_precise_t inner[]={{10,10},{12,8},{14,10},{12,12},{10,10}};
    static const lv_point_precise_t arrow[]={{3,11},{22,3},{15,22},{11,14},{3,11}};
    static const lv_point_precise_t menu1[]={{3,5},{21,5}},menu2[]={{3,12},{21,12}},menu3[]={{3,19},{21,19}};
    static const lv_point_precise_t layer1[]={{2,10},{15,4},{28,10},{15,16},{2,10}},layer2[]={{2,16},{15,22},{28,16}},layer3[]={{2,22},{15,28},{28,22}};
    static const lv_point_precise_t horizontal[]={{4,12},{20,12}},vertical[]={{12,4},{12,20}};
    auto* box=lv_obj_create(b);lv_obj_remove_style_all(box);const int icon_size=icon==MapIcon::Layers?30:24;lv_obj_set_size(box,icon_size,icon_size);
    lv_obj_clear_flag(box,lv_obj_flag_t(LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE));
    if(search_text)lv_obj_align(box,LV_ALIGN_LEFT_MID,10,0);else lv_obj_center(box);
    switch(icon){
        case MapIcon::Search:icon_line(box,lens,9);icon_line(box,handle,2);break;
        case MapIcon::Destination:icon_line(box,pin,8);icon_line(box,inner,5);break;
        case MapIcon::Recenter:icon_line(box,arrow,5);break;
        case MapIcon::Menu:icon_line(box,menu1,2);icon_line(box,menu2,2);icon_line(box,menu3,2);break;
        case MapIcon::Layers:icon_line(box,layer1,5);icon_line(box,layer2,3);icon_line(box,layer3,3);break;
        case MapIcon::Plus:icon_line(box,horizontal,2);icon_line(box,vertical,2);break;
        case MapIcon::Minus:icon_line(box,horizontal,2);break;
    }
    if(search_text){auto* l=lv_label_create(b);lv_label_set_text(l,"Search");lv_obj_set_style_text_font(l,&lv_font_montserrat_16,0);lv_obj_set_style_text_color(l,lv_color_white(),0);lv_obj_align(l,LV_ALIGN_LEFT_MID,42,0);}
}
static lv_obj_t* floating_button_on(lv_obj_t* parent,int x,int y,int w,int h,lv_event_cb_t cb){
    auto* b=lv_button_create(parent);lv_obj_set_size(b,w,h);lv_obj_set_pos(b,x,y);
    lv_obj_set_style_radius(b,h/2,0);lv_obj_set_style_bg_color(b,lv_color_hex(0x071825),0);
    lv_obj_set_style_bg_opa(b,LV_OPA_30,0);lv_obj_set_style_bg_opa(b,LV_OPA_60,LV_STATE_PRESSED);
    lv_obj_set_style_border_width(b,1,0);lv_obj_set_style_border_color(b,lv_color_hex(0xB5DCE8),0);
    lv_obj_set_style_border_opa(b,LV_OPA_50,0);lv_obj_set_style_shadow_width(b,0,0);lv_obj_set_style_pad_all(b,0,0);
    lv_obj_clear_flag(b,lv_obj_flag_t(LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_GESTURE_BUBBLE));
    lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,nullptr);return b;
}
static lv_obj_t* floating_button(int x,int y,int w,int h,lv_event_cb_t cb){return floating_button_on(map_screen,x,y,w,h,cb);}
// Snapshot identity is checked before every borrowed-reference access and
// before presenting a finished marker. No playback worker or extra SD job.
struct PlaybackSources {
    const maps::OverlayScene* scene=nullptr;
    const WaypointRender* wp=nullptr;
    const car_history::Entry* cars=nullptr;
    unsigned wp_count=0,car_count=0;
    uint32_t scene_rev=0,wp_rev=0,car_rev=0,epoch=0,media=0,source=0;
    bool allowed=false;
    bool operator==(const PlaybackSources& o)const{
        return scene==o.scene&&wp==o.wp&&cars==o.cars&&wp_count==o.wp_count&&car_count==o.car_count&&
               scene_rev==o.scene_rev&&wp_rev==o.wp_rev&&car_rev==o.car_rev&&epoch==o.epoch&&media==o.media&&source==o.source&&allowed==o.allowed;
    }
};
static PlaybackSources playback_bound{},playback_cached{};
static bool playback_available=false;
static uint32_t playback_check_at=0;
static PlaybackSources playback_context(){
    PlaybackSources s;
    if(!map_screen_is_active()||!gps_origin||(service_session&&!history_selection)||observation_origin||history_origin||
       power_screen_off()||power_screen_locked()||power_shutting_down()||crash_maps_blocked()||
       !tool_policy_enabled("tool:gps/map")||opening_map||map_modal||calculate_panel||
       route_picker||picking||has_target||calculated_active||selected_route>=0||maps::route_job_pending())return s;
    const auto sd=storage_stats();if(!sd.accepting||sd.usb_owned||!media_available||!instance.isCardReady())return s;
    s.allowed=true;s.epoch=vault::session_epoch();s.media=sd.media_generation;s.source=maps::map_source_revision();
    return s;
}
static PlaybackSources playback_sources(){
    auto s=playback_context();if(!s.allowed||scoped_metadata_wait)return {};
    if((history_tracks()||(!history_selection&&show_tracks))&&tool_policy_enabled("tool:gps/track")&&
       recovery_operation_allowed(RecoveryOperation::MapOverlays)&&!maps::overlay_recovery_paused()){
        if(maps::overlay_pending()||!overlay_requested||overlay_source_revision!=s.source||overlay_generation!=s.media||!overlay_sample_saved)return {};
        s.scene=maps::overlay_scene();s.scene_rev=maps::overlay_scene_revision();
    }
    if((history_waypoints()||(!history_selection&&show_waypoints))&&tool_policy_enabled("tool:gps/waypoints")&&recovery_operation_allowed(RecoveryOperation::MapWaypoints)){
        if(waypoint_pending||!waypoint_loaded||waypoint_epoch!=s.epoch||waypoint_media!=s.media||waypoint_source_revision!=s.source||waypoint_revision!=waypoints::revision())return {};
        unsigned first=0;while(first<waypoint_count&&waypoint_overlay[first].live)++first;
        if(first<waypoint_count){s.wp=waypoint_overlay+first;s.wp_count=waypoint_count-first;s.wp_rev=waypoint_token.load();}
    }
    if(car_history_visible_layer()&&tool_policy_enabled("tool:gps/car")&&recovery_operation_allowed(RecoveryOperation::MapCarHistory)){
        if(!history_checked||history_epoch!=s.epoch||history_media!=s.media||history_source_revision!=s.source||history_revision!=car_history::revision())return {};
        if(history_owned){
            const auto state=car_history::view_status();if(state==car_history::Status::Pending)return {};
            if(state==car_history::Status::Ready&&history_drawn)if(auto* v=car_history::view()){s.cars=v->entries;s.car_count=v->count;s.car_rev=history_revision;}
        }
    }
    return s;
}
static bool live_playback_context(const PlaybackSources& s){
    return s.allowed&&!history_selection&&show_live_track&&tool_policy_enabled("tool:gps/track");
}
static bool playback_snapshot_valid(){
    if(!playback_live)return playback_sources()==playback_bound;
    const auto s=playback_context();
    // Do not bind a live snapshot to saved map revisions or the recorder's
    // active part/revision. It owns its data, including across file rotation.
    return live_playback_context(s)&&s.epoch==playback_bound.epoch&&s.media==playback_bound.media;
}
static void playback_validate(){if(playback_active()&&!playback_snapshot_valid())playback_stop();}
static bool playback_has_dates(const PlaybackSources& s){
    if(!s.allowed)return false;
    if(s.scene)for(unsigned i=0;i<s.scene->line_count;++i)if(s.scene->lines[i].recorded){
        const auto& t=s.scene->tracks[i];for(unsigned j=0;j<t.count;++j)if(t.points[j].dated())return true;
    }
    for(unsigned i=0;i<s.wp_count;++i)if(s.wp[i].point.dated())return true;
    for(unsigned i=0;i<s.car_count;++i)if(s.cars[i].map_point.dated())return true;
    return false;
}
static void playback_release(){
    if(playback_timeline){encryption::clear(playback_timeline,sizeof(*playback_timeline));std::free(playback_timeline);playback_timeline=nullptr;}
}
static void playback_stop(){
    // Invalidate logical state before removing interactive widgets. LVGL
    // may deliver PRESS_LOST while deleting a slider that holds touch focus.
    const bool was_active=playback_active();playback_clock={};playback_point={};playback_bound={};playback_cached={};playback_available=false;playback_check_at=0;
    playback_release();
    if(playback_live){if(track_frame)track_frame->live_zoom=-1;encryption::clear(playback_live,sizeof(*playback_live));tw_memory::release(MemoryOwner::Maps,playback_live,sizeof(*playback_live));playback_live=nullptr;}
    playback_scrubbing=playback_resume_after_scrub=playback_slider_sync=false;
    playback_slider=playback_pause=playback_speed=playback_time=playback_status=nullptr;
    if(playback_panel){auto* obj=playback_panel;playback_panel=nullptr;lv_obj_delete(obj);}
    if(playback_footer){auto* obj=playback_footer;playback_footer=nullptr;lv_obj_delete(obj);}
    if(playback_close){auto* obj=playback_close;playback_close=nullptr;lv_obj_delete(obj);}
    if(playback_marker){auto* obj=playback_marker;playback_marker=nullptr;lv_obj_delete(obj);}
    if(playback_btn)show_obj(playback_btn,false);
    if(playback_live_btn)show_obj(playback_live_btn,false);
    if(was_active&&credit_label){lv_obj_set_width(credit_label,270);lv_obj_align(credit_label,LV_ALIGN_BOTTOM_MID,0,-72);}
    if(was_active&&overlay_layer)lv_obj_invalidate(overlay_layer);
}
static void playback_render_marker(){
    if(!playback_marker||!playback_active()||s_last_zoom<0)return;
    auto p=playback_point.world();const auto center=map_geometry::project({s_last_lat,s_last_lon},s_last_zoom);
    const double scale=std::ldexp(1.,s_last_zoom),world=map_geometry::world_size(s_last_zoom);
    double dx=p.x*scale-center.x;if(dx>world/2)dx-=world;else if(dx<-world/2)dx+=world;
    const int x=int(MAP_W/2.+dx),y=int(MAP_H/2.+p.y*scale-center.y);
    const bool visible=x>=0&&x<MAP_W&&y>=0&&y<MAP_H;
    show_obj(playback_marker,visible);if(visible)lv_obj_set_pos(playback_marker,x-11,y-11);
}
static void playback_labels(){
    if(!playback_panel)return;
    using maps::playback::State;using maps::sampling::Kind;
    const auto state=playback_clock.state();
    const char* kind=playback_live?"Live track":playback_point.kind()==Kind::Waypoint?"Waypoint":playback_point.kind()==Kind::CarHistory?"Car history":"Track";
    const char* event="";
    if(!playback_live&&playback_point.kind()==Kind::Track){
        const auto flags=playback_point.flags;
        if(flags&maps::sampling::GapAfter)event=" | Break";
        else if(flags&maps::sampling::End)event=" | End";
        else if(playback_clock.index()&&(flags&maps::sampling::Start))event=" | Segment";
    }
    if(playback_timeline&&playback_timeline->timing_limited())event=" | Timing limited";
    char line[80];time_t utc=static_cast<time_t>(playback_point.utc);struct tm date{};
    if(playback_point.dated()&&gmtime_r(&utc,&date)&&strftime(line,sizeof(line),"%Y-%m-%d %H:%M:%S UTC",&date))lv_label_set_text(playback_time,line);
    else lv_label_set_text(playback_time,"UTC unavailable");
    snprintf(line,sizeof(line),"%s | %u/%u%s",kind,playback_clock.index()+1,playback_clock.count(),state==State::Finished?" | Finished":state==State::Paused?" | Paused":event);
    lv_label_set_text(playback_status,line);
    lv_label_set_text(playback_pause,state==State::Finished?"Replay":state==State::Paused?"Resume":"Pause");
    lv_label_set_text(playback_speed,playback_clock.speed()==0?"0.5x":playback_clock.speed()==2?"2x":"1x");
    lv_obj_set_style_bg_color(playback_marker,lv_color_hex(playback_live?live_track_color:playback_point.kind()==Kind::Waypoint?saved_waypoint_color:playback_point.kind()==Kind::CarHistory?car_history_color:saved_track_color),0);
    if(playback_slider&&!playback_scrubbing){
        playback_slider_sync=true;
        if(lv_slider_get_value(playback_slider)!=int(playback_clock.index()))lv_slider_set_value(playback_slider,playback_clock.index(),LV_ANIM_OFF);
        playback_slider_sync=false;
    }
    playback_render_marker();
}
static lv_obj_t* playback_control(lv_obj_t* parent,int x,int y,int w,int h,const char* title,lv_event_cb_t cb,bool danger=false){
    auto* b=floating_button_on(parent,x,y,w,h,cb);
    if(danger){lv_obj_set_style_bg_color(b,lv_color_hex(0x932B38),0);lv_obj_set_style_bg_opa(b,LV_OPA_70,0);}
    auto* l=lv_label_create(b);lv_label_set_text(l,title);lv_obj_set_style_text_color(l,lv_color_white(),0);
    lv_obj_set_style_text_font(l,parent==map_screen?&lv_font_montserrat_22:&lv_font_montserrat_16,0);lv_obj_center(l);return l;
}
// Build from the immutable published map buffers, including when seeking or
// replaying after completion has released the previous timeline allocation.
static bool playback_build(const PlaybackSources& sources){
    if(playback_timeline)return true;
    auto* memory=storage_allocate(sizeof(maps::playback::Timeline));if(!memory)return false;
    auto* t=new(memory) maps::playback::Timeline;playback_timeline=t;bool ok=true;
    if(sources.scene)for(unsigned i=0;i<sources.scene->line_count&&ok;++i)if(sources.scene->lines[i].recorded){
        const auto& tr=sources.scene->tracks[i];ok=t->add_points(tr.points,tr.count,&tr.timing);
    }
    ok=ok&&t->add_records<WaypointRender,&WaypointRender::point>(sources.wp,sources.wp_count,maps::sampling::Kind::Waypoint)&&
        t->add_records<car_history::Entry,&car_history::Entry::map_point>(sources.cars,sources.car_count,maps::sampling::Kind::CarHistory);
    if(!ok||!t->build()){playback_release();return false;}return true;
}
static bool playback_current(){
    if(!playback_active())return false;
    if(!playback_snapshot_valid()){playback_stop();refresh(false);return false;}
    return true;
}
static bool playback_seek(unsigned index,bool playing){
    if(!playback_current())return false;
    if(playback_live){
        maps::sampling::Point point{};
        if(!playback_live->point(index,point)||!playback_clock.seek(index,millis(),playback_live->elapsed_ms(index),playback_live->interval_ms(index),playing))return false;
        playback_point=point;playback_labels();return true;
    }
    if(!playback_build(playback_bound))return false;
    auto* t=playback_timeline;maps::sampling::Point point{};
    if(t->count()!=playback_clock.count()||!t->point(index,point)||
       !playback_clock.seek(index,millis(),t->elapsed_ms(index),t->interval_ms(index),playing)){
        playback_stop();refresh(false);return false;
    }
    playback_point=point;playback_labels();return true;
}
static void playback_replay(){
    using maps::playback::State;
    if(playback_clock.state()!=State::Finished||!playback_current())return;
    // Restart only the clock/marker. Keep zoom, viewport and chosen speed.
    if(playback_seek(0,true)){if(overlay_layer)lv_obj_invalidate(overlay_layer);}
    else if(playback_status)lv_label_set_text(playback_status,"Playback memory unavailable");
}
static void playback_focus_scrub(){
    // A user-requested seek may land off-screen at a manually chosen zoom.
    // Recenter once on release if obscured/off-screen; never pan per tick
    // or load tiles continuously while the slider is dragged.
    if(!playback_marker||s_last_zoom<0)return;
    const auto p=playback_point.world();const auto center=map_geometry::project({s_last_lat,s_last_lon},s_last_zoom);
    const double scale=std::ldexp(1.,s_last_zoom),world=map_geometry::world_size(s_last_zoom);
    double dx=p.x*scale-center.x;if(dx>world/2)dx-=world;else if(dx<-world/2)dx+=world;
    const double x=MAP_W/2.+dx,y=MAP_H/2.+p.y*scale-center.y;
    if(x<22||x>MAP_W-62||y<82||y>MAP_H-150){const auto c=map_geometry::unproject(p,0);s_manual_pan=true;s_view_lat=c.lat;s_view_lon=c.lon;refresh(true);}
}
static void playback_scrub_event(lv_event_t* e){
    using maps::playback::State;
    if(playback_slider_sync||!playback_slider||!playback_current())return;
    const auto code=lv_event_get_code(e);
    if(code==LV_EVENT_PRESSED){
        playback_scrubbing=true;playback_resume_after_scrub=playback_clock.state()==State::Playing;
        if(playback_resume_after_scrub)playback_clock.toggle(millis());
        playback_labels();return;
    }
    if(code==LV_EVENT_VALUE_CHANGED){
        const unsigned index=unsigned(lv_slider_get_value(playback_slider));
        if(index>=playback_clock.count()||index==playback_clock.index())return;
        const bool was_finished=playback_clock.state()==State::Finished;
        const bool playing=!playback_scrubbing&&playback_clock.state()==State::Playing;
        if(!playback_seek(index,playing)){
            if(!playback_slider)return; // snapshot invalidated during seek
            playback_scrubbing=playback_resume_after_scrub=false;playback_labels();
            if(playback_status)lv_label_set_text(playback_status,"Playback memory unavailable");return;
        }
        // Re-enter the dimmed playback state when scrubbing after completion.
        if(was_finished&&overlay_layer)lv_obj_invalidate(overlay_layer);
        if(!playback_scrubbing)playback_focus_scrub();return;
    }
    if((code==LV_EVENT_RELEASED||code==LV_EVENT_PRESS_LOST)&&playback_scrubbing){
        const bool resume=playback_resume_after_scrub;playback_scrubbing=playback_resume_after_scrub=false;
        if(resume&&playback_clock.state()==State::Paused)playback_clock.toggle(millis());
        playback_labels();playback_focus_scrub();
    }
}
static void playback_start_view(unsigned count,const map_geometry::FitBounds& bounds,unsigned first_interval,unsigned min_interval){
    playback_clock.start(count,millis(),first_interval,min_interval);tap_pending=false;history_fit_pending=false;
    playback_marker=lv_obj_create(map_screen);lv_obj_remove_style_all(playback_marker);lv_obj_set_size(playback_marker,22,22);
    lv_obj_set_style_radius(playback_marker,LV_RADIUS_CIRCLE,0);lv_obj_set_style_bg_opa(playback_marker,LV_OPA_COVER,0);
    lv_obj_set_style_border_width(playback_marker,3,0);lv_obj_set_style_border_color(playback_marker,lv_color_white(),0);
    lv_obj_clear_flag(playback_marker,lv_obj_flag_t(LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE));
    // Keep the top clear except for Stop. The labels and slider form one
    // touch zone within the safe rounded lower edge of the display.
    playback_panel=lv_obj_create(map_screen);lv_obj_remove_style_all(playback_panel);lv_obj_set_size(playback_panel,322,73);lv_obj_set_pos(playback_panel,44,413);
    lv_obj_set_style_radius(playback_panel,12,0);lv_obj_set_style_bg_color(playback_panel,lv_color_hex(0x071825),0);lv_obj_set_style_bg_opa(playback_panel,LV_OPA_60,0);
    lv_obj_clear_flag(playback_panel,lv_obj_flag_t(LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_GESTURE_BUBBLE));
    playback_time=lv_label_create(playback_panel);lv_obj_set_style_text_font(playback_time,&lv_font_montserrat_16,0);lv_obj_set_style_text_color(playback_time,lv_color_hex(0xB0FFB8),0);lv_obj_align(playback_time,LV_ALIGN_TOP_MID,0,51);lv_obj_clear_flag(playback_time,LV_OBJ_FLAG_CLICKABLE);
    playback_status=lv_label_create(playback_panel);lv_obj_set_style_text_font(playback_status,&lv_font_montserrat_14,0);lv_obj_set_style_text_color(playback_status,lv_color_hex(0xB0FFB8),0);lv_obj_align(playback_status,LV_ALIGN_TOP_MID,0,4);lv_obj_clear_flag(playback_status,LV_OBJ_FLAG_CLICKABLE);
    auto stop=[](lv_event_t*){playback_stop();refresh(false);};
    playback_close=lv_obj_get_parent(playback_control(map_screen,326,46,56,56,LV_SYMBOL_CLOSE,stop,true));
    playback_footer=lv_obj_create(map_screen);lv_obj_remove_style_all(playback_footer);lv_obj_set_size(playback_footer,394,52);lv_obj_set_pos(playback_footer,8,361);
    lv_obj_clear_flag(playback_footer,lv_obj_flag_t(LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_GESTURE_BUBBLE));
    playback_speed=playback_control(playback_footer,336,0,54,52,"1x",[](lv_event_t*){if(playback_current()){playback_clock.change_speed(millis());playback_labels();}});
    playback_slider=lv_slider_create(playback_panel);lv_obj_set_size(playback_slider,298,12);lv_obj_set_pos(playback_slider,12,29);
    lv_obj_set_style_bg_opa(playback_slider,LV_OPA_30,0);lv_obj_set_style_bg_color(playback_slider,lv_color_hex(0xB5DCE8),0);
    lv_obj_set_style_bg_color(playback_slider,lv_color_hex(0x76D4EE),LV_PART_INDICATOR);lv_obj_set_style_pad_all(playback_slider,7,LV_PART_KNOB);
    // Extend native slider hit testing across both non-clickable labels and
    // the surrounding panel. Keep the thin bar and one existing event path.
    lv_obj_set_ext_click_area(playback_slider,32);lv_obj_clear_flag(playback_slider,lv_obj_flag_t(LV_OBJ_FLAG_GESTURE_BUBBLE|LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_ADV_HITTEST));
    lv_slider_set_range(playback_slider,0,std::max(1u,count-1));lv_slider_set_value(playback_slider,0,LV_ANIM_OFF);
    if(count==1)lv_obj_add_state(playback_slider,LV_STATE_DISABLED);
    for(auto code:{LV_EVENT_PRESSED,LV_EVENT_VALUE_CHANGED,LV_EVENT_RELEASED,LV_EVENT_PRESS_LOST})lv_obj_add_event_cb(playback_slider,playback_scrub_event,code,nullptr);
    playback_pause=playback_control(playback_footer,4,0,86,52,"Pause",[](lv_event_t*){if(playback_clock.state()==maps::playback::State::Finished)playback_replay();else if(playback_current()){playback_clock.toggle(millis());playback_labels();}});
    // Map attribution remains visible in the space between these controls.
    if(credit_label){lv_obj_set_width(credit_label,206);lv_obj_align(credit_label,LV_ALIGN_TOP_MID,14,376);}

    // Fit only on entry; replay and explicit seeks do not change zoom.
    s_manual_pan=true;s_zoom=bounds.zoom(s_zoom_min,s_zoom_max,zoom_levels,MAP_W-90,MAP_H-210);
    auto world=map_geometry::project(bounds.center(),0);world.y+=std::ldexp(24.,-s_zoom);
    auto center=map_geometry::unproject(world,0);s_view_lat=center.lat;s_view_lon=center.lon;
    lv_obj_invalidate(overlay_layer);playback_labels();refresh(true);
}
static void playback_start(){
    const auto sources=playback_sources();if(!playback_has_dates(sources))return;
    playback_stop();
    if(!playback_build(sources)||!playback_timeline->point(0,playback_point)){playback_stop();return;}
    auto* t=playback_timeline;playback_bound=sources;
    playback_start_view(t->count(),t->bounds,t->interval_ms(0),t->min_interval_ms());
}
static void playback_start_live(){
    const auto context=playback_context();if(scoped_metadata_wait||!live_playback_context(context))return;
    const auto live=track_logger_live_view();if(!live.active||!live.points||live.count<2)return;
    playback_stop();
    auto* memory=tw_memory::allocate(MemoryOwner::Maps,sizeof(maps::playback::LiveSnapshot));
    if(!memory)return;
    playback_live=new(memory) maps::playback::LiveSnapshot;
    if(!playback_live->build(live.points,live.projected,live.utc,live.count)||!playback_live->point(0,playback_point)){playback_stop();return;}
    playback_bound=context;if(track_frame)track_frame->live_zoom=-1;
    playback_start_view(playback_live->count(),playback_live->bounds,playback_live->interval_ms(0),playback_live->min_interval_ms());
}
static void playback_tick(){
    const uint32_t now=millis();
    if(!playback_active()&&playback_check_at&&int32_t(now-playback_check_at)<0)return;
    playback_check_at=now+250;
    if(playback_active()){
        if(!playback_snapshot_valid()){playback_stop();refresh(false);return;}
        if(!playback_clock.ready(now))return;
        const auto before=playback_clock.state();maps::sampling::Point next{};
        const unsigned index=playback_clock.index()+1,count=playback_clock.count();
        if(index<count&&!(playback_live?playback_live->point(index,next):playback_timeline&&playback_timeline->point(index,next))){playback_stop();refresh(false);return;}
        if(playback_clock.tick(now,playback_timeline?playback_timeline->interval_ms(index):0)){
            playback_point=next;playback_labels();
        }else if(before!=playback_clock.state()){
            playback_release();playback_labels();lv_obj_invalidate(overlay_layer);
        }
        return;
    }
    const auto sources=playback_sources();
    if(!(sources==playback_cached)){playback_cached=sources;playback_available=playback_has_dates(sources);}
    if(playback_btn)show_obj(playback_btn,playback_available);
    if(playback_live_btn){
        const auto live=track_logger_live_view();
        const bool eligible=!scoped_metadata_wait&&live_playback_context(playback_context())&&live.active&&live.points&&live.count>=2;
        if(eligible&&lv_obj_get_y(playback_live_btn)!=(playback_available?366:426))lv_obj_set_pos(playback_live_btn,36,playback_available?366:426);
        show_obj(playback_live_btn,eligible);
    }
}
static void load_map_ui(){
    // Feature groups and GPS presentation apply across all map profiles.
    smooth_gps_movement=true;
    Preferences layers;
    if(layers.begin("maps-ui",true)){
        smooth_gps_movement=layers.getBool("smooth-gps",true);
        maps::set_vector_groups(layers.getUInt("vector-groups",maps::AllVectorGroups));
        show_live_track=layers.getBool("live-track",true);show_car_history=layers.getBool("car-history",true);show_live_car=layers.getBool("live-car",true);
        show_waypoints=layers.getBool("waypoints",true);
        show_live_waypoints=layers.getBool("live-waypoints",true);show_tracks=layers.getBool("tracks",true);
        layers.end();
    }
    auto config=maps::map_config_scratch<maps::MapProfileConfig>();if(config&&maps::load_active_profile_config(*config)){const auto& c=*config;show_zoom=c.zoom;show_coords=c.coords;show_zoom_level=c.level;show_search=c.search;show_destination=c.dest;show_recenter=c.recenter;double_tap=c.doubletap;follow_on_open=c.follow;auto_recalculate=c.auto_recalc;auto_recalculate_loaded=true;calculate_engine=c.engine;calculate_profile=maps::TravelProfile(c.travel);calculate_avoid=c.avoid;calculate_trails=c.trails;calculate_fallback=c.fallback;std::snprintf(calculate_graph,sizeof(calculate_graph),"%s",maps::valid_routing_graph_path(c.graph)?c.graph:"/maps/index/routing/region.rg2");return;}
    Preferences p;if(!p.begin("maps-ui",true))return;
    show_zoom=p.getBool("zoom",false);show_coords=p.getBool("coords",false);show_zoom_level=p.getBool("level",false);
    show_search=p.getBool("search",true);show_destination=p.getBool("dest",true);show_recenter=p.getBool("recenter",true);
    double_tap=p.getBool("doubletap",true);follow_on_open=p.getBool("follow",true);p.end();
}
static bool toggle_ui(bool& value,const char* key){
    auto c=maps::map_config_scratch<maps::MapProfileConfig>();if(!c)return false;if(maps::load_active_profile_config(*c)){maps::map_profile_current(*c);value=!value;maps::map_profile_current(*c);if(maps::save_active_profile_config(*c))return true;value=!value;return false;}
    Preferences p;if(!p.begin("maps-ui",false))return false;
    bool ok=p.putBool(key,!value)==1;p.end();if(ok)value=!value;return ok;
}
static bool toggle_smooth_gps(){
    // Global display preference: leave existing binary map profiles unchanged.
    Preferences p;if(!p.begin("maps-ui",false))return false;
    const bool next=!smooth_gps_movement;
    const bool ok=p.putBool("smooth-gps",next)==1;p.end();
    if(ok){smooth_gps_movement=next;display_motion.reset();}
    return ok;
}
static void modal_label(const char* text){
    auto* l=lv_label_create(map_modal);lv_obj_set_width(l,296);lv_label_set_long_mode(l,LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_color(l,lv_color_hex(0xB5DCE8),0);lv_label_set_text(l,text);
}
static void modal_row(const char* text,lv_event_cb_t cb){
    auto* b=lv_button_create(map_modal);lv_obj_set_size(b,300,46);
    lv_obj_set_style_radius(b,10,0);lv_obj_set_style_bg_color(b,lv_color_hex(0x172B39),0);lv_obj_set_style_shadow_width(b,0,0);
    auto* l=lv_label_create(b);lv_label_set_text(l,text);lv_obj_set_width(l,252);lv_label_set_long_mode(l,LV_LABEL_LONG_DOT);lv_obj_set_style_text_color(l,lv_color_white(),0);lv_obj_align(l,LV_ALIGN_LEFT_MID,4,0);
    auto* chevron=lv_label_create(b);lv_label_set_text(chevron,LV_SYMBOL_RIGHT);lv_obj_align(chevron,LV_ALIGN_RIGHT_MID,-2,0);
    lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,nullptr);
}
static void modal_nav_button(lv_obj_t* parent,const char* text,bool cancel){
    auto* b=lv_button_create(parent);lv_obj_set_size(b,cancel?120:80,cancel?40:34);
    lv_obj_set_style_radius(b,12,0);lv_obj_set_style_shadow_width(b,0,0);
    lv_obj_set_style_bg_color(b,lv_color_hex(cancel?0x67313A:0x254354),0);
    auto* label=lv_label_create(b);lv_label_set_text(label,text);lv_obj_center(label);
    lv_obj_add_event_cb(b,[](lv_event_t*){modal_back();},LV_EVENT_CLICKED,nullptr);
}
static void modal_begin(maps::MenuPage page,const char* title,const char* coords=nullptr){
    modal_destroy();menu_trail.enter(page);tap_pending=false;
    modal_guard=lv_obj_create(map_screen);lv_obj_remove_style_all(modal_guard);lv_obj_set_size(modal_guard,MAP_W,MAP_H);lv_obj_set_pos(modal_guard,0,0);lv_obj_clear_flag(modal_guard,lv_obj_flag_t(LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_GESTURE_BUBBLE));lv_obj_add_flag(modal_guard,LV_OBJ_FLAG_CLICKABLE);
    modal_shell=lv_obj_create(map_screen);lv_obj_set_size(modal_shell,340,440);lv_obj_align(modal_shell,LV_ALIGN_TOP_MID,0,18);
    lv_obj_set_style_bg_color(modal_shell,lv_color_hex(0x09141E),0);lv_obj_set_style_bg_opa(modal_shell,LV_OPA_COVER,0);
    lv_obj_set_style_radius(modal_shell,18,0);lv_obj_set_style_border_width(modal_shell,1,0);lv_obj_set_style_border_color(modal_shell,lv_color_hex(0x375A6B),0);
    lv_obj_set_style_pad_all(modal_shell,10,0);lv_obj_set_style_pad_row(modal_shell,5,0);lv_obj_set_flex_flow(modal_shell,LV_FLEX_FLOW_COLUMN);
    lv_obj_clear_flag(modal_shell,lv_obj_flag_t(LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_GESTURE_BUBBLE));lv_obj_add_flag(modal_shell,LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    const bool layers_page=page==maps::MenuPage::Layers;
    auto* header=lv_obj_create(modal_shell);modal_header=header;lv_obj_remove_style_all(header);lv_obj_set_size(header,318,layers_page?86:62);lv_obj_clear_flag(header,LV_OBJ_FLAG_SCROLLABLE);
    auto* heading=lv_label_create(header);lv_label_set_text(heading,title);lv_obj_set_style_text_color(heading,lv_color_hex(0xB5DCE8),0);
    lv_obj_set_style_text_font(heading,coords?&lv_font_montserrat_14:&lv_font_montserrat_16,0);lv_obj_set_pos(heading,3,1);
    if(coords){auto* l=lv_label_create(header);lv_label_set_text(l,coords);lv_obj_set_style_text_font(l,&lv_font_montserrat_14,0);lv_obj_align(l,LV_ALIGN_TOP_RIGHT,-3,1);}
    modal_nav_button(header,LV_SYMBOL_LEFT " Back",false);lv_obj_align(lv_obj_get_child(header,lv_obj_get_child_count(header)-1),LV_ALIGN_BOTTOM_LEFT,0,layers_page?-13:0);
    map_modal=lv_obj_create(modal_shell);lv_obj_remove_style_all(map_modal);lv_obj_set_size(map_modal,318,0);lv_obj_set_flex_grow(map_modal,1);
    lv_obj_set_style_pad_row(map_modal,7,0);lv_obj_set_flex_flow(map_modal,LV_FLEX_FLOW_COLUMN);lv_obj_set_flex_align(map_modal,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scroll_dir(map_modal,LV_DIR_VER);lv_obj_add_flag(map_modal,LV_OBJ_FLAG_SCROLLABLE);lv_obj_clear_flag(map_modal,LV_OBJ_FLAG_GESTURE_BUBBLE);
    auto* footer=lv_obj_create(modal_shell);lv_obj_remove_style_all(footer);lv_obj_set_size(footer,318,42);lv_obj_clear_flag(footer,LV_OBJ_FLAG_SCROLLABLE);
    modal_nav_button(footer,"Cancel",true);lv_obj_center(lv_obj_get_child(footer,0));
    lv_obj_move_foreground(menu_btn);
}
static void open_saved_routes(){
    routing_settings=false;map_modal_close();if(!calculate_panel)on_calculate(nullptr);if(!calculate_panel)return;
    if(maps::route_job_pending()||service_calculate_pending)return;
    named_manager=true;named_epoch=vault::session_epoch();named_media=storage_stats().media_generation;
    calculate_message="";if(!named_submit(maps::RouteStoreAction::List))calculate_message="List unavailable.";calculate_render();
}
static uint32_t vector_draft=0;
static void paint_choice(lv_obj_t* button,bool selected){
    auto* mark=lv_obj_get_child(button,1);
    lv_label_set_text(mark,selected?LV_SYMBOL_OK:"-");
    lv_obj_set_style_text_color(mark,lv_color_hex(selected?0x69e6bc:0x8799aa),0);
    lv_obj_set_style_bg_color(button,lv_color_hex(selected?0x163b40:0x172b39),0);
}
static lv_obj_t* layer_choice(lv_obj_t* parent,const char* name,bool selected){
    auto* b=lv_button_create(parent);lv_obj_set_size(b,300,46);
    lv_obj_set_style_radius(b,10,0);lv_obj_set_style_shadow_width(b,0,0);
    auto* text=lv_label_create(b);lv_label_set_text(text,name);
    lv_obj_set_width(text,235);lv_label_set_long_mode(text,LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_align(text,LV_ALIGN_LEFT_MID,0,0);
    auto* mark=lv_label_create(b);lv_obj_align(mark,LV_ALIGN_RIGHT_MID,0,0);
    paint_choice(b,selected);return b;
}
static void update_live_track(){
    const auto live=track_logger_live_view();
    if(live.revision!=seen_live_revision){
        seen_live_revision=live.revision;
        if(show_live_track&&overlay_layer&&!playback_live)lv_obj_invalidate(overlay_layer);
    }
    if(live_track_choice){
        auto* label=lv_obj_get_child(live_track_choice,0);
        const char* name=live.active&&!live.points?"Live Tracker (unavailable)":"Live Tracker";
        if(std::strcmp(lv_label_get_text(label),name))lv_label_set_text(label,name);
    }
}
static void free_waypoint_render(WaypointRender*& points){
    if(points){encryption::clear(points,gps_waypoint_visible_limit*sizeof(WaypointRender));tw_memory::release(MemoryOwner::Maps,points,gps_waypoint_visible_limit*sizeof(WaypointRender));points=nullptr;}
}
static void discard_waypoint_result(){
    if(waypoint_pending&&waypoint_done.load(std::memory_order_acquire)){
        free_waypoint_render(waypoint_staging);waypoint_staging_count=waypoint_staging_groups=0;waypoint_staging_limited=false;waypoint_pending=false;
    }
}
static void clear_waypoint_layer(){
    waypoint_token.fetch_add(1);discard_waypoint_result();
    free_waypoint_render(waypoint_overlay);
    if(!waypoint_loaded&&!waypoint_count)return;waypoint_count=waypoint_history_groups=0;waypoint_loaded=waypoint_limited=false;if(overlay_layer)lv_obj_invalidate(overlay_layer);
}
static bool waypoint_current(const WaypointLoadJob& job){
    const auto sd=storage_stats();return job.token==waypoint_token.load()&&sd.accepting&&sd.media_generation==job.media&&
        job.epoch==vault::session_epoch()&&job.revision==waypoints::revision()&&job.source==maps::map_source_revision()&&tool_policy_enabled("tool:gps/waypoints");
}
static bool waypoint_load_work(const char*,const void* payload,size_t size){
    if(size!=sizeof(WaypointLoadJob))return false;const auto& job=*static_cast<const WaypointLoadJob*>(payload);
    waypoint_worker_token=job.token;
    if(!waypoint_current(job))return false;
    crash_mark(CrashLane::Storage,"tool:gps/map","Map waypoints","Load waypoint collections");
    bool ok=true;waypoints::Group* data=nullptr;unsigned visited=0;
    maps::sampling::Sampler<WaypointRender,WpSampleAccess> sampler(nullptr,0);bool sampler_ready=false;
    auto* rules=job.saved&&!job.history?static_cast<maps::LayerRules*>(storage_allocate(sizeof(maps::LayerRules))):nullptr;
    if(job.saved&&!job.history&&!rules)return false;
    if(rules){new(rules) maps::LayerRules{};maps::load_layer_rules(*rules);}
    auto append=[&](const char* group,bool live){
        if(!ok||!waypoint_current(job))return;
        if(!live&&job.live&&*job.active&&!strcmp(group,job.active))return;
        if(!live&&visited>=maps::sampling::source_limit){waypoint_staging_limited=true;return;}
        if(!live)++visited;
        if(!live&&rules){char path[maps::scope_path_capacity];if(!waypoints::path(group,path,sizeof(path))||!maps::layer_rule(*rules,path).enabled)return;}
        if(!data){data=waypoints::allocate();if(!data){ok=false;return;}}
        crash_stage(CrashLane::Storage,"Read waypoint group");
        auto result=waypoints::read(group,*data);
        if(result!=vault::Result::Ok){waypoint_staging_limited=true;CALLISTO_LOG(ToolId::Map,Warning,MapFileSkipped,0,uint8_t(result==vault::Result::Invalid?maps::FileIssue::InvalidData:maps::FileIssue::Unavailable));return;}
        if(job.history&&waypoint_current(job))++waypoint_staging_groups;
        if(data->count&&waypoint_current(job)){
            if(!waypoint_staging){waypoint_staging=static_cast<WaypointRender*>(tw_memory::allocate(MemoryOwner::Maps,gps_waypoint_visible_limit*sizeof(WaypointRender)));if(waypoint_staging)for(unsigned i=0;i<gps_waypoint_visible_limit;++i)new(waypoint_staging+i) WaypointRender{};}
            if(!waypoint_staging){ok=false;return;}
            if(!live&&!sampler_ready){sampler=maps::sampling::Sampler<WaypointRender,WpSampleAccess>(waypoint_staging+waypoint_staging_count,gps_waypoint_visible_limit-waypoint_staging_count);sampler_ready=true;}
            for(unsigned i=0;i<data->count;++i){const auto& p=data->points[i];WaypointRender dst{};strcpy(dst.name,p.name);dst.live=live;
                if(!maps::sampling::make(dst.point,p.lat,p.lon,p.utc,0,maps::sampling::Kind::Waypoint)){ok=false;break;}
                if(!live&&(i==0||i+1==data->count))dst.point.importance=255; // favor endpoints of each group
                if(live){if(waypoint_staging_count>=gps_waypoint_visible_limit){waypoint_staging_limited=true;break;}waypoint_staging[waypoint_staging_count++]=dst;}
                else if(!sampler.push(dst)){waypoint_staging_limited=true;break;}}
        }
    };
    if(job.live&&*job.active)append(job.active,true);
    if(job.saved&&ok){
        if(maps::collection_selected(job.scope,waypoint_group_root)){
            auto* list=waypoints::allocate_page();if(!list)ok=false;
            else{
                for(unsigned page=0;page<=1024&&ok&&waypoint_current(job);++page){
                    crash_stage(CrashLane::Storage,"List saved waypoint groups");
                    // The editor's virtual Default has no geometry until a
                    // committed or legacy file actually exists.
                    if(waypoints::list(page,*list,false)!=vault::Result::Ok){ok=false;break;}
                    for(unsigned i=0;i<list->count&&ok&&waypoint_current(job);++i)append(list->names[i],false);
                    if(!list->more)break;if(visited>=maps::sampling::source_limit){waypoint_staging_limited=true;break;}
                }
                waypoints::release_page(list);
            }
        }else for(unsigned i=0;i<maps::collection_count(job.scope)&&ok&&waypoint_current(job);++i){char group[waypoint_group_name_capacity];if(waypoints::from_path(maps::collection_path(job.scope,i),group,sizeof(group)))append(group,false);}
    }
    if(sampler_ready){unsigned n=sampler.finish();waypoint_staging_limited|=n<sampler.seen();waypoint_staging_count+=n;}
    waypoints::release(data);std::free(rules);return ok&&waypoint_current(job);
}
static void waypoint_load_complete(bool ok){
    ok=ok&&waypoint_worker_token==waypoint_token.load();
    if(!ok){free_waypoint_render(waypoint_staging);waypoint_staging_count=waypoint_staging_groups=0;waypoint_staging_limited=false;}
    waypoint_ok=ok;waypoint_done.store(true,std::memory_order_release);
}
static void update_waypoint_layer(){
    const auto sd=storage_stats();
    if(crash_maps_blocked()||!recovery_operation_allowed(RecoveryOperation::MapWaypoints)||((history_selection&&!history_waypoints())||(!history_waypoints()&&!show_waypoints&&!show_live_waypoints))||!tool_policy_enabled("tool:gps/waypoints")||!sd.accepting||power_screen_off()||power_screen_locked()){clear_waypoint_layer();return;}
    if(opening_map||scoped_metadata_wait)return;
    const char* active=waypoints::active();const auto epoch=vault::session_epoch(),revision=waypoints::revision(),source=maps::map_source_revision();
    const bool same=waypoint_epoch==epoch&&waypoint_media==sd.media_generation&&waypoint_revision==revision&&waypoint_source_revision==source;
    if(!same)clear_waypoint_layer();
    if(waypoint_pending){
        if(!waypoint_done.load(std::memory_order_acquire))return;
        if(same&&waypoint_ok&&waypoint_submitted==waypoint_token.load()){
            free_waypoint_render(waypoint_overlay);waypoint_overlay=waypoint_staging;waypoint_staging=nullptr;
            waypoint_count=waypoint_staging_count;waypoint_history_groups=waypoint_staging_groups;waypoint_limited=waypoint_staging_limited;waypoint_loaded=true;if(overlay_layer)lv_obj_invalidate(overlay_layer);
        }else waypoint_retry_at=millis()+1000;
        discard_waypoint_result();
    }
    if(waypoint_loaded&&same)return;
    if(waypoint_retry_at&&int32_t(millis()-waypoint_retry_at)<0)return;
    waypoint_epoch=epoch;waypoint_media=sd.media_generation;waypoint_revision=revision;waypoint_source_revision=source;
    auto* memory=storage_allocate(sizeof(WaypointLoadJob));if(!memory){waypoint_retry_at=millis()+1000;return;}
    auto* job=new(memory) WaypointLoadJob;job->history=history_waypoints();if(job->history)job->scope=*history_selection;else maps::load_scope(job->scope);
    std::snprintf(job->active,sizeof(job->active),"%s",active);job->saved=job->history||show_waypoints;job->live=!job->history&&show_live_waypoints;
    bool selected=false;if(job->saved)for(unsigned i=0;i<maps::collection_count(job->scope);++i)selected|=maps::in_folder(maps::collection_path(job->scope,i),waypoint_group_root);
    if(!selected&&(!job->live||!*job->active)){std::free(job);waypoint_loaded=true;return;}
    job->token=waypoint_token.load();job->epoch=epoch;job->media=sd.media_generation;job->revision=revision;job->source=source;
    waypoint_submitted=job->token;waypoint_pending=true;waypoint_done.store(false,std::memory_order_relaxed);
    if(!storage_submit_owned_completion("/maps/mapsdata/Waypoints",job,sizeof(*job),waypoint_load_work,sd.media_generation,waypoint_load_complete,StoragePriority::Background)){
        waypoint_pending=false;waypoint_retry_at=millis()+1000;
    }
}
static void clear_history_layer(){
    if(history_modal)map_modal_close();if(history_owned)car_history::cancel_view();history_owned=history_checked=history_drawn=history_sensitive=history_load_failed=false;history_retry=0;history_attempts=0;
    if(overlay_layer)lv_obj_invalidate(overlay_layer);
}
static void update_history_layer(){
    if(opening_map||!map_screen_is_active())return;
    const auto sd=storage_stats();const auto epoch=vault::session_epoch(),revision=car_history::revision(),source=maps::map_source_revision();
    if(!car_history_visible_layer()||!tool_policy_enabled("tool:gps/car")||!recovery_operation_allowed(RecoveryOperation::MapCarHistory)||crash_maps_blocked()||!sd.accepting||power_screen_locked()||power_screen_off()){
        if(history_checked||history_owned)clear_history_layer();return;
    }
    if(history_media!=sd.media_generation||history_epoch!=epoch||history_revision!=revision||history_source_revision!=source){clear_history_layer();history_media=sd.media_generation;history_epoch=epoch;history_revision=revision;history_source_revision=source;}
    if(history_owned){auto status=car_history::view_status();if(status==car_history::Status::Ready&&!history_drawn){history_drawn=true;const auto* view=car_history::view();history_sensitive=view&&view->count;if(overlay_layer)lv_obj_invalidate(overlay_layer);}return;}
    if(history_checked||(history_retry&&int32_t(millis()-history_retry)<0))return;
    bool selected=history_cars();
    if(selected)history_owned=car_history::request_view(history_selection,0,car_history::visible_limit,true,true);
    else {
        auto* mem=storage_allocate(sizeof(maps::Scope));if(!mem){history_retry=millis()+2000;if(++history_attempts>=3)history_checked=history_load_failed=true;return;}auto* scope=new(mem) maps::Scope;
        if(maps::load_scope(*scope))for(unsigned i=0;i<maps::collection_count(*scope);++i)selected|=maps::in_folder(maps::collection_path(*scope,i),maps::car_history_root);
        if(selected)history_owned=car_history::request_view(scope,0,car_history::visible_limit,true);
        std::free(scope);
    }
    history_checked=!selected||history_owned;if(!history_checked){history_retry=millis()+2000;if(++history_attempts>=3)history_checked=history_load_failed=true;}
}
static bool tap_history_point(int x,int y){
    if(!gps_origin||!history_owned||!history_drawn||!car_history_visible_layer()||power_screen_locked()||power_screen_off())return false;
    auto* v=car_history::view();if(!v)return false;unsigned best=v->count;double distance=100;
    maps::TrackViewport viewport({s_last_lat,s_last_lon},s_zoom,MAP_W,MAP_H);
    for(unsigned i=0;i<v->count;++i){const auto& e=v->entries[i];auto p=viewport.screen(e.map_point);double d=(p.x-x)*(p.x-x)+(p.y-y)*(p.y-y);if(d<distance){distance=d;best=i;}}
    if(best==v->count)return false;open_history_point(v->entries[best]);return true;
}
static void open_history_point(const car_history::Entry& e){
    modal_begin(maps::MenuPage::History,"CAR LOCATION HISTORY");history_modal=true;history_selected_point={e.lat,e.lon};history_selected_epoch=vault::session_epoch();history_selected_media=storage_stats().media_generation;char date[40];car_history::format_time(e,date,sizeof(date));modal_label(date);modal_label(e.source==car_history::Source::Gps?"GPS location":e.source==car_history::Source::MapCenter?"Map center":"Picked on map");if(e.name[0])modal_label(e.name);
    if(e.accuracy>=0){char accuracy[40];snprintf(accuracy,sizeof(accuracy),"GPS accuracy: %.1f m",e.accuracy);modal_label(accuracy);}
    modal_row("Navigate",[](lv_event_t*){if(history_selected_epoch!=vault::session_epoch()||history_selected_media!=storage_stats().media_generation||!tool_policy_enabled("tool:gps/car")||power_screen_locked()||power_screen_off()){map_modal_close();return;}auto point=history_selected_point;map_modal_close();set_target(point);});
    modal_row("Set as current car location",[](lv_event_t*){if(history_selected_epoch==vault::session_epoch()&&history_selected_media==storage_stats().media_generation&&tool_policy_enabled("tool:gps/car")&&!power_screen_locked()&&!power_screen_off()&&car_finder_restore(history_selected_point.lat,history_selected_point.lon)){map_modal_close();refresh(false);}else modal_label("Could not restore car location.");});

}
static void open_layers(){
    modal_begin(maps::MenuPage::Layers,"LAYERS");
    if(!recovery_operation_allowed(RecoveryOperation::MapIndex))modal_label("Basemap index paused in Diagnostics / Recovery Manager.");
    if(!recovery_operation_allowed(RecoveryOperation::MapWaypoints))modal_label("Waypoint layers paused in Diagnostics / Recovery Manager.");
    if(!recovery_operation_allowed(RecoveryOperation::MapCarHistory))modal_label("Car history paused in Diagnostics / Recovery Manager.");
    if(!recovery_operation_allowed(RecoveryOperation::MapOverlays))modal_label("Saved overlays paused in Diagnostics / Recovery Manager.");
    if(maps::overlay_recovery_paused())modal_label("Saved overlay scan paused in Diagnostics / Maps recovery.");
    if(waypoint_limited)modal_label("Waypoint display sampled or limited to 512 points.");
    if(const auto* scene=maps::overlay_scene();scene&&scene->sampled)modal_label("Saved tracks sampled for map display.");
    live_track_draft=show_live_track;tracks_draft=show_tracks;
    live_waypoints_draft=show_live_waypoints;waypoints_draft=show_waypoints;
    car_history_draft=show_car_history;live_car_draft=show_live_car;
    auto gps_choice=[](const char* name,bool& draft,uint32_t color){
        auto* b=layer_choice(map_modal,name,draft);
        lv_obj_set_style_text_color(lv_obj_get_child(b,0),lv_color_hex(color),0);
        lv_obj_add_event_cb(b,[](lv_event_t* e){
            auto& value=*static_cast<bool*>(lv_event_get_user_data(e));value=!value;
            paint_choice(static_cast<lv_obj_t*>(lv_event_get_target(e)),value);
        },LV_EVENT_CLICKED,&draft);return b;
    };
    const bool wp_enabled=tool_policy_enabled("tool:gps/waypoints"),car_enabled=tool_policy_enabled("tool:gps/car");
    if(history_selection)modal_label("Temporary history selection. Back returns to history; collections are unchanged.");
    else {
    modal_label("LIVE");
    if(wp_enabled)gps_choice("Live Waypoints",live_waypoints_draft,live_waypoint_color);
    if(car_enabled)gps_choice("Live Car Location",live_car_draft,live_car_color);
    live_track_choice=gps_choice("Live Tracker",live_track_draft,live_track_color);
    modal_label("SAVED");
    if(wp_enabled)gps_choice("Saved Waypoints",waypoints_draft,saved_waypoint_color);
    if(car_enabled)gps_choice("Car Location History",car_history_draft,car_history_color);
    gps_choice("Saved Tracker",tracks_draft,saved_track_color);
    if(car_enabled){
        if(history_load_failed)modal_label("Car history busy or unavailable. Toggle the layer or reopen Maps to retry.");
        if(history_owned){auto* v=car_history::view();if(v&&v->partial)modal_label("Some history files could not be read or scan limit reached.");if(v&&v->more)modal_label("Car history sampled to at most 512 locations.");if(car_history::view_status()==car_history::Status::Failed)modal_label("Could not read car history. Reopen Maps to retry.");}
        if(car_history::mutation_status()==car_history::Status::Failed)modal_label("Last car history update failed.");
    }
    }
    modal_label("OTHER LAYERS");
    update_live_track();
    vector_draft=maps::vector_groups();
    static const struct {const char* name;uint32_t bit;} groups[]={
        {"Water & Oceans",maps::Water},{"Landcover & Parks",maps::Land},
        {"Buildings",maps::Buildings},{"Boundaries",maps::Boundaries},
        {"Roads & Rail",maps::Roads},{"Street Names",maps::Streets},
        {"City & Place Names",maps::Places},{"Trails & Paths",maps::Trails},
        {"Points of Interest",maps::Points}
    };
    for(const auto& group:groups){
        auto* b=layer_choice(map_modal,group.name,(vector_draft&group.bit)!=0);
        lv_obj_add_event_cb(b,[](lv_event_t* e){
            const auto bit=uint32_t(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));
            vector_draft^=bit;
            paint_choice(static_cast<lv_obj_t*>(lv_event_get_target(e)),(vector_draft&bit)!=0);
        },LV_EVENT_CLICKED,reinterpret_cast<void*>(uintptr_t(group.bit)));
    }
    modal_label("Vector maps only. Street names start at zoom 12.");
    auto* apply=lv_button_create(modal_header);lv_obj_set_size(apply,172,54);lv_obj_align(apply,LV_ALIGN_BOTTOM_RIGHT,-5,-3);
    lv_obj_set_ext_click_area(apply,3);lv_obj_clear_flag(apply,lv_obj_flag_t(LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_GESTURE_BUBBLE));
    lv_obj_set_style_bg_color(apply,lv_color_hex(0x17634F),0);lv_obj_set_style_radius(apply,12,0);lv_obj_set_style_shadow_width(apply,0,0);
    auto* apply_label=lv_label_create(apply);lv_label_set_text(apply_label,"Apply layers");lv_obj_set_style_text_font(apply_label,&lv_font_montserrat_18,0);lv_obj_set_style_text_color(apply_label,lv_color_white(),0);lv_obj_center(apply_label);
    lv_obj_add_event_cb(apply,[](lv_event_t*){
        const bool vectors=vector_draft!=maps::vector_groups();
        bool saved=true;
        if(vectors){
            Preferences p;
            saved=p.begin("maps-ui",false)&&p.putUInt("vector-groups",vector_draft)==sizeof(uint32_t);
            p.end();
            if(saved)maps::set_vector_groups(vector_draft);
        }
        const bool vectors_saved=saved;
        if(live_track_draft!=show_live_track){
            Preferences p;
            const bool live_saved=p.begin("maps-ui",false)&&p.putBool("live-track",live_track_draft)==1;
            p.end();
            if(live_saved){show_live_track=live_track_draft;if(overlay_layer)lv_obj_invalidate(overlay_layer);}
            else {saved=false;modal_label("Could not save Live Tracker visibility.");}
        }
        if(waypoints_draft!=show_waypoints){
            Preferences p;const bool wp_saved=p.begin("maps-ui",false)&&p.putBool("waypoints",waypoints_draft)==1;p.end();
            if(wp_saved){show_waypoints=waypoints_draft;clear_waypoint_layer();update_waypoint_layer();}
            else{saved=false;modal_label("Could not save Saved Waypoints visibility.");}
        }
        if(live_waypoints_draft!=show_live_waypoints){
            Preferences p;const bool ok=p.begin("maps-ui",false)&&p.putBool("live-waypoints",live_waypoints_draft)==1;p.end();
            if(ok){show_live_waypoints=live_waypoints_draft;clear_waypoint_layer();update_waypoint_layer();}
            else {saved=false;modal_label("Could not save Live Waypoints visibility.");}
        }
        if(tracks_draft!=show_tracks){
            Preferences p;const bool ok=p.begin("maps-ui",false)&&p.putBool("tracks",tracks_draft)==1;p.end();
            if(ok){show_tracks=tracks_draft;if(overlay_layer)lv_obj_invalidate(overlay_layer);}
            else {saved=false;modal_label("Could not save Saved Tracker visibility.");}
        }
        if(live_car_draft!=show_live_car){Preferences p;const bool ok=p.begin("maps-ui",false)&&p.putBool("live-car",live_car_draft)==1;p.end();
            if(ok){show_live_car=live_car_draft;render_car(s_last_lat,s_last_lon);}
            else {saved=false;modal_label("Could not save Live Car Location visibility.");}}
        if(car_history_draft!=show_car_history){Preferences p;const bool ok=p.begin("maps-ui",false)&&p.putBool("car-history",car_history_draft)==1;p.end();
            if(ok){show_car_history=car_history_draft;clear_history_layer();update_history_layer();}
            else {saved=false;modal_label("Could not save Car Location History visibility.");}}
        if(saved)map_modal_close();
        else if(vectors)modal_label("Could not save all layer settings.");
        if(vectors&&vectors_saved){hide_tiles(false);refresh(true);}
    },LV_EVENT_CLICKED,nullptr);

}
static void open_map_menu(){
    modal_begin(maps::MenuPage::Main,"MAPS MENU");
    if(gps_origin){
        modal_row("Search",[](lv_event_t*){secondary_open(map_search_show);});
        modal_row("Destination",[](lv_event_t*){open_destination();});
        modal_row("Route",[](lv_event_t*){action_menu=menu_trail;map_modal_close();on_calculate(nullptr);});
    }
    modal_row("Layers",[](lv_event_t*){open_layers();});
    modal_row("Map Manager",[](lv_event_t*){secondary_open(map_manager_show);});
    modal_row("Map Settings",[](lv_event_t*){open_map_settings();});
}
static void open_coordinate_entry(){
    modal_begin(maps::MenuPage::Coordinates,"ENTER LATITUDE, LONGITUDE");
    auto* field=lv_textarea_create(map_modal);lv_obj_set_width(field,300);lv_textarea_set_one_line(field,true);lv_textarea_set_max_length(field,64);
    lv_textarea_set_placeholder_text(field,"35.0, -80.0");
    auto* keyboard=watch_keyboard_create(modal_shell,KeyboardProfile::Standard);
    lv_obj_add_event_cb(keyboard,[](lv_event_t* e){
        auto* field=static_cast<lv_obj_t*>(lv_event_get_user_data(e));const char* text=lv_textarea_get_text(field);
        double lat=0,lon=0;char extra=0;
        if(std::sscanf(text," %lf , %lf %c",&lat,&lon,&extra)!=2||!isfinite(lat)||!isfinite(lon)||fabs(lat)>90||fabs(lon)>180){lv_textarea_set_text(field,"");lv_textarea_set_placeholder_text(field,"Invalid coordinates; retry");return;}
        map_modal_close();set_target({lat,lon});
    },LV_EVENT_READY,field);
    lv_obj_add_event_cb(keyboard,[](lv_event_t*){modal_back();},LV_EVENT_CANCEL,nullptr);
    watch_keyboard_show(keyboard,field);
}
static void open_destination(){
    modal_begin(maps::MenuPage::Destination,"DESTINATION");
    if(has_target){
        modal_row("Direct navigation",[](lv_event_t*){map_modal_close();calculate_reset();route_reset();direct_suspended=false;refresh(true);});
        modal_row("Calculate route",[](lv_event_t*){action_menu=menu_trail;map_modal_close();on_calculate(nullptr);});
        if(tool_policy_enabled("tool:gps/savedplaces"))modal_row("Save destination",[](lv_event_t*){secondary_save(target.lat,target.lon);});
        modal_row("Clear destination",[](lv_event_t*){map_modal_close();cancel_navigation();});
        modal_label("Change destination");
    }
    modal_row("Search location",[](lv_event_t*){secondary_open(map_search_show);});
    if(tool_policy_enabled("tool:gps/savedplaces"))modal_row("Saved Places",[](lv_event_t*){secondary_open(saved_places_show_from_map);});
    modal_row("Personal search",[](lv_event_t*){secondary_open(map_search_show_personal);});
    modal_row("Pin map center",[](lv_event_t*){map_modal_close();set_target({s_last_lat,s_last_lon});});
    modal_row("Pick on map",[](lv_event_t*){action_menu=menu_trail;map_modal_close();pick_purpose=PickPurpose::Destination;picking=true;refresh(false);});
    modal_row("Enter coordinates",[](lv_event_t*){open_coordinate_entry();});
}
static void open_car_error(const char* message){
    modal_begin(maps::MenuPage::CarError,"CAR FINDER");modal_label(message);

}
static void save_car_at(map_geometry::Coordinate c,car_history::Source source,float accuracy){
    action_menu.clear();picking=false;pick_purpose=PickPurpose::Destination;map_modal_close();
    if(!tool_policy_enabled("tool:gps/car")||power_screen_locked()||power_screen_off()||!car_finder_save(c.lat,c.lon,source,accuracy)){
        refresh(false);open_car_error("Could not save car location to internal flash.");return;
    }
    history_save_pending=car_finder_history_queued();refresh(false);if(!history_save_pending)open_car_error("Car location saved. History not queued; check SD or retry later.");
}
static void open_car_actions(){
    modal_begin(maps::MenuPage::Car,"SAVE CAR LOCATION");
    modal_row("Current location",[](lv_event_t*){
        // Never store a stale fallback as the current parking position.
        if(!tool_policy_enabled("tool:gps/car")){open_car_error("Car Finder disabled.");return;}
        if(!gps_manager_has_fix()){map_gps_requested=true;gps_manager_acquire(GpsClient::Map);open_car_error("Waiting for a fresh GPS fix. Try again.");return;}
        auto fix=gps_manager_fix();save_car_at({fix.lat,fix.lon},fix.external?car_history::Source::ExternalGps:car_history::Source::Gps,fix.accuracy_valid?fix.accuracy_m:-1);
    });
    modal_row("Map center",[](lv_event_t*){save_car_at({s_last_lat,s_last_lon},car_history::Source::MapCenter);});
    modal_row("Pick on map",[](lv_event_t*){action_menu=menu_trail;map_modal_close();pick_purpose=PickPurpose::Car;picking=true;refresh(false);});

}
static map_geometry::Coordinate waypoint_save_location;
static char waypoint_group[waypoint_group_name_capacity];
static bool waypoint_letters=false,waypoint_repeat=false;
static unsigned waypoint_group_page=0;
static lv_obj_t* waypoint_field=nullptr;
static void open_waypoint_groups();
static void open_waypoint_name();
static void waypoint_error(const char* message){modal_label(message);}
static void waypoint_suggest(){auto* g=waypoints::allocate();if(!g){waypoint_error("Memory unavailable");return;}auto rc=waypoints::read(waypoint_group,*g);if(rc==vault::Result::Ok){char name[25];waypoints::suggest(*g,waypoint_letters,name);lv_textarea_set_text(waypoint_field,name);}else waypoint_error(vault::text(rc));waypoints::release(g);}
static void open_waypoint_name(){
    modal_begin(maps::MenuPage::WaypointName,"SAVE WAYPOINT");modal_label(waypoint_group);
    waypoint_field=lv_textarea_create(map_modal);lv_obj_set_width(waypoint_field,300);lv_textarea_set_one_line(waypoint_field,true);lv_textarea_set_max_length(waypoint_field,24);
    auto* g=waypoints::allocate();if(g){auto rc=waypoints::read(waypoint_group,*g);if(rc==vault::Result::Ok)waypoint_letters=g->letters;waypoints::release(g);}waypoint_suggest();
    modal_row("Auto Name",[](lv_event_t*){waypoint_suggest();});
    modal_row(waypoint_letters?"Naming: ABC":"Naming: 123",[](lv_event_t* e){waypoint_letters=!waypoint_letters;auto* l=lv_obj_get_child(static_cast<lv_obj_t*>(lv_event_get_target(e)),0);lv_label_set_text(l,waypoint_letters?"Naming: ABC":"Naming: 123");waypoint_suggest();});
    modal_row("Save",[](lv_event_t*){
        if(power_screen_locked()||power_screen_off()||!tool_policy_enabled("tool:gps/waypoints")){map_modal_close();return;}
        auto rc=waypoints::add(waypoint_group,lv_textarea_get_text(waypoint_field),waypoint_save_location.lat,waypoint_save_location.lon,waypoint_letters);
        if(rc!=vault::Result::Ok){waypoint_error(vault::text(rc));return;}
        waypoints::begin(waypoint_group,waypoint_repeat);show_live_waypoints=true;Preferences p;if(p.begin("maps-ui",false)){p.putBool("live-waypoints",true);p.end();}
        map_modal_close();clear_waypoint_layer();refresh(false);
    });

    auto* keyboard=watch_keyboard_create(modal_shell,KeyboardProfile::Standard);
    lv_obj_add_event_cb(waypoint_field,[](lv_event_t* e){watch_keyboard_show(static_cast<lv_obj_t*>(lv_event_get_user_data(e)),waypoint_field);},LV_EVENT_FOCUSED,keyboard);
    lv_obj_add_event_cb(keyboard,[](lv_event_t* e){watch_keyboard_hide(static_cast<lv_obj_t*>(lv_event_get_target(e)));},LV_EVENT_READY,nullptr);
    lv_obj_add_event_cb(keyboard,[](lv_event_t* e){watch_keyboard_hide(static_cast<lv_obj_t*>(lv_event_get_target(e)));},LV_EVENT_CANCEL,nullptr);
}
static void open_waypoint_session(){modal_begin(maps::MenuPage::WaypointSession,"WAYPOINT SESSION");modal_label(waypoint_group);modal_row("Keep adding to this group",[](lv_event_t*){waypoint_repeat=true;open_waypoint_name();});modal_row("Ask every time",[](lv_event_t*){waypoint_repeat=false;open_waypoint_name();});}
static void open_new_waypoint_group(){
    modal_begin(maps::MenuPage::NewWaypointGroup,"NEW WAYPOINT GROUP");waypoint_field=lv_textarea_create(map_modal);lv_obj_set_width(waypoint_field,300);lv_textarea_set_one_line(waypoint_field,true);lv_textarea_set_max_length(waypoint_field,63);
    modal_row("Auto Name",[](lv_event_t*){char generated[waypoint_group_name_capacity];char area[waypoint_group_name_capacity];maps::scope_region_name(waypoint_save_location.lat,waypoint_save_location.lon,storage_stats().media_generation,area,sizeof(area));waypoints::suggest_group(waypoint_save_location.lat,waypoint_save_location.lon,generated,area);lv_textarea_set_text(waypoint_field,generated);});
    modal_row("Save",[](lv_event_t*){char group[waypoint_group_name_capacity];snprintf(group,sizeof(group),"%s",lv_textarea_get_text(waypoint_field));auto rc=waypoints::create(group);if(rc!=vault::Result::Ok){waypoint_error(vault::text(rc));return;}strcpy(waypoint_group,group);menu_trail.back();open_waypoint_session();});

    auto* keyboard=watch_keyboard_create(modal_shell,KeyboardProfile::Standard);lv_obj_add_event_cb(waypoint_field,[](lv_event_t* e){watch_keyboard_show(static_cast<lv_obj_t*>(lv_event_get_user_data(e)),waypoint_field);},LV_EVENT_FOCUSED,keyboard);
    lv_obj_add_event_cb(keyboard,[](lv_event_t* e){watch_keyboard_hide(static_cast<lv_obj_t*>(lv_event_get_target(e)));},LV_EVENT_READY,nullptr);lv_obj_add_event_cb(keyboard,[](lv_event_t* e){watch_keyboard_hide(static_cast<lv_obj_t*>(lv_event_get_target(e)));},LV_EVENT_CANCEL,nullptr);
}
static void open_waypoint_groups(){
    modal_begin(maps::MenuPage::WaypointGroups,"SAVE WAYPOINT TO");modal_row("+ New group",[](lv_event_t*){open_new_waypoint_group();});
    auto* list=waypoints::allocate_page();
    const auto rc=list?waypoints::list(waypoint_group_page,*list):vault::Result::Limit;if(rc!=vault::Result::Ok)modal_label(vault::text(rc));
    if(rc==vault::Result::Ok)for(unsigned i=0;i<list->count;++i)modal_row(list->names[i],[](lv_event_t* e){auto* label=lv_obj_get_child(static_cast<lv_obj_t*>(lv_event_get_target(e)),0);snprintf(waypoint_group,sizeof(waypoint_group),"%s",lv_label_get_text(label));open_waypoint_session();});
    if(waypoint_group_page)modal_row("Previous page",[](lv_event_t*){--waypoint_group_page;open_waypoint_groups();});if(rc==vault::Result::Ok&&list->more)modal_row("Next page",[](lv_event_t*){++waypoint_group_page;open_waypoint_groups();});
    waypoints::release_page(list);

}
static void open_waypoint_save(map_geometry::Coordinate c){waypoint_save_location=c;if(waypoints::repeat()){strcpy(waypoint_group,waypoints::active());waypoint_repeat=true;open_waypoint_name();}else {waypoint_group_page=0;open_waypoint_groups();}}
static void open_location_actions(map_geometry::Coordinate c){
    location_action_point=c;
    char coords[64];std::snprintf(coords,sizeof(coords),"%.5f, %.5f",c.lat,c.lon);modal_begin(maps::MenuPage::Location,"MAP LOCATION",coords);
    modal_row("Set destination",[](lv_event_t*){map_modal_close();set_target(location_action_point);});
    if(tool_policy_enabled("tool:gps/savedplaces"))modal_row("Save place",[](lv_event_t*){secondary_save(location_action_point.lat,location_action_point.lon);});
    if(tool_policy_enabled("tool:gps/waypoints"))modal_row("Save waypoint",[](lv_event_t*){open_waypoint_save(location_action_point);});
    if(tool_policy_enabled("tool:gps/waypoints")&&*waypoints::active())modal_row("End live waypoints",[](lv_event_t*){bool ok=waypoints::select_saved(waypoints::active());waypoints::end();map_modal_close();clear_waypoint_layer();refresh(false);if(!ok){modal_begin(maps::MenuPage::Notice,"WAYPOINTS");modal_label("Group saved. Select it in Map Collections.");}});
    if(tool_policy_enabled("tool:gps/car")){
        if(car_finder_has())modal_row("Remove car location",[](lv_event_t*){
            if(!tool_policy_enabled("tool:gps/car")||!car_finder_clear()){open_car_error("Could not remove car location from internal flash.");return;}
            map_modal_close();refresh(false);
        });
        else modal_row("Save as car location",[](lv_event_t*){open_car_actions();});
    }
    if(tool_policy_enabled("tool:gps/track")){
        const auto t=track_logger_status();
        if(t.recording)modal_row("Stop live tracker",[](lv_event_t*){map_modal_close();gps_track_stop();refresh(false);});
        else if(!t.busy)modal_row("Start live tracker",[](lv_event_t*){
            map_modal_close();gps_track_start();refresh(false);
            if(!track_logger_status().recording){modal_begin(maps::MenuPage::Notice,"TRACK LOGGER");modal_label(track_logger_status().message);}
        });
        else modal_label("Track Logger is saving...");
    }
}
static void open_map_settings(){
    modal_begin(maps::MenuPage::Settings,"MAP SETTINGS");
    modal_row(smooth_gps_movement?"Smooth GPS movement: ON":"Smooth GPS movement: OFF",[](lv_event_t*){
        const bool saved=toggle_smooth_gps();
        if(saved)refresh(false);
        open_map_settings();
        if(!saved)modal_label("Could not save GPS movement setting.");
    });
    modal_row(show_zoom?"Zoom slider: ON":"Zoom slider: OFF",[](lv_event_t*){toggle_ui(show_zoom,"zoom");refresh(false);open_map_settings();});
    modal_row(show_coords?"Coordinates: ON":"Coordinates: OFF",[](lv_event_t*){toggle_ui(show_coords,"coords");refresh(false);open_map_settings();});
    modal_row(show_zoom_level?"Zoom level: ON":"Zoom level: OFF",[](lv_event_t*){toggle_ui(show_zoom_level,"level");refresh(false);open_map_settings();});
    if(has_region)modal_row("Go to map region",[](lv_event_t*){map_modal_close();on_region(nullptr);});
    modal_row(show_search?"Search bar: ON":"Search bar: OFF",[](lv_event_t*){toggle_ui(show_search,"search");refresh(false);open_map_settings();});
    modal_row(show_destination?"Destination icon: ON":"Destination icon: OFF",[](lv_event_t*){toggle_ui(show_destination,"dest");refresh(false);open_map_settings();});
    modal_row(show_recenter?"GPS recenter: ON":"GPS recenter: OFF",[](lv_event_t*){toggle_ui(show_recenter,"recenter");refresh(false);open_map_settings();});
    modal_row(double_tap?"Double tap zoom: ON":"Double tap zoom: OFF",[](lv_event_t*){toggle_ui(double_tap,"doubletap");open_map_settings();});
    modal_row(follow_on_open?"Follow GPS on open: ON":"Follow GPS on open: OFF",[](lv_event_t*){toggle_ui(follow_on_open,"follow");open_map_settings();});

}
static void restore_menu(maps::MenuTrail trail){
    menu_trail=trail;
    switch(menu_trail.current()){
        case maps::MenuPage::Main:open_map_menu();break;
        case maps::MenuPage::Location:open_location_actions(location_action_point);break;
        case maps::MenuPage::Layers:open_layers();break;
        case maps::MenuPage::Settings:open_map_settings();break;
        case maps::MenuPage::Destination:open_destination();break;
        case maps::MenuPage::Coordinates:open_coordinate_entry();break;
        case maps::MenuPage::Car:open_car_actions();break;
        case maps::MenuPage::WaypointGroups:open_waypoint_groups();break;
        case maps::MenuPage::NewWaypointGroup:open_new_waypoint_group();break;
        case maps::MenuPage::WaypointSession:open_waypoint_session();break;
        case maps::MenuPage::WaypointName:open_waypoint_name();break;
        default:map_modal_close();break;
    }
}
static void modal_back(){
    auto trail=menu_trail;trail.back();restore_menu(trail);
}
static void cancel_route_to_menu(){
    auto trail=action_menu;action_menu.clear();
    service_calculate_pending=false;if(maps::route_job_pending())discard_calculation=true;
    maps::route_job_cancel();calculate_close();refresh(true);restore_menu(trail);
}
void map_screen_create()
{
    if(map_screen)return;
    crash_mark(CrashLane::UI,"tool:gps/map","Map Viewer","Create Maps screen");
    load_auto_recalculate();load_map_ui();
    map_screen = owned_screen_create("tool:gps/map","Map Viewer");
    lv_obj_set_style_bg_color(map_screen, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_border_width(map_screen, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(map_screen, 0, LV_PART_MAIN);
    lv_obj_clear_flag(map_screen, LV_OBJ_FLAG_SCROLLABLE);

    // 3x3 tile images — empty until refresh() loads them.
    for (int i = 0; i < TILES; i++) {
        tile_imgs[i] = lv_image_create(map_screen);
        lv_obj_set_size(tile_imgs[i], TILE_PX, TILE_PX);
        lv_obj_add_flag(tile_imgs[i], LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(tile_imgs[i],LV_OBJ_FLAG_CLICKABLE);
    }

    overlay_layer=lv_obj_create(map_screen);lv_obj_remove_style_all(overlay_layer);lv_obj_set_size(overlay_layer,MAP_W,MAP_H);lv_obj_set_pos(overlay_layer,0,0);
    lv_obj_clear_flag(overlay_layer,lv_obj_flag_t(LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE));lv_obj_add_event_cb(overlay_layer,overlay_draw,LV_EVENT_DRAW_MAIN,nullptr);
    route_line=lv_line_create(map_screen);lv_obj_set_pos(route_line,0,0);lv_obj_set_size(route_line,MAP_W,MAP_H);
    lv_obj_set_style_line_color(route_line,lv_color_hex(0xFFDA45),0);lv_obj_set_style_line_width(route_line,3,0);
    lv_obj_clear_flag(route_line,LV_OBJ_FLAG_CLICKABLE);show_obj(route_line,false);
    crosshair=lv_line_create(map_screen);lv_line_set_points(crosshair,crosshair_points,5);lv_obj_set_size(crosshair,24,24);
    lv_obj_set_style_line_color(crosshair,lv_color_white(),0);lv_obj_set_style_line_width(crosshair,2,0);lv_obj_clear_flag(crosshair,LV_OBJ_FLAG_CLICKABLE);lv_obj_center(crosshair);
    pin_dot=lv_obj_create(map_screen);lv_obj_set_size(pin_dot,16,16);lv_obj_set_style_radius(pin_dot,LV_RADIUS_CIRCLE,0);
    lv_obj_set_style_bg_color(pin_dot,lv_color_hex(0xFFDA45),0);lv_obj_set_style_border_color(pin_dot,lv_color_black(),0);lv_obj_set_style_border_width(pin_dot,2,0);
    lv_obj_clear_flag(pin_dot,lv_obj_flag_t(LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE));
    pin_label=lv_label_create(map_screen);lv_label_set_text(pin_label,"TARGET");lv_obj_set_style_text_color(pin_label,lv_color_hex(0xFFDA45),0);
    lv_obj_set_style_text_font(pin_label,&lv_font_montserrat_14,0);lv_obj_set_style_bg_color(pin_label,lv_color_black(),0);lv_obj_set_style_bg_opa(pin_label,LV_OPA_80,0);
    show_obj(pin_dot,false);show_obj(pin_label,false);show_obj(crosshair,false);

    // Centre marker — sits exactly over the watch's GPS location.
    marker = lv_obj_create(map_screen);
    lv_obj_set_size(marker, 14, 14);
    lv_obj_set_style_radius(marker, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_bg_color(marker, lv_color_make(0xFF, 0x33, 0x33), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(marker, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(marker, lv_color_hex(0x401010), LV_PART_MAIN);
    lv_obj_set_style_border_width(marker, 1, LV_PART_MAIN);
    lv_obj_set_style_pad_all(marker, 0, LV_PART_MAIN);
    lv_obj_clear_flag(marker, lv_obj_flag_t(LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE));
    lv_obj_set_pos(marker,MAP_W/2-7,MAP_H/2-7);
    show_obj(marker,false);
    marker_age=lv_label_create(map_screen);
    lv_obj_set_width(marker_age,110);lv_label_set_text(marker_age,"");
    lv_obj_set_style_text_font(marker_age,&lv_font_montserrat_14,0);
    lv_obj_set_style_text_color(marker_age,lv_color_white(),0);
    lv_obj_set_style_bg_color(marker_age,lv_color_black(),0);
    lv_obj_set_style_bg_opa(marker_age,LV_OPA_70,0);
    lv_obj_clear_flag(marker_age,lv_obj_flag_t(LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE));show_obj(marker_age,false);
    motion_heading=lv_line_create(map_screen);
    lv_obj_set_size(motion_heading,32,32);
    lv_obj_set_style_line_color(motion_heading,lv_color_make(0xff,0x55,0x55),0);
    lv_obj_set_style_line_width(motion_heading,3,0);
    lv_obj_clear_flag(motion_heading,lv_obj_flag_t(LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE));
    show_obj(motion_heading,false);

    // Peer-node marker pool. Smaller (10x10) and blue so they're
    // visually distinct from the red GPS-centre marker. Labels are
    // 12-pt Montserrat white-on-translucent-black; positioned just
    // below the dot at refresh time. All hidden by default.
    for (int i = 0; i < MESH_MAX_NODES; i++) {
        node_dots[i] = lv_obj_create(map_screen);
        lv_obj_set_size(node_dots[i], 10, 10);
        lv_obj_set_style_radius(node_dots[i], LV_RADIUS_CIRCLE, LV_PART_MAIN);
        lv_obj_set_style_bg_color(node_dots[i], lv_color_black(), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(node_dots[i], LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_border_color(node_dots[i], lv_color_make(0x00, 0xFF, 0x00), LV_PART_MAIN);
        lv_obj_set_style_border_width(node_dots[i], 1, LV_PART_MAIN);
        lv_obj_set_style_pad_all(node_dots[i], 0, LV_PART_MAIN);
        lv_obj_clear_flag(node_dots[i], lv_obj_flag_t(LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE));
        lv_obj_add_flag(node_dots[i], LV_OBJ_FLAG_HIDDEN);

        node_labels[i] = lv_label_create(map_screen);
        lv_obj_set_style_text_color(node_labels[i], lv_color_make(0x00, 0xFF, 0x00), LV_PART_MAIN);
        lv_obj_set_style_text_font(node_labels[i], &lv_font_montserrat_14, LV_PART_MAIN);
        lv_obj_set_style_bg_color(node_labels[i], lv_color_black(), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(node_labels[i], LV_OPA_60, LV_PART_MAIN);
        lv_obj_set_style_pad_hor(node_labels[i], 3, LV_PART_MAIN);
        lv_obj_set_style_pad_ver(node_labels[i], 0, LV_PART_MAIN);
        lv_obj_set_style_radius(node_labels[i], 3, LV_PART_MAIN);
        lv_label_set_text(node_labels[i], "");
        lv_obj_add_flag(node_labels[i], LV_OBJ_FLAG_HIDDEN);
    }

    // Parked-car marker — cyan dot + "AUTO" label, distinct from the red GPS
    // marker and the green peer dots. Hidden until a car position is saved.
    car_dot = lv_obj_create(map_screen);
    lv_obj_set_size(car_dot, 14, 14);
    lv_obj_set_style_radius(car_dot, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_bg_color(car_dot, lv_color_hex(live_car_color), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(car_dot, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(car_dot, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_border_width(car_dot, 2, LV_PART_MAIN);
    lv_obj_set_style_pad_all(car_dot, 0, LV_PART_MAIN);
    lv_obj_clear_flag(car_dot, lv_obj_flag_t(LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE));
    lv_obj_add_flag(car_dot, LV_OBJ_FLAG_HIDDEN);

    car_label = lv_label_create(map_screen);
    lv_obj_set_style_text_color(car_label, lv_color_hex(live_car_color), LV_PART_MAIN);
    lv_obj_set_style_text_font(car_label, &lv_font_montserrat_14, LV_PART_MAIN);
    lv_obj_set_style_bg_color(car_label, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(car_label, LV_OPA_60, LV_PART_MAIN);
    lv_obj_set_style_pad_hor(car_label, 3, LV_PART_MAIN);
    lv_obj_set_style_pad_ver(car_label, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(car_label, 3, LV_PART_MAIN);
    lv_label_set_text(car_label, "CAR");
    lv_obj_add_flag(car_label, LV_OBJ_FLAG_HIDDEN);

    // Coordinate badge above Search; the separate GPS status stays below it.
    info_badge = lv_obj_create(map_screen);
    lv_obj_set_size(info_badge, 244, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(info_badge, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(info_badge, LV_OPA_40, LV_PART_MAIN);
    lv_obj_set_style_border_width(info_badge, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(info_badge, 6, LV_PART_MAIN);
    lv_obj_set_style_pad_hor(info_badge, 5, LV_PART_MAIN);
    lv_obj_set_style_pad_ver(info_badge, 2, LV_PART_MAIN);
    lv_obj_clear_flag(info_badge, lv_obj_flag_t(LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE));
    lv_obj_align(info_badge, LV_ALIGN_TOP_MID, 0, 8);

    info_label = lv_label_create(info_badge);
    lv_obj_set_style_text_color(info_label, lv_color_make(0x00, 0xFF, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(info_label, &lv_font_montserrat_14, LV_PART_MAIN);
    lv_obj_set_width(info_label,234);lv_label_set_long_mode(info_label,LV_LABEL_LONG_WRAP);lv_obj_set_style_text_align(info_label,LV_TEXT_ALIGN_CENTER,0);
    lv_label_set_text(info_label, "MAPS");
    lv_obj_align(info_label,LV_ALIGN_TOP_LEFT,0,0);

    gps_info_label=lv_label_create(map_screen);lv_obj_set_width(gps_info_label,250);lv_label_set_long_mode(gps_info_label,LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(gps_info_label,&lv_font_montserrat_14,0);lv_obj_set_style_text_color(gps_info_label,lv_color_hex(0x00FF00),0);
    lv_obj_set_style_text_align(gps_info_label,LV_TEXT_ALIGN_CENTER,0);lv_obj_set_style_bg_color(gps_info_label,lv_color_black(),0);lv_obj_set_style_bg_opa(gps_info_label,LV_OPA_40,0);
    lv_obj_set_style_radius(gps_info_label,6,0);lv_obj_set_style_pad_hor(gps_info_label,5,0);lv_obj_set_style_pad_ver(gps_info_label,3,0);
    lv_label_set_text(gps_info_label,"");lv_obj_align(gps_info_label,LV_ALIGN_TOP_MID,0,80);lv_obj_clear_flag(gps_info_label,LV_OBJ_FLAG_CLICKABLE);lv_obj_add_flag(gps_info_label,LV_OBJ_FLAG_HIDDEN);

    credit_label=lv_label_create(map_screen);
    lv_obj_set_width(credit_label,270);lv_label_set_long_mode(credit_label,LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_style_text_font(credit_label,&lv_font_montserrat_14,0);
    lv_obj_set_style_text_color(credit_label,lv_color_white(),0);
    lv_obj_set_style_bg_color(credit_label,lv_color_black(),0);lv_obj_set_style_bg_opa(credit_label,LV_OPA_80,0);
    lv_obj_align(credit_label,LV_ALIGN_CENTER,0,110);lv_obj_clear_flag(credit_label,LV_OBJ_FLAG_CLICKABLE);
    lv_label_set_text(credit_label,"");lv_obj_add_flag(credit_label,LV_OBJ_FLAG_HIDDEN);

    // Status overlay shown when there is no GPS fix.
    status_label = lv_label_create(map_screen);
    lv_obj_set_style_text_color(status_label, lv_color_make(0x00, 0xCC, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(status_label, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_label_set_text(status_label, "No GPS fix\n(enable GPS to centre the map)");
    lv_obj_set_style_text_align(status_label, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(status_label,lv_color_black(),0);lv_obj_set_style_bg_opa(status_label,LV_OPA_80,0);lv_obj_align(status_label,LV_ALIGN_CENTER,0,-70);

    nav_badge=lv_obj_create(map_screen);lv_obj_set_size(nav_badge,326,62);lv_obj_align(nav_badge,LV_ALIGN_TOP_MID,0,36);
    lv_obj_set_style_bg_color(nav_badge,lv_color_black(),0);lv_obj_set_style_bg_opa(nav_badge,LV_OPA_60,0);lv_obj_set_style_border_width(nav_badge,0,0);
    lv_obj_set_style_pad_all(nav_badge,3,0);lv_obj_clear_flag(nav_badge,lv_obj_flag_t(LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE));
    nav_label=lv_label_create(nav_badge);lv_obj_set_width(nav_label,320);lv_label_set_long_mode(nav_label,LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_color(nav_label,lv_color_hex(0xFFDA45),0);lv_obj_set_style_text_font(nav_label,&lv_font_montserrat_16,0);lv_obj_set_style_text_align(nav_label,LV_TEXT_ALIGN_CENTER,0);lv_obj_center(nav_label);
    nav_arrow=lv_line_create(nav_badge);lv_obj_set_size(nav_arrow,50,50);lv_obj_align(nav_arrow,LV_ALIGN_LEFT_MID,0,0);
    lv_obj_set_style_line_color(nav_arrow,lv_color_hex(0xFFDA45),0);lv_obj_set_style_line_width(nav_arrow,3,0);lv_obj_clear_flag(nav_arrow,LV_OBJ_FLAG_CLICKABLE);show_obj(nav_arrow,false);
    search_btn=floating_button(184,34,132,42,[](lv_event_t*){secondary_open(map_search_show);});icon_art(search_btn,MapIcon::Search,true);
    destination_btn=floating_button(324,38,42,42,[](lv_event_t*){open_destination();});icon_art(destination_btn,MapIcon::Destination);
    history_selection_badge=lv_label_create(map_screen);lv_obj_set_style_bg_color(history_selection_badge,lv_color_hex(0x071825),0);lv_obj_set_style_bg_opa(history_selection_badge,LV_OPA_80,0);lv_obj_set_style_text_color(history_selection_badge,lv_color_white(),0);lv_obj_set_style_text_font(history_selection_badge,&lv_font_montserrat_14,0);lv_obj_set_style_pad_all(history_selection_badge,6,0);lv_obj_set_style_radius(history_selection_badge,8,0);lv_obj_set_width(history_selection_badge,265);lv_label_set_long_mode(history_selection_badge,LV_LABEL_LONG_WRAP);lv_obj_set_pos(history_selection_badge,36,132);lv_obj_add_flag(history_selection_badge,LV_OBJ_FLAG_HIDDEN);
    layers_btn=floating_button(338,99,54,54,[](lv_event_t*){menu_trail.clear();open_layers();});lv_obj_set_ext_click_area(layers_btn,2);icon_art(layers_btn,MapIcon::Layers);
    playback_btn=floating_button(36,426,76,52,[](lv_event_t*){playback_start();});
    {auto* l=lv_label_create(playback_btn);lv_label_set_text(l,"Play");lv_obj_set_style_text_color(l,lv_color_white(),0);lv_obj_set_style_text_font(l,&lv_font_montserrat_18,0);lv_obj_center(l);}
    show_obj(playback_btn,false);
    playback_live_btn=floating_button(36,366,108,52,[](lv_event_t*){playback_start_live();});
    {auto* l=lv_label_create(playback_live_btn);lv_label_set_text(l,"Live play");lv_obj_set_style_text_color(l,lv_color_hex(live_track_color),0);lv_obj_set_style_text_font(l,&lv_font_montserrat_18,0);lv_obj_center(l);}
    show_obj(playback_live_btn,false);
    recentre_btn=floating_button(183,442,44,44,on_recentre);icon_art(recentre_btn,MapIcon::Recenter);
    menu_btn=floating_button(maps::menu_art::x,maps::menu_art::y,maps::menu_art::size,maps::menu_art::size,[](lv_event_t*){if(map_modal)map_modal_close();else open_map_menu();});
    icon_art(menu_btn,MapIcon::Menu);
    zoom_in_btn=floating_button(358,158,40,40,on_zoom_in);icon_art(zoom_in_btn,MapIcon::Plus);
    zoom_out_btn=floating_button(358,304,40,40,on_zoom_out);icon_art(zoom_out_btn,MapIcon::Minus);
    zoom_slider=lv_slider_create(map_screen);lv_obj_set_size(zoom_slider,8,90);lv_obj_set_pos(zoom_slider,374,206);
    lv_obj_set_style_bg_opa(zoom_slider,LV_OPA_30,0);lv_obj_set_style_bg_color(zoom_slider,lv_color_hex(0xB5DCE8),0);
    lv_obj_set_style_bg_color(zoom_slider,lv_color_hex(0x76D4EE),LV_PART_INDICATOR);
    lv_obj_set_style_pad_all(zoom_slider,7,LV_PART_KNOB);
    lv_obj_clear_flag(zoom_slider,LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(zoom_slider,[](lv_event_t*){
        int wanted=lv_slider_get_value(zoom_slider),best=s_zoom;int distance=100;
        for(int z=s_zoom_min;z<=s_zoom_max;++z)if((!zoom_levels||(zoom_levels&(1u<<z)))&&abs(z-wanted)<distance){best=z;distance=abs(z-wanted);}
        if(best!=s_zoom){s_zoom=best;refresh(true);}
    },LV_EVENT_RELEASED,nullptr);
    cancel_nav_btn=floating_button(210,104,104,42,[](lv_event_t*){
        if(!map_modal&&!calculate_panel&&!route_picker&&!picking)cancel_navigation();
    });
    lv_obj_set_style_bg_color(cancel_nav_btn,lv_color_hex(0x8C2831),0);
    lv_obj_set_style_bg_opa(cancel_nav_btn,LV_OPA_90,0);
    auto* cancel_text=lv_label_create(cancel_nav_btn);lv_label_set_text(cancel_text,"Cancel");lv_obj_center(cancel_text);
    route_nav_btn=floating_button(96,104,104,42,[](lv_event_t*){
        if(!map_modal&&!calculate_panel&&!route_picker&&has_target){tap_pending=false;on_calculate(nullptr);}
    });
    lv_obj_set_style_bg_opa(route_nav_btn,LV_OPA_90,0);
    auto* route_text=lv_label_create(route_nav_btn);lv_label_set_text(route_text,"Route");lv_obj_center(route_text);
    show_obj(cancel_nav_btn,false);show_obj(route_nav_btn,false);
    recalc_btn=floating_button(84,104,116,42,[](lv_event_t*){if(recalculate_pending)maps::route_job_cancel();else start_manual_recalculate();refresh(true);});
    auto* recalc_label=lv_label_create(recalc_btn);lv_label_set_text(recalc_label,"Recalc");lv_obj_center(recalc_label);
    show_obj(recalc_btn,false);show_obj(zoom_slider,false);
    lv_obj_align(credit_label,LV_ALIGN_BOTTOM_MID,0,-72);
    lv_obj_set_style_text_font(status_label,&lv_font_montserrat_14,0);lv_obj_set_width(status_label,290);lv_label_set_long_mode(status_label,LV_LABEL_LONG_WRAP);
    lv_obj_align(status_label,LV_ALIGN_CENTER,0,80);lv_obj_set_style_bg_opa(status_label,LV_OPA_40,0);
    lv_obj_add_event_cb(map_screen,[](lv_event_t*){dragged=false;drag_distance=drag_dx=drag_dy=0;pan_refresh_at=millis()-20;},LV_EVENT_PRESSED,nullptr);
    lv_obj_add_event_cb(map_screen,on_map_tap,LV_EVENT_SHORT_CLICKED,nullptr);
    lv_obj_add_event_cb(map_screen,[](lv_event_t*){if(pan_dirty)refresh(false);},LV_EVENT_RELEASED,nullptr);
    lv_obj_add_event_cb(map_screen,[](lv_event_t* e){
        if(playback_active()||!gps_origin||picking||dragged||map_modal||calculate_panel||route_picker)return;
        auto* in=lv_event_get_indev(e);if(!in)return;lv_point_t p;lv_indev_get_point(in,&p);tap_pending=false;
        open_location_actions(map_geometry::at_screen({double(p.x),double(p.y)},{s_last_lat,s_last_lon},s_zoom,MAP_W,MAP_H));
    },LV_EVENT_LONG_PRESSED,nullptr);
    lv_obj_add_event_cb(map_screen, on_gesture, LV_EVENT_GESTURE, NULL);
    lv_obj_add_event_cb(map_screen,[](lv_event_t*){
        playback_stop();
        if(secondary_launch){
            clear_history_layer();clear_waypoint_layer();map_modal_close();tap_pending=false;picking=false;service_calculate_pending=false;
            if(maps::route_job_pending()){maps::route_job_cancel();discard_calculation=true;}
            calculate_close();if(route_picker){lv_obj_delete(route_picker);route_picker=nullptr;}
            calculated_tick=last_guidance_ms=0;calculated_guidance=maps::CalculatedGuidance{};
            gps_manager_release(GpsClient::Map);hide_tiles();
        }else map_screen_stop();
    },LV_EVENT_SCREEN_UNLOAD_START,nullptr);
    // Press-and-drag panning runs alongside swipe-nav. Fast directional
    // flicks still fire LV_EVENT_GESTURE for nav; slow drags accumulate
    // in on_pan via the indev vector.
    lv_obj_add_event_cb(map_screen, on_pan, LV_EVENT_PRESSING, NULL);
    lv_timer_create(on_timer, 1000, NULL);
    lv_timer_create(on_tile_timer, 50, NULL);
}

static void show_map()
{
    playback_stop();opening_map=true;
    crash_mark(CrashLane::UI,"tool:gps/map","Map Viewer","Open Maps");
    if(!map_screen)map_screen_create();
    main_loop_request_lvgl_priority(12);
    crash_stage(CrashLane::UI,"Load map configuration");
    display_motion.reset();zoom_hint_until=0;tap_pending=false;
    hide_tiles();configure_sources();media_generation=storage_stats().media_generation;crash_stage(CrashLane::UI,"Discover map sources");detect_zooms();
    if (s_zoom < s_zoom_min) s_zoom = s_zoom_min;
    if (s_zoom > s_zoom_max) s_zoom = s_zoom_max;
    // Refresh from the central GPS snapshot/history even without a live fix.
    crash_stage(CrashLane::UI,"Initial map render");refresh(true);
    lv_scr_load(map_screen);opening_map=false;crash_stage(CrashLane::UI,"Ready");
}

bool map_screen_guidance_active(){
    if(!map_screen || !map_screen_is_active() || !gps_origin || picking ||
       service_view_only || !gps_manager_has_owner(GpsClient::Map) || !gps_manager_location_active())return false;
    if(calculated && calculated_active)return !calculated_guidance.guidance.arrived;
    if(selected_route>=0 && guidance)return !guidance->arrived;
    return has_target && !calculated && !direct_suspended && !direct_arrived;
}

bool map_screen_is_active()
{
    return map_screen&&lv_screen_active() == map_screen;
}

void map_screen_show_gps(){if(!tool_policy_enabled("tool:gps/map"))return;maps::resume_scope_index();crash_mark(CrashLane::UI,"tool:gps/map","Map Viewer","Create Maps screen");if(secondary_screen)map_screen_stop();service_clear();service_session=service_view_only=false;history_origin=false;observation_origin=false;gps_origin=true;map_gps_requested=true;picking=false;gps_manager_acquire(GpsClient::Map);if(!map_screen)map_screen_create();s_manual_pan=!follow_on_open&&s_last_zoom>=0;if(s_manual_pan){s_view_lat=s_last_lat;s_view_lon=s_last_lon;}show_map();}
bool map_screen_gps_back(){if(map_search_back())return true;if(saved_places_back())return true;if(map_manager_back())return true;if(!map_screen_is_active())return false;if(playback_active()){playback_stop();refresh(false);return true;}if(map_modal){modal_back();return true;}if(picking){auto trail=action_menu;action_menu.clear();picking=false;refresh(false);restore_menu(trail);return true;}if(calculate_panel){if(!maps::route_job_pending()&&!service_calculate_pending){if(calculate_edit){calculate_edit=false;calculate_render();return true;}if(routing_settings){routing_settings=false;calculate_render();return true;}if(named_manager){if(named_edit!=NamedEdit::None){named_edit=NamedEdit::None;calculate_render();return true;}if(named_selected[0]){named_selected[0]=0;calculate_render();return true;}named_clear();calculate_render();return true;}}cancel_route_to_menu();return true;}if(route_picker){close_trails_to_parent();return true;}if(service_session){
    auto caller=service_caller;service_session=service_view_only=false;
    if(service_epoch!=vault::session_epoch()){gps_tools_return();return true;}
    if(history_selection){
        if(!storage_stats().accepting||history_selection_media!=storage_stats().media_generation||!tool_policy_enabled(history_tool(caller))||power_screen_locked()||power_screen_off()){gps_tools_return();return true;}
        if(caller==maps::MapCaller::CarFinder)car_screen_history_return(*history_selection);
        else gps_navigation_history_return(caller==maps::MapCaller::TrackLogger,*history_selection);
        return true;
    }
    switch(caller){
        case maps::MapCaller::CarFinder:car_screen_show();break;
        case maps::MapCaller::Waypoints:gps_waypoints_show();break;
        case maps::MapCaller::TrackLogger:gps_track_show();break;
        case maps::MapCaller::SavedPlaces:saved_places_show();break;
        case maps::MapCaller::History:gps_history_screen_return();break;
        case maps::MapCaller::Observation:threat_radar_screen_show();break;
        case maps::MapCaller::Addon:
#ifdef TWATCH_ADDON_SDK
            if(addon_sdk_maps_return())break;
#endif
            gps_tools_return();break;
        default:gps_tools_return();break;
    }return true;
}if(history_origin){history_origin=false;gps_history_screen_return();return true;}if(observation_origin){observation_origin=false;threat_radar_screen_show();return true;}if(!gps_origin)return false;gps_tools_return();return true;}
void map_screen_stop(){
    playback_stop();release_track_frame();trails_from_route=false;secondary_menu.clear();action_menu.clear();display_motion.reset();history_save_pending=false;clear_history_layer();clear_waypoint_layer();has_target=direct_arrived=false;map_gps_requested=false;secondary_screen=nullptr;secondary_launch=false;map_modal_close();tap_pending=false;if(route_picker){lv_obj_delete(route_picker);route_picker=nullptr;}service_clear();calculate_reset();route_reset();maps::overlay_cancel();overlay_requested=false;hide_tiles();maps::source_release_configuration();maps::release_scope_index();picking=false;gps_manager_release(GpsClient::Map);}
void map_screen_focus(double lat, double lon)
{
    if(!tool_policy_enabled("tool:gps/map")||!isfinite(lat)||!isfinite(lon)||fabs(lat)>90||fabs(lon)>180)return;secondary_menu.clear();action_menu.clear();secondary_screen=nullptr;calculate_reset();route_reset();service_view_only=false;history_origin=false;observation_origin=false;gps_origin=true;picking=false;direct_suspended=false;direct_arrived=false;has_target=true;target={lat,lon};gps_manager_acquire(GpsClient::Map);
    if (!map_screen) map_screen_create();
    main_loop_request_lvgl_priority(12);
    hide_tiles();configure_sources();media_generation=storage_stats().media_generation;detect_zooms();
    // Finding a parked car needs street-level detail, not a country view:
    // jump straight to the closest zoom the SD actually has tiles for.
    s_zoom = s_zoom_max;
    if (s_zoom < s_zoom_min) s_zoom = s_zoom_min;
    // Pin the view to the requested point (the parked car) instead of GPS.
    s_manual_pan = true;
    s_view_lat   = lat;
    s_view_lon   = lon;
    refresh(true);
    lv_scr_load(map_screen);
}

void map_screen_observation(double lat,double lon){
    if(!tool_policy_enabled("tool:gps/map")||!isfinite(lat)||!isfinite(lon)||fabs(lat)>90||fabs(lon)>180)return;
    service_session=service_view_only=false;history_origin=false;observation_origin=true;observation_point={lat,lon};gps_origin=false;picking=false;
    if(!map_screen)map_screen_create();
    main_loop_request_lvgl_priority(12);
    hide_tiles();configure_sources();media_generation=storage_stats().media_generation;detect_zooms();
    s_zoom=s_zoom_max;s_manual_pan=true;s_view_lat=lat;s_view_lon=lon;
    refresh(true);lv_scr_load(map_screen);
}

void map_screen_history(double lat,double lon){
    service_session=service_view_only=false;
    if(!tool_policy_enabled("tool:gps/map")||!isfinite(lat)||!isfinite(lon)||fabs(lat)>90||fabs(lon)>180)return;
    map_screen_focus(lat,lon);history_origin=true;
}

void map_screen_secondary_rebind(){if(secondary_screen&&!power_screen_locked()&&!power_screen_off())secondary_screen=lv_screen_active();}
void map_screen_secondary_return_to_search(){
    if(secondary_valid()&&map_search_resume()){map_screen_secondary_rebind();return;}
    map_screen_manager_return(false);
}
void map_screen_manager_return(bool applied,bool basemap_changed){
    if(applied){clear_history_layer();clear_waypoint_layer();load_map_ui();}
    bool resume=secondary_valid();auto trail=secondary_menu;secondary_menu.clear();secondary_screen=nullptr;
    if(!resume){map_screen_stop();has_target=false;}
    if(gps_origin||map_gps_requested)gps_manager_acquire(GpsClient::Map);
    if(applied||!resume){route_reset();maps::overlay_cancel();overlay_requested=false;}
    // Reopening the viewer is not a collection change.
    if(applied&&basemap_changed)maps::invalidate_scope_index();
    show_map();if(resume)restore_menu(trail);
}

maps::MapServiceStatus maps::maps_open(const MapLaunchRequest& q){
    if(!valid_map_launch(q))return MapServiceStatus::Invalid;
    if(!tool_policy_enabled("tool:gps/map")||power_screen_locked()||power_screen_off()||power_shutting_down())return MapServiceStatus::Denied;
    if(route_job_pending()||(service_session&&service_caller==MapCaller::Addon&&q.caller!=MapCaller::Addon))return MapServiceStatus::Busy;
    service_clear();calculate_reset();route_reset();
    if(q.intent==MapIntent::Open){has_target=false;map_screen_show_gps();}
    else{
        auto c=route_coordinate(q.location);
        if(q.intent==MapIntent::Navigate)map_screen_focus(c.lat,c.lon);
        else{
            gps_manager_release(GpsClient::Map);gps_origin=false;history_origin=false;observation_origin=true;
            observation_point=c;has_target=false;picking=false;service_view_only=true;
            s_manual_pan=true;s_view_lat=c.lat;s_view_lon=c.lon;
            show_map();
        }
    }
    service_session=true;service_caller=q.caller;service_epoch=vault::session_epoch();
    return MapServiceStatus::Ready;
}

maps::MapServiceStatus maps::maps_open_history(MapCaller caller,const Scope& selection){
    if(!valid_history_selection(caller,selection))return MapServiceStatus::Invalid;
    const auto sd=storage_stats();if(!sd.accepting)return MapServiceStatus::Unavailable;
    if(!tool_policy_enabled(history_tool(caller)))return MapServiceStatus::Denied;
    auto* copy=static_cast<Scope*>(storage_allocate(sizeof(Scope)));if(!copy)return MapServiceStatus::Unavailable;new(copy) Scope(selection);
    MapLaunchRequest q;q.caller=caller;auto status=maps_open(q);if(status!=MapServiceStatus::Ready){std::free(copy);return status;}
    history_selection=copy;history_selection_media=sd.media_generation;history_fit_pending=true;
    route_reset();maps::overlay_cancel();overlay_requested=false;overlay_retry_at=0;clear_waypoint_layer();clear_history_layer();
    refresh(true);return status;
}

maps::MapServiceStatus maps::maps_present(const MapLaunchRequest& q,const MapPresentation& p){
    if(!valid_map_launch(q)||!valid_map_presentation(p))return MapServiceStatus::Invalid;
    auto* markers=p.marker_count?static_cast<MapServiceMarker*>(storage_allocate(p.marker_count*sizeof(MapServiceMarker)<1024?1024:p.marker_count*sizeof(MapServiceMarker))):nullptr;
    auto* line=p.line_count?static_cast<RoutePoint*>(storage_allocate(p.line_count*sizeof(RoutePoint)<1024?1024:p.line_count*sizeof(RoutePoint))):nullptr;
    if((p.marker_count&&!markers)||(p.line_count&&!line)){std::free(markers);std::free(line);return MapServiceStatus::Unavailable;}
    for(unsigned i=0;i<p.marker_count;++i)new(markers+i) MapServiceMarker(p.markers[i]);
    for(unsigned i=0;i<p.line_count;++i)new(line+i) RoutePoint(p.line[i]);
    auto status=maps_open(q);
    if(status!=MapServiceStatus::Ready){std::free(markers);std::free(line);return status;}
    service_markers=markers;service_line=line;service_marker_count=p.marker_count;service_line_count=p.line_count;
    if(overlay_layer)lv_obj_invalidate(overlay_layer);
    return MapServiceStatus::Ready;
}

maps::MapServiceStatus maps::maps_navigate(const MapNavigationRequest& q){
    if(!valid_map_navigation(q))return MapServiceStatus::Invalid;
    auto status=maps_open(q.launch);if(status!=MapServiceStatus::Ready)return status;
    calculate_profile=q.profile;calculate_avoid=q.avoid_highways;calculate_trails=q.prefer_trails;
    if(q.mode==MapNavigationMode::CalculateOffline){
        service_calculate_pending=true;service_calculate_started=millis();
        calculate_engine=0;calculate_fallback=false;
        on_calculate(nullptr);
    }
    return MapServiceStatus::Ready;
}

bool map_screen_addon_session(){return service_session&&service_caller==maps::MapCaller::Addon&&service_epoch==vault::session_epoch();}

void maps::map_profile_current(MapProfileConfig& c){
    c.engine=calculate_engine;c.travel=uint8_t(calculate_profile);c.avoid=calculate_avoid;c.trails=calculate_trails;c.fallback=calculate_fallback;c.auto_recalc=auto_recalculate;
    c.zoom=show_zoom;c.coords=show_coords;c.level=show_zoom_level;c.search=show_search;c.dest=show_destination;c.recenter=show_recenter;c.doubletap=double_tap;c.follow=follow_on_open;
    std::snprintf(c.graph,sizeof(c.graph),"%s",calculate_graph);
}

bool map_screen_car_history_visible(){return map_screen_is_active()&&(history_cars()||history_modal||(history_owned&&history_sensitive&&car_history_visible_layer()));}
