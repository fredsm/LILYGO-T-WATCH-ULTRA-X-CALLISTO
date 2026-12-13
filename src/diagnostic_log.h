#pragma once
#include "shortcut_registry.h"
#include <stdint.h>

namespace diaglog {
enum class Level : uint8_t { Off, Fatal, Error, Warning, Info, Debug, Inherit };
// Append only. No caller-provided strings or arbitrary payloads in the journal.
enum class Event : uint8_t {
    Launch, StorageJob, StorageCancelled, SdOperation, PanelRequest, Tile,
    InvalidTile, GpsClaim, ModeChanged, VaultLocked, Stall, TileRejected, ScreenLoaded, AbnormalBoot, Count
};
constexpr unsigned Storage=TOOL_CATALOG_COUNT, Tools=Storage+1, Addons=Tools+1, Sources=Addons+1, Global=Sources;
constexpr unsigned Capacity=128, Retained=12;
struct Record {
    uint32_t seq, session, ms, duration;
    uint16_t source;
    Level level;
    Event event;
};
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
Level setting(unsigned source);
bool configure(unsigned source, Level level);
bool enabled(unsigned source, Level level);
void write(unsigned source, Level level, Event event, uint32_t duration=0);
Status status();
// Copy newest first. Zero cursor starts at the newest record.
unsigned read(Record* out,unsigned limit,uint32_t before=0,unsigned source=Global,Level through=Level::Debug);
}
#define CALLISTO_LOG(source, severity, eventCode, ...) do { \
    const unsigned diagSource_ = static_cast<unsigned>(source); \
    if (diaglog::enabled(diagSource_,diaglog::Level::severity)) \
        diaglog::write(diagSource_,diaglog::Level::severity,diaglog::Event::eventCode, ##__VA_ARGS__); \
} while (0)
