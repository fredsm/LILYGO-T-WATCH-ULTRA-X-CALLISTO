#pragma once
#include "gps_snapshot.h"
#include "gps_map_marker.h"

// UI task. Explicitly configured external navigation fixes are distinct from watch fixes.
// A phone supplies a temporary view centre, never a synthetic GPS snapshot.
namespace location {
enum class Source : uint8_t { None, Watch, Recent, History, Panel, Ble, External };
struct Position {
    Source source=Source::None;
    double lat=0,lon=0;
    uint64_t age_ms=gps_display::unknown_age;
    float accuracy_m=0;
    Position()=default;
    Position(Source s,double latitude,double longitude,uint64_t age,float accuracy)
        : source(s),lat(latitude),lon(longitude),age_ms(age),accuracy_m(accuracy){}
    bool phone() const {return source==Source::Panel || source==Source::Ble;}
};
struct MapMarker {Position position;gps_display::MarkerStyle style=gps_display::MarkerStyle::Hidden;};
struct PhoneHint {
    double lat=0,lon=0;
    uint32_t accuracy_m=0,age_ms=0;
    PhoneHint()=default;
    PhoneHint(double latitude,double longitude,uint32_t accuracy,uint32_t age)
        : lat(latitude),lon(longitude),accuracy_m(accuracy),age_ms(age){}
};
constexpr uint32_t hint_lifetime=60000;
Position for_map(const GpsSnapshot& watch,uint32_t now,bool allow_phone,MapMarker* marker=nullptr);
bool weather_reusable(const GpsSnapshot& previous,uint32_t now);
bool from_panel(const PhoneHint& hint);
// Caller is an authenticated, explicitly opted-in companion transport.
bool from_ble(uint32_t session,const PhoneHint& hint);
void clear(Source source);
void tick();
}
