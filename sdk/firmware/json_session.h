#pragma once
#include <stdint.h>
// UI owner only. Authenticated launch and worker cleanup are serialized.
bool json_launch_request(const char* reference);
bool json_background_start(const char* reference);
void json_launch_completed();
void json_launch_cancel(); // cancel only pending foreground launch
bool json_launch_back();
void json_session_dispatch(uint64_t now);
bool json_background_running(const char* reference=nullptr);
void json_background_stop(const char* reference=nullptr); // null = all
bool json_background_pending(const char* reference);
const char* json_background_error(const char* reference);
unsigned json_background_count();
unsigned json_session_revision();
bool json_sessions_active();
void json_autostart_begin();
void json_autostart_tick();

void json_tool_stop(const char* ref);
