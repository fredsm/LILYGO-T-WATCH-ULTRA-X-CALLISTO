#include "ble_builtin_signatures.h"
#include "airtag.h"

void clock_screen_get_local_time(struct tm *out);
#include "gps_screen.h"
#include <LilyGoLib.h>
#include <SD.h>
#include "storage_text.h"
#include <string.h>
#include "esp_gap_ble_api.h"
#include "freertos/queue.h"

// Cap the captured advertising payload at 31 bytes — the BLE advertising
// PDU payload max. Anything bigger isn't a valid advert.
#define AIRTAG_APPLE_DATA_MAX 31

// Detection enqueued by the BT callback; drained by airtag_bg_tick() on the
// main task so the SD I/O doesn't run inside the BT controller's interrupt
// context.
struct AirtagHit {
    uint8_t mac[6];
    int8_t  rssi;
    uint8_t addr_type;
    uint8_t apple_data[AIRTAG_APPLE_DATA_MAX];
    uint8_t apple_data_len;
};

static int           s_count   = 0;
static QueueHandle_t s_queue   = nullptr;

// Dedup table. A single AirTag advertises every ~2 s — without this we'd be
// writing the same MAC to the SD many times a minute. Touched only from the
// BT task in ble_gap_cb(), so no locking needed.
#define AIRTAG_SEEN_SIZE 32
static struct { uint8_t mac[6]; uint32_t last_ms; } s_seen[AIRTAG_SEEN_SIZE];
static int s_seen_count = 0;
static const uint32_t AIRTAG_RELOG_MS = 300000;   // re-log after 5 min

// Returns true if the MAC has been logged within AIRTAG_RELOG_MS and we should
// skip it. Otherwise records / updates this MAC and returns false.
static bool seen_recently_or_mark(const uint8_t *mac)
{
    uint32_t now = millis();
    for (int i = 0; i < s_seen_count; i++) {
        if (memcmp(s_seen[i].mac, mac, 6) == 0) {
            if (now - s_seen[i].last_ms < AIRTAG_RELOG_MS)
                return true;
            s_seen[i].last_ms = now;
            return false;
        }
    }
    if (s_seen_count < AIRTAG_SEEN_SIZE) {
        memcpy(s_seen[s_seen_count].mac, mac, 6);
        s_seen[s_seen_count].last_ms = now;
        s_seen_count++;
    } else {
        // Table full — evict the oldest entry
        int oldest = 0;
        for (int i = 1; i < s_seen_count; i++)
            if (s_seen[i].last_ms < s_seen[oldest].last_ms) oldest = i;
        memcpy(s_seen[oldest].mac, mac, 6);
        s_seen[oldest].last_ms = now;
    }
    return false;
}

// Core detection: scan one advertisement for Apple Find My manufacturer data.
// Shared by the standalone scanner and the wardriver — both call this from the
// BT task, so the dedup table and counters need no locking.
bool airtag_check(const uint8_t *mac6, int8_t rssi, uint8_t addr_type,
                  const uint8_t *adv, int adv_len)
{
    size_t len=0;
    const uint8_t* data=adv_len>0?ble_find_my_data(adv,size_t(adv_len),len):nullptr;
    if(!data||seen_recently_or_mark(mac6))return false;
    if(!s_queue)s_queue=xQueueCreate(8,sizeof(AirtagHit));
    AirtagHit hit={};memcpy(hit.mac,mac6,6);hit.rssi=rssi;hit.addr_type=addr_type;
    hit.apple_data_len=len>AIRTAG_APPLE_DATA_MAX?AIRTAG_APPLE_DATA_MAX:uint8_t(len);
    memcpy(hit.apple_data,data,hit.apple_data_len);
    if(s_queue)xQueueSend(s_queue,&hit,0);
    ++s_count;return true;
}
int  airtag_get_count()  { return s_count;   }

void airtag_reset_count()
{
    s_count      = 0;
    s_seen_count = 0;
}

bool airtag_bg_tick_ready() { return s_queue && uxQueueMessagesWaiting(s_queue) != 0; }
void airtag_bg_tick()
{
    if (!s_queue) return;

    AirtagHit hit;
    if (xQueueReceive(s_queue, &hit, 0) != pdTRUE) return;

    if (!storage_stats().accepting) return;

    StorageText f;

    struct tm t;
    clock_screen_get_local_time(&t);

    f.printf("%04d-%02d-%02d %02d:%02d:%02d",
        t.tm_year + 1900, t.tm_mon + 1, t.tm_mday,
        t.tm_hour, t.tm_min, t.tm_sec);
    f.printf("\tMAC %02X:%02X:%02X:%02X:%02X:%02X (%s)",
        hit.mac[0], hit.mac[1], hit.mac[2], hit.mac[3], hit.mac[4], hit.mac[5],
        hit.addr_type == BLE_ADDR_TYPE_RANDOM ? "RAND" : "PUB");
    f.print("\tSource BLE");
    f.printf("\tRSSI %d", hit.rssi);

    // Headline fields decoded from the Apple manufacturer payload:
    //   apple_data[0..1] = company id (0x004C)
    //   apple_data[2]    = Find My sub-type (0x12 for offline finding)
    //   apple_data[3]    = payload length
    //   apple_data[4..]  = key material + status byte
    if (hit.apple_data_len >= 3) f.printf("\tFM_type 0x%02X", hit.apple_data[2]);
    if (hit.apple_data_len >= 4) f.printf("\tFM_len %u", (unsigned)hit.apple_data[3]);

    f.print("\tdata ");
    for (int i = 0; i < hit.apple_data_len; i++) f.printf("%02X", hit.apple_data[i]);

    if (gps_screen_has_lock() && instance.gps.location.isValid()) {
        f.printf("\tGPS %.6f,%.6f",
            instance.gps.location.lat(), instance.gps.location.lng());
        if (instance.gps.altitude.isValid())
            f.printf("\tAlt %.1fm", instance.gps.altitude.meters());
    }

    f.print("\n");
    f.commit("/AirTag/discovered.txt", StorageMode::Append);
}
