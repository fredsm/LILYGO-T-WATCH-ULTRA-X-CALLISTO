#include "psram_table.h"
#include "threat_radar.h"

void clock_screen_get_local_time(struct tm *out);   // defined in main.cpp
#include <cmath>
#include <algorithm>
#include <LilyGoLib.h>   // provides `instance`, whose .gps is a TinyGPSPlus
#include <SD.h>
#include "storage_text.h"
#include <string.h>
#include <stdio.h>
#include "freertos/queue.h"

// --- tuning ---------------------------------------------------------------
//
// A sighting only becomes a NEW waypoint once it is at least TR_WP_MIN_M from
// the last counted waypoint. This filters GPS jitter and the case where you sit
// still and the same tracker keeps re-advertising from one spot. Distinct
// waypoints are the backbone of the follow-score: a fixture has 1, something
// riding along with you accrues many.
static const double  TR_WP_MIN_M     = 120.0;   // metres between waypoints
static const uint32_t TR_STALE_MS    = 15UL * 60 * 1000;  // "active" window
static const uint16_t TR_SPAN_CAP_M  = 65000;   // clamp span into uint16

#define TR_MAX_CONTACTS 256

// One tracked device. Rather than store an array of waypoints we keep just the
// first, the last-counted, and the farthest-from-first waypoint: that captures
// the linear travel that "following" actually looks like, in ~50 bytes/contact.
// span = distance(first, far); waypoints = how many distinct ones we stepped
// through; the trio plus the count is enough to score co-movement robustly.
struct TrContact {
    bool     in_use;
    uint8_t  mac[6];
    char radio;
    uint8_t  category;
    uint8_t  level;
    bool     alerted;          // already buzzed for LIKELY+ (edge latch)

    uint16_t nwp;              // distinct waypoints stepped through
    double   first_lat, first_lon;
    double   last_lat,  last_lon;   // last counted waypoint (for the >=Dmin test)
    double   far_lat,   far_lon;    // waypoint farthest from first
    double   span_m;                // distance(first, far)

    int8_t   best_rssi;
    uint32_t first_ms;
    uint32_t last_ms;
    char     first_time[6];   // "HH:MM"
};

static bool survey_active=false, alerts_enabled=false;
static char report_path[96]{};
static TrContact*    s_contacts = nullptr;
static int           s_count   = 0;

// Pending alert edge (consumed by the screen) + a tiny non-blocking buzz
// sequencer so the alert is a distinctive triple-pulse felt without looking.
static bool      s_alert_pending = false;
static TrThreat  s_alert_snap;
static int       s_buzz_left = 0;
static uint32_t  s_buzz_last_ms = 0;

// ---------------------------------------------------------------------------

static const char *kCatNames[TR_CAT_COUNT] = {
    "AirTag", "Flipper", "Skimmer", "Flock", "Evil-Twin", "Vehicle", "Device"
};
static const char *kLvlNames[4] = { "—", "POSSIBLE", "LIKELY", "SUSTAINED" };

const char *threatradar_category_name(uint8_t c)
{ return c < TR_CAT_COUNT ? kCatNames[c] : "?"; }
const char *threatradar_level_name(uint8_t l)
{ return l < 4 ? kLvlNames[l] : "?"; }

// ---------------------------------------------------------------------------

void threatradar_begin(bool alerts,const char* path){
    threatradar_reset();survey_active=true;alerts_enabled=alerts;
    snprintf(report_path,sizeof(report_path),"%s",path?path:"");
}
void threatradar_end(){survey_active=false;s_buzz_left=0;s_alert_pending=false;}
static double distance_m(double a,double b,double c,double d){
    constexpr double rad=3.141592653589793/180;
    double x=sin((c-a)*rad/2),y=sin((d-b)*rad/2);
    return 12742000*asin(sqrt(std::min(1.0,x*x+cos(a*rad)*cos(c*rad)*y*y)));
}

// Re-derive a contact's follow-level from its accumulated geometry. Thresholds
// climb on all three axes together — count, distance and time — so a device has
// to genuinely ride along, not just be briefly strong.
static uint8_t score_level(const TrContact *c)
{
    uint32_t span_min = (c->last_ms - c->first_ms) / 60000UL;
    double   d        = c->span_m;
    uint16_t n        = c->nwp;

    if (n >= 4 && d >= 1500 && span_min >= 18) return TR_LVL_CONFIRMED;
    if (n >= 3 && d >=  600 && span_min >= 10) return TR_LVL_LIKELY;
    if (n >= 2 && d >=  250 && span_min >=  5) return TR_LVL_POSSIBLE;
    return TR_LVL_NONE;
}

