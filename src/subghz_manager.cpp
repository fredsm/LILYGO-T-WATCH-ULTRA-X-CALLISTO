#include "subghz_manager.h"
#include "radio_manager.h"
#include "lora_screen.h"
#include "pager.h"
#include "meshtastic.h"
#include "spi_bus_manager.h"
#include <LilyGoLib.h>
#include <stdio.h>
#include <math.h>

namespace {
SubGhzOwner owner=SubGhzOwner::None;
bool is_lora=false;
float tuned=915;
uint32_t tx_at=0;
volatile bool irq=false;
SubGhzReading reading{};
constexpr int16_t busy_error=-30001, config_error=-30002, timeout_error=-30003;
void on_irq(){irq=true;}
void clear() {
    radio.clearPacketReceivedAction();
    radio.clearPacketSentAction();
    radio.standby();
    irq=false;
}
}
void sx1262_power_boot_off(){instance.powerControl(POWER_RADIO,false);}
// The pinned LilyGoLib maps POWER_RADIO to AXP2101 ALDO3. Read the
// actual PMU enable bit rather than a requested state or mesh ownership.
bool sx1262_powered(){return instance.pmu.isEnableALDO3();}
bool sx1262_power_acquire(){
    if(!radio_mode_allows(RadioKind::LoRa)||radio_manager_stats().suspended)return false;
    if(!sx1262_powered())instance.powerControl(POWER_RADIO,true);
    return sx1262_powered();
}
void sx1262_power_release_if_idle(){
    if(subghz_active()||meshtastic_is_active()||pager_is_running()||radio_mode(RadioKind::LoRa)==RadioMode::On)return;
    if(sx1262_powered())instance.powerControl(POWER_RADIO,false);
}
bool subghz_owns(SubGhzOwner who){return who!=SubGhzOwner::None&&owner==who;}
bool subghz_active(){return owner!=SubGhzOwner::None;}
bool subghz_busy(SubGhzOwner who){
    return (subghz_active()&&owner!=who)||lora_screen_is_powered()||meshtastic_is_active()||pager_is_running();
}
const char* subghz_owner_name(){
    if(lora_screen_is_powered()||meshtastic_is_active())return "Meshtastic";
    if(pager_is_running())return "Pager";
    switch(owner){
        case SubGhzOwner::LoRa:return "LoRa Radio";
        case SubGhzOwner::SubGhz:return "SX1262 Sub-GHz Radio";
        case SubGhzOwner::Scanner:return "Band Scanner";
        case SubGhzOwner::Observation:return "Radio observation";
        default:return "Idle";
    }
}
int16_t subghz_begin(SubGhzOwner who,bool lora,float freq,int sf,float bw,int cr,
                     float bitrate,float deviation,float rxBw,bool gaussian,int power,uint8_t sync){
    if(!radio_mode_allows(RadioKind::LoRa)||who==SubGhzOwner::None||subghz_busy(who))return busy_error;
    if(!isfinite(freq)||freq<150||freq>960||power<0||power>10)return config_error;
    if(!spi_bus_ui_ready(SpiClient::LoRa))return busy_error;
    if(subghz_owns(who))subghz_release(who);
    if(!sx1262_power_acquire())return busy_error;
    owner=who; is_lora=lora; tuned=freq; reading={};
    int16_t rc=lora?radio.begin(freq,bw,sf,cr,sync,power,8,1.6f)
                   :radio.beginFSK(freq,bitrate,deviation,rxBw,power,32,1.6f);
    if(!rc&&!lora)rc=radio.setDataShaping(gaussian?RADIOLIB_SHAPING_0_5:RADIOLIB_SHAPING_NONE);
    if(!rc){
        irq=false; radio.setPacketReceivedAction(on_irq);
        rc=radio.startReceive();
    }
    if(rc)subghz_release(who);
    return rc;
}
void subghz_release(SubGhzOwner who){
    if(!subghz_owns(who))return;
    clear();reading.transmitting=false;owner=SubGhzOwner::None;
    sx1262_power_release_if_idle();
}
int16_t subghz_start_tx(SubGhzOwner who,const uint8_t* data,size_t len){
    // Deliberate, single packet on our native US band only, with margin
    // at the edges. This is not a certification of regulatory compliance.
    if(!subghz_owns(who)||reading.transmitting||!spi_bus_ui_ready(SpiClient::LoRa))return busy_error;
    if((who==SubGhzOwner::Scanner||who==SubGhzOwner::Observation)||!data||!len||len>32||tuned<903||tuned>927)return config_error;
    clear();radio.setPacketSentAction(on_irq);
    int16_t rc=radio.startTransmit(data,len);
    if(rc){reading.result=rc;radio.clearPacketSentAction();radio.setPacketReceivedAction(on_irq);radio.startReceive();return rc;}
    reading.transmitting=true;tx_at=millis();reading.result=0;
    return 0;
}
void subghz_poll(SubGhzOwner who){
    if(!subghz_owns(who)||!spi_bus_ui_ready(SpiClient::LoRa))return;
    if(reading.transmitting){
        if(!irq&&millis()-tx_at<5000)return;
        bool complete=irq;
        reading.result=complete?radio.finishTransmit():timeout_error;
        clear();reading.transmitting=false;
        radio.setPacketReceivedAction(on_irq);
        int16_t rc=radio.startReceive();
        if(rc)reading.result=rc;
        return;
    }
    if(irq){
        irq=false;
        uint8_t buf[255]{};
        size_t n=radio.getPacketLength();
        if(n&&n<=sizeof(buf)&&radio.readData(buf,n)==0){
            ++reading.packets;
            reading.rssi=radio.getRSSI(true);
            reading.snr=is_lora?radio.getSNR():0;
            size_t show=who==SubGhzOwner::Observation?0:(n>32?32:n);
            for(size_t i=0;i<show;++i)snprintf(reading.payload+3*i,4,"%02X ",buf[i]);
            reading.payload[show*3]=0;
        }
        reading.result=radio.startReceive();
    }
}
SubGhzReading subghz_reading(SubGhzOwner who){
    return subghz_owns(who)?reading:SubGhzReading{};
}
