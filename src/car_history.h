#pragma once
#include "map_scope.h"
#include "vault_manager.h"
#include "map_sampling.h"
#include <stdint.h>
namespace car_history {
constexpr unsigned visible_limit=512;
constexpr unsigned filename_capacity=24;
enum class Source:uint8_t { Gps,MapCenter,MapPick,ExternalGps };
struct Entry {
    double lat=0,lon=0;
    maps::sampling::Point map_point{}; // derived projection and UTC, never persisted
    int64_t time=0; // UTC seconds; zero means clock unavailable
    float accuracy=-1;
    uint32_t id=0;
    Source source=Source::Gps;
    char file[filename_capacity]{},name[25]{},date[9]{}; // derived local mm/dd/yy, never persisted
};
enum class Status:uint8_t { Idle,Pending,Ready,Failed,Unavailable,More };
struct View {Entry* entries=nullptr;unsigned count=0,files_loaded=0;bool more=false,partial=false;};
bool valid_path(const char*);
vault::Result inspect_file(const char* path);
// Worker-only directory scan; optional cooperative cancellation.
bool list_folders(unsigned page,maps::FolderPage&,bool (*keep_going)(void*)=nullptr,void* context=nullptr);
// UI-only submission. SD jobs own their payload; completion never touches LVGL.
bool record(double lat,double lon,Source source,float accuracy=-1,const char* name=nullptr);
bool erase(const Entry&);
bool clear_all();
Status mutation_status();
uint32_t revision();
// One history view per active GPS screen. nullptr scope = standalone history.
// Map sampling is opt-in and does not change standalone history pagination.
bool request_view(const maps::Scope* scope,unsigned offset,unsigned limit,bool sample_for_map=false,bool temporary_selection=false);
void cancel_view();
Status view_status();
const View* view(); // UI-only borrow; invalid on cancel/new request
void format_time(const Entry&,char* out,size_t capacity);
}