static TrContact *find_or_alloc(const uint8_t *mac,char radio,uint32_t now)
{
    if(!ensure_psram_table(s_contacts,TR_MAX_CONTACTS,MemoryOwner::ThreatRadar))return nullptr;
    int free_idx = -1;
    for (int i = 0; i < TR_MAX_CONTACTS; i++) {
        if (s_contacts[i].in_use) {
            if (s_contacts[i].radio==radio && memcmp(s_contacts[i].mac, mac, 6) == 0) return &s_contacts[i];
        } else if (free_idx < 0) {
            free_idx = i;
        }
    }
    if (free_idx >= 0) {
        TrContact *c = &s_contacts[free_idx];
        memset(c, 0, sizeof(*c));
        memcpy(c->mac, mac, 6);
        c->in_use = true; c->radio=radio; c->category=TR_CAT_DEVICE;
        s_count++;
        return c;
    }
    // Store full — evict the least interesting contact (lowest level, then
    // oldest last-seen). A real tail keeps trackers; idle noise gets recycled.
    int victim = 0;
    for (int i = 1; i < TR_MAX_CONTACTS; i++) {
        const TrContact *a = &s_contacts[victim], *b = &s_contacts[i];
        if (b->level < a->level ||
            (b->level == a->level && now-b->last_ms > now-a->last_ms))
            victim = i;
    }
    TrContact *c = &s_contacts[victim];
    memset(c, 0, sizeof(*c));
    memcpy(c->mac, mac, 6);
    c->in_use = true; c->radio=radio; c->category=TR_CAT_DEVICE;
    return c;
}

// Persist each correlation level transition locally on the main task.
static void log_tail_to_sd(const TrContact *c)
{
    if (!storage_stats().accepting) return;

    StorageText f;

    struct tm t;
    clock_screen_get_local_time(&t);

    f.printf("%04d-%02d-%02d %02d:%02d:%02d",
        t.tm_year + 1900, t.tm_mon + 1, t.tm_mday,
        t.tm_hour, t.tm_min, t.tm_sec);
    f.printf("\t%s", threatradar_level_name(c->level));
    f.printf("\t%s", threatradar_category_name(c->category));
    f.printf("\t%c MAC",c->radio);
    f.printf(" %02X:%02X:%02X:%02X:%02X:%02X",
        c->mac[0], c->mac[1], c->mac[2], c->mac[3], c->mac[4], c->mac[5]);
    f.printf("\tWaypoints %u", (unsigned)c->nwp);
    f.printf("\tSpan %.0fm", c->span_m);
    f.printf("\tDwell %lumin", (unsigned long)((c->last_ms - c->first_ms) / 60000UL));
    f.printf("\tRSSI %d", (int)c->best_rssi);
    f.printf("\tFirstSeen %s", c->first_time);
    f.printf("\tFirstGPS %.6f,%.6f", c->first_lat, c->first_lon);
    f.printf("\tFarGPS %.6f,%.6f", c->far_lat, c->far_lon);
    f.print("\n");
    if(report_path[0]) f.commit(report_path, StorageMode::Append);
}

static void fill_threat(const TrContact *c, TrThreat *t, uint32_t now)
{
    memcpy(t->mac, c->mac, 6);
    t->radio=c->radio;
    t->category  = c->category;
    t->level     = c->level;
    t->waypoints = c->nwp;
    t->span_m    = c->span_m > TR_SPAN_CAP_M ? TR_SPAN_CAP_M : (uint16_t)c->span_m;
    t->span_min  = (uint16_t)((c->last_ms - c->first_ms) / 60000UL);
    t->best_rssi = c->best_rssi;
    t->active    = (now - c->last_ms) < TR_STALE_MS;
    t->community = false;
    t->familiar  = false;
    t->first_lat = (float)c->first_lat;
    t->first_lon = (float)c->first_lon;
    memcpy(t->first_time, c->first_time, sizeof(t->first_time));
}

