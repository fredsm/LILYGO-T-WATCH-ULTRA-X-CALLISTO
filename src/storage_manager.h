#pragma once
#include <stddef.h>
namespace sd_folders { struct Report; }
#include <stdint.h>

// Bounded, FIFO SD work queue. All accepted payloads are immutable, owned by
// the manager until completion. Workers must never call LVGL or I2C.
// Only callers with independent work may request a non-normal priority.
enum class StoragePriority : uint8_t { Background, Normal, Interactive, Critical };
enum class StorageMode : uint8_t { Replace, Append };
using StorageJobFn = bool (*)(const char* path, const void* data, size_t bytes);
// Public lifecycle snapshot; the manager derives it under its ownership lock.
enum class StorageState : uint8_t { NotMounted, Ready, Draining, UsbExport, UsbRemount, Maintenance, RecoveryBlocked, Ejecting, Ejected };
const char* storage_state_name(StorageState state);
struct StorageStats {
    StorageState state=StorageState::NotMounted;
    bool upload_reserved=false, usb_handover_pending=false;
    unsigned usb_users=0;
    uint32_t accepted=0, completed=0, failed=0, rejected=0, cancelled=0, coalesced=0;
    uint32_t removals=0, ejects=0, mounts=0, priority_advances=0;
    uint32_t priority_dispatched[4]={}, allocation_failures=0;
    uint32_t timing_samples=0, max_wait_ms=0, peak_pending=0, peak_bytes=0;
    uint64_t total_wait_ms=0,total_job_ms=0,write_bytes=0,write_elapsed_ms=0;
    uint32_t write_calls=0,write_failures=0;
    uint32_t max_job_ms=0, queued_bytes=0, media_generation=0, min_stack_bytes=0;
    unsigned pending=0, local_users=0;
    bool active=false, media=false, usb_owned=false, accepting=false, worker=false, maintenance_busy=false;
};
// Crash guard stored in internal NVS, never on the SD card. The guard is
// armed before explicit maintenance/backup/mount and cleared only on return.
enum class StorageRisk:uint8_t { None, UnknownReset, Mount, HealthCheck, Maintenance, BackupCreate, BackupInspect, BackupRestore, UsbExport };
void storage_recovery_begin(bool abnormal_reset);
bool storage_recovery_blocked();
const char* storage_recovery_reason();
bool storage_recovery_start(StorageRisk risk,bool explicit_mount_retry=false);
// Reuse the durable USB export marker during the teardown/remount handoff.
bool storage_recovery_start_remount();
void storage_recovery_finish(bool mount_ok=true);
bool storage_recovery_request_retry();
bool storage_recovery_take_retry();
void storage_init(bool media);
// Idempotent repair of the modern Maps tree; caller is in a storage job.
bool storage_ensure_map_folders();
// Read directory entry names without opening each child. Callback may return
// false to stop enumeration successfully. The name is valid only during the
// callback. Caller validates the permitted path and must not recurse or retain
// handles; storage owns the lease.
using StorageDirectoryVisitor = bool (*)(const char* name,bool directory,void* context);
bool storage_visit_directory(const char* path,StorageDirectoryVisitor visitor,void* context);
// Worker-only: distinguish a confirmed absent path from a failed SD read.
bool storage_path_missing(const char* path);
void* storage_allocate(size_t bytes); // free() compatible (PSRAM only on hardware, may return null)
bool storage_submit_owned(const char* path, void* data, size_t bytes, StorageJobFn fn);
bool storage_submit_write(const char* path, const void* data, size_t bytes, StorageMode mode);
bool storage_submit_owned_write(const char* path, void* data, size_t bytes, StorageMode mode);
// Owned submission consumes data on BOTH success and rejection.
StorageStats storage_stats();
struct StorageUsage { uint64_t total=0, used=0; bool valid=false, pending=false; };
bool storage_request_usage();
// Exclusive maintenance jobs run on the storage worker, only when the
// queue, USB host, and local file handles are idle. Ownership is consumed.
struct StorageMaintenance {bool busy=false, success=false, exclusive=false;};
using StorageCompletionFn=void(*)(bool);
// Ordinary generation-checked FIFO job with completion (including cancellation).
// Consumes data even on rejection; callback is invoked only for accepted jobs.
bool storage_submit_owned_completion(const char* path,void* data,size_t bytes,StorageJobFn fn,uint32_t expected_generation,StorageCompletionFn completion,StoragePriority priority=StoragePriority::Normal);
// Ordinary background job with zeroized payload on all outcomes.
bool storage_submit_sensitive_completion(const char* path,void* data,size_t bytes,StorageJobFn fn,uint32_t generation,StorageCompletionFn completion);
bool storage_submit_sensitive_replace_completion(const char* path,void* data,size_t bytes,uint32_t generation,StorageCompletionFn completion);
// Only Panel upload control operations may enter exclusive maintenance while its reservation exists.
bool storage_submit_upload_control_owned(void* data,size_t bytes,StorageJobFn fn,uint32_t generation,StorageCompletionFn completion);
bool storage_submit_sensitive_maintenance_owned(void* data,size_t bytes,StorageJobFn fn,uint32_t expected_generation,StorageCompletionFn completion);
bool storage_submit_maintenance_owned(void* data,size_t bytes,StorageJobFn fn,uint32_t expected_generation);
// Nonexclusive SD Manager directory/create jobs still use the FIFO and
// generation guard, but do not require unrelated local files to be closed.
// Nonexclusive, generation-guarded job with zeroized payload and completion.
bool storage_submit_sensitive_browser_owned(void* data,size_t bytes,StorageJobFn fn,uint32_t expected_generation,StorageCompletionFn completion);
bool storage_submit_browser_owned(void* data,size_t bytes,StorageJobFn fn,uint32_t expected_generation);
StorageMaintenance storage_maintenance_status();
// Storage worker only, validated SD Manager destination. Null on success, static reason on failure.
const char* storage_create_folder(const char* path);
// Exclusive worker only. Caller validates access and path. Never removes files or traverses trees.
const char* storage_remove_empty_folder(const char* path);
bool storage_initialize_folders_exclusive(sd_folders::Report* report=nullptr); // only from an exclusive job

