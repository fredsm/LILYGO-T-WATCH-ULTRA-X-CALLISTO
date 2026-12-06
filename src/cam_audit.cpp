#include "memory_manager.h"
#include "tool_policy.h"
#include "cam_audit.h"
#include "pingsweep.h"
#include "flock.h"
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClient.h>
#include "network_access.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "lwip/etharp.h"
#include "lwip/ip_addr.h"
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <stdio.h>

#define CA_QLEN 24

static TaskHandle_t     s_task = nullptr;
static volatile bool    s_run  = false;
static volatile CamAuditPhase s_phase = CA_IDLE;
static volatile int     s_scanned = 0;
static volatile int     s_total   = 0;
static QueueHandle_t    s_q = nullptr;

// ---- low-level probe helpers -----------------------------------------------

static int read_resp(WiFiClient &c, char *buf, int maxlen, uint32_t to_ms)
{
    int n = 0;
    uint32_t start = millis();
    while (millis() - start < to_ms && n < maxlen - 1) {
        while (c.available() && n < maxlen - 1) buf[n++] = (char)c.read();
        if (n > 0 && !c.connected() && !c.available()) break;
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    buf[n] = '\0';
    return n;
}

static int status_code(const char *buf)
{
    const char *sp = strchr(buf, ' ');
    if (!sp) return -1;
    return atoi(sp + 1);
}

static void lower_copy(char *dst, const char *src, int n)
{
    int i = 0;
    for (; i < n - 1 && src[i]; i++) dst[i] = (char)tolower((unsigned char)src[i]);
    dst[i] = '\0';
}

// ---- service probes --------------------------------------------------------

// RTSP probe. Returns CL_RTSP_OPEN / CL_RTSP_AUTH, or 0 if not RTSP.
static uint8_t probe_rtsp(IPAddress ip, uint16_t port)
{
    if(!network_access_host("Camera Discovery",ip.toString().c_str(),"RTSP"))return 0;
    WiFiClient c;
    if (!c.connect(ip, port, 700)) return 0;
    char ips[16], uri[48], req[160], resp[256];
    snprintf(ips, sizeof(ips), "%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
    snprintf(uri, sizeof(uri), "rtsp://%s:%u/", ips, port);

    snprintf(req, sizeof(req), "OPTIONS %s RTSP/1.0\r\nCSeq: 1\r\nUser-Agent: 1337\r\n\r\n", uri);
    c.print(req);
    read_resp(c, resp, sizeof(resp), 700);
    if (strncmp(resp, "RTSP/", 5) != 0) { c.stop(); return 0; }

    snprintf(req, sizeof(req),
             "DESCRIBE %s RTSP/1.0\r\nCSeq: 2\r\nAccept: application/sdp\r\nUser-Agent: 1337\r\n\r\n", uri);
    c.print(req);
    int n = read_resp(c, resp, sizeof(resp), 800);
    c.stop();
    int code = (n > 0) ? status_code(resp) : -1;
    if (code == 200) return CL_RTSP_OPEN;
    return CL_RTSP_AUTH;
}

// HTTP probe. Returns 1 if the response looks like a camera/DVR, else 0.
// *needs_auth set true when the server answered 401.
static int http_probe(IPAddress ip, uint16_t port, bool *needs_auth)
{
    *needs_auth = false;
    if(!network_access_host("Camera Discovery",ip.toString().c_str(),"HTTP"))return 0;
    WiFiClient c;
    if (!c.connect(ip, port, 600)) return 0;
    char ips[16], req[96], resp[768], low[768];
    snprintf(ips, sizeof(ips), "%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
    snprintf(req, sizeof(req), "GET / HTTP/1.0\r\nHost: %s\r\nUser-Agent: 1337\r\n\r\n", ips);
    c.print(req);
    int n = read_resp(c, resp, sizeof(resp), 700);
    c.stop();
    if (n <= 0) return 0;
    *needs_auth = (status_code(resp) == 401);
    lower_copy(low, resp, sizeof(low));
    static const char *sig[] = {
        "uc-httpd", "boa/", "thttpd", "goahead", "hipcam", "netwave",
        "ip camera", "ipcam", "webcam", "network camera", "dvr", "nvr",
        "hikvision", "dahua", "axis", "reolink", "surveillance", "rtsp",
    };
    for (unsigned i = 0; i < sizeof(sig) / sizeof(sig[0]); i++)
        if (strstr(low, sig[i])) return 1;
    return 0;
}

// ---- audit task ------------------------------------------------------------

static void enqueue(uint32_t ip, const uint8_t *mac, bool has_mac,
                    const char *vendor, uint8_t level, uint16_t port, const char *note)
{
    if (!s_q) return;
    CamFinding f = {};
    f.ip = ip;
    if (has_mac) { memcpy(f.mac, mac, 6); f.has_mac = true; }
    f.vendor = vendor;
    f.level  = level;
    f.port   = port;
    if (note) strncpy(f.note, note, sizeof(f.note) - 1);
    xQueueSend(s_q, &f, 0);
}

// Read the MAC for an IP from the lwIP ARP cache. The host was just TCP-probed,
// which forces an ARP even for a ping-silent camera, so the entry is fresh.
static bool arp_lookup(uint32_t ip_hostorder, uint8_t out[6])
{
    uint32_t want = ((ip_hostorder >> 24) & 0xFF)
                  | (((ip_hostorder >> 16) & 0xFF) << 8)
                  | (((ip_hostorder >> 8) & 0xFF) << 16)
                  | ((ip_hostorder & 0xFF) << 24);   // network byte order
    for (int i = 0; i < 32; i++) {
        ip4_addr_t *ip = nullptr; struct netif *nif = nullptr; struct eth_addr *eth = nullptr;
        if (!etharp_get_entry(i, &ip, &nif, &eth)) continue;
        if (ip && eth && ip->addr == want) { memcpy(out, eth->addr, 6); return true; }
    }
    return false;
}

static void probe_host(const PingDevice *d)
{
    uint32_t ip = d->ip;
    IPAddress addr((ip >> 24) & 0xFF, (ip >> 16) & 0xFF, (ip >> 8) & 0xFF, ip & 0xFF);

    uint8_t  level = 0;
    uint16_t port  = 0;
    char     note[40] = "";

    static const uint16_t rtsp_ports[] = { 554, 8554 };
    for (unsigned p = 0; p < 2 && s_run; p++) {
        uint8_t lv = probe_rtsp(addr, rtsp_ports[p]);
        if (!lv) continue;
        port = rtsp_ports[p];
        if (lv == CL_RTSP_OPEN) {
            level = CL_RTSP_OPEN;
            snprintf(note, sizeof(note), "RTSP OPEN :%u", port);
        } else {
            level = CL_RTSP_AUTH;
            snprintf(note, sizeof(note), "RTSP auth :%u", port);
        }
        break;
    }

    if (level == 0) {
        static const uint16_t http_ports[] = { 80, 8080, 8000 };
        for (unsigned p = 0; p < 3 && s_run; p++) {
            bool na = false;
            if (!http_probe(addr, http_ports[p], &na)) continue;
            port = http_ports[p];
            level = CL_HTTP;
            snprintf(note, sizeof(note), na ? "HTTP auth :%u" : "HTTP cam :%u", port);
            break;
        }
    }

    // Resolve the vendor from the MAC — prefer the sweep's, else the fresh ARP
    // entry the probes above just created (this is what catches a ping-silent
    // camera whose MAC the sweep didn't capture, e.g. 192.168.1.11).
    uint8_t mac[6]; bool have_mac = d->has_mac;
    if (have_mac) memcpy(mac, d->mac, 6);
    else          have_mac = arp_lookup(ip, mac);
    const char *vendor = have_mac ? flock_classify(mac, nullptr) : nullptr;

    if (level == 0 && vendor) {
        level = CL_VENDOR;
        snprintf(note, sizeof(note), "OUI only");
    }

    if (level > 0)
        enqueue(ip, mac, have_mac, vendor, level, port, note);
}

static void audit_task(void *)
{
    tw_memory::stack_enter(MemoryOwner::CameraAudit,8192);
    if (pingsweep_is_running()) pingsweep_stop();
    for (int i = 0; i < 40 && pingsweep_is_running(); i++) vTaskDelay(pdMS_TO_TICKS(50));

    s_phase = CA_SWEEP;
    pingsweep_start();
    // Wait for the sweep to FULLY finish (incl. its final ARP-harvest pass that
    // adds slow power-save cameras). The old 40 s cap cut this off early — the
    // camera is often only added in the last second, so we'd probe a list that
    // didn't include it yet. 90 s is plenty; the loop still exits the instant
    // the sweep stops running.
    for (int i = 0; i < 2600 && s_run && pingsweep_is_running(); i++) vTaskDelay(pdMS_TO_TICKS(50));

    if (!s_run) { s_phase = CA_DONE; s_task = nullptr; tw_memory::stack_leave(MemoryOwner::CameraAudit,8192);vTaskDelete(nullptr); return; }

    int n = pingsweep_device_count();
    s_total   = n;
    s_scanned = 0;
    s_phase   = CA_PROBE;

    for (int i = 0; i < n && s_run; i++) {
        const PingDevice *d = pingsweep_device(i);
        if (d) probe_host(d);
        s_scanned++;
    }

    s_phase = CA_DONE;
    s_run   = false;
    s_task  = nullptr;
    tw_memory::stack_leave(MemoryOwner::CameraAudit,8192);vTaskDelete(nullptr);
}

// ---- public API ------------------------------------------------------------

bool cam_audit_start()
{
    if(!tool_policy_enabled("tool:wifi-audit/cameras"))return false;
    if (s_run) return true;
    if(s_task)return false;
    if (WiFi.status() != WL_CONNECTED) return false;

    if (!s_q) s_q = xQueueCreate(CA_QLEN, sizeof(CamFinding));
    else      xQueueReset(s_q);

    s_scanned = 0;
    s_total   = 0;
    s_phase   = CA_SWEEP;
    s_run     = true;
    if(xTaskCreatePinnedToCore(audit_task, "cam_audit", 8192, nullptr, 1, &s_task, 0)!=pdPASS){s_run=false;s_phase=CA_IDLE;s_task=nullptr;return false;}
    return true;
}

void cam_audit_stop()
{
    if (!s_run) return;
    s_run = false;
    for (int i = 0; i < 60 && s_task; i++) vTaskDelay(pdMS_TO_TICKS(5));
    pingsweep_stop();
    s_phase = CA_IDLE;
}

bool          cam_audit_is_running() { return s_run; }
CamAuditPhase cam_audit_phase()      { return s_phase; }
int           cam_audit_scanned()    { return s_scanned; }
int           cam_audit_total()      { return s_total; }

bool cam_audit_next_finding(CamFinding *out)
{
    if (!s_q) return false;
    return xQueueReceive(s_q, out, 0) == pdTRUE;
}
