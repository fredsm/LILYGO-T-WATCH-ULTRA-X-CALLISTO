#pragma once
#include <stdint.h>
#include <cstring>

// One-based IDs are stored in Diagnostics. Append only, parents before children.
// The legacy /map root signals installed media and must not be auto-created.
namespace sd_folders {
constexpr const char* paths[]={
    "/Settings","/Layouts","/Addons","/AddonData","/Screenshots","/Recordings",
    "/Meshtastic","/Meshtastic/Messages","/Meshtastic/Nodes","/Wardrive",
    "/Pager","/PingSweeps","/AirTag","/Skimmers","/EvilTwin",
    "/BLE","/Flock","/Flipper","/meta","/frantic",
    "/pwn","/Panel","/Backups","/IDWallet","/IDWallet/cards","/IDWallet/import",
    "/maps","/maps/mapsdata","/maps/index","/maps/index/routing","/maps/index/search",
    "/maps/cache","/maps/savedplaces","/maps/routes","/maps/inbox",
    "/maps/savedplaces/import","/maps/savedplaces/export","/maps/mapsdata/Tracks","/maps/mapsdata/Waypoints","/maps/mapsdata/car_location_history","/GPS",
    "/nfc","/nfc/profiles","/nfc/snapshots","/nfc/snapshots/before","/nfc/snapshots/after","/nfc/imports","/nfc/exports"
};
constexpr unsigned count=sizeof(paths)/sizeof(*paths);
static_assert(count<=255,"Folder IDs must fit in one byte");
inline const char* path(unsigned id){return id && id<=count?paths[id-1]:"";}
inline bool is_maps(const char* dir){return !std::strcmp(dir,"/maps")||!std::strncmp(dir,"/maps/",6);}
struct Counts { unsigned created=0,existing=0,failed=0; };
struct Report {
    Counts total,maps;
    uint8_t first_failed=0;
    const char* reason=""; // static diagnostic text only
};
}
