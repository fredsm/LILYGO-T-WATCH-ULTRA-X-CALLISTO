#include "car_finder.h"
#include <LilyGoLib.h>
#include <SD.h>
#include <Preferences.h>
#include "tool_policy.h"
#include "storage_manager.h"
#include <math.h>
#include <stdio.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

namespace {
constexpr char kCarPath[]="/car.txt";
struct Active {uint32_t version=1;uint32_t present=0;double lat=0,lon=0;};
Active active;bool loaded=false,history_queued=false;
bool valid_coordinate(double lat,double lon){return isfinite(lat)&&isfinite(lon)&&fabs(lat)<=90&&fabs(lon)<=180;}
bool persist(const Active& value){Preferences p;if(!p.begin("car-location",false))return false;
    bool ok=p.putBytes("active",&value,sizeof(value))==sizeof(value);p.end();if(ok){active=value;loaded=true;}return ok;}
void load_once(){
    if(loaded)return;Preferences p;
    if(p.begin("car-location",true)){
        if(p.isKey("active")){Active candidate;bool ok=p.getBytesLength("active")==sizeof(candidate)&&p.getBytes("active",&candidate,sizeof(candidate))==sizeof(candidate)&&candidate.version==1&&candidate.present<=1&&valid_coordinate(candidate.lat,candidate.lon);p.end();if(ok){active=candidate;loaded=true;}return;}
        p.end();
    }
    StorageAccess access;if(!access||!instance.isCardReady())return;
    if(!SD.exists(kCarPath)){loaded=true;return;}
    auto f=SD.open(kCarPath,FILE_READ);if(!f)return;char buf[64];size_t n=0;
    while(f.available()&&n<sizeof(buf)-1){int c=f.read();if(c<0||c=='\n')break;if(c!='\r')buf[n++]=char(c);}buf[n]=0;f.close();
    double lat,lon;char extra;if(sscanf(buf,"%lf,%lf%c",&lat,&lon,&extra)==2&&valid_coordinate(lat,lon)){Active candidate;candidate.present=1;candidate.lat=lat;candidate.lon=lon;if(!persist(candidate)){active=candidate;}}
}
}
bool car_finder_restore(double lat,double lon){if(!tool_policy_enabled("tool:gps/car")||!valid_coordinate(lat,lon))return false;Active value;value.present=1;value.lat=lat;value.lon=lon;return persist(value);}
bool car_finder_save(double lat,double lon,car_history::Source source,float accuracy){history_queued=false;if(!car_finder_restore(lat,lon))return false;history_queued=car_history::record(lat,lon,source,accuracy);return true;}
bool car_finder_history_queued(){return history_queued;}
bool car_finder_clear(){if(!tool_policy_enabled("tool:gps/car"))return false;return persist(Active{});}
bool car_finder_has(){load_once();return active.present!=0;}
bool car_finder_get(double* lat,double* lon){load_once();if(!active.present)return false;if(lat)*lat=active.lat;if(lon)*lon=active.lon;return true;}

double geo_distance_m(double lat1, double lon1, double lat2, double lon2)
{
    const double R = 6371000.0;
    double p1 = lat1 * M_PI / 180.0, p2 = lat2 * M_PI / 180.0;
    double dp = (lat2 - lat1) * M_PI / 180.0;
    double dl = (lon2 - lon1) * M_PI / 180.0;
    double a = sin(dp / 2) * sin(dp / 2) + cos(p1) * cos(p2) * sin(dl / 2) * sin(dl / 2);
    return 2.0 * R * asin(fmin(1.0, sqrt(a)));
}

double geo_bearing_deg(double lat1, double lon1, double lat2, double lon2)
{
    double p1 = lat1 * M_PI / 180.0, p2 = lat2 * M_PI / 180.0;
    double dl = (lon2 - lon1) * M_PI / 180.0;
    double y = sin(dl) * cos(p2);
    double x = cos(p1) * sin(p2) - sin(p1) * cos(p2) * cos(dl);
    double b = atan2(y, x) * 180.0 / M_PI;
    if (b < 0) b += 360.0;
    return b;
}
