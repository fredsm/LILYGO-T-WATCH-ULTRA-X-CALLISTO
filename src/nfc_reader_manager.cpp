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
#include "spi_bus_manager.h"
#include "i2c_bus_manager.h"
#include "tool_policy.h"
#include <LilyGoLib.h>
#include <stdarg.h>
#include <string.h>

namespace {
NfcOwner owner = NfcOwner::None;
NfcReaderStats stats;
NfcHealthStats health;
bool manual_power = false, ready = false, paused = false;
NfcRequest serial = 0, request = 0;
NfcReadMode mode;
NfcReadResult* result=nullptr;
void clear_result(){
    if(result){memset(static_cast<void*>(result),0,sizeof(*result));tw_memory::release(MemoryOwner::NFC,result,sizeof(*result));result=nullptr;}
}
uint32_t started, timeout, finished;
unsigned memory_expected=0,memory_offset=0;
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
    paused=false;
    if(!result){nfc_reader_release(NfcOwner::Reader);return;}
    if(status!=NfcReadStatus::Ok){result->memory_length=0;memset(result->memory,0,sizeof(result->memory));}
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
bool nfc_reader_acquire(NfcOwner who) {
    if (radio_control_nfc_saving() || radio_usb_spi_paused() || who==NfcOwner::None || owner!=NfcOwner::None || !tool_policy_enabled("NFC") ||
        !radio_mode_allows(RadioKind::Nfc) || radio_manager_stats().suspended ||
        (who==NfcOwner::Writer&&!tool_policy_enabled("tool:nfc/writer")) ||
        (who==NfcOwner::Emulator&&!tool_policy_enabled("tool:nfc/emulator")) ||
        !spi_bus_ui_ready(SpiClient::Nfc)) return false;
    owner=who;
    if(!power(true)){owner=NfcOwner::None;return false;}
    return true;
}
void nfc_reader_release(NfcOwner who) {
    if (who==NfcOwner::None || owner!=who) return;
    NFCReader.rfalNfcDeactivate(false);
    owner=NfcOwner::None;
    if (!manual_power) power(false);
}
bool nfc_reader_set_powered(bool on) {
    if (on && (radio_control_nfc_saving() || radio_usb_spi_paused() || !tool_policy_enabled("NFC") || !radio_mode_allows(RadioKind::Nfc) ||
               radio_manager_stats().suspended || (!nfc_reader_powered()&&!spi_bus_ui_ready(SpiClient::Nfc)))) return false;
    if (!on && owner==NfcOwner::Emulator)nfc_emulator_stop();
    if (!on && (owner==NfcOwner::Reader || paused)) finish(NfcReadStatus::Cancelled);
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
bool nfc_reader_paused(){return paused;}
void nfc_reader_suspend_idle(){
    // Only a foreground wait is pausable. Leave bounded transactions and
    // active RFAL owners intact. Their normal release drops the rail.
    if(!radio_control_nfc_saving())return;
    manual_power=false;
    if(owner==NfcOwner::Reader && request && result && !timeout && !ready){
        paused=true;++health.pauses;
        nfc_reader_release(NfcOwner::Reader);
    }else if(owner==NfcOwner::None && nfc_reader_powered())power(false);
}
void nfc_reader_stop_all() {
    nfc_screen_clear_result();
    nfc_emulator_stop();
    nfc_saved_screen_stop();
    nfc_memory_screen_stop();
    nfc_write_screen_stop();
    mifare_screen_stop();
    // All known writers/MIFARE workers are now stopped. A direct UI lease
    // has no outstanding worker and can also be revoked globally.
    if(owner==NfcOwner::Writer||owner==NfcOwner::Mifare)nfc_reader_release(owner);
    nfc_reader_set_powered(false);
}
bool nfc_classic_sak(uint8_t sak){return sak==8||sak==0x18||sak==9;}
bool nfc_begin_poll(NfcOwner who,bool all,void (*callback)(rfalNfcState)){
    if((who!=NfcOwner::Reader&&who!=NfcOwner::Writer)||
       owner!=who||!callback||!nfc_reader_powered()||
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
void nfc_reader_resume(NfcRequest id){
    if(!paused || !id || id!=request || radio_control_nfc_saving())return;
    if(!radio_mode_allows(RadioKind::Nfc) || !tool_policy_enabled("tool:nfc/reader") ||
       !tool_policy_enabled("NFC")){finish(NfcReadStatus::Cancelled);return;}
    if(owner!=NfcOwner::None || radio_usb_spi_paused() || radio_manager_stats().suspended ||
       !i2c_bus_ready(0x34) || !spi_bus_ui_ready(SpiClient::Nfc))return;
    if(!nfc_reader_acquire(NfcOwner::Reader)){finish(NfcReadStatus::Error);return;}
    paused=false;ready=false;
    discover();
}
NfcRequest nfc_reader_foreground(NfcReadMode requested){
    if(requested!=NfcReadMode::Ndef && requested!=NfcReadMode::CardInfo)return 0;
    if(!tool_policy_enabled("tool:nfc/reader"))return 0;
    const auto id=nfc_reader_request(requested);
    if(id && nfc_reader_status(id)==NfcReadStatus::Pending)timeout=0;
    return id;
}
NfcRequest nfc_reader_request(NfcReadMode requested, uint32_t timeout_ms) {
    if(radio_control_nfc_saving()||!radio_mode_allows(RadioKind::Nfc)||radio_manager_stats().suspended)return 0;
    if(requested==NfcReadMode::Memory&&(!tool_policy_enabled("tool:nfc/reader")||!tool_policy_enabled("tool:nfc/memory")))return 0;
    if (requested!=NfcReadMode::CardInfo && requested!=NfcReadMode::Ndef && requested!=NfcReadMode::Type2Memory && requested!=NfcReadMode::Memory) return 0;
    if(request&&result->status!=NfcReadStatus::Pending&&millis()-finished>=30000){request=0;clear_result();}
    if(request)return 0;
    auto* mem=tw_memory::allocate(MemoryOwner::NFC,sizeof(NfcReadResult));if(!mem)return 0;
    result=new(mem) NfcReadResult{};
    if(!nfc_reader_acquire(NfcOwner::Reader)){clear_result();return 0;}
    if (++serial==0) ++serial;
    request=serial; mode=requested; result->status=NfcReadStatus::Pending;
    ready=false; started=millis(); timeout=timeout_ms<1000?1000:timeout_ms>30000?30000:timeout_ms;
    discover();
    return request;
}
NfcReadStatus nfc_reader_status(NfcRequest id) {
    return id && id==request ? result->status : NfcReadStatus::Invalid;
}
bool nfc_reader_take(NfcRequest id,NfcReadResult& out) {
    auto state=nfc_reader_status(id);
    if (state==NfcReadStatus::Invalid || state==NfcReadStatus::Pending) return false;
    out=*result; request=0; clear_result(); return true;
}
bool nfc_reader_cancel(NfcRequest id) {
    if (nfc_reader_status(id)!=NfcReadStatus::Pending) return false;
    finish(NfcReadStatus::Cancelled); return true;
}
uint32_t nfc_reader_expiry_ms(uint32_t now){
    if(!request || paused || owner==NfcOwner::Reader || !result ||
       result->status==NfcReadStatus::Pending)return UINT32_MAX;
    const uint32_t age=now-finished;
    return age>=30000u ? 0u : 30000u-age;
}
bool nfc_reader_tick_ready() {
    if(owner==NfcOwner::Emulator || owner==NfcOwner::Reader)return true;
    return nfc_reader_expiry_ms(millis())==0;
}
void nfc_reader_tick() {
    if(owner==NfcOwner::Emulator){nfc_emulator_tick();return;}
    if (owner!=NfcOwner::Reader) {
        if(nfc_reader_expiry_ms(millis())==0){request=0;clear_result();}
        return;
    }
    if(!result){nfc_reader_release(NfcOwner::Reader);return;}
    if (!tool_policy_enabled("NFC")||!radio_mode_allows(RadioKind::Nfc)||(mode==NfcReadMode::Memory&&(!tool_policy_enabled("tool:nfc/memory")||!tool_policy_enabled("tool:nfc/reader")))) {finish(NfcReadStatus::Cancelled); return;}
    if (!timeout && !tool_policy_enabled("tool:nfc/reader")){finish(NfcReadStatus::Cancelled);return;}
    if (!timeout && radio_control_nfc_saving() && !ready)return;
    if (timeout && millis()-started>=timeout) {finish(NfcReadStatus::Timeout); return;}
    if (!spi_bus_ui_ready(SpiClient::Nfc)) return;
    if(memory_expected){memory_step();return;}
    NFCReader.rfalNfcWorker();
    if (!ready) return;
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
