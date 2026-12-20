#pragma once
#include <lvgl.h>
#include <cstdint>
#include <cstdio>
#include <cmath>
#include <ctime>
#include "hardware.hpp"
constexpr int DEVICE_MAX_BRIGHTNESS_LEVEL=255;
// A firmware busy-wait must advance even while the LVGL callback owns the thread.
// Keep a deterministic sub-tick clock; do not advance LVGL recursively.
inline void (*sim_micro_tick)(uint32_t)=nullptr;
inline uint32_t micros(){
 static uint64_t us=0;const uint64_t scheduled=uint64_t(lv_tick_get())*1000;
 us+=100;if(us<scheduled)us=scheduled;
 if(sim_micro_tick)sim_micro_tick(uint32_t(us));
 return uint32_t(us);
}
inline uint32_t millis() { return lv_tick_get(); }
struct SimGpsValue {
 bool isValid() const {return sim::hardware.gps_fix;} unsigned long age() const {return 0;}
 double lat() const {return sim::hardware.gps_lat;} double lng() const {return sim::hardware.gps_lon;}
 int year() const {return 2026;} int month() const {return 1;} int day() const {return 1;}
 int hour() const {return 12;} int minute() const {return 0;} int second() const {return 0;}
 unsigned long value() const {return sim::hardware.satellites;} double meters() const {return 220;} double kmph() const {return sim::hardware.gps_speed;} double deg() const {return sim::hardware.gps_course;}
};
struct SimGps {SimGpsValue location,date,time,satellites,altitude,speed,course;};
struct SimRtc {
 inline static std::time_t base=1795608000;inline static uint32_t base_at=0;
 inline static bool integrity=true,running=true;
 bool isClockIntegrityGuaranteed()const{return integrity;}
 bool isRunning()const{return running;}
 void setDateTime(int y,int m,int d,int h,int min,int sec){
  struct tm t={};t.tm_year=y-1900;t.tm_mon=m-1;t.tm_mday=d;t.tm_hour=h;t.tm_min=min;t.tm_sec=sec;
  base=std::mktime(&t);base_at=lv_tick_get();integrity=true;
 } void hwClockRead(){}
 void getDateTime(struct tm* out) const {
  // A fixed simulated epoch advances with LVGL, not the computer's clock.
  std::time_t value=base + uint32_t(lv_tick_get()-base_at)/1000;
  *out=*std::gmtime(&value);
 }
};
enum {POWER_GPS,POWER_RADIO,POWER_NFC};
constexpr int RADIOLIB_ERR_NONE=0;
constexpr int RADIOLIB_SHAPING_NONE=0,RADIOLIB_SHAPING_0_5=2;
struct SimRadio {
 float frequency=915; bool receiving=false;
 inline static size_t pending_packet=0;inline static bool lora_modulation=false;
 void (*packet_action)()=nullptr;
 template<class... T> int beginFSK(float f,T...){frequency=f;lora_modulation=false;pending_packet=0;return 0;}
 int setDataShaping(int){return 0;}
 void clearPacketReceivedAction(){packet_action=nullptr;}
 void clearPacketSentAction(){packet_action=nullptr;}
 void setPacketReceivedAction(void(*f)()){packet_action=f;}
 void setPacketSentAction(void(*f)()){packet_action=f;}
 int startTransmit(const uint8_t*,size_t){receiving=false;if(packet_action)packet_action();return 0;}
 int finishTransmit(){return 0;}
 size_t getPacketLength(){return pending_packet;}
 int readData(uint8_t* data,size_t n){for(size_t i=0;i<n;++i)data[i]=uint8_t(i+1);pending_packet=0;return 0;}
 void inject_packet(size_t n=3){if(receiving&&packet_action){pending_packet=n;packet_action();}}
 float getSNR(){return 7.5f;}
 void setRxBoostedGainMode(bool,bool){}
 template<class... T> int begin(float f,T...){frequency=f;lora_modulation=true;pending_packet=0;return 0;}
 int setFrequency(float f,bool=false){frequency=f;return 0;}
 int startReceive(){receiving=true;return 0;}
 int standby(){receiving=false;return 0;}
 float getRSSI(bool=false){return receiving ? -110.0f + std::fmod(frequency*7+lv_tick_get()/100,65.0f) : -127;}
}; inline SimRadio radio;
struct SimPmu {int getBatteryPercent()const{return sim::hardware.watch.battery();} bool isCharging()const{return sim::hardware.watch.charging();} bool isVbusIn()const{return sim::hardware.watch.usb_power_present();} bool nfc=false,radio_rail=false;bool isEnableDLDO1()const{return nfc;}bool isEnableALDO3()const{return radio_rail;}};
// Card-detect and mount adapters read only the simulation control panel.
constexpr int EXPANDS_SD_DET=10;
constexpr int LOW=0,HIGH=1;
struct SimIo { int digitalRead(int)const{return sim::hardware.sd_ready?LOW:HIGH;} };
#include "nfc.hpp"
struct SimLilyGo { SimIo io; bool installSD(){return sim::hardware.sd_ready;} void uninstallSD(){} SimPmu pmu; bool initNFC(){return !NFCReader.fail_init;}  SimGps gps; SimRtc rtc; void powerControl(int power,bool on){if(power==POWER_NFC)pmu.nfc=on;else if(power==POWER_RADIO)pmu.radio_rail=on;} void initLoRa(){} void setBrightness(uint8_t v){sim::hardware.watch.set_brightness(v);} void vibrator() {} bool isCardReady() const { return sim::hardware.sd_ready; } };
inline SimLilyGo instance;

struct SimSerial { void println(const char* s){std::puts(s);} void print(const char* s){std::printf("%s",s);}  template<class... Args> void printf(const char* fmt, Args... args) { std::printf(fmt,args...); } };
inline SimSerial Serial;

struct SimUart {void end(){}}; inline SimUart Serial1;

#include "Arduino.h"

struct SimEsp {unsigned getFreeHeap()const{return 16*1024*1024;}};inline SimEsp ESP;

// Arduino.h defines bit(b) on the embedded target. Keep the mock compatible.
#ifndef bit
#define bit(b) (1UL << (b))
#endif
