#include "gps_history.h"
#include "gps_manager.h"
#include "gps_service.h"
#include <LilyGoLib.h>
#include <Preferences.h>
namespace {
GpsHistoryData data;
GpsHistoryPolicy policy;
bool loaded=false,healthy=true,suppress_session=false;
uint32_t checked=0,last_attempt=0;
bool attempted=false;
struct Checkpoint {uint32_t version=2;uint8_t enabled=1,count=0,reserved[2]{};GpsHistoryRecord record{};};
static_assert(sizeof(Checkpoint)==56,"Compact last-known GPS checkpoint");
bool save(const GpsHistoryData& next){
    Preferences p;if(!p.begin("gps-history",false)){healthy=false;return false;}
    Checkpoint checkpoint;checkpoint.enabled=next.enabled;checkpoint.count=next.count?1:0;if(checkpoint.count)checkpoint.record=next.records[0];
    const bool ok=p.putBytes("state",&checkpoint,sizeof(checkpoint))==sizeof(checkpoint);
    p.end();healthy=ok;if(ok)data=next;return ok;
}
void load(){
    if(loaded)return;loaded=true;
    Preferences p;if(!p.begin("gps-history",false)){healthy=false;data.enabled=0;return;}
    if(p.isKey("state")){
        if(p.getBytesLength("state")==sizeof(Checkpoint)){
            Checkpoint c;bool ok=p.getBytes("state",&c,sizeof(c))==sizeof(c)&&c.version==2&&c.enabled<=1&&c.count<=1&&(!c.count||gps_history_record_valid(c.record));
            p.end();if(ok){data.enabled=c.enabled;data.count=c.count;if(c.count)data.records[0]=c.record;}else{healthy=false;data.enabled=0;}return;
        }
        GpsHistoryData read;
        bool ok=p.getBytesLength("state")==sizeof(read)&&p.getBytes("state",&read,sizeof(read))==sizeof(read)&&
            read.version==1&&read.enabled<=1&&read.count<=10;
        for(unsigned i=0;ok&&i<read.count;++i)ok=gps_history_record_valid(read.records[i])&&(!i||read.records[i].utc<read.records[i-1].utc);
        if(ok){
            data=read;
            // Expose only the newest legacy checkpoint; next successful
            // normal save replaces the older records in flash.
            if(data.count>1){data.count=1;for(unsigned i=1;i<10;++i)data.records[i]=GpsHistoryRecord{};}
            p.end();save(data);return; // atomic replacement; failed write retains legacy checkpoint
        }else{healthy=false;data.enabled=0;}
    }
    p.end();
}
int64_t utc_seconds(int y,int m,int d,int h,int min,int sec){
    if(y<2020||y>2099||m<1||m>12||d<1||h<0||h>23||min<0||min>59||sec<0||sec>59)return 0;
    const int days[]={31,28,31,30,31,30,31,31,30,31,30,31};
    if(d>days[m-1]+(m==2&&y%4==0))return 0;
    int64_t total=0;for(int i=1970;i<y;++i)total+=365+(i%4==0&&(i%100!=0||i%400==0));
    for(int i=1;i<m;++i)total+=days[i-1]+(i==2&&y%4==0);
    return ((total+d-1)*24+h)*3600+min*60+sec;
}
template<class T> bool fresh(const T& x){return x.isValid()&&x.age()<5000;}
}
const GpsHistoryData& gps_history_data(){load();return data;}
const char* gps_history_status(){load();return healthy?(data.enabled?"Enabled":"Disabled"):"Storage error";}
bool gps_history_last(GpsHistoryRecord& out){load();if(!data.enabled||!data.count)return false;out=data.records[0];return true;}
bool gps_history_set_enabled(bool enabled){
    load();auto next=data;next.enabled=enabled;
    if(!enabled){next.count=0;for(auto& r:next.records)r=GpsHistoryRecord{};}
    if(!save(next))return false;suppress_session=false;policy.begin();return true;
}
bool gps_history_clear(){
    load();auto next=data;next.count=0;for(auto& r:next.records)r=GpsHistoryRecord{};
    if(!save(next))return false;suppress_session=true;return true;
}
void gps_history_begin(){load();suppress_session=false;policy.begin();}
void gps_history_tick(bool shutdown){
    load();if(suppress_session||!data.enabled||(!shutdown&&!gps_manager_powered()))return;
    const uint32_t now=millis();
    if(!shutdown&&uint32_t(now-checked)<1000)return;checked=now;
    if(attempted&&uint32_t(now-last_attempt)<60000)return;
    const auto f=shutdown?gps_snapshot():gps_manager_internal_fix();
    if(!f.navigation_ready(now)||!fresh(instance.gps.date)||!fresh(instance.gps.time))return;
#ifndef TWATCH_SIMULATOR
    // Require a receiver-reported valid fix and acceptable geometry. GSA
    // fix dimension is optional; reject known 2D/no-fix, not missing GSA.
    if(!f.receiver_fix_known||!f.receiver_quality||(f.fix_type&&f.fix_type!=3)||!f.hdop_valid||f.hdop<=0||f.hdop>5)return;
#endif
    GpsHistoryRecord r;r.lat=f.lat;r.lon=f.lon;r.satellites=uint16_t(f.satellites);r.fix_type=f.fix_type;
    r.utc=utc_seconds(instance.gps.date.year(),instance.gps.date.month(),instance.gps.date.day(),instance.gps.time.hour(),instance.gps.time.minute(),instance.gps.time.second());
    if(f.altitude_valid&&isfinite(f.altitude_m)){r.flags|=HistoryAltitude;r.altitude=f.altitude_m;}
    if(f.speed_valid&&isfinite(f.speed_kmph)){r.flags|=HistorySpeed;r.speed=f.speed_kmph;}
    if(f.course_valid&&isfinite(f.course_deg)){r.flags|=HistoryCourse;r.course=f.course_deg;}
    if(f.hdop_valid){r.flags|=HistoryHdop;r.hdop=f.hdop;}
    if(f.accuracy_valid){r.flags|=HistoryAccuracy;r.accuracy=f.accuracy_m;}
    GpsHistoryData next;
    if(policy.propose(data,r,now,shutdown,next)){
        attempted=true;last_attempt=now;
        if(save(next)){attempted=false;policy.committed(now);}
    }
}
