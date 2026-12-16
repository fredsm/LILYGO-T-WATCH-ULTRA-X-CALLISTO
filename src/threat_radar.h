#pragma once
#include <stdint.h>
#include <stdbool.h>

// Local, session-scoped receiver-location correlation. Repeated observations
// over distance and time are indicators, not proof of following; mobile
// hotspots, passengers, rotating addresses and wide coverage affect results.
// Which detector surfaced the device.
enum TrCategory {
    TR_CAT_AIRTAG = 0,
    TR_CAT_FLIPPER,
    TR_CAT_SKIMMER,
    TR_CAT_FLOCK,
    TR_CAT_EVILTWIN,
    TR_CAT_VEHICLE,        // ambient BLE/WiFi promoted by counter-tail (a car)
    TR_CAT_DEVICE,
    TR_CAT_COUNT
};

// Strength of the receiver-location correlation.
enum TrLevel {
    TR_LVL_NONE = 0,   // seen, but not co-moving (one spot / you were idle)
    TR_LVL_POSSIBLE,   // re-seen at a couple of spread-out waypoints
    TR_LVL_LIKELY,     // sustained co-movement over distance + time
    TR_LVL_CONFIRMED   // sustained indicator, not confirmation of intent
};

// Main task only. Observations are accepted only between begin/end calls.
void threatradar_begin(bool alerts, const char* history_path);
void threatradar_end();
void threatradar_survey_observe(const uint8_t* mac, char radio, int8_t rssi,
                               uint8_t category, double lat, double lon, uint32_t now);
bool threatradar_bg_tick_ready();
void threatradar_bg_tick();

// --- read API for the screen + home-screen badge (main/LVGL task only) ------

// Snapshot of one ranked threat for the list UI / map pin.
struct TrThreat {
    uint8_t  mac[6];
    char     radio;       // W = WiFi, L = BLE
    uint8_t  category;     // TrCategory
    uint8_t  level;        // TrLevel
    uint8_t  waypoints;    // distinct >=TR_WP_MIN_M-apart spots it re-appeared at
    uint16_t span_m;       // distance between its extreme waypoints (m, capped)
    uint16_t span_min;     // minutes between first and last sighting
    int8_t   best_rssi;    // strongest (closest) RSSI seen — proximity hint
    bool     active;       // seen within the staleness window
    bool     community;    // legacy wire-format field; always false
    bool     familiar;     // legacy wire-format field; always false
    float    first_lat;    // where it was first picked up — the map pin
    float    first_lon;
    char     first_time[6];// "HH:MM" first seen
};

// Number of indicators (includes stale results after survey end).
int  threatradar_threat_count();
// Highest level among active contacts — drives badge colour / banner.
int  threatradar_top_level();

// Fills up to `max` threats sorted by (level, span) desc. Returns the count.
int  threatradar_get_threats(TrThreat *out, int max);

// Edge-triggered alert: returns true (and fills `out`) once when a contact
// first crosses into TR_LVL_LIKELY. Consuming it clears the edge so the screen
// can flash the banner exactly once.
bool threatradar_take_alert(TrThreat *out);

// Wipe the whole contact store — start of a new trip / panic clear.
void threatradar_reset();

// Display helpers.
const char *threatradar_category_name(uint8_t category);
const char *threatradar_level_name(uint8_t level);
