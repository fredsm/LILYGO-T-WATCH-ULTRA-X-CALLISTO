#pragma once
#include <stdint.h>

// Shared NFC hardware manager: reader, writer, MIFARE and emulator.
// Main-loop service. All public calls are from the UI/application task;
// callers must not access RFAL directly or call this from an ISR.
enum class NfcOwner : uint8_t { None, Reader, Writer, Mifare, Emulator };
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
    uint32_t init_attempts=0, init_failures=0, discovery_errors=0, discovered[4]{}, pauses=0;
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
// Only the interactive Reader may wait without an automation timeout.
NfcRequest nfc_reader_foreground(NfcReadMode mode);
bool nfc_reader_paused();
void nfc_reader_resume(NfcRequest id);
void nfc_reader_suspend_idle();
// UINT32_MAX when no completed result awaits expiry.
uint32_t nfc_reader_expiry_ms(uint32_t now);
bool nfc_reader_tick_ready();
void nfc_reader_tick();
bool nfc_reader_acquire(NfcOwner owner);
void nfc_reader_release(NfcOwner owner);
NfcOwner nfc_reader_owner();
bool nfc_reader_powered();
bool nfc_reader_set_powered(bool on); // off cancels read; refuses active writer/MIFARE
bool nfc_reader_manual_powered();
void nfc_reader_release_manual(); // idle claim only; never cancel a live owner
void nfc_reader_stop_all(); // UI/policy/radios-off; stops all sessions before cutting power
