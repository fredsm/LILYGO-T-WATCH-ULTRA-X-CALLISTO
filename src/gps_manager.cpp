#include "diagnostic_log.h"
#include "gps_manager.h"
#include "track_logger.h"
#include "gps_service.h"
#include "gps_idle.h"
#include "i2c_bus_manager.h"
#include "gps_history.h"
#include "tool_policy.h"
#include "radio_manager.h"
#include "power_manager.h"
#include "pin_lock_screen.h"
#include <Preferences.h>
#include <LilyGoLib.h>
#include <math.h>
#include <initializer_list>
#include "gps_aiding.h"
#include "gps_aga.h"
#include "gps_dbd.h"
#include "gps_external.h"
#include "timezone.h"
void clock_screen_set_gps_active(bool active);

namespace {
uint32_t owners=0,paused=0;
bool powered=false,cooling=false;
GpsStationaryWindow stationary;
GpsPowerStats power_stats;
bool saving=false,monitoring=false,session_fixed=false,signal_timeout=false;
uint32_t checked_at=0,signal_at=0;
constexpr uint32_t map_budget=120000,signal_budget=300000;
void reset_window(){monitoring=false;stationary.reset();}
bool rail_ready(){
#ifdef TWATCH_SIMULATOR
    return true;
#else
    return i2c_bus_ready(0x34);
#endif
}
uint32_t released_at=0,cooldown_ms=60000;
bool cooldown_loaded=false;
bool aid_loaded=false,aid_enabled=true,aid_pending=false;
uint32_t aid_started=0,aid_attempt=0,aid_step_at=0; // physical receiver session
bool aid_time_accepted=false;
enum class ReceiverModel { Unknown, M10Q, Other };
ReceiverModel receiver_model=ReceiverModel::Unknown;
bool receiver_is_m10(){
#ifdef TWATCH_SIMULATOR
    return true;
#else
    if(receiver_model==ReceiverModel::Unknown)
        receiver_model=instance.gps.getModel()=="MIA-M10Q"?ReceiverModel::M10Q:ReceiverModel::Other;
    return receiver_model==ReceiverModel::M10Q;
#endif
}
enum class AidStage { Configure, Time, WaitTime, Position, WaitPosition };
AidStage aid_stage=AidStage::Configure;
const char* aid_state="Not attempted";
GpsAidStats aid_evidence;
bool orbit_enabled=true;
enum class OrbitStage { Idle, Deferred, Pending, Readback };
OrbitStage orbit_stage=OrbitStage::Idle;
uint32_t orbit_started=0,orbit_attempt=0;
const char* orbit_state="Off";
// Small diagnostic checkpoint, NOT a backup of the orbit database.
struct OrbitCheckpoint {
    gps_orbit::Coverage coverage;
    gps_orbit::Identity identity;
    uint32_t tag=0,reserved=0;
};
static_assert(sizeof(OrbitCheckpoint)<=56,"Compact orbit evidence record");
constexpr uint32_t orbit_checkpoint_tag=0x4f464131;
OrbitCheckpoint checkpoint;
bool checkpoint_restored=false,checkpoint_saved=false;
void load_aid(){
    if(aid_loaded)return;
    aid_loaded=true;
    Preferences p;
    if(p.begin("gps-power",true)){
        aid_enabled=p.getUInt("offline-aid",1)==1;
        orbit_enabled=p.getUInt("orbit",1)==1;
        if(p.getBytesLength("orbit-obsv")==sizeof(checkpoint)&&
           p.getBytes("orbit-obsv",&checkpoint,sizeof(checkpoint))==sizeof(checkpoint)&&
           checkpoint.tag==orbit_checkpoint_tag&&checkpoint.identity.complete())checkpoint_restored=checkpoint_saved=true;
        else checkpoint=OrbitCheckpoint{};
        p.end();
    }
    if(orbit_enabled)orbit_state="Next GPS start";
}
gps_orbit::Grace orbit_grace;
bool monitor_orbits=false,early_valid=false,was_busy=false;
gps_orbit::Coverage early;
uint32_t polled_status=0,polled_database=0,polled_identity=0;
void poll_identity(uint32_t now){
    if(uint32_t(now-aid_started)>15000||uint32_t(now-polled_identity)<1000||!receiver_is_m10())return;
    const auto sample=gps_service_observation();
    if(sample.identity.complete())return;
    polled_identity=now;
    gps_service_poll_identity((sample.identity.verified&1)!=0);
}
void checkpoint_orbits(const gps_orbit::Observation& sample){
    if(!monitor_orbits||!sample.coverage_valid||uint32_t(millis()-sample.coverage_at)>=90000||
       !sample.identity.complete()||!receiver_is_m10())return;
    if(checkpoint_saved&&checkpoint.tag==orbit_checkpoint_tag&&checkpoint.identity.matches(sample.identity)&&
       sample.coverage.count()==checkpoint.coverage.count()&&
       sample.coverage.count(&checkpoint.coverage)==sample.coverage.count())return;
    checkpoint.coverage=sample.coverage;checkpoint.identity=sample.identity;checkpoint.tag=orbit_checkpoint_tag;
    checkpoint_restored=false;checkpoint_saved=false;
    Preferences p;if(p.begin("gps-power",false)){
        checkpoint_saved=p.putBytes("orbit-obsv",&checkpoint,sizeof(checkpoint))==sizeof(checkpoint);p.end();
    }
}
void poll_orbits(uint32_t now){
    if(!monitor_orbits)return;
    if(uint32_t(now-polled_status)>=(orbit_grace.active?1000u:3000u)){
        polled_status=now;
        gps_service_poll_orbits(false);
    }
    const auto sample=gps_service_observation();
    if(!early_valid && sample.coverage_valid && uint32_t(sample.coverage_at-aid_started)<=15000){
        early_valid=true;early=sample.coverage;
    }
    // Capture newly learned satellites between the first and second idle
    // samples. Keep routine database reads infrequent on the 38400-baud UART.
    const bool finished=was_busy && sample.fresh(now) && !sample.busy;
    if(sample.fresh(now))was_busy=sample.busy;
    if(finished || (!orbit_grace.active &&
       uint32_t(now-polled_database)>=(sample.coverage_valid?60000u:5000u))){
        polled_database=now;
        gps_service_poll_orbits(true);
    }
}
bool defer_idle_stop(uint32_t now){
    return monitor_orbits && power_save_enabled() && power_options().gps &&
           !power_shutting_down() && radio_mode_allows(RadioKind::Gps) &&
           !radio_manager_stats().suspended && orbit_grace.wait(gps_service_observation(),now);
}
void schedule_orbit(uint32_t now){
    monitor_orbits=false;
    orbit_grace.active=false;
    gps_service_cancel_orbit_query();
    orbit_started=now;
    orbit_attempt=0;
    orbit_stage=OrbitStage::Pending;
    orbit_state="Waiting for receiver";
}
void service_orbit(uint32_t now,bool can_send){
    if(orbit_stage==OrbitStage::Idle)return;
    if(orbit_stage==OrbitStage::Deferred){
        if(can_send)schedule_orbit(now);
        return;
    }
    const uint32_t elapsed=now-orbit_started;
    if(orbit_stage==OrbitStage::Readback){
        using gps_orbit::Reply;
        const auto result=gps_service_orbit_reply();
        if(result==Reply::None && elapsed<3000)return;
        gps_service_cancel_orbit_query();
        orbit_stage=OrbitStage::Idle;
        switch(result){
            case Reply::On:orbit_state="Receiver confirmed ON";break;
            case Reply::Off:monitor_orbits=false;orbit_state="Receiver confirmed OFF";break;
            case Reply::Rejected:monitor_orbits=false;orbit_state="Receiver rejected request";break;
            default:orbit_state="No receiver confirmation";break;
        }
        return;
    }
    // A tool may relinquish GPS before its first startup check. Wait for
    // another user of the warm receiver without extending its cooldown.
    if(!can_send && !orbit_attempt){
        orbit_stage=OrbitStage::Deferred;
        orbit_state="Next GPS use";
        return;
    }
    if(elapsed>10000){
        orbit_stage=OrbitStage::Idle;
        orbit_state="Request expired";
        return;
    }
    if(!can_send || elapsed-orbit_attempt<1000)return;
    orbit_attempt=elapsed;
#ifndef TWATCH_SIMULATOR
    if(!receiver_is_m10()){
        orbit_stage=OrbitStage::Idle;
        orbit_state="MIA-M10Q not identified";
        return;
    }
#endif
    using gps_orbit::Send;
    const auto result=gps_service_set_orbit(orbit_enabled);
    if(result==Send::Busy){orbit_state="UART busy";return;}
    orbit_stage=OrbitStage::Idle;
    if(result==Send::Sent){
        monitor_orbits=orbit_enabled;
        polled_status=now-3000;
        polled_database=now-5000;
        orbit_stage=OrbitStage::Readback;
        orbit_started=now;
        orbit_state="Checking receiver";
    }else if(result==Send::Partial)orbit_state="Incomplete UART write";
    else orbit_state="Simulator only";
}
void finish_aid(const char* state){
    if(aid_stage==AidStage::WaitTime&&!aid_time_accepted&&strcmp(aid_evidence.time,"Rejected"))aid_evidence.time="Unconfirmed";
    if(aid_stage==AidStage::WaitPosition&&!strcmp(aid_evidence.position,"Sent"))aid_evidence.position="Unconfirmed";
    aid_pending=false;aid_state=state;gps_service_cancel_aid();
}
void service_aid(){
    if(!aid_pending)return;
    const auto now_ms=millis();
    const uint32_t elapsed=now_ms-aid_started;
    if(elapsed>15000){finish_aid("Aid window expired");return;}
#ifdef TWATCH_SIMULATOR
    finish_aid("Simulator: no receiver");
#else
    using gps_orbit::Send;
    using gps_aiding::Result;
    const bool waiting=aid_stage==AidStage::WaitTime||aid_stage==AidStage::WaitPosition;
    if(waiting){
        const auto ack=gps_service_aid_reply();
        if(ack.result==Result::None&&uint32_t(now_ms-aid_step_at)<2000)return;
        gps_service_cancel_aid();
        if(aid_stage==AidStage::WaitPosition){
            aid_evidence.position=ack.result==Result::Accepted?"Accepted":ack.result==Result::Rejected?"Rejected":"Unconfirmed";
            if(ack.result==Result::Accepted)
                finish_aid(aid_time_accepted?"Time + position accepted":"Position accepted; time unconfirmed");
            else if(ack.result==Result::Rejected)
                finish_aid(aid_time_accepted?"Time accepted; position rejected":"Position rejected; time unconfirmed");
            else finish_aid(aid_time_accepted?"Time accepted; position unconfirmed":"Time + position unconfirmed");
            return;
        }
        if(ack.result==Result::Rejected){aid_evidence.time="Rejected";finish_aid("Time rejected by receiver");return;}
        aid_time_accepted=ack.result==Result::Accepted;
        aid_evidence.time=aid_time_accepted?"Accepted":"Unconfirmed";
        aid_state=aid_time_accepted?"Time accepted":"Time sent (no ACK)";
        aid_stage=AidStage::Position;
        aid_step_at=now_ms;aid_attempt=elapsed;
        return;
    }
    // Do not interleave VALSET commands with the existing autonomous-orbit
    // readback; generic receiver NAKs do not identify a configuration key.
    if(aid_stage==AidStage::Configure&&
       (orbit_stage==OrbitStage::Pending||orbit_stage==OrbitStage::Readback))return;
    // No tight loops, no retransmission of a partially written or unconfirmed frame.
    // Time and position get independent bounded UART admission opportunities.
    if(elapsed<1000||elapsed-aid_attempt<250)return;
    aid_attempt=elapsed;
    if(!receiver_is_m10()){
        finish_aid("Receiver not identified as M10Q");return;
    }
    if(gps_manager_internal_fix().navigation_ready(now_ms)){
        if(!aid_time_accepted)aid_evidence.time="Skipped: already fixed";
        aid_evidence.position="Skipped: already fixed";
        finish_aid(aid_time_accepted?"Time accepted; already fixed":"Already fixed");return;
    }
    GpsAidTime trusted;
    if(!timezone_gps_time(trusted)){
        if(aid_stage==AidStage::Position){aid_evidence.position="No trusted age";finish_aid(aid_time_accepted?"Time accepted; position age unknown":"Time unconfirmed; position age unknown");return;}
        aid_evidence.time="No trusted UTC";aid_state="No recent synchronized UTC";return;
    }
    const int64_t now=trusted.epoch;
    if(aid_stage==AidStage::Configure){
        // No reset, flash/config persistence, or new radio lease.
        const auto send=gps_service_enable_aid_ack();
        if(send==Send::Busy){aid_state="UART busy";return;}
        if(send!=Send::Sent){finish_aid("Ack setup UART incomplete");return;}
        aid_stage=AidStage::Time;aid_state="Preparing time aid";return;
    }
    if(aid_stage==AidStage::Time){
        uint8_t frame[32];
        if(!gps_aiding::time_frame(trusted.utc,frame,trusted.uncertainty)){finish_aid("Invalid UTC");return;}
        const auto send=gps_service_send_aid(frame,sizeof(frame));
        if(send==Send::Busy){aid_state="Time: UART busy";return;}
        if(send!=Send::Sent){finish_aid("Time UART incomplete");return;}
        aid_evidence.time="Sent";aid_evidence.time_error_seconds=trusted.uncertainty;
        aid_stage=AidStage::WaitTime;aid_step_at=now_ms;aid_state="Time sent; awaiting ACK";return;
    }
    GpsHistoryRecord saved;uint8_t pos[28];
    const auto ext=gps_external::snapshot();
    const bool from_external=gps_external::mode()==gps_external::Mode::Hybrid&&gps_external::assist_enabled()&&
        ext.navigation_ready(now_ms)&&ext.external&&ext.accuracy_valid&&gps_aiding::recent_position(int64_t(now),ext.utc)&&
        gps_aiding::position_frame(ext.lat,ext.lon,pos,gps_aiding::uncertainty_cm(uint32_t(now-ext.utc)+trusted.uncertainty,ext.accuracy_m));
    if(!from_external&&(!gps_history_last(saved)||!gps_aiding::recent_position(int64_t(now),saved.utc)||
       !gps_aiding::position_frame(saved.lat,saved.lon,pos,gps_aiding::uncertainty_cm(uint32_t(now-saved.utc)+trusted.uncertainty,(saved.flags&HistoryAccuracy)?saved.accuracy:0)))){
        if(gps_external::mode()==gps_external::Mode::Hybrid&&gps_external::assist_enabled()&&uint32_t(now_ms-aid_step_at)<2000){aid_state="Waiting for external position";return;}
        aid_evidence.position="No usable recent position";
        finish_aid(aid_time_accepted?"Time accepted; no recent position":"Time unconfirmed; no recent position");return;
    }
    const auto send=gps_service_send_aid(pos,sizeof(pos));
    if(send==Send::Busy){aid_state="Position: UART busy";return;}
    if(send!=Send::Sent){finish_aid("Position UART incomplete");return;}
    aid_evidence.position="Sent";aid_evidence.position_age_seconds=int(now-(from_external?ext.utc:saved.utc));
    aid_evidence.position_error_cm=uint32_t(pos[22])|(uint32_t(pos[23])<<8)|(uint32_t(pos[24])<<16)|(uint32_t(pos[25])<<24);
    aid_stage=AidStage::WaitPosition;aid_step_at=now_ms;aid_state=from_external?"External position sent; awaiting ACK":"Position sent; awaiting ACK";
#endif
}
void load_cooldown(){if(cooldown_loaded)return;cooldown_loaded=true;Preferences p;if(p.begin("gps-power",true)){auto v=p.getUInt("idle-ms",60000);p.end();if(v<=300000)cooldown_ms=v;}}
uint32_t client_mask(GpsClient c){return unsigned(c)<unsigned(GpsClient::Count)?1u<<unsigned(c):0;}
uint32_t external_clients(){return client_mask(GpsClient::Car)|client_mask(GpsClient::Map)|client_mask(GpsClient::Waypoints)|client_mask(GpsClient::Track)|client_mask(GpsClient::Manual)|client_mask(GpsClient::Status);}
bool receiver_needed(){
    return owners&&(gps_external::mode()!=gps_external::Mode::External||(owners&~external_clients())||
        (owners&client_mask(GpsClient::Manual)));
}
void enable(){
    cooling=false;power_stats.map_wait=false;
    orbit_grace.active=false;
    if(powered)return;
    early_valid=false;early=gps_orbit::Coverage{};polled_identity=millis();
    if(power_stats.suspended)++power_stats.restores;
    power_stats.suspended=false;
    session_fixed=false;checked_at=millis()-1000;reset_window();
    Serial1.end();
#ifndef TWATCH_SIMULATOR
    Serial1.setRxBufferSize(1024);
    // The ESP32-S3's default TX FIFO is only 128 bytes. An M10 DBD frame
    // can be 172 bytes, and the nonblocking whole-frame admission would
    // otherwise remain Busy forever. Allocate only for the active UART.
    Serial1.setTxBufferSize(512);
#endif
    instance.powerControl(POWER_GPS,true);
    gps_service_session(true);
    gps_history_begin();
    powered=true;
    load_aid();aid_pending=aid_enabled;aid_started=millis();aid_attempt=0;aid_step_at=aid_started;aid_stage=AidStage::Configure;aid_time_accepted=false;receiver_model=ReceiverModel::Unknown;aid_state=aid_enabled?"Pending":"Disabled";
    aid_evidence={};if(!aid_enabled)aid_evidence.time=aid_evidence.position="Disabled";
    if(orbit_enabled)schedule_orbit(aid_started);
    else orbit_state="Off";
    clock_screen_set_gps_active(true);
}
void disable(){
    gps_dbd::end();gps_aga::session_end();
    if(aid_pending)finish_aid("Aid interrupted: receiver stopped");
    cooling=false;aid_pending=false;gps_service_cancel_aid();power_stats.map_wait=false;
    reset_window();
    if(!powered)return;
    const auto sample=gps_service_observation();
    checkpoint_orbits(sample);
    early_valid=false;was_busy=false;
    monitor_orbits=false;
    orbit_grace.active=false;
    gps_history_tick(true);
    orbit_stage=OrbitStage::Idle;
    orbit_state=orbit_enabled?"Next GPS start":"Off";
    gps_service_session(false);
    instance.powerControl(POWER_GPS,false);
    Serial1.end();
    powered=false;
    clock_screen_set_gps_active(false);
}
}
bool gps_manager_acquire(GpsClient c){
    const auto b=client_mask(c);
    if(!b||!tool_policy_enabled("GPS")||!radio_mode_allows(RadioKind::Gps)||radio_manager_stats().suspended)return false;
    const char* child=nullptr;
    switch(c){
        case GpsClient::Car:child="tool:gps/car";break;
        case GpsClient::Map:child="tool:gps/map";break;
        case GpsClient::Waypoints:child="tool:gps/waypoints";break;
        case GpsClient::Track:child="tool:gps/track";break;
        case GpsClient::Status:child="tool:gps/status";break;
        case GpsClient::Adsb:child="tool:api/adsb";break;
        default:break;
    }
    if(child&&!tool_policy_enabled(child))return false;
    gps_external::config();
    if((owners&b) && (powered||!receiver_needed()))return true;
    if(power_stats.suspended && !rail_ready())return false;
    owners|=b;
    paused&=~b;
    reset_window();
    if(receiver_needed())enable();
    CALLISTO_LOG(ToolId::Gps, Debug, GpsClaim);
    return true;
}
void gps_manager_release(GpsClient c){
    const auto b=client_mask(c);paused&=~b;
    if(c==GpsClient::Map && power_stats.map_wait)disable();
    if(c==GpsClient::Manual)power_stats.suspended=false;
    if(!(owners&b))return;
    owners&=~b;if(!(owners&external_clients()))gps_external::stop_demand();if(!owners){
        load_cooldown();
        if(powered&&cooldown_ms&&radio_mode(RadioKind::Gps)==RadioMode::Auto&&!power_screen_off()&&!power_screen_locked()&&!power_shutting_down()&&!radio_manager_stats().suspended){cooling=true;released_at=millis();}
        else disable();
    }
}
void gps_manager_force_off(){paused=0;owners=0;gps_external::cancel();power_stats.suspended=false;disable();}
void gps_manager_smart_idle(bool value){
    if(saving!=value){saving=value;reset_window();}
}
GpsPowerStats gps_manager_power_stats(){
    auto s=power_stats;
    s.stationary_ms=stationary.elapsed();
    s.session_ready=powered&&session_fixed;
    s.state=orbit_grace.active?"Finishing GPS orbits":s.suspended?(signal_timeout?"Suspended (no fix)":"Suspended (stationary)"):
        !powered?"Off":s.map_wait?(cooling?"Maps warm":"Maps acquiring"):cooling?"Warm retention":
        monitoring?"Checking movement":session_fixed?"Active":"Acquiring";
    return s;
}
void gps_manager_tick(){
    track_logger_tick();
    static uint32_t aga_checked=0;
    const auto now=millis();
    if(uint32_t(now-aga_checked)>=100){
        aga_checked=now;
        const bool permitted=radio_mode_allows(RadioKind::Gps)&&tool_policy_enabled("GPS")&&!radio_manager_stats().suspended&&!power_shutting_down();
        // Source changes are reconciled here, never by the HTTPS worker.
        const bool need_receiver=receiver_needed();
        if(permitted&&owners&&!power_stats.suspended&&need_receiver!=powered&&rail_ready()){
            if(need_receiver)enable();
            else disable();
        }
        const bool external_demand=(owners&external_clients())&&
            (gps_external::mode()!=gps_external::Mode::Hybrid||!gps_manager_internal_has_fix());
        const bool track=(owners&client_mask(GpsClient::Track))!=0;
        gps_external::tick(now,external_demand,permitted,
            !track&&(saving||power_mode()!=PowerMode::Awake||pin_lock_active()||power_screen_off()||power_screen_locked()));
        const bool aga_owned=powered&&owners&&permitted&&receiver_is_m10();
        const bool aid_ready=aga_owned&&aid_enabled&&!aid_pending&&aid_time_accepted&&orbit_stage==OrbitStage::Idle;
        const bool quiet=saving||power_mode()!=PowerMode::Awake||pin_lock_active()||power_screen_locked();
        const bool live_fix=gps_manager_internal_has_fix();
        gps_dbd::tick(now,aid_started,aga_owned&&aid_enabled&&orbit_enabled,aid_ready&&!gps_aga::uart_busy(),
            session_fixed||live_fix,live_fix,quiet);
        gps_aga::tick(now,aid_started,aga_owned&&aid_enabled,aid_ready&&!gps_dbd::busy(),session_fixed||live_fix,quiet);
    }
    if(!powered && (!power_stats.suspended || saving))return;
    // The UI calls this every pass. Only inspect a live fix once per second.
    if(powered && owners && !aid_pending && uint32_t(now-checked_at)<1000)return;
    const bool allowed=radio_mode_allows(RadioKind::Gps) && tool_policy_enabled("GPS") &&
                       !radio_manager_stats().suspended && !power_shutting_down();
    if(power_stats.suspended){
        if(allowed && owners==client_mask(GpsClient::Manual) && rail_ready())enable();
        return;
    }
    if(allowed && !gps_aga::uart_busy()&&!gps_dbd::wire_busy()){
        if(owners&&(orbit_enabled||aid_enabled))poll_identity(now);
        if(monitor_orbits)poll_orbits(now);
    }
    if(orbit_grace.active && !owners){
        if(allowed && defer_idle_stop(now))return;
        if(rail_ready())disable();
        return;
    }
    if(power_stats.map_wait && (!allowed || saving || !power_save_enabled() || !power_options().gps ||
       !tool_policy_enabled("tool:gps/map") || power_screen_locked() || pin_lock_active() || !cooldown_ms ||
       (cooling?uint32_t(now-released_at)>=cooldown_ms:uint32_t(now-aid_started)>=map_budget))){
        if(allowed && !pin_lock_active() && defer_idle_stop(now))return;
        if(rail_ready())disable();
        return;
    }
    const bool can_send=allowed && (owners || power_stats.map_wait);
    // Keep the two RAM configuration transactions distinct. In the usual
    // case orbit readback finishes well before the time/position exchange.
    if(!aid_pending||aid_stage==AidStage::Configure)service_orbit(now,can_send);
    if(can_send)service_aid();
    else if(aid_pending && uint32_t(now-aid_started)>15000)finish_aid("Aid window expired");
    if(allowed && uint32_t(now-checked_at)>=1000){
        checked_at=now;
        const auto fix=gps_manager_internal_fix();
        const bool ready=fix.navigation_ready(now);
        if(ready && !session_fixed){
            session_fixed=true;power_stats.measured=true;
            power_stats.last_fix_ms=uint32_t(now-aid_started);
        }
        if(power_stats.map_wait && ready && !cooling){cooling=true;released_at=now;}
        // Manual alone can be suspended. Every tool, including Track and
        // opted-in Mesh, has priority for its entire lease.
        if(saving && owners==client_mask(GpsClient::Manual)){
            if(!monitoring){monitoring=true;signal_at=now;}
            if(ready)signal_at=now;
            const bool still=stationary.sample(fix,now);
            const bool lost=uint32_t(now-signal_at)>=signal_budget;
            if((still || lost) && rail_ready()){
                if(defer_idle_stop(now))return;
                signal_timeout=lost;
                disable();power_stats.suspended=true;++power_stats.suspensions;
                return;
            }
            if(!still && !lost)orbit_grace.active=false;
        }else{reset_window();orbit_grace.active=false;}
    }
    if(cooling && !power_stats.map_wait && !owners &&
       (uint32_t(now-released_at)>=cooldown_ms || !allowed || power_screen_off() || power_screen_locked())){
        if(allowed && power_screen_off() && defer_idle_stop(now))return;
        disable();
    }
}
uint32_t gps_manager_cooldown_remaining(){if(!cooling||owners)return 0;auto elapsed=uint32_t(millis()-released_at);return elapsed<cooldown_ms?cooldown_ms-elapsed:0;}
uint32_t gps_manager_cooldown_setting(){load_cooldown();return cooldown_ms;}
bool gps_manager_set_cooldown(uint32_t ms){if(ms>300000)return false;Preferences p;if(!p.begin("gps-power",false))return false;bool ok=p.putUInt("idle-ms",ms)==sizeof(uint32_t);p.end();if(ok){cooldown_loaded=true;cooldown_ms=ms;gps_manager_tick();}return ok;}
void gps_manager_pause_foreground(){
    const auto mask=client_mask(GpsClient::Car)|client_mask(GpsClient::Map)|client_mask(GpsClient::Waypoints)|client_mask(GpsClient::Status);
    paused|=owners&mask;owners&=~mask;
    if(!(owners&external_clients()))gps_external::stop_demand();
    if(owners)return;
    load_cooldown();
    // Keep the existing Maps acquisition alive across a short screen blank.
    // Never start a receiver just because the display went dark.
    if((paused&client_mask(GpsClient::Map)) && powered && !pin_lock_active() &&
       power_save_enabled() && power_options().gps && cooldown_ms && !saving &&
       radio_mode(RadioKind::Gps)==RadioMode::Auto && !power_shutting_down()){
        if(gps_manager_internal_has_fix()){
            cooling=true;released_at=millis();power_stats.map_wait=true;return;
        }
        if(!session_fixed && uint32_t(millis()-aid_started)<map_budget){
            power_stats.map_wait=true;return;
        }
    }
    if(!pin_lock_active() && defer_idle_stop(millis()))return;
    disable();
}
void gps_manager_resume_foreground(){
    const auto mask=paused;paused=0;if(!mask||!tool_policy_enabled("GPS")||!radio_mode_allows(RadioKind::Gps)||radio_manager_stats().suspended)return;
    for(auto client:{GpsClient::Car,GpsClient::Map,GpsClient::Waypoints,GpsClient::Status})
        if(mask&client_mask(client))gps_manager_acquire(client);
}
bool gps_manager_unclaimed(){
    return powered && !owners && !cooling && !power_stats.map_wait && !orbit_grace.active;
}
bool gps_manager_powered(){return powered;}
bool gps_manager_has_owner(GpsClient c){return (owners&client_mask(c))!=0;}
uint32_t gps_manager_owners(){return owners;}
const char* gps_manager_client_name(GpsClient c){
    static const char* const names[]={"Manual","Car Finder","Map","Waypoints","Track Logger","Mesh sharing","ADS-B","Wireless survey","Time sync","Weather","GPS Status"};
    return unsigned(c)<unsigned(GpsClient::Count)?names[unsigned(c)]:"Unknown";
}
GpsSnapshot gps_manager_internal_fix(){
#ifdef TWATCH_SIMULATOR
    GpsSnapshot f;
    f.valid=gps_manager_powered()&&instance.gps.location.isValid();
    if(f.valid){
        f.receiver_fix_known=true;f.receiver_quality=1;f.fix_type=3;f.hdop_valid=true;f.hdop=1;
        f.lat=instance.gps.location.lat();f.lon=instance.gps.location.lng();f.fix_ms=millis();f.satellites=instance.gps.satellites.value();f.altitude_valid=true;f.altitude_m=instance.gps.altitude.meters();f.speed_valid=true;f.speed_kmph=instance.gps.speed.kmph();f.course_valid=true;f.course_deg=instance.gps.course.deg();}
    return f;
#else
    return gps_snapshot();
#endif
}
GpsSnapshot gps_manager_fix(){
    const auto mode=gps_external::mode();
    if(mode==gps_external::Mode::Internal)return gps_manager_internal_fix();
    return gps_external::select(mode,gps_manager_internal_fix(),gps_external::snapshot(),millis());
}
bool gps_manager_internal_has_fix(){return gps_manager_powered()&&gps_manager_internal_fix().navigation_ready(millis());}
bool gps_manager_location_active(){
    return gps_manager_powered()||(owners&&gps_external::mode()!=gps_external::Mode::Internal&&radio_mode_allows(RadioKind::Gps));
}
bool gps_manager_has_fix(){
    auto f=gps_manager_fix();
    return gps_manager_location_active()&&f.navigation_ready(millis());
}

