#include "gps_service.h"
#include "gps_snapshot.h"
#include <atomic>
#include "event_manager.h"
#ifndef TWATCH_SIMULATOR
#include <LilyGoLib.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/semphr.h>

namespace {
constexpr unsigned chunk_size=256;
struct Chunk { uint32_t generation,started; uint16_t len; char data[chunk_size]; };
struct Fix {
    uint32_t generation=0;
    decltype(instance.gps.location) location;
    decltype(instance.gps.date) date;
    decltype(instance.gps.time) time;
    decltype(instance.gps.satellites) satellites;
    decltype(instance.gps.altitude) altitude;
    decltype(instance.gps.speed) speed;
    decltype(instance.gps.course) course;
    decltype(instance.gps.hdop) hdop;
};
StaticSemaphore_t uart_storage;
SemaphoreHandle_t uart_guard=nullptr;
TaskHandle_t worker=nullptr;
portMUX_TYPE fix_mux=portMUX_INITIALIZER_UNLOCKED;
Fix latest;
GpsDetails latest_details;
uint32_t details_generation=0,details_at=0;
static GpsNmeaDiagnostics worker_diagnostics,fallback_diagnostics;
static uint32_t session_started=0;
void publish_details(const GpsNmeaDiagnostics& parser,uint32_t gen,uint32_t now){
    auto d=parser.details(now);
    portENTER_CRITICAL(&fix_mux);
    if(details_generation==gen){latest_details=d;details_at=now;}
    portEXIT_CRITICAL(&fix_mux);
}
uint32_t generation=0;
std::atomic<uint32_t> backlog_peak{0}, bytes_read{0}, sentences{0}, saturated_reads{0};
bool enabled=false;
void snapshot(TinyGPSPlus& parser,uint32_t gen,const GpsNmeaDiagnostics& diagnostics){
    GpsSnapshot f;
    f.valid=parser.location.isValid();
    if(f.valid){auto loc=parser.location;f.lat=loc.lat();f.lon=loc.lng();f.fix_ms=millis()-loc.age();}
    auto sats=parser.satellites;
    if(sats.isValid()&&sats.age()<5000)f.satellites=sats.value();
    auto alt=parser.altitude;f.altitude_valid=alt.isValid()&&alt.age()<5000;if(f.altitude_valid)f.altitude_m=alt.meters();
    auto speed=parser.speed;f.speed_valid=speed.isValid()&&speed.age()<5000;if(f.speed_valid)f.speed_kmph=speed.kmph();
    auto course=parser.course;f.course_valid=course.isValid()&&course.age()<5000;if(f.course_valid)f.course_deg=course.deg();
    const auto d=diagnostics.fix_details(millis());
    f.receiver_fix_known=d.fix_known;f.receiver_quality=d.quality;f.fix_type=d.fix_type;
    f.hdop_valid=d.hdop_valid;f.hdop=d.hdop;
    f.accuracy_valid=d.accuracy_valid;f.accuracy_m=d.accuracy_m;
    if(d.fix_known)f.satellites=d.used;
    gps_snapshot_publish(gen,f);
}
void publish(TinyGPSPlus& parser,uint32_t gen){
    snapshot(parser,gen,worker_diagnostics);
    Fix f;
    f.generation=gen;f.location=parser.location;f.date=parser.date;
    f.time=parser.time;f.satellites=parser.satellites;f.altitude=parser.altitude;
    f.speed=parser.speed;f.course=parser.course;f.hdop=parser.hdop;
    portENTER_CRITICAL(&fix_mux);latest=f;portEXIT_CRITICAL(&fix_mux);
    UiEvent e;e.kind=UiEventKind::GPS;e.generation=gen;event_publish(e);
}
// Only the worker reads an active UART. The UI starts/stops the session
// around driver begin/end; the mutex covers only a nonblocking bounded read,
// never parsing, an LVGL call, a power-rail change or a wait on serial data.
void parser_task(void*){
    TinyGPSPlus parser;
    uint32_t current=0,last_details=0;
    for(;;){
        Chunk chunk{};
        xSemaphoreTake(uart_guard,portMAX_DELAY);
        const bool active=enabled;
        if(active){
            chunk.generation=generation;chunk.started=session_started;
            int available=Serial1.available();
            if(available>0 && uint32_t(available)>backlog_peak.load())backlog_peak=available;
            if(available>=int(chunk_size))++saturated_reads;
            // HardwareSerial::read(buffer,n) uses zero timeout in the pinned
            // Arduino core; read only the available bytes, capped per slice.
            if(available>0)chunk.len=Serial1.read(reinterpret_cast<uint8_t*>(chunk.data),
                available>int(chunk_size)?chunk_size:unsigned(available));
        }
        xSemaphoreGive(uart_guard);
        if(!active){
            ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
            continue;
        }
        if(current!=chunk.generation){
            parser=TinyGPSPlus();current=chunk.generation;
            worker_diagnostics.reset(chunk.started);last_details=millis()-1000;
        }
        bytes_read+=chunk.len;
        bool complete=false;
        const uint32_t now=millis();
        for(unsigned i=0;i<chunk.len;++i){
            worker_diagnostics.feed(chunk.data[i],now);
            if(parser.encode(chunk.data[i])){complete=true;++sentences;}
        }
        if(uint32_t(now-last_details)>=1000){publish_details(worker_diagnostics,current,now);last_details=now;}
        if(complete)publish(parser,current);
        // UART 38400 baud: a 10ms interval delivers ~38 bytes. Block
        // between bounded reads so this task does not spin on an empty FIFO.
        ulTaskNotifyTake(pdTRUE,pdMS_TO_TICKS(10));
    }
}
void invalidate(){
    Fix f;
    instance.gps.location=f.location;instance.gps.date=f.date;
    instance.gps.time=f.time;instance.gps.satellites=f.satellites;
    instance.gps.altitude=f.altitude;instance.gps.speed=f.speed;
    instance.gps.course=f.course;instance.gps.hdop=f.hdop;
}
}
void gps_service_init(){
    if(uart_guard)return;
    uart_guard=xSemaphoreCreateMutexStatic(&uart_storage);
    if(uart_guard && xTaskCreatePinnedToCore(parser_task,"gps_uart",3072,nullptr,2,&worker,0)!=pdPASS)
        worker=nullptr; // bounded UI fallback, never fail boot
}
void gps_service_session(bool on){
    if(!ui_task_is_owner())return;
    if(uart_guard)xSemaphoreTake(uart_guard,portMAX_DELAY);
    const bool changed=enabled!=on;
    if(changed){
        enabled=on;++generation;session_started=millis();gps_snapshot_session(generation,on);
        portENTER_CRITICAL(&fix_mux);details_generation=generation;latest_details=GpsDetails{};
        latest_details.active=on;details_at=session_started;portEXIT_CRITICAL(&fix_mux);
        if(!worker)fallback_diagnostics.reset(session_started);
    }
    if(uart_guard)xSemaphoreGive(uart_guard);
    if(!changed)return;
    UiEvent ignored;event_take(UiEventKind::GPS,ignored);
    invalidate();
    if(worker)xTaskNotifyGive(worker);
}
void gps_service_tick(){
    if(!ui_task_is_owner()||!enabled)return;
    if(!worker){
        // Allocation failure: keep the prior bounded, single-owner path.
        int available=Serial1.available();
        if(available>0 && uint32_t(available)>backlog_peak.load())backlog_peak=available;
        if(available>=int(chunk_size))++saturated_reads;
        uint8_t buf[chunk_size];
        size_t n=available>0?Serial1.read(buf,available>int(chunk_size)?chunk_size:unsigned(available)):0;
        bytes_read+=n;
        bool complete=false;
        const uint32_t now=millis();
        for(size_t i=0;i<n;++i){fallback_diagnostics.feed(char(buf[i]),now);if(instance.gps.encode(char(buf[i]))){++sentences;complete=true;}}
        if(uint32_t(now-details_at)>=1000)publish_details(fallback_diagnostics,generation,now);
        if(complete)snapshot(instance.gps,generation,fallback_diagnostics);
    }
    UiEvent e;
    if(event_take(UiEventKind::GPS,e)&&e.generation==generation){
        Fix f;
        portENTER_CRITICAL(&fix_mux);f=latest;portEXIT_CRITICAL(&fix_mux);
        if(f.generation==generation){
            instance.gps.location=f.location;instance.gps.date=f.date;
            instance.gps.time=f.time;instance.gps.satellites=f.satellites;
            instance.gps.altitude=f.altitude;instance.gps.speed=f.speed;
            instance.gps.course=f.course;instance.gps.hdop=f.hdop;
        }
    }
}
GpsDetails gps_service_details(){
    portENTER_CRITICAL(&fix_mux);auto d=latest_details;const auto at=details_at;portEXIT_CRITICAL(&fix_mux);
    if(d.active&&uint32_t(millis()-at)>3000){d.fix_known=false;d.hdop_valid=false;d.accuracy_valid=false;d.visible_valid=false;d.signal_count=0;}
    return d;
}
uint32_t gps_service_backlog(){return backlog_peak.load();}
GpsServiceStats gps_service_stats(){
    GpsServiceStats s;s.bytes=bytes_read;s.sentences=sentences;s.backlog_peak=backlog_peak;
    s.saturated_reads=saturated_reads;s.worker=worker!=nullptr;return s;
}
#else
void gps_service_init(){}
void gps_service_session(bool){}
void gps_service_tick(){}
uint32_t gps_service_backlog(){return 0;}
GpsServiceStats gps_service_stats(){return {};}
GpsDetails gps_service_details(){return {};}
#endif
