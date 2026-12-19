#include "../../src/nfc_emulator.h"
#include "../../src/nfc_type4.h"
#include "../../src/nfc_emulator_screen.h"
#include "../../src/power_manager.h"
#include "../../src/tool_policy.h"
#include "../../src/sim/screens.hpp"
#include <LilyGoLib.h>
#include <SD.h>
#include "../../src/storage_manager.h"
#include <array>
#include <cstring>
#include <cstdio>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"NFC emulator check failed at %d: %s\n",__LINE__,#x);return 1;}}while(0)
namespace {
std::array<uint16_t,410*32> buffer{};
void flush(lv_display_t* d,const lv_area_t*,uint8_t*){lv_display_flush_ready(d);}
const uint8_t select_app[]={0,0xa4,4,0,7,0xd2,0x76,0,0,0x85,1,1,0};
const uint8_t select_cc[]={0,0xa4,0,0x0c,2,0xe1,3};
const uint8_t select_ndef[]={0,0xa4,0,0x0c,2,0xe1,4};
const uint8_t read_cc[]={0,0xb0,0,0,15};
const uint8_t read_ndef[]={0,0xb0,0,0,14};
const uint8_t write_ndef[]={0,0xd6,0,0,1,0};
uint8_t response[NfcType4::ReplySize];
template<size_t N> bool status(NfcType4& t,const uint8_t(&apdu)[N],uint16_t sw){
    auto len=t.exchange(apdu,N,response,sizeof(response));
    return len==2&&(uint16_t(response[0])*256+response[1])==sw;
}
}
int main(){
    lv_init();auto* d=lv_display_create(410,502);
    lv_display_set_color_format(d,LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d,buffer.data(),nullptr,sizeof(buffer),LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d,flush);
    sim::initialize_screens(lv_screen_active());sim::show_home();nfc_reader_stop_all();
    NfcProfile text;strcpy(text.name,"Test");strcpy(text.payload,"hello");
    sim::hardware.sd_ready=true;storage_init(true);
    for(unsigned i=0;i<10;++i){NfcProfile p=text;snprintf(p.name,sizeof(p.name),"SD-%02u",i);CHECK(nfc_library::save("Test group",p));}
    nfc_library::Page page;CHECK(nfc_library::groups(0,page)&&page.count==1&&!strcmp(page.names[0],"Test group"));
    CHECK(nfc_library::list("Test group",0,"",page)&&page.count==8&&page.more);
    CHECK(nfc_library::list("Test group",1,"",page)&&page.count==2&&!page.more);
    CHECK(nfc_library::list("Test group",0,"SD-09",page)&&page.count==1);
    NfcProfile sd;CHECK(nfc_library::load("Test group","SD-09",sd)&&!strcmp(sd.payload,"hello"));
    CHECK(nfc_library::export_ndef(sd));CHECK(SD.exists("/nfc/exports/SD-09.ndef"));
    CHECK(nfc_library::import_ndef("SD-09",sd,true)&&!strcmp(sd.payload,"hello"));
    CHECK(nfc_library::export_native(sd)&&!nfc_library::export_native(sd));
    CHECK(nfc_library::import_native("SD-09",sd,true)&&!strcmp(sd.payload,"hello"));
    CHECK(!nfc_library::import_native("../SD-09",sd,true)&&!sd.payload[0]);
    {auto f=SD.open("/nfc/imports/Native.nfc",FILE_WRITE);CHECK(f);f.print("CALLISTO-NFC1\nT:6869");f.close();}
    CHECK(nfc_library::import_native("Native",sd)&&!strcmp(sd.payload,"hi"));
    {auto f=SD.open("/nfc/imports/Invalid.nfc",FILE_WRITE);CHECK(f);f.print("CALLISTO-NFC2\nT:6869");f.close();}
    CHECK(!nfc_library::import_native("Invalid",sd)&&!sd.payload[0]);
    {auto f=SD.open("/nfc/imports/Test.ndef",FILE_WRITE);CHECK(f);const uint8_t raw[]={0xd1,1,4,'T',2,'e','n','x'};CHECK(f.write(raw,sizeof(raw))==sizeof(raw));f.close();}
    CHECK(nfc_library::import_ndef("Test",sd)&&!strcmp(sd.payload,"x"));
    CHECK(SD.rename("/nfc/profiles/Test group/SD-08.nfc","/nfc/profiles/Test group/SD-08.nfc.secure-old"));
    CHECK(nfc_library::list("Test group",0,"SD-08",page)&&page.count==1);
    CHECK(nfc_library::load("Test group","SD-08",sd)&&SD.exists("/nfc/profiles/Test group/SD-08.nfc"));
    CHECK(nfc_library::remove("Test group","SD-09")&&!nfc_library::load("Test group","SD-09",sd));
    CHECK(nfc_profiles_load());CHECK(nfc_profile_save(-1,text)==0);
    CHECK(nfc_profile_save(-1,text)==-1);
    NfcProfile url=text;strcpy(url.name,"URL");url.kind=NfcPayloadKind::Uri;
    strcpy(url.payload,"file:///tmp/test");CHECK(nfc_profile_save(-1,url)==-1);
    strcpy(url.payload,"https://example.org");CHECK(nfc_profile_save(-1,url)==1);
    CHECK(nfc_profiles_load());NfcProfile loaded;
    CHECK(nfc_profile_get(1,loaded)&&!strcmp(loaded.payload,url.payload)&&loaded.kind==NfcPayloadKind::Uri);
    for(int i=2;i<8;++i){NfcProfile p=text;snprintf(p.name,sizeof(p.name),"Slot %d",i);CHECK(nfc_profile_save(-1,p)==i);}
    NfcProfile extra=text;strcpy(extra.name,"Extra");CHECK(nfc_profile_save(-1,extra)==-1);
    CHECK(nfc_profile_remove(7)&&nfc_profile_save(-1,extra)==7);
    CHECK(nfc_profiles_load()&&nfc_profile_get(7,loaded)&&!strcmp(loaded.name,"Extra"));
    auto id=nfc_reader_request(NfcReadMode::Ndef);CHECK(id);nfc_reader_tick();NfcReadResult r;
    CHECK(nfc_reader_take(id,r));NfcProfile imported=text;CHECK(nfc_profile_from_read(r,imported));
    CHECK(!strcmp(imported.payload,"SIM NFC tag")&&r.uid_length);
    r.record_count=2;CHECK(!nfc_profile_from_read(r,imported));r.record_count=1;
    r.payload_complete=false;CHECK(!nfc_profile_from_read(r,imported));
    NfcType4 t;CHECK(t.load(text));CHECK(status(t,read_ndef,0x6986));
    CHECK(status(t,select_app,0x9000));CHECK(status(t,select_cc,0x9000));
    CHECK(t.exchange(read_cc,sizeof(read_cc),response,sizeof(response))==17&&response[1]==15&&response[14]==0xff&&response[15]==0x90);
    CHECK(status(t,select_ndef,0x9000));CHECK(t.exchange(read_ndef,sizeof(read_ndef),response,sizeof(response))==16);
    const uint8_t expected[]={0,12,0xd1,1,8,'T',2,'e','n','h','e','l','l','o',0x90,0};
    CHECK(!memcmp(response,expected,sizeof(expected)));CHECK(status(t,write_ndef,0x6982));
    t.reset();CHECK(status(t,read_ndef,0x6986));
    CHECK(t.load(url)&&status(t,select_app,0x9000)&&status(t,select_ndef,0x9000));
    CHECK(t.exchange(read_ndef,sizeof(read_ndef),response,sizeof(response))==16&&response[5]=='U'&&response[6]==0&&!memcmp(response+7,"https:/",7));
    const uint8_t bad[]={0,0xa4,4,0,1,0};CHECK(status(t,bad,0x6a82));
    CHECK(status(t,read_ndef,0x6986));CHECK(t.exchange(bad,2,response,sizeof(response))==2&&response[0]==0x67);
    CHECK(!nfc_emulator_start(text)&&nfc_emulator_state()==NfcEmulatorState::Unsupported);
    CHECK(nfc_reader_owner()==NfcOwner::None&&!nfc_reader_powered());
    CHECK(nfc_reader_set_powered(true));CHECK(!nfc_emulator_start(text)&&nfc_reader_powered());
    CHECK(nfc_reader_set_powered(false));
    NFCReader.listen_supported=true;
    CHECK(nfc_emulator_start(text)&&nfc_reader_owner()==NfcOwner::Emulator&&nfc_reader_powered());
    CHECK(!nfc_reader_request(NfcReadMode::Ndef)&&!nfc_reader_acquire(NfcOwner::Writer));
    NFCReader.reader_present=true;nfc_reader_tick();CHECK(nfc_emulator_state()==NfcEmulatorState::Active);
    NFCReader.inject_apdu(select_app,sizeof(select_app));nfc_reader_tick();
    CHECK(NFCReader.last_reply_len==2&&NFCReader.last_reply[0]==0x90);
    NFCReader.inject_apdu(select_ndef,sizeof(select_ndef));nfc_reader_tick();
    NFCReader.inject_apdu(read_ndef,sizeof(read_ndef));nfc_reader_tick();
    CHECK(NFCReader.last_reply_len==sizeof(expected)&&!memcmp(NFCReader.last_reply,expected,sizeof(expected)));
    lv_tick_inc(60001);nfc_reader_tick();CHECK(nfc_emulator_state()==NfcEmulatorState::Timeout&&!nfc_reader_powered());
    CHECK(nfc_emulator_start(text));CHECK(tool_policy_set("tool:nfc/emulator",false));
    CHECK(!nfc_emulator_running()&&!nfc_reader_powered()&&!nfc_emulator_start(text));
    CHECK(tool_policy_set("tool:nfc/emulator",true));
    CHECK(tool_policy_set("tool:nfc/saved",false)&&nfc_profile_save(0,text)==-1&&nfc_profile_get(0,loaded));
    CHECK(tool_policy_set("tool:nfc/saved",true));
    nfc_emulator_screen_show();CHECK(nfc_emulator_screen_is_active());
    CHECK(nfc_emulator_start(text));sim::show_home();CHECK(!nfc_emulator_running()&&!nfc_reader_powered());
    CHECK(nfc_emulator_start(text));screenoff();CHECK(!nfc_emulator_running()&&!nfc_reader_powered());screenon();
    CHECK(nfc_emulator_start(text)&&nfc_reader_set_powered(false)&&!nfc_emulator_running());
    CHECK(nfc_emulator_start(text)&&tool_policy_set("NFC",false)&&!nfc_emulator_running());
    CHECK(tool_policy_set("NFC",true));NFCReader.listen_supported=false;
    id=nfc_reader_request(NfcReadMode::Ndef);CHECK(id);nfc_reader_tick();CHECK(nfc_reader_take(id,r)&&r.status==NfcReadStatus::Ok);
    lv_deinit();std::puts("NFC profiles, Type 4 protocol, ownership and limitations verified");return 0;
}