bool gps_manager_aiding_enabled(){load_aid();return aid_enabled;}
bool gps_manager_set_aiding(bool enabled){load_aid();if(enabled==aid_enabled)return true;Preferences p;if(!p.begin("gps-power",false))return false;bool ok=p.putUInt("offline-aid",enabled?1:0)==sizeof(uint32_t);p.end();if(ok){gps_dbd::end();gps_aga::stop_injection();aid_loaded=true;aid_enabled=enabled;aid_pending=false;aid_time_accepted=false;gps_service_cancel_aid();aid_state=enabled?"Enabled: next power cycle":"Disabled";aid_evidence={};aid_evidence.time=aid_evidence.position=aid_state;}return ok;}
const char* gps_manager_aiding_status(){return aid_state;}
GpsAidStats gps_manager_aid_stats(){return aid_evidence;}
const char* gps_manager_receiver_status(){
#ifdef TWATCH_SIMULATOR
    return "Simulator";
#else
    return receiver_model==ReceiverModel::M10Q?"MIA-M10Q":
           receiver_model==ReceiverModel::Other?"Not identified as M10Q":"Not checked";
#endif
}
bool gps_manager_orbit_enabled(){load_aid();return orbit_enabled;}
const char* gps_manager_orbit_status(){load_aid();return orbit_state;}
GpsOrbitStats gps_manager_orbit_stats(){
    GpsOrbitStats result;
    const auto sample=gps_service_observation();
    const uint32_t now=millis();
    if(monitor_orbits && sample.fresh(now))
        result.activity=!sample.enabled?"Disabled":sample.busy?"Calculating":"Idle";
    if(monitor_orbits && sample.coverage_valid && uint32_t(now-sample.coverage_at)<90000)
        result.usable=int(sample.coverage.count());
    result.identity=sample.identity.complete()?"Verified":sample.identity.verified?"Partial":"Unverified";
    if(early_valid)result.startup=int(early.count());
    if(checkpoint.tag==orbit_checkpoint_tag){
        result.before=int(checkpoint.coverage.count());result.prior_from_boot=checkpoint_restored;result.prior_saved=checkpoint_saved;
        if(early_valid&&checkpoint.identity.matches(sample.identity))result.matched=int(early.count(&checkpoint.coverage));
    }
    result.waiting=orbit_grace.active;
    return result;
}
bool gps_manager_set_orbit(bool enabled){
    load_aid();
    if(enabled==orbit_enabled)return true;
    Preferences p;
    if(!p.begin("gps-power",false))return false;
    const bool ok=p.putUInt("orbit",enabled?1:0)==sizeof(uint32_t);
    p.end();
    if(!ok)return false;
    gps_dbd::end();gps_aga::stop_injection();
    orbit_enabled=enabled;
    if(powered)schedule_orbit(millis());
    else orbit_state=enabled?"Next GPS start":"Off";
    return true;
}