void threatradar_survey_observe(const uint8_t* mac,char radio,int8_t rssi,uint8_t category,
                                double lat,double lon,uint32_t now){
    if(!survey_active||!mac||category>=TR_CAT_COUNT||(radio!='W'&&radio!='L')||
       !std::isfinite(lat)||!std::isfinite(lon)||fabs(lat)>90||fabs(lon)>180)return;
    auto* c=find_or_alloc(mac,radio,now);
    if(!c)return;
    if(category!=TR_CAT_DEVICE)c->category=category;
    c->last_ms=now;
    if(!c->nwp||rssi>c->best_rssi)c->best_rssi=rssi;
    if(!c->nwp){
        c->first_lat=c->last_lat=c->far_lat=lat;
        c->first_lon=c->last_lon=c->far_lon=lon;
        c->first_ms=now;c->nwp=1;
        struct tm t;clock_screen_get_local_time(&t);
        snprintf(c->first_time,sizeof(c->first_time),"%02d:%02d",t.tm_hour,t.tm_min);
    }else if(distance_m(c->last_lat,c->last_lon,lat,lon)>=TR_WP_MIN_M){
        if(c->nwp<255)++c->nwp;
        c->last_lat=lat;c->last_lon=lon;
        double span=distance_m(c->first_lat,c->first_lon,lat,lon);
        if(span>c->span_m){c->span_m=span;c->far_lat=lat;c->far_lon=lon;}
    }
    // Every threshold transition is saved locally, even if alerts are off.
    auto lvl=score_level(c);
    if(lvl>c->level){
        c->level=lvl;log_tail_to_sd(c);
        if(lvl>=TR_LVL_LIKELY&&!c->alerted&&alerts_enabled){
            c->alerted=true;fill_threat(c,&s_alert_snap,now);s_alert_pending=true;s_buzz_left=3;
        }
    }
}

bool threatradar_bg_tick_ready() { return s_buzz_left > 0; }
void threatradar_bg_tick()
{
    // Non-blocking buzz sequencer — one pulse every ~300 ms.
    if (s_buzz_left > 0) {
        uint32_t now = millis();
        if (now - s_buzz_last_ms >= 300) {
            instance.vibrator();
            s_buzz_last_ms = now;
            s_buzz_left--;
        }
    }

}

// ---------------------------------------------------------------------------

int threatradar_threat_count()
{
    if(!s_contacts)return 0;
    uint32_t now = millis();
    int n = 0;
    for (int i = 0; i < TR_MAX_CONTACTS; i++) {
        const TrContact *c = &s_contacts[i];
        if (c->in_use && c->level >= TR_LVL_POSSIBLE &&
            (!survey_active||(now - c->last_ms) < TR_STALE_MS))
            n++;
    }
    return n;
}

int threatradar_top_level()
{
    if(!s_contacts)return TR_LVL_NONE;
    uint32_t now = millis();
    int top = TR_LVL_NONE;
    for (int i = 0; i < TR_MAX_CONTACTS; i++) {
        const TrContact *c = &s_contacts[i];
        if (c->in_use && (now - c->last_ms) < TR_STALE_MS && c->level > top)
            top = c->level;
    }
    return top;
}

int threatradar_get_threats(TrThreat *out, int max)
{
    if(!s_contacts)return 0;
    uint32_t now = millis();
    if(!out||max<=0)return 0;
    int n=0;
    for(int i=0;i<TR_MAX_CONTACTS;++i){
        const auto* c=&s_contacts[i];
        if(!c->in_use||c->level<TR_LVL_POSSIBLE)continue;
        TrThreat t{};fill_threat(c,&t,now);
        int pos=0;
        while(pos<n && (out[pos].active!=t.active?out[pos].active:
              out[pos].level!=t.level?out[pos].level>t.level:out[pos].span_m>=t.span_m))++pos;
        if(pos>=max)continue;
        if(n<max)++n;
        for(int j=n-1;j>pos;--j)out[j]=out[j-1];
        out[pos]=t;
    }
    return n;
}

bool threatradar_take_alert(TrThreat *out)
{
    if (!s_alert_pending) return false;
    if (out) *out = s_alert_snap;
    s_alert_pending = false;
    return true;
}

void threatradar_reset()
{
    if(s_contacts)memset(s_contacts,0,sizeof(TrContact)*TR_MAX_CONTACTS);
    s_count = 0;
    s_alert_pending = false;
    s_buzz_left = 0;
}
