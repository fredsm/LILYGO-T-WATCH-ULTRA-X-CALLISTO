#pragma once
#include <stdint.h>
// UI owner only. The storage worker returns a parsed/authenticated Launch;
// no raw archive or LVGL handle crosses between contexts.
bool json_launch_request(const char* reference);
void json_launch_completed(); // invoked once for each manager result
void json_launch_cancel();
bool json_launch_back();
void json_session_dispatch(uint64_t now);
bool json_background_running();
void json_background_stop();
