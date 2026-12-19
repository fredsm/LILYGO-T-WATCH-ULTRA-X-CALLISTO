#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <algorithm>
using ReturnCode=int;
using rfalNfcState=int;
constexpr int ST_ERR_NONE=0,ST_ERR_NOTSUPP=2,ST_ERR_BUSY=3;
constexpr int RFAL_NFC_STATE_IDLE=1,RFAL_NFC_STATE_START_DISCOVERY=2,RFAL_NFC_STATE_ACTIVATED=30;
constexpr int RFAL_NFC_POLL_TECH_A=1,RFAL_NFC_POLL_TECH_B=2,RFAL_NFC_POLL_TECH_F=4,RFAL_NFC_POLL_TECH_V=8,RFAL_BR_212=1,RFAL_NFC_LISTEN_TECH_A=0x1000,RFAL_NFCDEP_GB_MAX_LEN=48;
constexpr int RFAL_NFC_POLL_TYPE_NFCA=10,RFAL_NFC_INTERFACE_ISODEP=1,RFAL_COMPLIANCE_MODE_NFC=1,RFAL_LM_NFCID_LEN_04=4;
constexpr uint32_t RFAL_FWT_NONE=0xffffffff;
struct rfalNfcDiscoverParam {int devLimit,techs2Find,GBLen,nfcfBR;void(*notifyCb)(rfalNfcState);unsigned totalDuration;bool wakeupEnabled;int compMode;struct{int nfcidLen;uint8_t nfcid[10],SENS_RES[2],SEL_RES;}lmConfigPA;};
constexpr int RFAL_NFC_LISTEN_TYPE_NFCA=1,RFAL_NFC_LISTEN_TYPE_NFCB=2,RFAL_NFC_LISTEN_TYPE_NFCF=3,RFAL_NFC_LISTEN_TYPE_NFCV=4;
struct rfalNfcDevice {int type=RFAL_NFC_LISTEN_TYPE_NFCA,rfInterface=0; struct {struct {struct {uint8_t sak=0;} selRes;struct {uint8_t anticollisionInfo=4,platformInfo=0;} sensRes;} nfca;} dev;uint8_t nfcidLen=4,nfcid[10]={2,0,0,1};};
struct SimNfc {
 // Hardware wake fixture: IRQ is explicit, not driven by tag_present or time.
 bool wake_active=false,wake_irq=false,wake_detected=true,fail_wake_start=false,fail_wake_stop=false;
 unsigned wake_starts=0,wake_stops=0,wake_services=0;
 bool startWake(){++wake_starts;if(fail_wake_start)return false;wake_active=true;wake_irq=false;return true;}
 bool stopWake(){++wake_stops;wake_active=false;wake_irq=false;return !fail_wake_stop;}
 bool serviceWake(){++wake_services;wake_irq=false;return wake_detected;}
 void(*notify)(rfalNfcState)=nullptr;bool pending=false,tag_present=true,fail_init=false,fail_discovery=false,fail_memory=false,blank_memory=false;
 rfalNfcDevice device,listener_peer;
 bool listen_supported=false,listen=false,reader_present=false,command_ready=false;
 int state=RFAL_NFC_STATE_IDLE,discovery_mask=0;
 uint8_t incoming[256]={},last_reply[256]={};uint16_t incoming_len=0,last_reply_len=0;
 int rfalNfcDiscover(const rfalNfcDiscoverParam* p){
    if(fail_discovery)return 1;
    discovery_mask=p->techs2Find;
    listen=p->techs2Find==RFAL_NFC_LISTEN_TECH_A;
    if(listen&&!listen_supported){listen=false;return ST_ERR_NOTSUPP;}
    notify=p->notifyCb;pending=true;state=RFAL_NFC_STATE_START_DISCOVERY;return 0;
 }
 void rfalNfcWorker(){
    const int tech=device.type==RFAL_NFC_LISTEN_TYPE_NFCA?1:device.type==RFAL_NFC_LISTEN_TYPE_NFCB?2:device.type==RFAL_NFC_LISTEN_TYPE_NFCF?4:device.type==RFAL_NFC_LISTEN_TYPE_NFCV?8:0;
    if(pending&&(listen?reader_present:(tag_present&&(discovery_mask&tech)))){
        pending=false;state=RFAL_NFC_STATE_ACTIVATED;
        if(listen){listener_peer.type=RFAL_NFC_POLL_TYPE_NFCA;listener_peer.rfInterface=RFAL_NFC_INTERFACE_ISODEP;}
        if(notify)notify(RFAL_NFC_STATE_ACTIVATED);
    }
 }
 int rfalNfcGetState(){return state;}
 int rfalNfcGetActiveDevice(rfalNfcDevice** p){if(!listen&&!tag_present)return 1;*p=listen?&listener_peer:&device;return 0;}
 int rfalNfcDeactivate(bool){pending=false;listen=false;command_ready=false;state=RFAL_NFC_STATE_IDLE;return 0;}
 int rfalNfcDataExchangeStart(uint8_t* tx,uint16_t len,uint8_t** rx,uint16_t** count,uint32_t){
    if(!listen||len>sizeof(last_reply))return 1;
    if(len){memcpy(last_reply,tx,len);last_reply_len=len;}
    *rx=incoming;*count=&incoming_len;return 0;
 }
 int rfalNfcDataExchangeGetStatus(){if(!reader_present)return 1;if(!command_ready)return ST_ERR_BUSY;command_ready=false;return ST_ERR_NONE;}
 void inject_apdu(const uint8_t* bytes,uint16_t len){if(len<=sizeof(incoming)){memcpy(incoming,bytes,len);incoming_len=len;command_ready=true;}}
 void rfalNfcaPollerSleep(){}
 bool fail_v_info=false;uint8_t v_blocks=8,v_block_size=4;
 int rfalNfcvPollerGetSystemInformation(uint8_t,const uint8_t* uid,uint8_t* out,uint16_t cap,uint16_t* got){
    if(fail_v_info||cap<12||!v_blocks||!v_block_size||!tag_present)return 1;
    out[0]=0;out[1]=4;memcpy(out+2,uid,8);out[10]=v_blocks-1;out[11]=v_block_size-1;*got=12;return 0;
 }
 int rfalNfcvPollerReadSingleBlock(uint8_t,const uint8_t*,uint8_t block,uint8_t* out,uint16_t cap,uint16_t* got){
    if(!tag_present||fail_memory||block>=v_blocks||cap<unsigned(v_block_size)+1)return 1;
    out[0]=0;for(unsigned i=0;i<v_block_size;++i)out[1+i]=uint8_t(block*v_block_size+i);*got=v_block_size+1;return 0;
 }
 int rfalT2TPollerRead(int page,uint8_t* out,int size,uint16_t* received){if(size<16||(fail_memory&&page>0))return 1;for(int i=0;i<16;++i)out[i]=uint8_t(page*4+i);if(blank_memory&&page>0)memset(out,0,16);if(page==0){out[10]=out[11]=0;out[12]=0xe1;out[13]=0x10;out[14]=6;out[15]=0;}*received=16;return 0;}
};
inline SimNfc NFCReader;
struct ndefConstBuffer {const uint8_t* buffer;uint32_t length;};
struct ndefConstBuffer8 {const uint8_t* buffer;uint8_t length;};
enum {NDEF_TYPE_RTD_TEXT,NDEF_TYPE_RTD_URI,NDEF_TYPE_MEDIA_WIFI,NDEF_TYPE_RTD_AAR};
enum {NDEF_URI_PREFIX_NONE,NDEF_URI_PREFIX_HTTP_WWW,NDEF_URI_PREFIX_HTTPS_WWW,NDEF_URI_PREFIX_HTTP,NDEF_URI_PREFIX_HTTPS,NDEF_URI_PREFIX_TEL};
constexpr int TEXT_ENCODING_UTF8=0;
enum {NDEF_STATE_INVALID,NDEF_STATE_INITIALIZED,NDEF_STATE_READWRITE,NDEF_STATE_READONLY};
struct ndefInfo {uint32_t areaLen=0,areaAvalableSpaceLen=0,messageLen=0;int state=NDEF_STATE_READWRITE;};
struct ndefType {int id=NDEF_TYPE_RTD_TEXT;std::string value="SIM NFC tag";int prefix=0;};
struct ndefRecord {ndefType type;};
struct ndefMessage {ndefRecord record;bool has_record=false;};
struct ndefTypeWifi {ndefConstBuffer bufNetworkSSID,bufNetworkKey;};
inline ndefType sim_ndef;
// Binary override for malformed and multiple-record fixtures. Default mock
// encodes the same on-wire Text/URI records as the firmware reader expects.
inline std::string sim_ndef_raw_override;
inline int sim_ndef_state=NDEF_STATE_READWRITE;
inline uint32_t sim_ndef_capacity=504;
inline bool sim_ndef_fail_read=false,sim_ndef_fail_write=false,sim_ndef_fail_detect=false;
inline unsigned sim_ndef_writes=0,sim_ndef_formats=0;
inline std::string sim_ndef_bytes(){
    if(sim_ndef_state==NDEF_STATE_INITIALIZED)return {};
    if(!sim_ndef_raw_override.empty())return sim_ndef_raw_override;
    const bool text=sim_ndef.id==NDEF_TYPE_RTD_TEXT;
    std::string payload;
    if(text)payload=std::string("\2en",3);
    else payload+=char(sim_ndef.prefix);
    payload+=sim_ndef.value;
    std::string raw;
    raw+=char(payload.size()<=255?0xd1:0xc1);raw+=char(1);
    if(payload.size()>255){raw+=char(0);raw+=char(0);raw+=char(payload.size()>>8);}
    raw+=char(payload.size());raw+=text?'T':'U';raw+=payload;return raw;
}
inline ndefRecord* ndefMessageGetFirstRecord(ndefMessage* m){return m->has_record?&m->record:nullptr;}
inline ndefRecord* ndefMessageGetNextRecord(ndefRecord*){return nullptr;}
class NdefClass {
public:
 explicit NdefClass(SimNfc*){}
 int ndefPollerContextInitialization(rfalNfcDevice*){return 0;}
 int ndefPollerNdefDetect(ndefInfo* info){if(sim_ndef_fail_detect||!NFCReader.tag_present)return 1;info->areaLen=sim_ndef_capacity;info->areaAvalableSpaceLen=sim_ndef_capacity;info->messageLen=uint32_t(sim_ndef_bytes().size());info->state=sim_ndef_state;return 0;}
 int ndefPollerReadRawMessage(uint8_t* out,uint32_t size,uint32_t* actual){auto raw=sim_ndef_bytes();if(sim_ndef_fail_read||raw.size()>size||!NFCReader.tag_present)return 1;*actual=uint32_t(raw.size());std::memcpy(out,raw.data(),*actual);return 0;}
 int ndefMessageDecode(ndefConstBuffer*,ndefMessage* m){m->record.type=sim_ndef;m->has_record=true;return 0;}
 int ndefRecordToType(ndefRecord* r,ndefType* t){*t=r->type;return 0;}
 int ndefGetRtdText(ndefType* t,uint8_t* enc,ndefConstBuffer8* lang,ndefConstBuffer* text){*enc=0;*lang={(const uint8_t*)"en",2};*text={(const uint8_t*)t->value.data(),uint32_t(t->value.size())};return 0;}
 int ndefGetRtdUri(ndefType* t,ndefConstBuffer* prefix,ndefConstBuffer* url){static const char* p[]={"","http://www.","https://www.","http://","https://","tel:"};const char* v=p[t->prefix%6];*prefix={(const uint8_t*)v,uint32_t(std::strlen(v))};*url={(const uint8_t*)t->value.data(),uint32_t(t->value.size())};return 0;}
 int ndefGetWifi(ndefType*,ndefTypeWifi* w){*w={{(const uint8_t*)"SIM",3},{(const uint8_t*)"SIM-KEY",7}};return 0;}
 int ndefGetRtdAar(ndefType*,ndefConstBuffer* b){*b={(const uint8_t*)"sim.app",7};return 0;}
 int ndefPollerCheckAvailableSpace(uint32_t len){return len<=sim_ndef_capacity?0:1;}
 int ndefPollerWriteRawMessage(const uint8_t* in,uint32_t len){
    ++sim_ndef_writes;
    if(sim_ndef_fail_write||!NFCReader.tag_present)return 1;
    sim_ndef_raw_override.assign(reinterpret_cast<const char*>(in),len);
    sim_ndef_state=NDEF_STATE_READWRITE;
    // Existing interaction fixtures also inspect the decoded text value.
    if(len>=5&&in[0]==0xd1&&in[1]==1&&in[2]==len-4){
        unsigned skip=in[3]=='T'?1+(in[4]&63):1;
        if(4+skip<=len){sim_ndef.id=in[3]=='T'?NDEF_TYPE_RTD_TEXT:NDEF_TYPE_RTD_URI;
            sim_ndef.prefix=in[4];sim_ndef.value.assign(reinterpret_cast<const char*>(in+4+skip),len-4-skip);}
    }
    return 0;
 }
 int ndefPollerTagFormat(void*,int){
    ++sim_ndef_formats;
    if(!NFCReader.blank_memory||!NFCReader.tag_present)return 1;
    NFCReader.blank_memory=false;sim_ndef_state=NDEF_STATE_INITIALIZED;sim_ndef_raw_override.clear();return 0;
 }
 int ndefRtdUri(ndefType* t,int prefix,const ndefConstBuffer* v){t->id=NDEF_TYPE_RTD_URI;t->prefix=prefix;t->value.assign((const char*)v->buffer,v->length);return 0;}
 int ndefRtdText(ndefType* t,int,ndefConstBuffer8*,ndefConstBuffer* v){t->id=NDEF_TYPE_RTD_TEXT;t->value.assign((const char*)v->buffer,v->length);return 0;}
 int ndefTypeToRecord(ndefType* t,ndefRecord* r){r->type=*t;return 0;}
 void ndefMessageInit(ndefMessage* m){*m={};}
 void ndefMessageAppend(ndefMessage* m,ndefRecord* r){m->record=*r;m->has_record=true;}
 int ndefPollerWriteMessage(ndefMessage* m){sim_ndef=m->record.type;return 0;}
};
