#include "car_finder.h"
#include <LilyGoLib.h>
#include <SD.h>
#include "storage_manager.h"
#include <math.h>
#include <stdio.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static const char *kCarPath = "/car.txt";

// RAM cache of the persisted waypoint. s_loaded stays false until the SD is
// ready AND we've actually read (or confirmed absent) the file, so a save/get
// issued before the card mounts retries on the next call rather than caching a
// bogus "nothing saved".
static bool   s_loaded = false;
static bool   s_has    = false;
static double s_lat    = 0;
static double s_lon    = 0;
static uint32_t s_generation=0;
static bool valid_coordinate(double lat,double lon){return isfinite(lat)&&isfinite(lon)&&fabs(lat)<=90&&fabs(lon)<=180;}
static void check_media(){
    const auto media=storage_stats();
    if(s_generation!=media.media_generation){s_generation=media.media_generation;s_loaded=s_has=false;s_lat=s_lon=0;}
}

static void load_once()
{
    check_media();
    if (s_loaded) return;
    StorageAccess sd_access;
    if (!sd_access) { return; }
    if (!instance.isCardReady()) return;    // try again once the card is up
    s_loaded = true;s_has=false;

    if (!SD.exists(kCarPath)) { s_has = false; return; }
    File f = SD.open(kCarPath, FILE_READ);
    if (!f) { s_loaded = false; return; }   // transient — retry next call
    char buf[64]; size_t n = 0;
    while (f.available() && n < sizeof(buf) - 1) {
        int c = f.read();
        if (c < 0 || c == '\n') break;
        if (c == '\r') continue;
        buf[n++] = (char)c;
    }
    buf[n] = '\0';
    f.close();
    double la, lo;
    if (sscanf(buf, "%lf,%lf", &la, &lo) == 2 && valid_coordinate(la,lo)) { s_lat = la; s_lon = lo; s_has = true; }
}

bool car_finder_save(double lat, double lon)
{
    if(!valid_coordinate(lat,lon))return false;
    check_media();
    StorageAccess sd_access;
    if (!sd_access || !instance.isCardReady()) return false;
    char data[64];const int n=snprintf(data,sizeof(data),"%.7f,%.7f\n",lat,lon);
    if(n<=0||size_t(n)>=sizeof(data))return false;
    File f=SD.open(kCarPath,FILE_WRITE);
    if(!f)return false;
    const bool ok=f.write(reinterpret_cast<const uint8_t*>(data),size_t(n))==size_t(n);
    f.flush();f.close();
    if(!ok){s_loaded=false;return false;}
    s_lat=lat;s_lon=lon;s_has=true;s_loaded=true;
    return true;
}

bool car_finder_clear()
{
    check_media();
    StorageAccess sd_access;
    if(!sd_access||!instance.isCardReady())return false;
    if(SD.exists(kCarPath)&&!SD.remove(kCarPath))return false;
    s_has=false;s_lat=s_lon=0;s_loaded=true;
    return true;
}

bool car_finder_has() { load_once(); return s_has; }

bool car_finder_get(double *lat, double *lon)
{
    load_once();
    if (!s_has) return false;
    if (lat) *lat = s_lat;
    if (lon) *lon = s_lon;
    return true;
}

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
