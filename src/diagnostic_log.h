#pragma once
#include "shortcut_registry.h"
#include <stdint.h>
#include <stddef.h>

namespace diaglog {
enum class Level : uint8_t { Off, Fatal, Error, Warning, Info, Debug, Inherit };
// Append only. No caller-provided strings or arbitrary payloads in the journal.
enum class Event : uint8_t {
    Launch, StorageJob, StorageCancelled, SdOperation, PanelRequest, Tile,
    InvalidTile, GpsClaim, ModeChanged, VaultLocked, Stall, TileRejected, ScreenLoaded, AbnormalBoot,
    InitWatch, InitPanel, InitBoot, InitRemount, InitFormat, InitMaps, InitSubmit, InitWorker,
    InitBusy, InitGuard, InitAllocation, InitRejected, InitCancelled, InitComplete, InitFailed,
    FolderExists, FolderCreated, FolderConflict, FolderCreateFailed, FolderVerifyFailed,
    SdSingleWrite, SdMultiWrite, SdTestOpen, SdTestWrite, SdTestRead, SdTestCleanup,
    // FatFs FRESULT 1..19 in order. Keep the journal IDs stable.
    MkDisk, MkInternal, MkNotReady, MkNoFile, MkNoPath, MkName, MkDenied, MkExists,
    MkObject, MkProtected, MkDrive, MkDisabled, MkFilesystem, MkAborted, MkTimeout,
    MkLocked, MkMemory, MkHandles, MkParameter,
    PanelReceive, PanelReceiveFailed, PanelQueue, PanelWrite, PanelSync,
    PanelCheckpoint, PanelWriteFailed, PanelRecovered, PanelIdle, PanelResumed,
    MapIndex, MapLookup, MapRead, MapInflate, MapRender, MapParent, MapSampleFailed,
    MapFirstVisible, MapViewport, MapRouteReady, MapRouteLimit, MapRouteInvalid, MapRouteMissing,
    MapDecodeFailed, MapTileMissing, MapTileRetry, MapGapRecheck, MapFileSkipped, Count
};
constexpr unsigned Storage=TOOL_CATALOG_COUNT, Tools=Storage+1, Addons=Tools+1, Sources=Addons+1, Global=Sources;
constexpr unsigned Capacity=128, Retained=12;
struct Record {
    uint32_t seq, session, ms, duration;
    // Previously a little-endian uint16_t source. Old entries have folder ID zero.
    uint8_t source, detail_id; // folder ID, write response or map zoom + 1 by event
    Level level;
    Event event;
};
static_assert(Sources<=256 && sizeof(Record)==20,"Preserve compact journal layout");
struct Status {
    uint32_t session, overwritten, dropped;
    unsigned count;
    bool ready, dirty, failed;
};
void init();
void service();
void persistence_unavailable();
const char* name(unsigned source);
const char* level_name(Level level);
const char* message(Event event);
const char* describe(const Record& row,char* text,size_t size);
Level setting(unsigned source);
bool configure(unsigned source, Level level);
bool enabled(unsigned source, Level level);
void write(unsigned source, Level level, Event event, uint32_t duration=0,uint8_t detail_id=0);
Status status();
// Copy newest first. Zero cursor starts at the newest record.
unsigned read(Record* out,unsigned limit,uint32_t before=0,unsigned source=Global,Level through=Level::Debug);
}
#define CALLISTO_LOG(source, severity, eventCode, ...) do { \
    const unsigned diagSource_ = static_cast<unsigned>(source); \
    if (diaglog::enabled(diagSource_,diaglog::Level::severity)) \
        diaglog::write(diagSource_,diaglog::Level::severity,diaglog::Event::eventCode, ##__VA_ARGS__); \
} while (0)
