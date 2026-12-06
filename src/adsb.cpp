#include "storage_manager.h"
#include <SD.h>
#include "task_policy.h"
#include "memory_manager.h"
#include "psram_table.h"
#include "tool_policy.h"
#include "adsb.h"
#include "radio_manager.h"
#include "gps_snapshot.h"
#include <atomic>
#include "wifi_creds.h"
#include <Arduino.h>
#include <LilyGoLib.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include "network_access.h"
#include <math.h>
#include <string.h>

// ---------------------------------------------------------------------------
// adsb.fi OpenData v2 — free, no key. Returns aircraft within `dist` nm of the
// point. We ask for a modest radius and cap what we keep so a busy sky (London,
// a hub) can't blow past the heap.  API etiquette: <=1 req/s; we poll every 5s.
//   https://github.com/adsbfi/opendata
// ---------------------------------------------------------------------------
#define ADSB_HOST_FMT "https://opendata.adsb.fi/api/v2/lat/%.5f/lon/%.5f/dist/%d"

#define ADSB_MAX      48        // aircraft retained per snapshot
#define ADSB_POLL_MS  5000      // between successful fetches
#define ADSB_WIFI_TMO 15000     // give WiFi this long to associate

static const int RANGES[] = { 20, 40, 80, 150 };
static std::atomic<int> s_range_idx{1};   // default 40 nm

// ---- shared state (guarded by s_mtx) ---------------------------------------
static SemaphoreHandle_t s_mtx = nullptr;
static AdsbAircraft* s_ac = nullptr;
static int          s_n        = 0;
static std::atomic<AdsbStatus> s_status{ADSB_IDLE};
static std::atomic<uint32_t> s_last_ok{0};
static std::atomic<uint32_t> s_seq{0};
static float        s_clat = 0, s_clon = 0;
static bool         s_have_center = false;

static std::atomic<bool> s_run{false}, s_worker_active{false};
static char s_ssid[33],s_pass[65];
constexpr size_t ca_capacity=4097;
static char* s_ca=nullptr;
static void release_ca(){tw_memory::release(MemoryOwner::ADSB,s_ca,ca_capacity);s_ca=nullptr;}
static void release_request(){
    release_ca();
    memset(s_ssid,0,sizeof(s_ssid));memset(s_pass,0,sizeof(s_pass));
}
static bool load_ca(){
    StorageAccess access;if(!access||!instance.isCardReady())return false;
    File f=SD.open("/adsb_ca.pem",FILE_READ);if(!f)return false;
    size_t n=f.size();if(!n||n>=ca_capacity){f.close();return false;}
    s_ca=static_cast<char*>(tw_memory::allocate(MemoryOwner::ADSB,ca_capacity));if(!s_ca){f.close();return false;}
    size_t read=f.read((uint8_t*)s_ca,n);f.close();if(read!=n)return false;s_ca[n]=0;
    return strstr(s_ca,"-----BEGIN CERTIFICATE-----")&&strstr(s_ca,"-----END CERTIFICATE-----");
}

// ---- small helpers ---------------------------------------------------------

// Great-circle distance (nm) and initial bearing (deg, 0=N CW) from a->b.
static void geo(float lat0, float lon0, float lat1, float lon1,
                float *dist_nm, float *bearing)
{
    const double R = 3440.065;                 // Earth radius in nm
    double p0 = lat0 * DEG_TO_RAD, p1 = lat1 * DEG_TO_RAD;
    double dp = (lat1 - lat0) * DEG_TO_RAD;
    double dl = (lon1 - lon0) * DEG_TO_RAD;
    double a  = sin(dp / 2) * sin(dp / 2) +
                cos(p0) * cos(p1) * sin(dl / 2) * sin(dl / 2);
    *dist_nm  = (float)(2 * R * atan2(sqrt(a), sqrt(1 - a)));
    double y  = sin(dl) * cos(p1);
    double x  = cos(p0) * sin(p1) - sin(p0) * cos(p1) * cos(dl);
    double b  = atan2(y, x) * RAD_TO_DEG;
    *bearing  = (float)fmod(b + 360.0, 360.0);
}

