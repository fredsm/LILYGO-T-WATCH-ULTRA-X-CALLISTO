#include "nfc_manager.h"
#include "nfc_polling.h"
#include "nfc_ndef.h"
#include "memory_manager.h"
#include <new>
#include "nfc_emulator.h"
#include "nfc_saved_screen.h"
#include "nfc_screen.h"
#include "nfc_write_screen.h"
#include "nfc_memory_screen.h"
#include "radio_manager.h"
#include "radio_control.h"
#include "mifare_screen.h"
#include "mifare.h"
#include "spi_bus_manager.h"
#include "i2c_bus_manager.h"
#include "tool_policy.h"
#include "power_manager.h"
#include "pin_lock_screen.h"
#include <LilyGoLib.h>
#include <stdarg.h>
#include <string.h>

namespace {
NfcOwner owner = NfcOwner::None;
NfcReaderStats stats;
NfcHealthStats health;
bool manual_power = false, ready = false, cancel_pending=false, discard_pending=false, stop_all_pending=false;
bool foreground_read=false;
uint32_t lease_started=0, lease_duration=0;
NfcRequest serial = 0, request = 0;
NfcReadMode mode;
NfcReadResult* result=nullptr;
void clear_result(){
    if(result){memset(static_cast<void*>(result),0,sizeof(*result));tw_memory::release(MemoryOwner::NFC,result,sizeof(*result));result=nullptr;}
}
uint32_t started, finished;
unsigned memory_expected=0,memory_offset=0;
struct Detection {
    NfcDetectionId id=0;
    NfcDetectionState state=NfcDetectionState::Invalid, terminal=NfcDetectionState::Invalid;
    NfcReadMode mode=NfcReadMode::CardInfo;
    uint32_t started=0,duration=0,cooldown_started=0,cooldown_ms=0;
    NfcRequest read=0;
    uint8_t uid[10]{},uid_len=0;
    NfcTechnology tech=NfcTechnology::Unknown;
    uint8_t failures=0;
    bool resume_requested=false;
} detection;
NfcDetectionId detection_serial=0;
NfcDetectionStats detection_stats;
bool detection_active(){
    const auto s=detection.state;
    return detection.id&&s!=NfcDetectionState::Expired&&s!=NfcDetectionState::Failed&&s!=NfcDetectionState::Invalid;
}
bool detection_irq(){
#ifdef TWATCH_SIMULATOR
    return NFCReader.wake_irq;
#else
    // Driver's existing rising-edge ISR only latches pending. The pin
    // stays high until the IRQ registers are read on the UI task.
    return digitalRead(NFC_INT)==HIGH;
#endif
}
bool detection_hw_start(){
#ifdef TWATCH_SIMULATOR
    return NFCReader.startWake();
#else
    rfalWakeUpConfig cfg{};
    cfg.period=RFAL_WUM_PERIOD_500MS;
    cfg.irqTout=false;cfg.swTagDetect=false;
    cfg.indAmp.enabled=true;cfg.indAmp.delta=4;
    cfg.indAmp.reference=RFAL_WUM_REFERENCE_AUTO;
    // Explicit hardware amplitude measurement; no SW timer fallback.
    return NFCReader.getRfalRf()->rfalWakeUpModeStart(&cfg)==ST_ERR_NONE;
#endif
}
bool detection_hw_stop(){
#ifdef TWATCH_SIMULATOR
    return NFCReader.stopWake();
#else
    return NFCReader.getRfalRf()->rfalWakeUpModeStop()==ST_ERR_NONE;
#endif
}
bool detection_hw_service(){
#ifdef TWATCH_SIMULATOR
    return NFCReader.serviceWake();
#else
    auto* rf=NFCReader.getRfalRf();
    rf->rfalWorker();
    return rf->rfalWakeUpModeHasWoke();
#endif
}
void detection_yield();
void detection_suspend();
void detection_tick();
uint32_t detection_due(uint32_t now);

bool power(bool on) {
    if (on == nfc_reader_powered()) return !on || health.health!=NfcHealth::Failed;
    instance.powerControl(POWER_NFC, on);
    if (on) {
        ++health.init_attempts;
        if (!nfc_reader_powered() || !instance.initNFC()) {
            ++health.init_failures;health.health=NfcHealth::Failed;
            instance.powerControl(POWER_NFC,false);return false;
        }
        health.health=NfcHealth::Ready;
    }
    return nfc_reader_powered()==on;
}
void notify(rfalNfcState state) {
    if (state == RFAL_NFC_STATE_ACTIVATED) ready = true;
}
void finish(NfcReadStatus status) {
    cancel_pending=false;
    if(!result){nfc_reader_release(NfcOwner::Reader);return;}
    if(status!=NfcReadStatus::Ok){
        result->memory_length=0;memset(result->memory,0,sizeof(result->memory));
        result->payload_kind=NfcPayloadKind::None;result->payload_length=0;
        result->payload_complete=false;result->record_count=0;memset(result->payload,0,sizeof(result->payload));
    }
    memory_expected=memory_offset=0;
    switch(status){
        case NfcReadStatus::Ok:++stats.completed;break;
        case NfcReadStatus::Unsupported:++stats.unsupported;break;
        case NfcReadStatus::Error:++stats.errors;break;
        case NfcReadStatus::Timeout:++stats.timeouts;break;
        case NfcReadStatus::Cancelled:++stats.cancelled;break;
        default:break;
    }
    result->status = status;
    finished=millis();
    nfc_note_operation(mode==NfcReadMode::CardInfo?NfcOperation::Info:mode==NfcReadMode::Ndef?NfcOperation::Ndef:NfcOperation::Memory,status,finished-started);
    nfc_reader_release(NfcOwner::Reader);
    if(discard_pending){discard_pending=false;request=0;clear_result();}
}
void append(const char* fmt, ...) {
    size_t n = strlen(result->text);
    if (n >= sizeof(result->text)-1) return;
    va_list args;
    va_start(args, fmt);
    vsnprintf(result->text+n, sizeof(result->text)-n, fmt, args);
    va_end(args);
}
void payload(NfcPayloadKind kind,const char* prefix,nfc_ndef::Bytes value) {
    if(result->payload_kind!=NfcPayloadKind::None)return;
    const size_t prefix_len=prefix?strlen(prefix):0;
    if(prefix_len>sizeof(result->payload)||value.size>sizeof(result->payload)-prefix_len)return;
    result->payload_kind=kind;
    if(prefix_len)memcpy(result->payload,prefix,prefix_len);
    if(value.size)memcpy(result->payload+prefix_len,value.data,value.size);
    result->payload_length=prefix_len+value.size;result->payload_complete=true;
}
void inspect_record(const nfc_ndef::Record& record,void*) {
    ++result->record_count;
    nfc_ndef::Bytes value;
    const char* prefix=nullptr;
    if(nfc_ndef::text(record,value)){
        append("Text: %.*s\n",int(value.size),(const char*)value.data);
        payload(NfcPayloadKind::Text,nullptr,value);
    }else if(nfc_ndef::uri(record,prefix,value)){
        const char* name=!strcmp(prefix,"tel:")?"Phone":!strcmp(prefix,"mailto:")?"Email":
            !*prefix&&value.size>=4&&!memcmp(value.data,"sms:",4)?"SMS":
            !*prefix&&value.size>=4&&!memcmp(value.data,"geo:",4)?"Location":!strncmp(prefix,"http",4)?"URL":"URI";
        append("%s: %s%.*s\n",name,prefix,int(value.size),(const char*)value.data);
        payload(NfcPayloadKind::Uri,prefix,value);
    }else if(record.tnf==2){
        // MIME data can contain Wi-Fi credentials, contacts or binary data.
        // Show only the type, never dump, execute or persist arbitrary bytes.
        append("MIME: %.*s (%u bytes)\n",int(record.type.size),(const char*)record.type.data,unsigned(record.payload.size));
    }else if(record.tnf==4){
        append("External record (%u bytes)\n",unsigned(record.payload.size));
    }else append("Record TNF %u (%u bytes, content omitted)\n",unsigned(record.tnf),unsigned(record.payload.size));
}
NfcReadStatus read_ndef(rfalNfcDevice* dev) {
    NdefClass ndef(&NFCReader);
    ndefInfo info={};
    if(!nfc_manager_remaining_ms(NfcOwner::Reader,millis()))return NfcReadStatus::Timeout;
    if (ndef.ndefPollerContextInitialization(dev)!=ST_ERR_NONE ||
        ndef.ndefPollerNdefDetect(&info)!=ST_ERR_NONE) {
        append("No readable NDEF message");
        return NfcReadStatus::Unsupported;
    }
    append("NDEF area: %lu bytes | %s\n",(unsigned long)info.areaLen,
        info.state==NDEF_STATE_READONLY?"Read-only":info.state==NDEF_STATE_READWRITE||info.state==NDEF_STATE_INITIALIZED?"Read/write":"Unknown access");
    append("Message: %lu bytes\n",(unsigned long)info.messageLen);
    if(info.messageLen>nfc_ndef::MaxMessage){append("Message exceeds reader limit");return NfcReadStatus::Unsupported;}
    if(info.state==NDEF_STATE_INITIALIZED){append("Empty formatted tag");return NfcReadStatus::Ok;}
    // Reuse the already-allocated PSRAM Type 2 memory buffer while reading
    // NDEF; these modes are mutually exclusive. Do not publish raw snapshots.
    static_assert(nfc_ndef::MaxMessage<=sizeof(NfcReadResult::memory),"NDEF scratch budget");
    uint32_t actual=0;
    if(!nfc_manager_remaining_ms(NfcOwner::Reader,millis()))return NfcReadStatus::Timeout;
    const auto rc=ndef.ndefPollerReadRawMessage(result->memory,nfc_ndef::MaxMessage,&actual);
    const bool ok=rc==ST_ERR_NONE && actual==info.messageLen &&
        nfc_ndef::walk({result->memory,actual},inspect_record,nullptr);
    memset(result->memory,0,nfc_ndef::MaxMessage);
    if(!ok){append("Invalid or unsupported NDEF message");return NfcReadStatus::Error;}
    return NfcReadStatus::Ok;
}
NfcReadStatus read_memory() {
    if(result->technology==NfcTechnology::V && mode==NfcReadMode::Memory){
        uint8_t info[32]={};uint16_t got=0;
        if(result->uid_length!=8||NFCReader.rfalNfcvPollerGetSystemInformation(2,result->uid,info,sizeof(info),&got)!=ST_ERR_NONE||
           got<12||info[0]!=0||memcmp(info+2,result->uid,8)){append("Type 5 geometry unavailable");return NfcReadStatus::Unsupported;}
        unsigned pos=10;const auto flags=info[1];
        if(flags&1)++pos;if(flags&2)++pos;
        if(!(flags&4)||pos+2>got||(info[pos+1]&0xe0)){append("Type 5 memory layout unsupported");return NfcReadStatus::Unsupported;}
        const unsigned blocks=unsigned(info[pos])+1,unit=unsigned(info[pos+1])+1;
        if(blocks*unit>sizeof(result->memory)){append("Memory exceeds capture limit");return NfcReadStatus::Unsupported;}
        result->memory_unit=unit;result->memory_first=0;
        memory_expected=blocks*unit;memory_offset=0;
        append("Type 5: %u blocks x %u bytes; read access only",blocks,unit);
        return NfcReadStatus::Pending;
    }
    // Only NFC-A Type 2, free-read capability container, no authentication,
    // no manufacturer, lock, configuration or password pages in snapshots.
    if (!result->nfca || result->sak!=0){append("Physical memory unavailable; use Card Info or NDEF");return NfcReadStatus::Unsupported;}
    uint8_t block[16]; uint16_t got=0;
    if (NFCReader.rfalT2TPollerRead(0,block,sizeof(block),&got)!=ST_ERR_NONE || got!=16)
        return NfcReadStatus::Error;
    unsigned size=unsigned(block[14])*8;
    if (block[12]!=0xE1 || (block[13]>>4)!=1 || (block[15]&0xF0)!=0 ||
        size<16 || size>sizeof(result->memory)) return NfcReadStatus::Unsupported;
    result->memory_unit=4;result->memory_first=4;
    append("Type 2: %u user bytes; %s",size,(block[15]&15)==15?"read-only":(block[15]&15)==0?"write access advertised":"write access restricted");
    memory_expected=size;memory_offset=0;
    return NfcReadStatus::Pending;
}
void memory_step() {
    // Small chunks per cooperative scheduler pass so a large tag doesn't
    // monopolize the UI task or SPI bus. No partial data is published.
    for(unsigned pass=0;pass<4&&memory_offset<memory_expected;++pass) {
        if(!nfc_manager_remaining_ms(NfcOwner::Reader,millis())){finish(NfcReadStatus::Timeout);return;}
        if(result->technology==NfcTechnology::V){
            uint8_t block[35];uint16_t got=0;const unsigned unit=result->memory_unit;
            if(NFCReader.rfalNfcvPollerReadSingleBlock(2,result->uid,uint8_t(memory_offset/unit),block,sizeof(block),&got)!=ST_ERR_NONE||
               got!=unit+1||block[0]!=0){append(" Block unreadable/protected");finish(NfcReadStatus::Error);return;}
            memcpy(result->memory+memory_offset,block+1,unit);memory_offset+=unit;continue;
        }
        uint8_t block[16];uint16_t got=0;
        unsigned base=memory_offset+16<=memory_expected?memory_offset:memory_expected-16;
        if(NFCReader.rfalT2TPollerRead(4+base/4,block,sizeof(block),&got)!=ST_ERR_NONE||got!=16){
            finish(NfcReadStatus::Error);return;
        }
        unsigned count=16-(memory_offset-base);
        memcpy(result->memory+memory_offset,block+(memory_offset-base),count);
        memory_offset+=count;
    }
    if(memory_offset==memory_expected){result->memory_length=memory_expected;finish(NfcReadStatus::Ok);}

}
}
NfcReaderStats nfc_reader_stats(){return stats;}
NfcHealthStats nfc_health_stats(){return health;}
void nfc_note_operation(NfcOperation op,NfcReadStatus status,uint32_t duration){
    if(unsigned(op)>=unsigned(NfcOperation::Count))return;
    auto& s=health.operations[unsigned(op)];
    switch(status){case NfcReadStatus::Ok:++s.ok;break;case NfcReadStatus::Error:case NfcReadStatus::Unsupported:++s.failed;break;
        case NfcReadStatus::Cancelled:++s.cancelled;break;case NfcReadStatus::Timeout:++s.timed_out;break;default:return;}
    s.last_ms=duration;if(duration>s.max_ms)s.max_ms=duration;
}
const char* nfc_technology_name(NfcTechnology t){
    switch(t){case NfcTechnology::A:return "NFC-A";case NfcTechnology::B:return "NFC-B";case NfcTechnology::F:return "NFC-F";case NfcTechnology::V:return "NFC-V";default:return "Unknown";}
}
const char* nfc_card_family(const NfcReadResult& r){
    if(r.technology==NfcTechnology::A){
        switch(r.sak){case 0x00:return "Type 2 candidate (NTAG / Ultralight)";case 0x08:return "Classic 1K compatible";case 0x18:return "Classic 4K compatible";case 0x09:return "Classic Mini compatible";default:if(r.sak&0x20)return "ISO-DEP (Type 4 candidate)";return "Other NFC-A";}
    }
    switch(r.technology){case NfcTechnology::B:return "ISO 14443B (Type 4 candidate)";case NfcTechnology::F:return "FeliCa (Type 3 candidate)";case NfcTechnology::V:return "ISO 15693 (Type 5 candidate)";default:return "Unknown card family";}
}
bool nfc_reader_powered() { return instance.pmu.isEnableDLDO1(); }
NfcOwner nfc_reader_owner() { return owner; }
NfcPowerProfile nfc_manager_power_profile(){
    if(!nfc_reader_powered())return NfcPowerProfile::Off;
    return owner==NfcOwner::None?NfcPowerProfile::Standby:owner==NfcOwner::Detector?NfcPowerProfile::LowPowerDetect:NfcPowerProfile::Normal;
}
const char* nfc_power_profile_name(NfcPowerProfile profile){
    switch(profile){
        case NfcPowerProfile::Off:return "Off";
        case NfcPowerProfile::Standby:return "Standby";
        case NfcPowerProfile::Normal:return "Normal";
        case NfcPowerProfile::LowPowerDetect:return "Low Power Detect";
    }
    return "Unknown";
}
// Production admission remains Normal-only until physical acceptance.
// The scoped trial API is the only experimental Low Power Detect entry.
bool nfc_manager_profile_available(NfcPowerProfile profile){return profile==NfcPowerProfile::Normal;}
uint32_t nfc_manager_remaining_ms(NfcOwner who,uint32_t now){
    if(who==NfcOwner::None||owner!=who)return 0;
    if(who==NfcOwner::Detector){const uint32_t age=now-detection.started;return age>=detection.duration?0:detection.duration-age;}
    const uint32_t elapsed=now-lease_started;
    return elapsed>=lease_duration?0:lease_duration-elapsed;
}
bool nfc_manager_acquire(NfcOwner who,NfcPowerProfile profile,uint32_t duration_ms) {
    if(!nfc_manager_profile_available(profile)||who<=NfcOwner::None||who>NfcOwner::Emulator)return false;
    if (stop_all_pending || radio_control_nfc_saving() || radio_usb_spi_paused() || !tool_policy_enabled("NFC") ||
        !radio_mode_allows(RadioKind::Nfc) || radio_manager_stats().suspended ||
        (who==NfcOwner::Writer&&!tool_policy_enabled("tool:nfc/writer")) ||
        (who==NfcOwner::Emulator&&!tool_policy_enabled("tool:nfc/emulator")) ||
        !spi_bus_ui_ready(SpiClient::Nfc)||!i2c_bus_ready(0x34)) return false;
    // Preempt only the detection trial, never another manual owner.
    if(owner==NfcOwner::Detector||detection.read)detection_yield();
    if(owner!=NfcOwner::None)return false;
    const uint32_t cap=who==NfcOwner::Reader?NFC_NDEF_READ_MS:who==NfcOwner::Writer?NFC_WRITE_MS:NFC_RESERVED_SESSION_MS;
    lease_started=millis();lease_duration=!duration_ms||duration_ms>cap?cap:duration_ms;
    owner=who;cancel_pending=false;
    if(!power(true)){owner=NfcOwner::None;lease_duration=0;return false;}
    return true;
}
bool nfc_reader_acquire(NfcOwner who,uint32_t duration_ms){return nfc_manager_acquire(who,NfcPowerProfile::Normal,duration_ms);}
void nfc_reader_release(NfcOwner who) {
    if (who==NfcOwner::None || owner!=who) return;
    if(who==NfcOwner::Detector){
        if(!spi_bus_ui_ready(SpiClient::Nfc))return;
        if(!detection_hw_stop()){++detection_stats.failures;health.health=NfcHealth::Failed;manual_power=false;power(false);}
    }else NFCReader.rfalNfcDeactivate(false);
    owner=NfcOwner::None;lease_duration=0;cancel_pending=false;
    if (!manual_power) power(false);
}
bool nfc_reader_set_powered(bool on) {
    if (on && (stop_all_pending || radio_control_nfc_saving() || radio_usb_spi_paused() || !tool_policy_enabled("NFC") || !radio_mode_allows(RadioKind::Nfc) ||
               radio_manager_stats().suspended || (!nfc_reader_powered()&&(!spi_bus_ui_ready(SpiClient::Nfc)||!i2c_bus_ready(0x34))))) return false;
    if(!on&&nfc_reader_powered()&&(!spi_bus_ui_ready(SpiClient::Nfc)||!i2c_bus_ready(0x34))){
        if(owner==NfcOwner::Reader)cancel_pending=true;
        return false;
    }
    if (!on && owner==NfcOwner::Emulator)nfc_emulator_stop();
    if (!on && owner==NfcOwner::Reader){
        if(!spi_bus_ui_ready(SpiClient::Nfc)){cancel_pending=true;return false;}
        if(request&&result&&result->status==NfcReadStatus::Pending)finish(NfcReadStatus::Cancelled);
        else nfc_reader_release(NfcOwner::Reader);
    }
    if (!on && owner!=NfcOwner::None) return false;
    manual_power=on;
    if(!power(on)){manual_power=false;return false;}
    return nfc_reader_powered()==on;
}
bool nfc_reader_manual_powered(){return manual_power&&nfc_reader_powered();}
void nfc_reader_release_manual(){
    manual_power=false;
    if(owner==NfcOwner::None)power(false);
}
// Called only with UI SPI admission by radio reconciliation / manager tick.
static void end_lease(NfcReadStatus reason){
    switch(owner){
        case NfcOwner::Reader:
            if(request&&result&&result->status==NfcReadStatus::Pending)finish(reason);
            else nfc_reader_release(NfcOwner::Reader);
            break;
        case NfcOwner::Writer:
            nfc_write_screen_stop(reason);
            // A direct lease without a screen session is also revocable.
            nfc_reader_release(NfcOwner::Writer);
            break;
        case NfcOwner::Emulator:
            if(nfc_emulator_running()){
                if(reason==NfcReadStatus::Timeout)nfc_emulator_tick();
                else nfc_emulator_stop();
            }
            nfc_reader_release(NfcOwner::Emulator);
            break;
        case NfcOwner::Detector:nfc_reader_release(NfcOwner::Detector);break;
        case NfcOwner::Mifare:
            // Reserved legacy worker must finish cooperatively; never cut
            // its rail while it owns RFAL.
            if(mifare_dict_running()){mifare_dict_request_stop();return;}
            mifare_screen_stop();
            nfc_reader_release(NfcOwner::Mifare);
            break;
        default:break;
    }
}
void nfc_reader_suspend_idle(){
    if(!radio_control_nfc_saving())return;
    manual_power=false;
    detection_suspend();
    if(owner!=NfcOwner::None&&spi_bus_ui_ready(SpiClient::Nfc)&&i2c_bus_ready(0x34)){
        auto previous=owner;end_lease(NfcReadStatus::Cancelled);
        if(previous!=owner)++health.smart_cancels;
    }
    if(owner==NfcOwner::None&&nfc_reader_powered()&&spi_bus_ui_ready(SpiClient::Nfc)&&i2c_bus_ready(0x34))power(false);
}
static void drain_stop_all(){
    // A policy/UI callback can run while SD or LoRa owns the shared bus.
    // Keep the claim until safe teardown; never deactivate underneath it.
    if(mifare_dict_running()){mifare_dict_request_stop();return;}
    if(!spi_bus_ui_ready(SpiClient::Nfc)||!i2c_bus_ready(0x34))return;
    if(detection_active())nfc_detection_cancel(detection.id);
    nfc_emulator_stop();
    nfc_write_screen_stop();
    mifare_screen_stop();
    // All known writers/MIFARE workers are now stopped. A direct UI lease
    // has no outstanding worker and can also be revoked globally.
    if(owner==NfcOwner::Writer||owner==NfcOwner::Mifare)nfc_reader_release(owner);
    stop_all_pending=!nfc_reader_set_powered(false);
}
void nfc_reader_stop_all() {
    stop_all_pending=true;
    manual_power=false;
    if(detection_active())nfc_detection_revoke();
    nfc_screen_clear_result();
    nfc_saved_screen_stop();
    nfc_memory_screen_stop();
    nfc_write_screen_hidden();
    // Completed unclaimed content must not survive an explicit global stop.
    // A pending direct request still receives its cancellation status.
    if(request&&result&&result->status!=NfcReadStatus::Pending){request=0;clear_result();}
    drain_stop_all();
}
bool nfc_classic_sak(uint8_t sak){return sak==8||sak==0x18||sak==9;}
bool nfc_begin_poll(NfcOwner who,bool all,void (*callback)(rfalNfcState)){
    if((who!=NfcOwner::Reader&&who!=NfcOwner::Writer)||
       owner!=who||!nfc_manager_remaining_ms(who,millis())||!callback||!nfc_reader_powered()||
       !radio_mode_allows(RadioKind::Nfc)||radio_control_nfc_saving()||
       radio_usb_spi_paused()||!spi_bus_ui_ready(SpiClient::Nfc))return false;
    rfalNfcDiscoverParam p={};
    p.devLimit=1;p.techs2Find=RFAL_NFC_POLL_TECH_A;
    if(all){p.techs2Find|=RFAL_NFC_POLL_TECH_B|RFAL_NFC_POLL_TECH_F|RFAL_NFC_POLL_TECH_V;p.nfcfBR=RFAL_BR_212;}
    p.GBLen=RFAL_NFCDEP_GB_MAX_LEN;p.notifyCb=callback;p.totalDuration=1000U;
    if(NFCReader.rfalNfcDiscover(&p)==ST_ERR_NONE)return true;
    ++health.discovery_errors;return false;
}
static void discover(){
    if(!nfc_begin_poll(NfcOwner::Reader,mode!=NfcReadMode::Type2Memory,notify))finish(NfcReadStatus::Error);
}
NfcRequest nfc_reader_foreground(NfcReadMode requested){
    if(requested!=NfcReadMode::Ndef && requested!=NfcReadMode::CardInfo && requested!=NfcReadMode::Memory)return 0;
    const auto id=nfc_reader_request(requested,requested==NfcReadMode::CardInfo?NFC_CARD_INFO_MS:requested==NfcReadMode::Ndef?NFC_NDEF_READ_MS:NFC_MEMORY_READ_MS);
    if(id)foreground_read=true;
    return id;
}
static NfcRequest request_read(NfcReadMode requested, uint32_t timeout_ms) {
    if(radio_control_nfc_saving()||!radio_mode_allows(RadioKind::Nfc)||radio_manager_stats().suspended)return 0;
    if(!tool_policy_enabled("tool:nfc/reader"))return 0;
    if(requested==NfcReadMode::Memory&&(!tool_policy_enabled("tool:nfc/reader")||!tool_policy_enabled("tool:nfc/memory")))return 0;
    if (requested!=NfcReadMode::CardInfo && requested!=NfcReadMode::Ndef && requested!=NfcReadMode::Type2Memory && requested!=NfcReadMode::Memory) return 0;
    if(request&&result->status!=NfcReadStatus::Pending&&millis()-finished>=30000){request=0;clear_result();}
    if(request)return 0;
    auto* mem=tw_memory::allocate(MemoryOwner::NFC,sizeof(NfcReadResult));if(!mem)return 0;
    result=new(mem) NfcReadResult{};
    const uint32_t cap=requested==NfcReadMode::CardInfo?NFC_CARD_INFO_MS:requested==NfcReadMode::Ndef?NFC_NDEF_READ_MS:NFC_MEMORY_READ_MS;
    const uint32_t duration=timeout_ms<1000?1000:timeout_ms>cap?cap:timeout_ms;
    started=millis();
    if(!nfc_reader_acquire(NfcOwner::Reader,duration)){clear_result();return 0;}
    if (++serial==0) ++serial;
    request=serial; mode=requested; result->status=NfcReadStatus::Pending;
    ready=false;cancel_pending=false;discard_pending=false;foreground_read=false;
    discover();
    return request;
}
NfcRequest nfc_reader_request(NfcReadMode requested,uint32_t timeout_ms){
    if(requested<=NfcReadMode::Memory&&tool_policy_enabled("tool:nfc/reader")&&!radio_usb_spi_paused()&&
       !radio_control_nfc_saving()&&radio_mode_allows(RadioKind::Nfc)&&spi_bus_ui_ready(SpiClient::Nfc))detection_yield();
    return request_read(requested,timeout_ms);
}
NfcReadStatus nfc_reader_status(NfcRequest id) {
    if(!id||id!=request||!result)return NfcReadStatus::Invalid;
    if(result->status!=NfcReadStatus::Pending&&millis()-finished>=30000u)return NfcReadStatus::Invalid;
    return result->status;
}
bool nfc_reader_take(NfcRequest id,NfcReadResult& out) {
    auto state=nfc_reader_status(id);
    if (state==NfcReadStatus::Invalid || state==NfcReadStatus::Pending) return false;
    out=*result; request=0; clear_result(); return true;
}
bool nfc_reader_cancel(NfcRequest id) {
    if (nfc_reader_status(id)!=NfcReadStatus::Pending) return false;
    if(!spi_bus_ui_ready(SpiClient::Nfc)||!i2c_bus_ready(0x34)){cancel_pending=true;return true;}
    finish(NfcReadStatus::Cancelled); return true;
}
void nfc_reader_abandon(NfcRequest id){
    const auto state=nfc_reader_status(id);
    if(state==NfcReadStatus::Invalid)return;
    if(state==NfcReadStatus::Pending){discard_pending=true;nfc_reader_cancel(id);return;}
    request=0;discard_pending=false;clear_result();
}
static uint32_t result_expiry_ms(uint32_t now){
    if(!request||!result||result->status==NfcReadStatus::Pending)return UINT32_MAX;
    const uint32_t age=now-finished;
    return age>=30000u?0u:30000u-age;
}
uint32_t nfc_reader_expiry_ms(uint32_t now){
    if(stop_all_pending)return 0;
    const auto result_due=result_expiry_ms(now);
    const auto lease_due=owner==NfcOwner::None||owner==NfcOwner::Detector?UINT32_MAX:nfc_manager_remaining_ms(owner,now);
    const auto due=detection_due(now);
    const auto base=result_due<lease_due?result_due:lease_due;
    return due<base?due:base;
}
bool nfc_reader_tick_ready(){
    if(stop_all_pending)return true;
    if(owner==NfcOwner::Emulator||owner==NfcOwner::Reader)return true;
    if(detection_active()&&owner==NfcOwner::Detector&&detection_irq())return true;
    if(detection_active()&&((detection.state==NfcDetectionState::Reading&&nfc_reader_status(detection.read)!=NfcReadStatus::Pending)||(detection.state==NfcDetectionState::Result&&nfc_reader_status(detection.read)==NfcReadStatus::Invalid)))return true;
    return (owner!=NfcOwner::None&&radio_control_nfc_saving())||nfc_reader_expiry_ms(millis())==0;
}
void nfc_reader_tick(){
    if(stop_all_pending){drain_stop_all();return;}
    detection_tick();
    if(result_expiry_ms(millis())==0){request=0;clear_result();}
    if(owner==NfcOwner::None||owner==NfcOwner::Detector)return;
    // Never enter the driver while another SPI owner holds the bus.
    if(!spi_bus_ui_ready(SpiClient::Nfc)||!i2c_bus_ready(0x34))return;
    if(radio_control_nfc_saving()){nfc_reader_suspend_idle();return;}
    if(!radio_mode_allows(RadioKind::Nfc)||!tool_policy_enabled("NFC")){
        end_lease(NfcReadStatus::Cancelled);return;
    }
    if(owner==NfcOwner::Reader&&cancel_pending){finish(NfcReadStatus::Cancelled);return;}
    if(!nfc_manager_remaining_ms(owner,millis())){end_lease(NfcReadStatus::Timeout);return;}
    if(owner==NfcOwner::Emulator){nfc_emulator_tick();return;}
    if(owner!=NfcOwner::Reader)return;
    if(!request||!result||result->status!=NfcReadStatus::Pending){nfc_reader_release(NfcOwner::Reader);return;}
    if(foreground_read&&(power_screen_off()||power_screen_locked()||pin_lock_active())){
        finish(NfcReadStatus::Cancelled);return;
    }
    if(!tool_policy_enabled("tool:nfc/reader")||(mode==NfcReadMode::Memory&&!tool_policy_enabled("tool:nfc/memory"))){
        finish(NfcReadStatus::Cancelled);return;
    }
    if(memory_expected){memory_step();return;}
    NFCReader.rfalNfcWorker();
    if (!ready) return;
    if(!nfc_manager_remaining_ms(NfcOwner::Reader,millis())){finish(NfcReadStatus::Timeout);return;}
    rfalNfcDevice* dev=nullptr;
    if (NFCReader.rfalNfcGetActiveDevice(&dev)!=ST_ERR_NONE || !dev || !dev->nfcidLen) {
        finish(NfcReadStatus::Error); return;
    }
    result->uid_length=dev->nfcidLen>10?10:dev->nfcidLen;
    memcpy(result->uid,dev->nfcid,result->uid_length);
    switch(dev->type){
        case RFAL_NFC_LISTEN_TYPE_NFCA:result->technology=NfcTechnology::A;break;
        case RFAL_NFC_LISTEN_TYPE_NFCB:result->technology=NfcTechnology::B;break;
        case RFAL_NFC_LISTEN_TYPE_NFCF:result->technology=NfcTechnology::F;break;
        case RFAL_NFC_LISTEN_TYPE_NFCV:result->technology=NfcTechnology::V;break;
        default:break;
    }
    result->nfca=result->technology==NfcTechnology::A;
    if(result->technology!=NfcTechnology::Unknown)++health.discovered[unsigned(result->technology)-1];
    if (result->nfca) {
        result->sak=dev->dev.nfca.selRes.sak;
        result->atqa[0]=dev->dev.nfca.sensRes.anticollisionInfo;
        result->atqa[1]=dev->dev.nfca.sensRes.platformInfo;
    }
    const bool classic=result->nfca&&nfc_classic_sak(result->sak);
    if(classic&&mode==NfcReadMode::Ndef){append("Protected Classic memory; NDEF access not supported");finish(NfcReadStatus::Unsupported);return;}
    auto state=mode==NfcReadMode::Ndef?read_ndef(dev):(mode==NfcReadMode::Type2Memory||mode==NfcReadMode::Memory)?read_memory():NfcReadStatus::Ok;
    if(mode==NfcReadMode::CardInfo)append("Identity only; NDEF not checked");
    if(state!=NfcReadStatus::Pending)finish(state);
}

