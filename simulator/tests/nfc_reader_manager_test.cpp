#include "../../src/nfc_reader_manager.h"
#include "../../src/nfc_snapshot.h"
#include "../../src/memory_manager.h"
#include "../../src/sim/screens.hpp"
#include "../../src/tool_policy.h"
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
    sim::tick(); // Expire an abandoned result even while home is visible.
    CHECK(!nfc_reader_tick_ready());
    CHECK(nfc_reader_status(id)==NfcReadStatus::Invalid);
    CHECK(nfc_reader_expiry_ms(millis())==UINT32_MAX);
    CHECK(tw_memory::stats(MemoryOwner::NFC).bytes==baseline);
    CHECK(tool_policy_set("NFC",false));CHECK(!nfc_reader_request(NfcReadMode::Ndef));
    CHECK(!nfc_reader_set_powered(true));CHECK(tool_policy_set("NFC",true));
    CHECK(tw_memory::stats(MemoryOwner::NFC).bytes==baseline);
    sim::show_home();lv_deinit();std::puts("Shared NFC reader manager verified");return 0;
}
