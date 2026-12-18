#pragma once
#include <stdint.h>
struct CrashReport;
struct StartupTraceEntry;

// UI-owned recovery state; admission and error counters are safe to read from
// workers. Never write flash or manipulate UI from a worker.
enum class RecoveryOperation : uint8_t { MapIndex, MapOverlays, MapWaypoints, MapSearchIndex, MapCarHistory, GpsAssistance, GpsExternal, MapDownload, Count };
struct RecoveryItem {
    uint32_t key;
    const char* name;
    uint8_t strikes;
    bool trial;
    const char* owner; // stable catalog reference, including feature owners
    bool operation;
};
void recovery_boot(bool abnormal,const CrashReport* report,const StartupTraceEntry* interrupted=nullptr);
void recovery_service();
bool recovery_tool_allowed(const char* ref);
bool recovery_operation_allowed(RecoveryOperation op);
bool recovery_safe_mode();
bool recovery_rescue_mode();
bool recovery_retry_startup();
bool recovery_saved();
// Last storage failure, retained in RAM; never includes settings or payloads.
const char* recovery_storage_error();
// NVS entries, not bytes. Returns false if statistics are unavailable.
bool recovery_storage_stats(unsigned& used,unsigned& free,unsigned& total);
bool recovery_save();
unsigned recovery_count();
bool recovery_item(unsigned index,RecoveryItem& out);
// Retry the selected entry and its enclosing tool/folder, never unrelated
// entries. A failed flash save does not block a boot-local retry. Leaving
// Safe Mode is a separate, explicit confirmation.
bool recovery_retry(uint32_t key,bool exit_safe=false);
// Temporary shortcuts survive Mark stable until this boot ends.
bool recovery_shortcut_requested(unsigned catalog_index);
// Return whether the user decision was applied in RAM; recovery_saved()
// separately indicates whether that decision was persisted across boots.
bool recovery_confirm(uint32_t key);
bool recovery_exit_safe_mode();
void recovery_note_error();
uint32_t recovery_error_count();
