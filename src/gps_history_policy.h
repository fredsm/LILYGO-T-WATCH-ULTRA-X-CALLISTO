#pragma once
#include <stdint.h>
#include <math.h>
struct GpsHistoryRecord {
    double lat=0,lon=0;
    int64_t utc=0;
    float altitude=0,speed=0,course=0,hdop=0,accuracy=0;
    uint16_t satellites=0;
    uint8_t fix_type=0,flags=0;
};
enum : uint8_t { HistoryAltitude=1,HistorySpeed=2,HistoryCourse=4,HistoryHdop=8,HistoryAccuracy=16 };
struct GpsHistoryData {
    uint32_t version=1;
    uint8_t enabled=1,count=0;
    uint8_t reserved[2]{};
    GpsHistoryRecord records[10]{};
};
inline bool gps_history_record_valid(const GpsHistoryRecord& r){
    return isfinite(r.lat)&&isfinite(r.lon)&&fabs(r.lat)<=90&&fabs(r.lon)<=180&&r.satellites>=4&&r.utc>=1577836800LL&&r.utc<4102444800LL;
}
inline double gps_history_distance(const GpsHistoryRecord& a,const GpsHistoryRecord& b){
    constexpr double rad=0.017453292519943295;
    const double p=(b.lat-a.lat)*rad,q=(b.lon-a.lon)*rad;
    double h=sin(p/2)*sin(p/2)+cos(a.lat*rad)*cos(b.lat*rad)*sin(q/2)*sin(q/2);
    if(h>1)h=1;if(h<0)h=0;return 12742000*asin(sqrt(h));
}
struct GpsHistoryPolicy {
    bool session_saved=false,written=false;
    uint32_t last_write=0;
    void begin(){session_saved=false;}
    bool propose(const GpsHistoryData& old,const GpsHistoryRecord& r,uint32_t now,bool shutdown,GpsHistoryData& next)const{
        if(!old.enabled||old.count>10||!gps_history_record_valid(r))return false;
        const auto& previous=old.records[0];
        if(old.count&&r.utc<=previous.utc)return false;
        const bool moved=!old.count||gps_history_distance(previous,r)>=100;
        const bool interval=!written||uint32_t(now-last_write)>=60000;
        const bool refresh=old.count&&r.utc-previous.utc>=300;
        if(!shutdown&&session_saved&&(!interval||(!moved&&!refresh)))return false;
        if(shutdown&&old.count&&!moved&&!refresh&&session_saved&&gps_history_distance(previous,r)<10)return false;
        // Keep the persisted last-known checkpoint, not a movement history.
        // Retain the existing on-flash layout for safe migration.
        next=old;next.count=1;
        for(unsigned i=1;i<10;++i)next.records[i]=GpsHistoryRecord{};
        next.records[0]=r;return true;
    }
    void committed(uint32_t now){written=true;session_saved=true;last_write=now;}
};
