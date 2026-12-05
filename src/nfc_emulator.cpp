#include "nfc_emulator.h"
#include "nfc_type4.h"
#include "spi_bus_manager.h"
#include "tool_policy.h"
#include <LilyGoLib.h>
#ifndef TWATCH_SIMULATOR
#include <esp_system.h>
#endif

namespace {
NfcType4 tag;
NfcEmulatorState state=NfcEmulatorState::Idle;
uint32_t started=0;
constexpr uint32_t SESSION_MS=60000;
rfalNfcDiscoverParam params={};
uint8_t *rx=nullptr;
uint16_t *rx_len=nullptr;
uint8_t reply[NfcType4::ReplySize];
bool exchanging=false;
void finish(NfcEmulatorState next){
    exchanging=false;rx=nullptr;rx_len=nullptr;tag=NfcType4{};
    nfc_reader_release(NfcOwner::Emulator);state=next;
}
bool discover(){
    ReturnCode rc=NFCReader.rfalNfcDiscover(&params);
    if(rc==ST_ERR_NONE){state=NfcEmulatorState::Waiting;return true;}
    finish(rc==ST_ERR_NOTSUPP?NfcEmulatorState::Unsupported:NfcEmulatorState::Error);
    return false;
}
void restart(){
    exchanging=false;rx=nullptr;rx_len=nullptr;tag.reset();
    // End the old exchange completely; never switch to polling or replay.
    NFCReader.rfalNfcDeactivate(false);
    discover();
}
}
bool nfc_emulator_running(){return state==NfcEmulatorState::Waiting||state==NfcEmulatorState::Active;}
NfcEmulatorState nfc_emulator_state(){return state;}
const char* nfc_emulator_status(){
    switch(state){
        case NfcEmulatorState::Waiting:return "Listening - tap a compatible reader";
        case NfcEmulatorState::Active:return "Reader connected - read-only NDEF";
        case NfcEmulatorState::Unsupported:return "Listen mode unsupported by NFC driver";
        case NfcEmulatorState::Busy:return "NFC busy or disabled";
        case NfcEmulatorState::Error:return "NFC emulation failed";
        case NfcEmulatorState::Timeout:return "Session ended (60 seconds)";
        default:return "Stopped";
    }
}
bool nfc_emulator_start(const NfcProfile& profile){
    if(nfc_emulator_running())return false;
    if(!tool_policy_enabled("tool:nfc/emulator")||!nfc_reader_acquire(NfcOwner::Emulator)){state=NfcEmulatorState::Busy;return false;}
    if(!tag.load(profile)){finish(NfcEmulatorState::Error);return false;}
    params={};params.compMode=RFAL_COMPLIANCE_MODE_NFC;params.devLimit=1;
    params.techs2Find=RFAL_NFC_LISTEN_TECH_A;params.totalDuration=1000;
    params.lmConfigPA.nfcidLen=RFAL_LM_NFCID_LEN_04;
    // Synthetic, session-local NFCID; never derived from a captured card.
    params.lmConfigPA.nfcid[0]=0x08;
#ifdef TWATCH_SIMULATOR
    uint32_t random=millis()^0x1728aa;
#else
    uint32_t random=esp_random();
#endif
    for(unsigned i=1;i<4;++i)params.lmConfigPA.nfcid[i]=uint8_t(random>>(8*(i-1)));
    params.lmConfigPA.SENS_RES[0]=0x04;params.lmConfigPA.SENS_RES[1]=0x00;
    params.lmConfigPA.SEL_RES=0x20; // ISO-DEP / Type 4A
    started=millis();exchanging=false;
    return discover();
}
void nfc_emulator_stop(){if(nfc_emulator_running())finish(NfcEmulatorState::Idle);}
void nfc_emulator_tick(){
    if(!nfc_emulator_running())return;
    if(!tool_policy_enabled("tool:nfc/emulator")||nfc_reader_owner()!=NfcOwner::Emulator){finish(NfcEmulatorState::Idle);return;}
    if(millis()-started>=SESSION_MS){finish(NfcEmulatorState::Timeout);return;}
    if(!spi_bus_ui_ready(SpiClient::Nfc))return;
    NFCReader.rfalNfcWorker();
    auto current=NFCReader.rfalNfcGetState();
    if(current==RFAL_NFC_STATE_IDLE){restart();return;}
    if(!exchanging){
        if(current!=RFAL_NFC_STATE_ACTIVATED)return;
        rfalNfcDevice* device=nullptr;
        if(NFCReader.rfalNfcGetActiveDevice(&device)!=ST_ERR_NONE||!device||
           device->type!=RFAL_NFC_POLL_TYPE_NFCA||device->rfInterface!=RFAL_NFC_INTERFACE_ISODEP){restart();return;}
        tag.reset();
        if(NFCReader.rfalNfcDataExchangeStart(nullptr,0,&rx,&rx_len,RFAL_FWT_NONE)!=ST_ERR_NONE){restart();return;}
        exchanging=true;state=NfcEmulatorState::Active;
    }
    // Only ISO-DEP APDUs, not raw frames or card identity.
    auto rc=NFCReader.rfalNfcDataExchangeGetStatus();
    if(rc==ST_ERR_BUSY)return;
    if(rc!=ST_ERR_NONE||!rx||!rx_len){restart();return;}
    size_t n=tag.exchange(rx,*rx_len<=256?*rx_len:0,reply,sizeof(reply));
    if(!n||NFCReader.rfalNfcDataExchangeStart(reply,n,&rx,&rx_len,RFAL_FWT_NONE)!=ST_ERR_NONE)restart();
}
