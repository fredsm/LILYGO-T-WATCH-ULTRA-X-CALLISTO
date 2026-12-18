#include "gps_service.h"
#include "gps_aga_protocol.h"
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
struct Chunk { uint32_t generation,started,query,aid; uint16_t len; char data[chunk_size]; };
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
// The parser task is admitted once at boot, before any receiver session.
// If admission fails, only the UI fallback parses the UART for this boot.
// Both paths therefore own the same diagnostics state exclusively; keeping
// two full satellite tables wastes several KiB of internal static DRAM.
static GpsNmeaDiagnostics diagnostics;
static uint32_t session_started=0;
uint32_t query_serial=0;
std::atomic<uint32_t> orbit_query{0};
gps_orbit::Reply orbit_reply=gps_orbit::Reply::None;
gps_orbit::Decoder fallback_orbit;
gps_orbit::Monitor fallback_monitor,worker_monitor;
gps_orbit::Observation observation;
std::atomic<uint32_t> aid_query{0};
uint32_t aid_serial=0;
gps_aiding::Signature aid_expected;
gps_aiding::Ack aid_reply;
gps_aiding::AckDecoder fallback_aid;
void read_aid(gps_aiding::AckDecoder& decoder,uint32_t gen,uint32_t query,uint8_t byte,uint32_t now){
    gps_aiding::Ack ack;
    if(!decoder.feed(byte,now,ack)||!query)return;
    portENTER_CRITICAL(&fix_mux);
    if(details_generation==gen&&query==aid_query.load()&&ack.message==aid_expected){
        aid_reply=ack;aid_query.store(0);
    }
    portEXIT_CRITICAL(&fix_mux);
}
bool nav_byte(gps_orbit::Monitor& monitor,uint32_t gen,uint8_t byte,uint32_t now){
    bool publish=false;
    bool consumed=monitor.feed(byte,now,publish);
    if(publish){
        portENTER_CRITICAL(&fix_mux);
        if(details_generation==gen)observation=monitor.sample;
        portEXIT_CRITICAL(&fix_mux);
    }
    return consumed;
}
void read_orbit(gps_orbit::Decoder& decoder,uint32_t query,uint8_t byte){
    const auto result=decoder.feed(byte);
    if(result==gps_orbit::Reply::None)return;
    portENTER_CRITICAL(&fix_mux);
    if(query && query==orbit_query.load()){
        orbit_reply=result;
        orbit_query.store(0);
    }
    portEXIT_CRITICAL(&fix_mux);
}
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
    snapshot(parser,gen,diagnostics);
    Fix f;
    f.generation=gen;f.location=parser.location;f.date=parser.date;
    f.time=parser.time;f.satellites=parser.satellites;f.altitude=parser.altitude;
    f.speed=parser.speed;f.course=parser.course;f.hdop=parser.hdop;
    portENTER_CRITICAL(&fix_mux);latest=f;portEXIT_CRITICAL(&fix_mux);
    UiEvent e;e.kind=UiEventKind::GPS;e.generation=gen;event_publish(e);
}
// Only the worker reads an active UART. The UI starts/stops the session
// around driver begin/end. The mutex covers bounded reads and command writes,
// never parsing, an LVGL call, a power-rail change or a wait on serial data.
void parser_task(void*){
    TinyGPSPlus parser;
    uint32_t current=0,last_details=0,last_query=0;
    gps_orbit::Decoder orbit;
    gps_aiding::AckDecoder aid;
    for(;;){
        Chunk chunk{};
        xSemaphoreTake(uart_guard,portMAX_DELAY);
        const bool active=enabled;
        if(active){
            chunk.generation=generation;chunk.started=session_started;chunk.query=orbit_query.load();chunk.aid=aid_query.load();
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
            worker_monitor.reset();aid.reset();
            diagnostics.reset(chunk.started);last_details=millis()-1000;
        }
        if(chunk.query!=last_query){orbit.reset();last_query=chunk.query;}
        bytes_read+=chunk.len;
        bool complete=false;
        const uint32_t now=millis();
        for(unsigned i=0;i<chunk.len;++i){
            if(chunk.query)read_orbit(orbit,chunk.query,uint8_t(chunk.data[i]));
            read_aid(aid,current,chunk.aid,uint8_t(chunk.data[i]),now);
            if(nav_byte(worker_monitor,current,uint8_t(chunk.data[i]),now))continue;
            diagnostics.feed(chunk.data[i],now);
            if(parser.encode(chunk.data[i])){complete=true;++sentences;}
        }
        if(uint32_t(now-last_details)>=1000){publish_details(diagnostics,current,now);last_details=now;}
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
gps_orbit::Observation gps_service_observation(){
    portENTER_CRITICAL(&fix_mux);
    const auto result=observation;
    portEXIT_CRITICAL(&fix_mux);
    return result;
}
bool gps_service_poll_orbits(bool database){
    if(!ui_task_is_owner() || !enabled)return false;
    uint8_t data[8];
    gps_orbit::poll(database,data);
    if(uart_guard && xSemaphoreTake(uart_guard,0)!=pdTRUE)return false;
    const bool ok=Serial1.availableForWrite()>=int(sizeof(data)) && Serial1.write(data,sizeof(data))==sizeof(data);
    if(uart_guard)xSemaphoreGive(uart_guard);
    return ok;
}
gps_orbit::Send gps_service_set_orbit(bool on){
    using gps_orbit::Send;
    if(!ui_task_is_owner() || !enabled)return Send::Busy;
    uint8_t frames[33];
    gps_orbit::request(on,frames);
    if(uart_guard && xSemaphoreTake(uart_guard,0)!=pdTRUE)return Send::Busy;
    Send result=Send::Busy;
    if(Serial1.availableForWrite()>=int(sizeof(frames))){
        if(++query_serial==0)++query_serial;
        fallback_orbit.reset();
        portENTER_CRITICAL(&fix_mux);
        orbit_reply=gps_orbit::Reply::None;
        orbit_query.store(query_serial);
        portEXIT_CRITICAL(&fix_mux);
        result=Serial1.write(frames,sizeof(frames))==sizeof(frames)?Send::Sent:Send::Partial;
        if(result==Send::Partial)orbit_query.store(0);
    }
    if(uart_guard)xSemaphoreGive(uart_guard);
    return result;
}
void gps_service_cancel_orbit_query(){orbit_query.store(0);}
gps_orbit::Reply gps_service_orbit_reply(){
    portENTER_CRITICAL(&fix_mux);
    const auto result=orbit_reply;
    portEXIT_CRITICAL(&fix_mux);
    return result;
}
gps_orbit::Send gps_service_enable_aid_ack(){
    using gps_orbit::Send;
    if(!ui_task_is_owner()||!enabled)return Send::Busy;
    uint8_t frame[17];gps_aiding::enable_ack_frame(frame);
    if(uart_guard&&xSemaphoreTake(uart_guard,0)!=pdTRUE)return Send::Busy;
    Send result=Send::Busy;
    if(Serial1.availableForWrite()>=int(sizeof(frame)))
        result=Serial1.write(frame,sizeof(frame))==sizeof(frame)?Send::Sent:Send::Partial;
    if(uart_guard)xSemaphoreGive(uart_guard);
    return result;
}
gps_orbit::Send gps_service_send_aid(const uint8_t* frame,unsigned size){
    using gps_orbit::Send;
    gps_aiding::Signature sig;
    if(!ui_task_is_owner()||!enabled||aid_query.load())return Send::Busy;
    // Locally constructed INI UTC/LLH or strictly validated dated ANO. Do not pass
    // arbitrary UBX data through to the receiver.
    if(!gps_aiding::signature(frame,size,sig)||(!gps_aga::ano_frame(frame,size)&&(sig.id!=0x40||
       !((sig.start[0]==0x10&&size==32)||(sig.start[0]==1&&size==28))||sig.start[1]!=0)))
        return Send::Partial;
    if(uart_guard&&xSemaphoreTake(uart_guard,0)!=pdTRUE)return Send::Busy;
    Send result=Send::Busy;
    if(Serial1.availableForWrite()>=int(size)){
        if(++aid_serial==0)++aid_serial;
        portENTER_CRITICAL(&fix_mux);
        aid_expected=sig;aid_reply=gps_aiding::Ack{};aid_query.store(aid_serial);
        portEXIT_CRITICAL(&fix_mux);
        result=Serial1.write(frame,size)==size?Send::Sent:Send::Partial;
        if(result==Send::Partial)aid_query.store(0);
    }
    if(uart_guard)xSemaphoreGive(uart_guard);
    return result;
}
gps_aiding::Ack gps_service_aid_reply(){
    portENTER_CRITICAL(&fix_mux);auto result=aid_reply;portEXIT_CRITICAL(&fix_mux);return result;
}
void gps_service_cancel_aid(){
    portENTER_CRITICAL(&fix_mux);aid_query.store(0);aid_reply=gps_aiding::Ack{};portEXIT_CRITICAL(&fix_mux);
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
        orbit_query.store(0);orbit_reply=gps_orbit::Reply::None;
        aid_query.store(0);aid_reply=gps_aiding::Ack{};
        observation=gps_orbit::Observation{};
        latest_details.active=on;details_at=session_started;portEXIT_CRITICAL(&fix_mux);
        if(!worker){fallback_monitor.reset();diagnostics.reset(session_started);fallback_aid.reset();}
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
        const uint32_t query=orbit_query.load(),aid=aid_query.load();
        for(size_t i=0;i<n;++i){
            if(query)read_orbit(fallback_orbit,query,buf[i]);
            read_aid(fallback_aid,generation,aid,buf[i],now);
            if(nav_byte(fallback_monitor,generation,buf[i],now))continue;
            diagnostics.feed(char(buf[i]),now);
            if(instance.gps.encode(char(buf[i]))){++sentences;complete=true;}
        }
        if(uint32_t(now-details_at)>=1000)publish_details(diagnostics,generation,now);
        if(complete)snapshot(instance.gps,generation,diagnostics);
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
gps_orbit::Observation gps_service_observation(){return {};}
bool gps_service_poll_orbits(bool){return false;}
void gps_service_cancel_orbit_query(){}
gps_orbit::Send gps_service_set_orbit(bool){return gps_orbit::Send::Simulated;}
gps_orbit::Reply gps_service_orbit_reply(){return gps_orbit::Reply::None;}
gps_orbit::Send gps_service_enable_aid_ack(){return gps_orbit::Send::Simulated;}
gps_orbit::Send gps_service_send_aid(const uint8_t*,unsigned){return gps_orbit::Send::Simulated;}
gps_aiding::Ack gps_service_aid_reply(){return {};}
void gps_service_cancel_aid(){}
void gps_service_init(){}
void gps_service_session(bool){}
void gps_service_tick(){}
uint32_t gps_service_backlog(){return 0;}
GpsServiceStats gps_service_stats(){return {};}
GpsDetails gps_service_details(){return {};}
#endif
