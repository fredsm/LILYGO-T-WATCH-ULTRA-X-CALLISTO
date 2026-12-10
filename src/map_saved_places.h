#pragma once
#include "map_route.h"
namespace maps {
constexpr unsigned saved_place_limit=500;
constexpr char saved_places_root[]="/maps/savedplaces";
constexpr char saved_places_path[]="/maps/savedplaces/places.db";
constexpr char saved_places_backup[]="/maps/savedplaces/places.bak";
enum class LocationSource:uint8_t {Saved,Waypoint,History,Car,Map,Imported,Online,Coordinate};
struct GeographicLocation {
    RoutePoint point{};
    uint32_t id=0;
    LocationSource source=LocationSource::Coordinate;
    char name[64]{};
};
struct SavedPlace {
    uint32_t id=0;
    int32_t lat_e7=0,lon_e7=0;
    uint32_t created=0,modified=0;
    int32_t altitude_cm=0;
    uint32_t accuracy_cm=0;
    uint8_t favorite=0,has_altitude=0;
    char name[64]{},address[160]{},category[32]{},tags[96]{},notes[192]{};
};
struct SavedPlaces {
    uint32_t revision=0,next_id=1;
    unsigned count=0;
    SavedPlace items[saved_place_limit]{};
};
enum class PlacesStatus:uint8_t {Ready,Empty,Recovered,Unavailable,Corrupt,Conflict,Invalid,Limit,Io};
bool valid_saved_place(const SavedPlace&);
GeographicLocation saved_location(const SavedPlace&);
SavedPlaces* allocate_saved_places(); // PSRAM; caller frees
const SavedPlace* find_saved_place(const SavedPlaces&,uint32_t id);
PlacesStatus put_saved_place(SavedPlaces&,SavedPlace&); // id=0 inserts; updates preserve creation/id
bool remove_saved_place(SavedPlaces&,uint32_t id);
// Storage worker only, caller holds StorageAccess. Do not write after a
// failed load. Revision check prevents stale snapshots overwriting newer ones.
PlacesStatus load_saved_places(SavedPlaces&);
PlacesStatus save_saved_places(SavedPlaces&);
// ASCII case-insensitive substring search; exact name and favorites first.
// Returns IDs, not pointers into a mutable snapshot.
unsigned search_saved_places(const SavedPlaces&,const char* query,uint32_t* ids,unsigned capacity);
}
