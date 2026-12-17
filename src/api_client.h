#pragma once
#include <stdint.h>
constexpr unsigned API_PROFILE_COUNT=8;
struct ApiProfile {
    uint32_t version=1,interval_minutes=0; // 0 manual, 5..1440 opt-in periodic
    uint8_t method=0; // GET, POST, PUT, PATCH, DELETE
    char name[65]{},url[257]{},body[769]{};
    struct Header {char name[65]{},reference[129]{};} headers[2];
};
bool api_client_inventory(uint8_t& mask); // distinguish empty slots from unavailable flash
bool api_client_load(unsigned slot,ApiProfile& out);
bool api_client_save(unsigned slot,const ApiProfile& profile);
bool api_client_remove(unsigned slot);
bool api_client_run(unsigned slot);
void api_client_stop();
bool api_client_running();
void api_client_tick(bool check_schedule=true);
bool api_client_schedule_due();
// Cached schedule only. UINT32_MAX means no permitted periodic work.
uint32_t api_client_next_ms(uint32_t now);
class BackgroundDeadlines;
void api_client_wakes(BackgroundDeadlines& jobs,uint32_t now);
struct ApiClientStatus {int slot=-1,http=0;uint32_t bytes=0;const char* text="Idle";bool running=false;};
ApiClientStatus api_client_status();

// RAM-only completion metadata, no headers, URL, body or response data.
struct ApiClientHistory {int slot=-1,http=0;uint32_t bytes=0,duration_ms=0,finished_ms=0;const char* text="Idle";};
unsigned api_client_history_count();
bool api_client_history_get(unsigned newest,ApiClientHistory& out);