// Experimental detection lifecycle. No RFAL service while Armed unless
// the controller's IRQ line is asserted. All state lives on the UI task.
namespace {
bool detection_allowed(){
    return !stop_all_pending&&radio_mode_allows(RadioKind::Nfc)&&tool_policy_enabled("NFC")&&tool_policy_enabled("tool:nfc/reader")&&
        !radio_usb_spi_paused()&&!radio_manager_stats().suspended&&!power_shutting_down();
}
bool detection_awake(){
    return !radio_control_nfc_saving()&&!power_screen_off()&&!power_screen_locked()&&!pin_lock_active()&&!power_is_asleep()&&!power_motion_glance();
}
bool detection_bus_ready(){return i2c_bus_ready(0x34)&&spi_bus_ui_ready(SpiClient::Nfc);}
void detection_cooldown(uint32_t ms){
    detection.state=NfcDetectionState::Cooldown;detection.cooldown_started=millis();detection.cooldown_ms=ms;
}
void detection_discard(){
    if(detection.read){auto id=detection.read;detection.read=0;nfc_reader_abandon(id);}
}
bool detection_drop(){
    if(owner==NfcOwner::Detector&&!detection_bus_ready())return false;
    detection_discard();
    if(owner==NfcOwner::Detector)nfc_reader_release(NfcOwner::Detector);
    return true;
}
void detection_end(NfcDetectionState reason){
    detection.terminal=reason;detection.state=NfcDetectionState::Stopping;
    if(!detection_drop())return;
    memset(detection.uid,0,sizeof(detection.uid));detection.uid_len=0;
    detection.state=reason;
}
void detection_yield(){
    if(!detection_active()||detection.state==NfcDetectionState::Suspended||detection.state==NfcDetectionState::Stopping)return;
    if(owner!=NfcOwner::Detector&&!detection.read)return;
    if(!detection_drop())return;
    ++detection_stats.preemptions;detection_cooldown(2000);
}
void detection_suspend(){
    if(radio_control_nfc_saving())manual_power=false;
    if(!detection_active()||detection.state==NfcDetectionState::Stopping)return;
    if(detection.state!=NfcDetectionState::Suspended)++detection_stats.suspensions;
    detection.state=NfcDetectionState::Suspended;
    detection.resume_requested=false;
    memset(detection.uid,0,sizeof(detection.uid));detection.uid_len=0;
    detection_drop(); // retried once SPI becomes available
}
void detection_fail(){
    ++detection_stats.failures;
    if(++detection.failures>=3){detection_end(NfcDetectionState::Failed);return;}
    detection_cooldown(4000u*detection.failures);
}
bool detection_arm(){
    if(owner!=NfcOwner::None||request||!detection_awake())return false;
    if(!detection_bus_ready()){detection_cooldown(500);return false;}
    if(!power(true)){detection_fail();return false;}
    if(!detection_hw_start()){
        // Failed start may have modified the controller. Reset the rail;
        // normal ON reconciliation can restore a clean Standby later.
        health.health=NfcHealth::Failed;manual_power=false;power(false);detection_fail();return false;
    }
    owner=NfcOwner::Detector;
    detection.state=NfcDetectionState::Armed;++detection_stats.arms;
    return true;
}
uint32_t detection_due(uint32_t now){
    if(!detection_active())return UINT32_MAX;
    const uint32_t age=now-detection.started;
    const uint32_t life=age>=detection.duration?0:detection.duration-age;
    if(!detection_allowed()||detection.state==NfcDetectionState::Stopping)return 0;
    if(detection.state==NfcDetectionState::Suspended)return owner==NfcOwner::Detector||detection.read||detection.resume_requested?0:life;
    if(!detection_awake())return 0;
    if(detection.state==NfcDetectionState::Waiting&&owner==NfcOwner::None&&!request)return 0;
    if(detection.state==NfcDetectionState::Cooldown&&owner==NfcOwner::None&&!request){
        const uint32_t elapsed=now-detection.cooldown_started;
        const uint32_t wait=elapsed>=detection.cooldown_ms?0:detection.cooldown_ms-elapsed;
        return wait<life?wait:life;
    }
    return life;
}
void detection_tick(){
    if(!detection_active())return;
    if(detection.state==NfcDetectionState::Stopping){detection_end(detection.terminal);return;}
    if(!detection_allowed()){detection_end(NfcDetectionState::Invalid);return;}
    if(millis()-detection.started>=detection.duration){detection_end(NfcDetectionState::Expired);return;}
    if(!detection_awake()){detection_suspend();return;}
    if(detection.state==NfcDetectionState::Suspended){
        if(detection_drop()&&detection.resume_requested){
            detection.resume_requested=false;detection_cooldown(500);
        }
        return;
    }
    if(detection.state==NfcDetectionState::Waiting||detection.state==NfcDetectionState::Cooldown){
        if(detection.state==NfcDetectionState::Cooldown&&millis()-detection.cooldown_started<detection.cooldown_ms)return;
        detection_arm();return;
    }
    if(detection.state==NfcDetectionState::Armed){
        if(owner!=NfcOwner::Detector){detection_cooldown(2000);return;}
        if(!detection_irq()||!detection_bus_ready())return;
        ++detection_stats.irqs;
        const bool woke=detection_hw_service();
        // Exit wake mode with Normal discovery following. Avoid releasing
        // and reinitializing the rail on a successful transition.
        const bool stopped=detection_hw_stop();
        owner=NfcOwner::None;
        if(!stopped){health.health=NfcHealth::Failed;manual_power=false;power(false);detection_fail();return;}
        if(!woke){++detection_stats.false_triggers;if(!manual_power)power(false);detection_fail();return;}
        const auto elapsed=millis()-detection.started;
        const auto left=elapsed>=detection.duration?0:detection.duration-elapsed;
        if(left<1000){if(!manual_power)power(false);detection_end(NfcDetectionState::Expired);return;}
        const auto max_read=left<NFC_MEMORY_READ_MS?left:NFC_MEMORY_READ_MS;
        detection.read=request_read(detection.mode,max_read);
        if(!detection.read){if(!manual_power)power(false);detection_fail();return;}
        detection.state=NfcDetectionState::Reading;return;
    }
    if(detection.state==NfcDetectionState::Reading){
        auto status=nfc_reader_status(detection.read);
        if(status==NfcReadStatus::Pending)return;
        if(status!=NfcReadStatus::Ok||!result){
            // A complete no-tag timeout is the only evidence to clear
            // the remembered identity; an RF/parse error is not removal.
            if(status==NfcReadStatus::Timeout){memset(detection.uid,0,sizeof(detection.uid));detection.uid_len=0;}
            detection_discard();++detection_stats.false_triggers;detection_fail();return;
        }
        if(detection.uid_len==result->uid_length&&detection.tech==result->technology&&
           !memcmp(detection.uid,result->uid,result->uid_length)){
            ++detection_stats.duplicates;detection_discard();detection_cooldown(4000);return;
        }
        detection.uid_len=result->uid_length;detection.tech=result->technology;
        memcpy(detection.uid,result->uid,result->uid_length);
        ++detection_stats.reads;detection.failures=0;detection.state=NfcDetectionState::Result;return;
    }
    if(detection.state==NfcDetectionState::Result&&nfc_reader_status(detection.read)==NfcReadStatus::Invalid){
        detection.read=0;detection_cooldown(2000);
    }
}
}
NfcDetectionId nfc_detection_subscribe(NfcReadMode mode,uint32_t duration_ms,bool experimental){
    if(!experimental||detection_active()||!detection_allowed()||!detection_awake()||
       owner!=NfcOwner::None||request||(mode!=NfcReadMode::CardInfo&&mode!=NfcReadMode::Ndef)||
       duration_ms<1000)return 0;
    detection=Detection{};if(++detection_serial==0)++detection_serial;
    detection.id=detection_serial;detection.mode=mode;detection.started=millis();
    detection.duration=duration_ms>NFC_DETECTION_MAX_MS?NFC_DETECTION_MAX_MS:duration_ms;
    detection.state=NfcDetectionState::Waiting;return detection.id;
}
NfcDetectionState nfc_detection_state(NfcDetectionId id){
    return id&&id==detection.id?detection.state:NfcDetectionState::Invalid;
}
const char* nfc_detection_state_name(NfcDetectionState state){
    switch(state){
        case NfcDetectionState::Waiting:return "Waiting";
        case NfcDetectionState::Armed:return "Armed";
        case NfcDetectionState::Reading:return "Reading";
        case NfcDetectionState::Result:return "Result";
        case NfcDetectionState::Cooldown:return "Cooldown";
        case NfcDetectionState::Suspended:return "Suspended";
        case NfcDetectionState::Stopping:return "Stopping";
        case NfcDetectionState::Expired:return "Expired";
        case NfcDetectionState::Failed:return "Failed";
        default:return "Inactive";
    }
}
bool nfc_detection_take(NfcDetectionId id,NfcReadResult& out){
    if(nfc_detection_state(id)!=NfcDetectionState::Result||!detection_allowed()||!detection_awake()||
       millis()-detection.started>=detection.duration)return false;
    if(!nfc_reader_take(detection.read,out))return false;
    detection.read=0;detection_cooldown(2000);return true;
}
bool nfc_detection_ack(NfcDetectionId id){
    if(nfc_detection_state(id)!=NfcDetectionState::Result||!detection_allowed()||!detection_awake()||
       millis()-detection.started>=detection.duration)return false;
    detection_discard();detection_cooldown(2000);return true;
}
bool nfc_detection_cancel(NfcDetectionId id){
    if(!id||id!=detection.id||!detection_active())return false;
    detection_end(NfcDetectionState::Invalid);return true;
}
bool nfc_detection_revoke(){
    if(!detection_active())return false;
    detection.state=NfcDetectionState::Stopping;detection.terminal=NfcDetectionState::Invalid;return true;
}
void nfc_detection_user_activity(){
    if(detection.state==NfcDetectionState::Suspended&&detection_awake()&&detection_allowed()){
        // Remember the genuine wake even if the bus still prevents teardown.
        detection.resume_requested=true;
        if(owner!=NfcOwner::Detector&&!detection.read){
            detection.resume_requested=false;detection_cooldown(500);
        }
    }
}
NfcDetectionStats nfc_detection_stats(){return detection_stats;}