StorageUsage storage_usage();

// Existing synchronous readers/writers take a short lifecycle lease (not a
// filesystem mutex). This prevents unmount/MSC takeover while a File is live.
// The native FAT and SPI drivers still arbitrate individual transactions.
bool storage_local_acquire();
void storage_local_release();
class StorageAccess {
    bool held_;
public:
    explicit StorageAccess(bool acquire=true):held_(acquire&&storage_local_acquire()){}
    ~StorageAccess(){if(held_)storage_local_release();}
    explicit operator bool() const{return held_;}
    StorageAccess(const StorageAccess&)=delete;
    StorageAccess& operator=(const StorageAccess&)=delete;
};
bool storage_try_usb_claim();
void storage_usb_release();
bool storage_usb_acquire();
void storage_usb_io_release();
bool storage_usb_owned();
bool storage_needs_remount(); // host may have modified FAT; local gate stays closed
void storage_media_removed(); // stop accepting; queued jobs are cancelled
void storage_media_inserted();
// An exclusive synchronous lease is for configuration backup/restore only.
// Nested StorageAccess on the owning task is permitted, but other callers
// and the FIFO cannot open files or claim USB during the transaction.
bool storage_exclusive_acquire();
void storage_exclusive_release();
class StorageExclusiveAccess {
    bool held_;
public:
    StorageExclusiveAccess():held_(storage_exclusive_acquire()){}
    ~StorageExclusiveAccess(){if(held_)storage_exclusive_release();}
    explicit operator bool() const{return held_;}
    StorageExclusiveAccess(const StorageExclusiveAccess&)=delete;
    StorageExclusiveAccess& operator=(const StorageExclusiveAccess&)=delete;
};
bool storage_idle();
void storage_suspend();       // stop accepting; drain accepted jobs
void storage_resume();
void storage_release_image_cache();
void storage_bind_lvgl();     // gate POSIX LVGL file/dir lifetimes on drive A

#ifdef TWATCH_SIMULATOR
// Deterministic backend: normally completes inline; tests may defer/pump.
void storage_sim_defer(bool defer);
bool storage_sim_pump();
#endif


// Panel upload reservation blocks USB admission between acknowledged blocks.
bool storage_upload_reserve(uint32_t generation);
void storage_upload_release(uint32_t generation);
// Reserved upload worker cleanup only; release with storage_local_release().
bool storage_upload_cleanup_acquire(uint32_t generation);

bool storage_submit_upload_owned(void* data,size_t bytes,StorageJobFn fn,uint32_t generation,StorageCompletionFn completion);

// Explicit physical-card lifecycle, serviced by the hardware mount owner.
// Eject is conservative: existing leases must drain before hardware teardown.
bool storage_request_eject();
bool storage_eject_ready();
void storage_eject_finish(bool success);
bool storage_request_mount();
bool storage_take_mount_request();

// USB handover intent blocks new upload reservations until cancelled or claimed.
bool storage_begin_usb_handover();
bool storage_usb_handover_pending();
void storage_cancel_usb_handover();
