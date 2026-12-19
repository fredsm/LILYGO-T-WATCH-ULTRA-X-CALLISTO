#include "../../src/nfc_reader_manager.h"
#include "../../src/nfc_snapshot.h"
#include "../../src/memory_manager.h"
#include "../../src/sim/screens.hpp"
#include "../../src/tool_policy.h"
#include "../../src/spi_bus_manager.h"
#include "../../src/radio_control.h"
#include "../../src/power_manager.h"
#include <LilyGoLib.h>
#include <array>
#include <cstdio>
#include <cstring>
#define CHECK(x) do { if(!(x)){std::fprintf(stderr,"NFC check failed at %d: %s\n",__LINE__,#x);return 1;} } while(0)
namespace {
std::array<uint16_t,410*32> buffer{};
void flush(lv_display_t* d,const lv_area_t*,uint8_t*){lv_display_flush_ready(d);}
}
int main(){
    lv_init();
    auto* d=lv_display_create(410,502);
    lv_display_set_color_format(d,LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d,buffer.data(),nullptr,sizeof(buffer),LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d,flush);
    sim::initialize_screens(lv_screen_active());
    sim::show_home();
    nfc_reader_stop_all();
    CHECK(!nfc_reader_tick_ready());
    NfcReadResult r;
    const auto baseline=tw_memory::stats(MemoryOwner::NFC).bytes;
    auto health=nfc_health_stats();NFCReader.fail_init=true;
    CHECK(!nfc_reader_request(NfcReadMode::Ndef)&&nfc_reader_owner()==NfcOwner::None&&!nfc_reader_powered());
    auto failed=nfc_health_stats();CHECK(failed.init_attempts==health.init_attempts+1&&failed.init_failures==health.init_failures+1&&failed.health==NfcHealth::Failed);
    CHECK(tw_memory::stats(MemoryOwner::NFC).bytes==baseline);NFCReader.fail_init=false;
    sim_heap_mock::fail_psram=true;
    CHECK(!nfc_reader_request(NfcReadMode::Ndef)&&!nfc_reader_powered());
    sim_heap_mock::fail_psram=false;
    auto id=nfc_reader_request(NfcReadMode::Ndef);
    CHECK(id&&nfc_reader_status(id)==NfcReadStatus::Pending&&nfc_reader_powered());
    CHECK(tw_memory::stats(MemoryOwner::NFC).bytes==baseline+sizeof(NfcReadResult));
    CHECK(!nfc_reader_request(NfcReadMode::CardInfo));
    CHECK(!nfc_reader_acquire(NfcOwner::Writer));
    CHECK(!nfc_reader_acquire(NfcOwner::Mifare));
    CHECK(!nfc_reader_take(id,r));
    CHECK(nfc_reader_tick_ready());
    sim::tick();
    CHECK(!nfc_reader_tick_ready());
    CHECK(nfc_reader_status(id)==NfcReadStatus::Ok&&!nfc_reader_powered());
    CHECK(!nfc_reader_request(NfcReadMode::CardInfo));
    CHECK(!nfc_reader_take(id+1,r));
    CHECK(nfc_reader_take(id,r)&&r.uid_length==4&&r.payload_kind==NfcPayloadKind::Text&&r.payload_complete);
    auto successful=nfc_health_stats();CHECK(successful.health==NfcHealth::Ready&&successful.operations[unsigned(NfcOperation::Ndef)].ok==health.operations[unsigned(NfcOperation::Ndef)].ok+1);
    CHECK(successful.discovered[0]==health.discovered[0]+1);
    CHECK(r.payload_length==11&&!memcmp(r.payload,"SIM NFC tag",11));
    CHECK(r.record_count==1&&r.memory_length==0);
    for(auto byte:r.memory)CHECK(byte==0);
    CHECK(!nfc_reader_take(id,r));
    CHECK(r.technology==NfcTechnology::A);
    CHECK(NFCReader.discovery_mask==15);
    const uint8_t multi[]={0x91,1,4,'T',2,'e','n','x',0x51,1,2,'U',4,'a'};
    sim_ndef_raw_override.assign((const char*)multi,sizeof(multi));
    id=nfc_reader_request(NfcReadMode::Ndef);CHECK(id);nfc_reader_tick();
    CHECK(nfc_reader_take(id,r)&&r.status==NfcReadStatus::Ok&&r.record_count==2&&r.payload_length==1);
    CHECK(strstr(r.text,"https://a")&&strstr(r.text,"Message:"));
    for(auto byte:r.memory)CHECK(byte==0);
    sim_ndef_raw_override.pop_back();
    id=nfc_reader_request(NfcReadMode::Ndef);CHECK(id);nfc_reader_tick();
    CHECK(nfc_reader_take(id,r)&&r.status==NfcReadStatus::Error&&!r.payload_complete&&!r.record_count);
    sim_ndef_raw_override.assign(513,'x');
    id=nfc_reader_request(NfcReadMode::Ndef);CHECK(id);nfc_reader_tick();
    CHECK(nfc_reader_take(id,r)&&r.status==NfcReadStatus::Unsupported&&!r.payload_complete);
    sim_ndef_raw_override.clear();
    for(auto tech:{RFAL_NFC_LISTEN_TYPE_NFCB,RFAL_NFC_LISTEN_TYPE_NFCF,RFAL_NFC_LISTEN_TYPE_NFCV}){
        NFCReader.device.type=tech;id=nfc_reader_request(NfcReadMode::CardInfo);CHECK(id);nfc_reader_tick();
        CHECK(nfc_reader_take(id,r)&&r.status==NfcReadStatus::Ok&&!r.nfca&&r.technology!=NfcTechnology::Unknown&&strstr(r.text,"NDEF not checked"));
    }
    NFCReader.device.type=RFAL_NFC_LISTEN_TYPE_NFCA;
    CHECK(tw_memory::stats(MemoryOwner::NFC).bytes==baseline);
    CHECK(nfc_reader_set_powered(true));
    CHECK(nfc_reader_acquire(NfcOwner::Writer));
    CHECK(!nfc_reader_set_powered(false));
    CHECK(!nfc_reader_request(NfcReadMode::CardInfo));
    nfc_reader_release(NfcOwner::Mifare);
    CHECK(nfc_reader_owner()==NfcOwner::Writer);
    nfc_reader_release(NfcOwner::Writer);
    CHECK(nfc_reader_powered());
    CHECK(nfc_reader_set_powered(false));
    NFCReader.tag_present=false;
    id=nfc_reader_request(NfcReadMode::CardInfo,1000);CHECK(id);
    lv_tick_inc(1001);nfc_reader_tick();
    CHECK(nfc_reader_take(id,r)&&r.status==NfcReadStatus::Timeout&&!nfc_reader_powered());
    auto timed=nfc_health_stats().operations[unsigned(NfcOperation::Info)];CHECK(timed.timed_out==1&&timed.last_ms>=1000&&timed.max_ms>=timed.last_ms);
    id=nfc_reader_request(NfcReadMode::CardInfo);CHECK(id);
    CHECK(nfc_reader_cancel(id));CHECK(nfc_reader_take(id,r)&&r.status==NfcReadStatus::Cancelled);
    NFCReader.tag_present=true;
    id=nfc_reader_request(NfcReadMode::Type2Memory);CHECK(id);nfc_reader_tick();nfc_reader_tick();
    CHECK(nfc_reader_take(id,r)&&r.status==NfcReadStatus::Ok&&r.memory_length==48&&r.memory[0]==16);
    CHECK(NFCReader.discovery_mask==RFAL_NFC_POLL_TECH_A);
    CHECK(r.memory_unit==4&&r.memory_first==4&&nfc_snapshot::valid(r));
    uint8_t encoded[nfc_snapshot::MaxBytes];auto n=nfc_snapshot::encode(r,encoded,sizeof(encoded));
    NfcReadResult recovered;CHECK(n&&nfc_snapshot::decode(encoded,n,recovered)&&nfc_snapshot::comparable(r,recovered));
    encoded[n-1]^=1;CHECK(!nfc_snapshot::decode(encoded,n,recovered));
    NFCReader.device.type=RFAL_NFC_LISTEN_TYPE_NFCV;NFCReader.device.nfcidLen=8;
    id=nfc_reader_request(NfcReadMode::Memory);CHECK(id);nfc_reader_tick();nfc_reader_tick();nfc_reader_tick();
    CHECK(nfc_reader_take(id,r)&&r.status==NfcReadStatus::Ok&&r.memory_unit==4&&r.memory_first==0&&r.memory_length==32&&r.memory[31]==31);
    CHECK(NFCReader.discovery_mask==15&&!nfc_reader_powered());
    NFCReader.fail_memory=true;id=nfc_reader_request(NfcReadMode::Memory);CHECK(id);nfc_reader_tick();nfc_reader_tick();
    CHECK(nfc_reader_take(id,r)&&r.status==NfcReadStatus::Error&&!r.memory_length);
    NFCReader.fail_memory=false;NFCReader.fail_v_info=true;
    id=nfc_reader_request(NfcReadMode::Memory);CHECK(id);nfc_reader_tick();
    CHECK(nfc_reader_take(id,r)&&r.status==NfcReadStatus::Unsupported&&!r.memory_length);
    NFCReader.fail_v_info=false;NFCReader.device.type=RFAL_NFC_LISTEN_TYPE_NFCA;NFCReader.device.nfcidLen=4;
    NFCReader.device.dev.nfca.selRes.sak=8;
    auto before=nfc_reader_stats();
    id=nfc_reader_request(NfcReadMode::Ndef);CHECK(id);nfc_reader_tick();
    CHECK(nfc_reader_take(id,r)&&r.status==NfcReadStatus::Unsupported&&strstr(nfc_card_family(r),"Classic"));
    CHECK(nfc_reader_stats().unsupported==before.unsupported+1);
    id=nfc_reader_request(NfcReadMode::Type2Memory);CHECK(id);nfc_reader_tick();
    CHECK(nfc_reader_take(id,r)&&r.status==NfcReadStatus::Unsupported&&!r.memory_length);
    NFCReader.device.dev.nfca.selRes.sak=0;NFCReader.fail_memory=true;
    id=nfc_reader_request(NfcReadMode::Type2Memory);CHECK(id);nfc_reader_tick();nfc_reader_tick();
    CHECK(nfc_reader_take(id,r)&&r.status==NfcReadStatus::Error&&!r.memory_length);
    NFCReader.fail_memory=false;NFCReader.fail_discovery=true;
    id=nfc_reader_request(NfcReadMode::CardInfo);CHECK(id);
    CHECK(nfc_reader_take(id,r)&&r.status==NfcReadStatus::Error&&!nfc_reader_powered());
    NFCReader.fail_discovery=false;
    CHECK(nfc_health_stats().discovery_errors==health.discovery_errors+1);
    id=nfc_reader_request(NfcReadMode::CardInfo);CHECK(id);nfc_reader_stop_all();
    CHECK(nfc_reader_take(id,r)&&r.status==NfcReadStatus::Cancelled&&!nfc_reader_powered());
    id=nfc_reader_request(NfcReadMode::CardInfo);CHECK(id&&nfc_reader_cancel(id));
    CHECK(!nfc_reader_tick_ready());
    CHECK(nfc_reader_expiry_ms(millis())==30000);
    lv_tick_inc(29999);
    CHECK(!nfc_reader_tick_ready() && nfc_reader_expiry_ms(millis())==1);
    lv_tick_inc(1);
    CHECK(nfc_reader_tick_ready());
    CHECK(!nfc_reader_take(id,r)); // The caller cannot race the expiry service.
    sim::tick(); // Expire an abandoned result even while home is visible.
    CHECK(!nfc_reader_tick_ready());
    CHECK(nfc_reader_status(id)==NfcReadStatus::Invalid);
    CHECK(nfc_reader_expiry_ms(millis())==UINT32_MAX);
    CHECK(tw_memory::stats(MemoryOwner::NFC).bytes==baseline);
    // PM-A/C: actual profile never claims unimplemented Low Power Detect.
    CHECK(nfc_manager_power_profile()==NfcPowerProfile::Off);
    CHECK(!nfc_manager_profile_available(NfcPowerProfile::LowPowerDetect));
    const auto init_before=nfc_health_stats().init_attempts;
    CHECK(!nfc_manager_acquire(NfcOwner::Reader,NfcPowerProfile::LowPowerDetect,1000));
    CHECK(nfc_health_stats().init_attempts==init_before&&!nfc_reader_powered());
    // PM-B: raw UI lease has a manager deadline even without a Writer screen.
    CHECK(nfc_reader_acquire(NfcOwner::Writer,1000));
    CHECK(nfc_manager_power_profile()==NfcPowerProfile::Normal);
    CHECK(nfc_manager_remaining_ms(NfcOwner::Writer,millis())==1000);
    lv_tick_inc(999);CHECK(!nfc_reader_acquire(NfcOwner::Writer,60000));
    CHECK(nfc_manager_remaining_ms(NfcOwner::Writer,millis())==1);
    lv_tick_inc(1);CHECK(nfc_reader_tick_ready());nfc_reader_tick();
    CHECK(nfc_reader_owner()==NfcOwner::None&&!nfc_reader_powered());
    CHECK(nfc_reader_acquire(NfcOwner::Writer,1000));
    CHECK(spi_bus_lifecycle_begin());
    lv_tick_inc(1000);nfc_reader_tick();
    CHECK(nfc_reader_owner()==NfcOwner::Writer&&nfc_manager_remaining_ms(NfcOwner::Writer,millis())==0);
    spi_bus_lifecycle_end();nfc_reader_tick();
    CHECK(nfc_reader_owner()==NfcOwner::None&&!nfc_reader_powered());
    // Global policy stop must not release a live raw lease during SPI handover.
    CHECK(nfc_reader_acquire(NfcOwner::Writer,60000));
    CHECK(spi_bus_lifecycle_begin());nfc_reader_stop_all();
    CHECK(nfc_reader_owner()==NfcOwner::Writer&&nfc_reader_powered()&&nfc_reader_tick_ready());
    nfc_reader_tick();CHECK(nfc_reader_owner()==NfcOwner::Writer);
    spi_bus_lifecycle_end();
    CHECK(!nfc_reader_acquire(NfcOwner::Reader,1000));
    nfc_reader_tick();CHECK(nfc_reader_owner()==NfcOwner::None&&!nfc_reader_powered());
    CHECK(nfc_reader_set_powered(true));
    CHECK(nfc_manager_power_profile()==NfcPowerProfile::Standby);
    CHECK(nfc_reader_acquire(NfcOwner::Writer,UINT32_MAX));
    CHECK(nfc_manager_remaining_ms(NfcOwner::Writer,millis())==NFC_WRITE_MS);
    lv_tick_inc(NFC_WRITE_MS);nfc_reader_tick();
    CHECK(nfc_reader_owner()==NfcOwner::None&&nfc_manager_power_profile()==NfcPowerProfile::Standby);
    CHECK(nfc_reader_set_powered(false));
    NFCReader.tag_present=false;
    for(auto mode:{NfcReadMode::CardInfo,NfcReadMode::Ndef,NfcReadMode::Memory}){
        const uint32_t cap=mode==NfcReadMode::CardInfo?NFC_CARD_INFO_MS:mode==NfcReadMode::Ndef?NFC_NDEF_READ_MS:NFC_MEMORY_READ_MS;
        id=nfc_reader_request(mode,UINT32_MAX);CHECK(id&&nfc_reader_expiry_ms(millis())==cap);
        lv_tick_inc(cap-1);nfc_reader_tick();CHECK(nfc_reader_status(id)==NfcReadStatus::Pending);
        lv_tick_inc(1);nfc_reader_tick();CHECK(nfc_reader_take(id,r)&&r.status==NfcReadStatus::Timeout&&!nfc_reader_powered());
    }
    // A manual tool leaving while SPI is busy abandons its result; no
    // 30-second mailbox reservation survives the deferred cancellation.
    id=nfc_reader_foreground(NfcReadMode::CardInfo);CHECK(id);
    CHECK(spi_bus_lifecycle_begin());nfc_reader_abandon(id);
    CHECK(nfc_reader_status(id)==NfcReadStatus::Pending);
    spi_bus_lifecycle_end();nfc_reader_tick();
    CHECK(nfc_reader_status(id)==NfcReadStatus::Invalid&&!nfc_reader_powered());
    CHECK(tw_memory::stats(MemoryOwner::NFC).bytes==baseline);
    NFCReader.tag_present=true;
    power_set_save_enabled(false);screenunlock();screenon();power_note_activity(millis());
    // PM-D/I: only explicitly authorized trials can arm hardware.
    CHECK(!nfc_detection_subscribe(NfcReadMode::CardInfo,60000));
    auto trial=nfc_detection_subscribe(NfcReadMode::CardInfo,60000,true);CHECK(trial);
    CHECK(!nfc_detection_subscribe(NfcReadMode::CardInfo,60000,true));
    nfc_reader_tick();CHECK(nfc_detection_state(trial)==NfcDetectionState::Armed);
    CHECK(nfc_manager_power_profile()==NfcPowerProfile::LowPowerDetect&&NFCReader.wake_active);
    auto serviced=NFCReader.wake_services;
    for(int i=0;i<3;++i){CHECK(!nfc_reader_tick_ready());nfc_reader_tick();}
    CHECK(NFCReader.wake_services==serviced);
    // IRQ is held pending until the shared bus admits UI service.
    CHECK(spi_bus_lifecycle_begin());NFCReader.wake_irq=true;nfc_reader_tick();
    CHECK(NFCReader.wake_services==serviced&&nfc_detection_state(trial)==NfcDetectionState::Armed);
    spi_bus_lifecycle_end();nfc_reader_tick();nfc_reader_tick();
    CHECK(nfc_detection_state(trial)==NfcDetectionState::Result&&!NFCReader.wake_active&&!nfc_reader_powered());
    CHECK(nfc_detection_take(trial,r)&&r.status==NfcReadStatus::Ok);
    CHECK(!nfc_detection_take(trial,r));
    lv_tick_inc(2000);nfc_reader_tick();CHECK(NFCReader.wake_active);
    auto duplicates=nfc_detection_stats().duplicates;
    NFCReader.wake_irq=true;nfc_reader_tick();nfc_reader_tick();
    CHECK(nfc_detection_stats().duplicates==duplicates+1&&nfc_detection_state(trial)==NfcDetectionState::Cooldown);
    // Manual preemption must preserve ownership and not rearm before it finishes.
    lv_tick_inc(4000);nfc_reader_tick();CHECK(NFCReader.wake_active);
    id=nfc_reader_foreground(NfcReadMode::CardInfo);CHECK(id&&!NFCReader.wake_active);
    nfc_reader_tick();CHECK(nfc_reader_take(id,r)&&r.status==NfcReadStatus::Ok);
    lv_tick_inc(2000);nfc_reader_tick();CHECK(NFCReader.wake_active);
    radio_control_nfc_idle(true);nfc_reader_tick();
    CHECK(nfc_detection_state(trial)==NfcDetectionState::Suspended&&!nfc_reader_powered());
    radio_control_nfc_idle(false);nfc_reader_tick();CHECK(!nfc_reader_powered()); // no silent resume
    nfc_detection_user_activity();lv_tick_inc(500);nfc_reader_tick();CHECK(NFCReader.wake_active);
    CHECK(nfc_detection_cancel(trial)&&!nfc_reader_powered());
    // A real user wake during a congested bus must not lose the resume event.
    trial=nfc_detection_subscribe(NfcReadMode::CardInfo,60000,true);CHECK(trial);nfc_reader_tick();
    CHECK(spi_bus_lifecycle_begin());
    radio_control_nfc_idle(true);nfc_reader_tick();
    CHECK(nfc_detection_state(trial)==NfcDetectionState::Suspended&&NFCReader.wake_active);
    radio_control_nfc_idle(false);nfc_detection_user_activity();nfc_reader_tick();
    CHECK(nfc_detection_state(trial)==NfcDetectionState::Suspended);
    spi_bus_lifecycle_end();nfc_reader_tick();
    CHECK(nfc_detection_state(trial)==NfcDetectionState::Cooldown&&!nfc_reader_powered());
    lv_tick_inc(500);nfc_reader_tick();CHECK(NFCReader.wake_active);
    CHECK(nfc_detection_cancel(trial)&&!nfc_reader_powered());
    // False measurement events back off, then terminate instead of polling endlessly.
    trial=nfc_detection_subscribe(NfcReadMode::CardInfo,60000,true);CHECK(trial);nfc_reader_tick();
    NFCReader.wake_detected=false;
    for(unsigned i=1;i<=3;++i){
        NFCReader.wake_irq=true;nfc_reader_tick();CHECK(!nfc_reader_powered());
        if(i<3){lv_tick_inc(4000*i);nfc_reader_tick();CHECK(NFCReader.wake_active);}
    }
    CHECK(nfc_detection_state(trial)==NfcDetectionState::Failed);NFCReader.wake_detected=true;
    trial=nfc_detection_subscribe(NfcReadMode::CardInfo,1000,true);CHECK(trial);nfc_reader_tick();
    lv_tick_inc(1000);nfc_reader_tick();CHECK(nfc_detection_state(trial)==NfcDetectionState::Expired&&!nfc_reader_powered());
    trial=nfc_detection_subscribe(NfcReadMode::CardInfo,1000,true);CHECK(trial);nfc_reader_tick();
    radio_control_nfc_idle(true);nfc_reader_tick();CHECK(nfc_detection_state(trial)==NfcDetectionState::Suspended);
    lv_tick_inc(1000);nfc_reader_tick();CHECK(nfc_detection_state(trial)==NfcDetectionState::Expired);
    radio_control_nfc_idle(false);nfc_detection_user_activity();CHECK(!nfc_reader_powered());
    // Suspended trials can be explicitly revoked even with the rail already off.
    trial=nfc_detection_subscribe(NfcReadMode::CardInfo,60000,true);CHECK(trial);nfc_reader_tick();
    radio_control_nfc_idle(true);nfc_reader_tick();CHECK(nfc_detection_revoke());
    radio_control_nfc_idle(false);nfc_reader_tick();nfc_detection_user_activity();
    CHECK(nfc_detection_state(trial)==NfcDetectionState::Invalid&&!nfc_reader_powered());
    // Driver start/stop fault paths return to a safe rail state.
    NFCReader.fail_wake_start=true;trial=nfc_detection_subscribe(NfcReadMode::CardInfo,60000,true);CHECK(trial);
    nfc_reader_tick();CHECK(!nfc_reader_powered()&&nfc_detection_state(trial)==NfcDetectionState::Cooldown);
    CHECK(nfc_detection_cancel(trial));NFCReader.fail_wake_start=false;
    trial=nfc_detection_subscribe(NfcReadMode::CardInfo,60000,true);CHECK(trial);nfc_reader_tick();CHECK(NFCReader.wake_active);
    NFCReader.fail_wake_stop=true;CHECK(nfc_detection_cancel(trial)&&!nfc_reader_powered());
    NFCReader.fail_wake_stop=false;
    CHECK(nfc_reader_set_powered(true));
    trial=nfc_detection_subscribe(NfcReadMode::CardInfo,60000,true);CHECK(trial);nfc_reader_tick();CHECK(NFCReader.wake_active);
    CHECK(nfc_detection_cancel(trial)&&nfc_manager_power_profile()==NfcPowerProfile::Standby);
    CHECK(nfc_reader_set_powered(false));
    CHECK(tw_memory::stats(MemoryOwner::NFC).bytes==baseline);
    CHECK(tool_policy_set("NFC",false));CHECK(!nfc_reader_request(NfcReadMode::Ndef));
    CHECK(!nfc_reader_set_powered(true));CHECK(tool_policy_set("NFC",true));
    CHECK(tw_memory::stats(MemoryOwner::NFC).bytes==baseline);
    sim::show_home();lv_deinit();std::puts("Shared NFC reader manager verified");return 0;
}