// Find "key": and read the number after it inside [obj, end). Returns false if
// the key is absent or the value is null. Handles ints and floats.
static bool num_field(const char *obj, const char *end,
                      const char *key, double *out)
{
    char pat[24];
    int pn = snprintf(pat, sizeof(pat), "\"%s\":", key);
    const char *p = obj;
    while ((p = strstr(p, pat)) && p < end) {
        const char *v = p + pn;
        while (v < end && (*v == ' ' || *v == '\t')) v++;
        if (v < end && *v == '"') { p = v; continue; }        // string value: skip
        if (v + 4 <= end && strncmp(v, "null", 4) == 0) return false;
        *out = atof(v);
        return true;
    }
    return false;
}

// Copy the string value of "key":"..." into dst (trimmed). Returns false if
// absent. dst is always NUL-terminated.
static bool str_field(const char *obj, const char *end,
                      const char *key, char *dst, size_t dsz)
{
    dst[0] = '\0';
    char pat[24];
    int pn = snprintf(pat, sizeof(pat), "\"%s\":\"", key);
    const char *p = strstr(obj, pat);
    if (!p || p >= end) return false;
    p += pn;
    size_t i = 0;
    while (p < end && *p != '"' && i + 1 < dsz) dst[i++] = *p++;
    dst[i] = '\0';
    // trim trailing spaces (adsb.fi pads callsigns to 8 chars)
    while (i > 0 && dst[i - 1] == ' ') dst[--i] = '\0';
    return true;
}

// Parse the JSON body into a local array, then publish under the mutex.
static void parse_and_store(const char *body, float clat, float clon)
{
    const char *ac = strstr(body, "\"ac\":");
    if (ac) ac = strchr(ac, '[');
    if (!ac) { // some responses use "aircraft"
        ac = strstr(body, "\"aircraft\":");
        if (ac) ac = strchr(ac, '[');
    }
    if (!ac) return;

    AdsbAircraft tmp[ADSB_MAX];
    int n = 0;
    const char *p = ac + 1;                         // just past '['

    // Walk objects by brace matching. Cheap and robust to unknown fields.
    while (n < ADSB_MAX) {
        const char *o = strchr(p, '{');
        if (!o) break;
        int depth = 0;
        const char *e = o;
        for (; *e; e++) {
            if (*e == '{') depth++;
            else if (*e == '}') { depth--; if (depth == 0) { e++; break; } }
        }
        if (depth != 0) break;                      // truncated
        p = e;                                      // advance for next iteration

        AdsbAircraft a = {};
        double d;
        bool has_lat = num_field(o, e, "lat", &d); if (has_lat) a.lat = (float)d;
        bool has_lon = num_field(o, e, "lon", &d); if (has_lon) a.lon = (float)d;
        if (!has_lat || !has_lon) continue;         // no position: not plottable

        str_field(o, e, "flight", a.flight, sizeof(a.flight));
        str_field(o, e, "hex",    a.hex,    sizeof(a.hex));

        // Altitude: numeric ft, or the string "ground".
        char altbuf[12];
        if (str_field(o, e, "alt_baro", altbuf, sizeof(altbuf)) &&
            strncmp(altbuf, "ground", 6) == 0) {
            a.on_ground = true;
            a.alt_ft = 0;
        } else if (num_field(o, e, "alt_baro", &d)) {
            a.alt_ft = (int32_t)d;
        } else {
            a.alt_ft = -1;
        }
        a.gs_kt     = num_field(o, e, "gs",    &d) ? (float)d : -1.f;
        a.track_deg = num_field(o, e, "track", &d) ? (float)d : -1.f;

        geo(clat, clon, a.lat, a.lon, &a.dist_nm, &a.bearing_deg);
        tmp[n++] = a;
    }

    // Sort nearest-first (insertion sort; n is small).
    for (int i = 1; i < n; i++) {
        AdsbAircraft key = tmp[i];
        int j = i - 1;
        while (j >= 0 && tmp[j].dist_nm > key.dist_nm) { tmp[j + 1] = tmp[j]; j--; }
        tmp[j + 1] = key;
    }

    xSemaphoreTake(s_mtx, portMAX_DELAY);
    memcpy(s_ac, tmp, sizeof(AdsbAircraft) * n);
    s_n = n;
    s_seq++;
    xSemaphoreGive(s_mtx);
}

