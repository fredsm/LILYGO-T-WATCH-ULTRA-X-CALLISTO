#pragma once
#include "vault_manager.h"
#include <cstdint>
constexpr unsigned gps_waypoint_limit=128;
constexpr unsigned gps_waypoint_visible_limit=512;
constexpr unsigned waypoint_group_name_capacity=64;
constexpr char waypoint_group_root[]="/maps/mapsdata/Waypoints";
// UTC seconds, zero means unavailable (including version 1 groups). Uses the
// alignment gap before the coordinates where available.
struct GpsWaypoint {char name[25]{};uint32_t utc=0;double lat=0,lon=0;};
namespace waypoints {
using Result=vault::Result;
struct Group {GpsWaypoint points[gps_waypoint_limit];unsigned count=0,next_number=1,next_letter=1;bool letters=false;};
struct Page {char names[12][waypoint_group_name_capacity]{};unsigned count=0;bool more=false;};
Group* allocate();
void release(Group*);
Page* allocate_page();
void release_page(Page*);
bool valid_name(const char*);
bool path(const char* group,char* out,size_t capacity);
bool from_path(const char* path,char* out,size_t capacity);
// The standalone editor offers a virtual Default; map rendering only needs
// groups with a committed file, recoverable backup or legacy dataset.
Result list(unsigned page,Page&,bool include_virtual_default=true);
Result read(const char* group,Group&);
Result create(const char* group);
Result add(const char* group,const char* name,double lat,double lon,bool letters);
Result remove(const char* group,unsigned index);
Result rename_group(const char* group,const char* replacement);
Result delete_group(const char* group);
void suggest(const Group&,bool letters,char (&out)[25]);
void suggest_group(double lat,double lon,char (&out)[waypoint_group_name_capacity],const char* area=nullptr);
uint32_t revision();
// UI only. Editing is not a GPS lease and data is saved before the session changes.
const char* active();
bool repeat();
void begin(const char* group,bool repeat);
void end();
bool select_saved(const char* group);
}
