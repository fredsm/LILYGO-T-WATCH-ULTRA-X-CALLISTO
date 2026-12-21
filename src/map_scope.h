#pragma once
#include <cstddef>
#include <cstdint>
namespace maps {
constexpr size_t scope_path_capacity=192;
constexpr unsigned additional_limit=7, scoped_limit=128, folder_page_limit=24;
enum class BasemapPreference:uint8_t {Vector,Raster,VectorOnly,RasterOnly,None,Hybrid};
enum class OverlapPreference:uint8_t {Priority,Primary,Coverage};
enum class LayerKind:uint8_t {Archive,GPX,GeoJSON,KML,WaypointGroup,CarHistory,Unknown,NativeTrack};
enum class FileIssue:uint8_t {None,UnknownFormat,InvalidData,Unavailable,WrongLocation,Unsupported};
const char* file_issue_name(FileIssue issue);
struct Scope {
    uint8_t version=1,count=0;
    BasemapPreference basemap=BasemapPreference::Vector;
    OverlapPreference overlap=OverlapPreference::Priority;
    char primary[scope_path_capacity]="/map";
    char additional[additional_limit][scope_path_capacity]{};
};
enum class SourceRole:uint8_t {Auto,Base,VectorOverlay,RasterOverlay};
struct LayerRule {char path[scope_path_capacity]{};uint8_t priority=0;bool enabled=true;
    SourceRole role=SourceRole::Auto;uint8_t group=0,opacity=100,order=0,min_zoom=0,max_zoom=18;
};
const char* source_role_name(SourceRole role);
SourceRole effective_role(SourceRole role,uint8_t tile_type);
bool default_layer_rule(const LayerRule& rule);
struct LayerRules {uint8_t version=2,count=0;LayerRule items[scoped_limit];};
// Atomic combined settings record; legacy independent keys remain readable.
bool load_map_settings(Scope& scope,LayerRules& rules);
bool save_map_settings(const Scope& scope,const LayerRules& rules);
// Compact, atomic collection-only update; preserves file rules and providers.
bool save_map_collections(const Scope& scope);
constexpr unsigned profile_limit=4;
constexpr size_t profile_name_capacity=32;
bool load_map_profile(unsigned slot,char* name,Scope& scope,LayerRules& rules);
bool save_map_profile(unsigned slot,const char* name,const Scope& scope,const LayerRules& rules);
bool map_profile_name(unsigned slot,char* name,size_t capacity);
bool delete_map_profile(unsigned slot);
bool load_layer_rules(LayerRules& rules);
bool save_layer_rules(const LayerRules& rules);
LayerRule layer_rule(const LayerRules& rules,const char* path);
bool set_layer_rule(LayerRules& rules,const LayerRule& rule);
struct ScopedLayer {char path[scope_path_capacity]{};LayerKind kind=LayerKind::Archive;bool primary=false;uint8_t tile_type=0;FileIssue issue=FileIssue::None;};
struct ScopedCatalog {ScopedLayer layers[scoped_limit];unsigned count=0;bool truncated=false,missing=false;};
struct FolderPage {char names[folder_page_limit][80]{};unsigned count=0;bool more=false;bool files[folder_page_limit]{};};
constexpr char map_data_root[]="/maps/mapsdata";
constexpr char car_history_root[]="/maps/mapsdata/car_location_history";
constexpr char track_data_root[]="/maps/mapsdata/Tracks";
constexpr char legacy_map_root[]="/map";
constexpr char map_index_root[]="/maps/index";
constexpr char map_inbox_root[]="/maps/inbox";
constexpr char map_cache_root[]="/maps/cache";
bool map_data_path(const char* path);
// Storage writers signal only. The Maps UI consumes changes when visible.
void notify_map_change(const char* path);
bool consume_map_change();
uint32_t map_source_revision();
bool map_inbox_path(const char* path);
const char* map_folder_root(const char* path);
bool valid_folder(const char* path);
// A full /map-relative archive path, including .pmtiles.
bool valid_archive_path(const char* path);
// Content-validated ordinary archives may have other suffixes. Split/archive
// management operations still require the canonical .pmtiles path.
bool valid_archive_read_path(const char* path);
bool in_folder(const char* path,const char* folder);
bool valid_scope(const Scope& scope);
// Version 2 reuses the exact persisted layout. All nonempty paths are peers;
// an empty primary with zero additional entries is a valid empty selection.
constexpr unsigned collection_limit=additional_limit+1;
unsigned collection_count(const Scope& scope);
const char* collection_path(const Scope& scope,unsigned index);
bool collection_selected(const Scope& scope,const char* path);
// Recursive selection, with recorded GPS collections explicitly opt-in.
bool collection_covers(const Scope& scope,const char* path);
bool collection_path_covers(const char* selection,const char* path);
bool set_collection(Scope& scope,const char* path,bool enabled);
void clear_collections(Scope& scope);
// Remove only selections inside a collection root; no file operations.
bool remove_collections_under(Scope& scope,const char* root);
// Flash-only recovery, accessible without opening Maps or mounting SD.
bool recover_map_collections(bool all,bool waypoint_groups=false);
// A missing setting is reported explicitly; the viewer starts with no collections.
bool load_scope(Scope& scope);
bool save_scope(const Scope& scope);
// Worker only, caller holds StorageAccess. Root paths include /map.
bool list_folders(const char* folder,unsigned page,FolderPage& out);
using IndexContinue = bool (*)();
// Confirmed absent selections set out.missing but still return success; an
// unreadable path or cancelled scan is not a complete catalog.
bool scan_scope(const Scope& scope,ScopedCatalog& out,bool inspect_headers=true,IndexContinue keep_going=nullptr);
// Manager-only listing; includes logical secure waypoint/history files without
// feeding them into the basemap library or generic geometry parser.
bool scan_managed_collections(const Scope& scope,ScopedCatalog& out);
}