// Use only a fresh quality fix. Never transmit a stale GPS center.
static bool current_center(float *lat, float *lon)
{
    const auto fix=gps_snapshot();
    xSemaphoreTake(s_mtx,portMAX_DELAY);
    if (fix.fresh(millis(),5000) && fix.satellites>=4 && isfinite(fix.lat) && isfinite(fix.lon) && fabs(fix.lat)<=90 && fabs(fix.lon)<=180) {
        s_clat = (float)fix.lat;
        s_clon = (float)fix.lon;
        s_have_center = true;
    } else s_have_center=false;
    bool valid=s_have_center;
    if(valid){*lat=s_clat;*lon=s_clon;}
    xSemaphoreGive(s_mtx);return valid;
}

static bool do_fetch(float clat, float clon)
{
    if(!network_access_external("ADS-B Radar","opendata.adsb.fi","HTTPS"))return false;
    char url[128];
    snprintf(url, sizeof(url), ADSB_HOST_FMT, clat, clon, RANGES[s_range_idx]);

    WiFiClientSecure cli;
    cli.setCACert(s_ca); // Fail closed unless the server chains to the configured CA.
    HTTPClient http;
    http.setConnectTimeout(4000);
    http.setTimeout(9000);
    http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
    if (!http.begin(cli, url)) return false;

    bool ok = false;
    int code = http.GET();
    if (code == 200) {
        String body = http.getString();      // lives in PSRAM on the S3
        parse_and_store(body.c_str(), clat, clon);
        ok = true;
    }
    http.end();
    return ok;
}

static void adsb_task(void *)
{
    tw_memory::stack_enter(MemoryOwner::ADSB,8192);
    if(!radio_job_begin(RadioJob::Adsb)){
        s_status=ADSB_RADIO_BUSY;s_run=false;release_request();s_worker_active=false;
        tw_memory::stack_leave(MemoryOwner::ADSB,8192);vTaskDelete(nullptr);return;
    }
    const bool owned=WiFi.getMode()==WIFI_OFF;
    if((owned && (!s_ssid[0] || !WiFi.mode(WIFI_STA)))
        || (!owned && WiFi.status()!=WL_CONNECTED)){
        if(owned)WiFi.mode(WIFI_OFF);
        radio_job_end(RadioJob::Adsb);
        s_status=ADSB_ERR_WIFI;s_run=false;release_request();s_worker_active=false;
        tw_memory::stack_leave(MemoryOwner::ADSB,8192);vTaskDelete(nullptr);return;
    }
    if(owned)WiFi.begin(s_ssid,s_pass);
    s_status=ADSB_WIFI;

    uint32_t wifi_since = millis();
    while (s_run && network_access_enabled() && !(radio_manager_stats().suspended||!radio_mode_allows(RadioKind::Wifi))) {
        if (WiFi.status() != WL_CONNECTED) {
            s_status = ADSB_WIFI;
            if (millis() - wifi_since > ADSB_WIFI_TMO) {
                s_status = ADSB_ERR_WIFI;
                if(owned){WiFi.disconnect();WiFi.begin(s_ssid,s_pass);}
                wifi_since = millis();
            }
            vTaskDelay(pdMS_TO_TICKS(400));
            continue;
        }

        float clat, clon;
        if (!current_center(&clat, &clon)) {
            s_status = ADSB_NOGPS;
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }

        if(!s_run)break;
        s_status = ADSB_FETCH;
        if (do_fetch(clat, clon)) {
            s_status = ADSB_OK;
            s_last_ok = millis();
        } else {
            s_status = ADSB_ERR_HTTP;
        }

        // Poll interval, but stay responsive to stop().
        for (int i = 0; i < ADSB_POLL_MS / 100 && s_run && network_access_enabled(); i++)
            vTaskDelay(pdMS_TO_TICKS(100));
    }

    if(owned){WiFi.disconnect(true);WiFi.mode(WIFI_OFF);}
    radio_job_end(RadioJob::Adsb);
    s_status = network_access_enabled()?ADSB_IDLE:ADSB_INTERNET_BLOCKED;
    s_run = false;
    release_request();
    s_worker_active = false;
    tw_memory::stack_leave(MemoryOwner::ADSB,8192);vTaskDelete(nullptr);
}

