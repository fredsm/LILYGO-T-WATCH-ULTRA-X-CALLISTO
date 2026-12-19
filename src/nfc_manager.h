#pragma once
#include <stdint.h>

// Shared NFC hardware manager: reader, writer, MIFARE and emulator.
// Main-loop service. All public calls are from the UI/application task;
// callers must not access RFAL directly or call this from an ISR.
enum class NfcOwner : uint8_t { None, Reader, Writer, Mifare, Emulator, Detector };
// Operational profiles are separate from Auto/On/Off policy. Off and
// Standby are observed hardware states. Low Power Detect requires a scoped trial subscription.
enum class NfcPowerProfile : uint8_t { Off, Standby, Normal, LowPowerDetect };
constexpr uint32_t NFC_CARD_INFO_MS=15000, NFC_NDEF_READ_MS=30000,
    NFC_MEMORY_READ_MS=10000, NFC_WRITE_MS=60000, NFC_RESERVED_SESSION_MS=60000;
NfcPowerProfile nfc_manager_power_profile();
const char* nfc_power_profile_name(NfcPowerProfile);
bool nfc_manager_profile_available(NfcPowerProfile);
// Immutable lease; durations are capped by owner. 0 selects its default.
// Raw acquisition admits Normal only; detection is managed by subscriptions.
bool nfc_manager_acquire(NfcOwner, NfcPowerProfile, uint32_t duration_ms=0);
uint32_t nfc_manager_remaining_ms(NfcOwner, uint32_t now);
enum class NfcReadMode : uint8_t { CardInfo, Ndef, Type2Memory, Memory };
enum class NfcReadStatus : uint8_t { Invalid, Pending, Ok, Timeout, Cancelled, Unsupported, Error };
enum class NfcTechnology : uint8_t { Unknown, A, B, F, V };
const char* nfc_technology_name(NfcTechnology technology);
struct NfcReaderStats { uint32_t completed=0, unsupported=0, errors=0, timeouts=0, cancelled=0; };
NfcReaderStats nfc_reader_stats();
// Aggregate, payload-free diagnostics updated only by existing operations.
enum class NfcHealth : uint8_t { Untested, Ready, Failed };
enum class NfcOperation : uint8_t { Info, Ndef, Memory, Write, Format, Count };
struct NfcOperationStats {
    uint32_t ok=0, failed=0, cancelled=0, timed_out=0, last_ms=0, max_ms=0;
};
struct NfcHealthStats {
    NfcOperationStats operations[unsigned(NfcOperation::Count)]{};
    uint32_t init_attempts=0, init_failures=0, discovery_errors=0, discovered[4]{}, smart_cancels=0;
    NfcHealth health=NfcHealth::Untested;
};
static_assert(sizeof(NfcHealthStats)<=160,"NFC diagnostics scalar budget");
NfcHealthStats nfc_health_stats();
void nfc_note_operation(NfcOperation operation,NfcReadStatus status,uint32_t duration_ms);
enum class NfcPayloadKind : uint8_t { None, Text, Uri };
using NfcRequest = uint32_t;
struct NfcReadResult {
    NfcReadStatus status = NfcReadStatus::Invalid;
    uint8_t uid[10] = {}, uid_length = 0, sak = 0, atqa[2] = {};
    bool nfca = false;
    NfcTechnology technology=NfcTechnology::Unknown;
    // Untrusted tag content. Never execute a URL or treat a UID as authentication.
    char text[510] = {}; // human-readable summary, may be truncated
    NfcPayloadKind payload_kind = NfcPayloadKind::None;
    uint16_t payload_length = 0;
    uint8_t payload[512] = {}; // exact bytes of first supported record
    bool payload_complete = false;
    uint8_t record_count = 0; // occupies prior alignment padding
    uint16_t memory_length = 0;
    uint8_t memory_unit = 0, memory_first = 0; // size and first page/block
    uint8_t memory[1008] = {}; // bounded readable user data
};
static_assert(sizeof(NfcReadResult)<=2056,"NFC request budget must not grow");
// Advisory identification; SAK is not proof of a particular chip or identity.
const char* nfc_card_family(const NfcReadResult& result);
// Explicit one-shot read. 0 means busy/disabled/invalid. Bounded timeout,
// no background polling unless requested. A result belongs to its request
// ID and is consumed on take. Unclaimed results expire after 30 seconds;
// until then, a second read is rejected rather than stealing the result.
NfcRequest nfc_reader_request(NfcReadMode mode, uint32_t timeout_ms = 10000);
NfcReadStatus nfc_reader_status(NfcRequest request);
bool nfc_reader_take(NfcRequest request, NfcReadResult& result);
bool nfc_reader_cancel(NfcRequest request);
// Cancel and discard a tool-owned result, even if SPI cleanup must wait.
void nfc_reader_abandon(NfcRequest request);
// Interactive Reader uses finite Card Info / NDEF deadlines.
NfcRequest nfc_reader_foreground(NfcReadMode mode);
void nfc_reader_suspend_idle();
// Earliest lease/result expiry; UINT32_MAX when none exists.
uint32_t nfc_reader_expiry_ms(uint32_t now);
bool nfc_reader_tick_ready();
void nfc_reader_tick();
bool nfc_reader_acquire(NfcOwner owner, uint32_t duration_ms=0);
void nfc_reader_release(NfcOwner owner);
NfcOwner nfc_reader_owner();
bool nfc_reader_powered();
bool nfc_reader_set_powered(bool on); // off cancels read; refuses active writer/MIFARE
bool nfc_reader_manual_powered();
void nfc_reader_release_manual(); // idle claim only; never cancel a live owner
void nfc_reader_stop_all(); // UI/policy/radios-off; stops all sessions before cutting power

// One UI-task subscriber, no Automation engine or background worker. The
// hardware path remains experimental: the caller must explicitly opt in.
// Trial lifetime includes suspension; no implicit renewal or persistent enable.
using NfcDetectionId=uint32_t;
enum class NfcDetectionState:uint8_t { Invalid, Waiting, Armed, Reading, Result, Cooldown, Suspended, Stopping, Expired, Failed };
constexpr uint32_t NFC_DETECTION_MAX_MS=60000;
struct NfcDetectionStats {
    uint32_t arms=0, irqs=0, reads=0, false_triggers=0, duplicates=0, failures=0, suspensions=0, preemptions=0;
};
NfcDetectionId nfc_detection_subscribe(NfcReadMode mode,uint32_t duration_ms,bool experimental=false);
NfcDetectionState nfc_detection_state(NfcDetectionId);
const char* nfc_detection_state_name(NfcDetectionState);
bool nfc_detection_take(NfcDetectionId,NfcReadResult&);
bool nfc_detection_ack(NfcDetectionId); // acknowledge without copying sensitive data
bool nfc_detection_cancel(NfcDetectionId);
bool nfc_detection_revoke(); // policy callback: defer hardware cancellation to UI service
void nfc_detection_user_activity(); // only explicit normal user activity can resume
NfcDetectionStats nfc_detection_stats();
