#include "ble_builtin_signatures.h"
#include "skimmer.h"

void clock_screen_get_local_time(struct tm *out);
#include "gps_screen.h"
#include "usb_sd.h"
#include <LilyGoLib.h>
#include <SD.h>
#include "storage_text.h"
#include <string.h>
#include "esp_gap_ble_api.h"
#include "freertos/queue.h"

#define SKIMMER_NAME_MAX 33
// Detection enqueued by the BT callback; drained by skimmer_bg_tick() on the
// main task so the SD I/O doesn't run inside the BT controller's context.
struct SkimmerHit {
    uint8_t mac[6];
    int8_t  rssi;
    uint8_t addr_type;
    char    name[SKIMMER_NAME_MAX];
};

static int           s_count   = 0;
static QueueHandle_t s_queue   = nullptr;

// Dedup table — same shape as the AirTag / Flipper scanners. Touched only
// from the BT task in skimmer_check(), no locking needed.
#define SKIMMER_SEEN_SIZE 32
static struct { uint8_t mac[6]; uint32_t last_ms; } s_seen[SKIMMER_SEEN_SIZE];
static int s_seen_count = 0;
static const uint32_t SKIMMER_RELOG_MS = 300000;   // re-log after 5 min

static bool seen_recently_or_mark(const uint8_t *mac)
{
    uint32_t now = millis();
    for (int i = 0; i < s_seen_count; i++) {
        if (memcmp(s_seen[i].mac, mac, 6) == 0) {
            if (now - s_seen[i].last_ms < SKIMMER_RELOG_MS) return true;
            s_seen[i].last_ms = now;
            return false;
        }
    }
    if (s_seen_count < SKIMMER_SEEN_SIZE) {
        memcpy(s_seen[s_seen_count].mac, mac, 6);
        s_seen[s_seen_count].last_ms = now;
        s_seen_count++;
    } else {
        int oldest = 0;
        for (int i = 1; i < s_seen_count; i++)
            if (s_seen[i].last_ms < s_seen[oldest].last_ms) oldest = i;
        memcpy(s_seen[oldest].mac, mac, 6);
        s_seen[oldest].last_ms = now;
    }
    return false;
}

// Walk AD records looking for an HC-0x local name. AD type 0x09 = complete
// local name, 0x08 = shortened — accept either; the bare modules normally
// emit 0x09 with the 5-char default name.
bool skimmer_check(const uint8_t *mac6, int8_t rssi, uint8_t addr_type,
                   const uint8_t *adv, int adv_len)
{
    char name[SKIMMER_NAME_MAX];
    if (!ble_serial_match(adv, adv_len>0?size_t(adv_len):0, name, sizeof(name))) return false;
    if (seen_recently_or_mark(mac6)) return false;

    if (!s_queue) s_queue = xQueueCreate(8, sizeof(SkimmerHit));

    SkimmerHit hit = {};
    memcpy(hit.mac, mac6, 6);
    hit.rssi      = rssi;
    hit.addr_type = addr_type;
    // name is "" for a service-only (0xFFE0/0xFFF0) match on a renamed module.
    strncpy(hit.name, name[0] ? name : "(serial-BLE)", sizeof(hit.name) - 1);
    hit.name[sizeof(hit.name) - 1] = '\0';

    if (s_queue) xQueueSend(s_queue, &hit, 0);
    s_count++;
    return true;
}

int  skimmer_get_count()  { return s_count;   }

void skimmer_reset_count()
{
    s_count      = 0;
    s_seen_count = 0;
}

bool skimmer_bg_tick_ready() { return s_queue && uxQueueMessagesWaiting(s_queue) != 0; }
void skimmer_bg_tick()
{
    if (!s_queue) return;

    SkimmerHit hit;
    if (xQueueReceive(s_queue, &hit, 0) != pdTRUE) return;

    if (!storage_stats().accepting) return;
    // Folder name matches the user spec ("Skimmers" / "Skimmmers" was a
    // typo in the request).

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
    f.printf("\tName %s", hit.name);

    if (gps_screen_has_lock() && instance.gps.location.isValid()) {
        f.printf("\tGPS %.6f,%.6f",
            instance.gps.location.lat(), instance.gps.location.lng());
        if (instance.gps.altitude.isValid())
            f.printf("\tAlt %.1fm", instance.gps.altitude.meters());
    }

    f.print("\n");
    f.commit("/Skimmers/discovered.txt", StorageMode::Append);
}