// ---- public API ------------------------------------------------------------

void adsb_start()
{
    if(!tool_policy_enabled("tool:api/adsb"))return;
    if(!network_access_external("ADS-B Radar","opendata.adsb.fi","HTTPS")){s_status=ADSB_INTERNET_BLOCKED;return;}
    if (!ensure_psram_table(s_ac,ADSB_MAX,MemoryOwner::ADSB)) return;
    if (!s_mtx) s_mtx = xSemaphoreCreateMutex();
    if (!s_mtx || s_worker_active.exchange(true)) return;
    if(!load_ca()){s_status=ADSB_ERR_CA;release_request();s_worker_active=false;return;}
    s_ssid[0]=s_pass[0]=0;
    if(WiFi.status()!=WL_CONNECTED && !wifi_creds_get(s_ssid,sizeof(s_ssid),s_pass,sizeof(s_pass))){
        s_status=ADSB_ERR_WIFI;release_request();s_worker_active=false;return;
    }
    s_run = true;
    s_status = ADSB_WIFI;
    if(watch_tasks::start_background(adsb_task, "adsb", 8192, nullptr)!=pdPASS){
        s_status=ADSB_ERR_WIFI;s_run=false;release_request();s_worker_active=false;
    }
}

void adsb_stop()
{
    s_run = false;    // task restores WiFi and self-deletes
}

bool adsb_is_running() { return s_run; }

int adsb_get(AdsbAircraft *out, int max)
{
    if (!s_mtx || !s_ac) return 0;
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    int n = s_n < max ? s_n : max;
    memcpy(out, s_ac, sizeof(AdsbAircraft) * n);
    xSemaphoreGive(s_mtx);
    return n;
}

int adsb_count()
{
    if (!s_mtx || !s_ac) return 0;
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    int n = s_n;
    xSemaphoreGive(s_mtx);
    return n;
}

AdsbStatus adsb_status() { return s_status; }

const char *adsb_status_text()
{
    switch (s_status.load()) {
        case ADSB_WIFI:     return "WiFi...";
        case ADSB_NOGPS:    return "waiting GPS fix";
        case ADSB_FETCH:    return "fetching";
        case ADSB_OK:       return "live";
        case ADSB_ERR_WIFI: return "no WiFi (check /wifi.txt)";
        case ADSB_ERR_HTTP: return "API / TLS error";
        case ADSB_ERR_CA: return "SD: /adsb_ca.pem required";
        case ADSB_INTERNET_BLOCKED:return "Internet access OFF";
        case ADSB_RADIO_BUSY:return "radio busy - try again";
        default:            return "idle";
    }
}

uint32_t adsb_age_ms() { const auto at=s_last_ok.load();return at ? (millis() - at) : 0; }

uint32_t adsb_seq() { return s_seq; }

bool adsb_center(float *lat, float *lon)
{
    if(!s_mtx)return false;
    xSemaphoreTake(s_mtx,portMAX_DELAY);
    bool valid=s_have_center;
    if(valid){*lat=s_clat;*lon=s_clon;}
    xSemaphoreGive(s_mtx);return valid;
}

int  adsb_range_nm()   { return RANGES[s_range_idx]; }

void adsb_cycle_range()
{
    s_range_idx = (s_range_idx + 1) % (int)(sizeof(RANGES) / sizeof(RANGES[0]));
}
