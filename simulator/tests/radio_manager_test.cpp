#include "../../src/radio_manager.h"
#include <cstdlib>
#include <cstring>
#include <thread>
#define CHECK(x) do { if(!(x)) std::abort(); } while(0)
int main(){
    radio_manager_init();
    {
        RadioTransition a,b;
        CHECK(a && b);
        CHECK(!radio_action_allowed(RadioAction::WifiUp,false,true));
        CHECK(radio_manager_stats().last_failure==RadioFailure::OtherRadio);
        CHECK(!radio_action_allowed(RadioAction::BleUp,true,false));
        CHECK(radio_action_allowed(RadioAction::WifiDown,true,false));
        CHECK(radio_action_allowed(RadioAction::BleUp,false,false));
        std::thread waiter([]{RadioTransition l;CHECK(!l);});
        waiter.join();
        CHECK(radio_manager_stats().last_failure==RadioFailure::LockTimeout);
    }
    CHECK(radio_job_begin(RadioJob::Weather));
    CHECK(radio_job_busy());
    CHECK(!radio_job_begin(RadioJob::Adsb));
    CHECK(radio_action_allowed(RadioAction::WifiUp,false,false));
    CHECK(!radio_action_allowed(RadioAction::BleUp,false,false));
    CHECK(radio_manager_stats().last_failure==RadioFailure::Busy);
    std::thread other([]{
        CHECK(!radio_job_begin(RadioJob::TimeSync));
        RadioTransition l;CHECK(l);
        CHECK(!radio_action_allowed(RadioAction::WifiDown,true,false));
        CHECK(!radio_action_allowed(RadioAction::WifiChange,true,false));
        radio_job_end(RadioJob::Weather);
    });
    other.join();
    CHECK(radio_job_busy());
    radio_manager_suspend(true);
    CHECK(radio_action_allowed(RadioAction::WifiDown,true,false));
    radio_job_end(RadioJob::Weather);
    CHECK(!radio_job_busy());
    CHECK(!radio_job_begin(RadioJob::Adsb));
    CHECK(!radio_action_allowed(RadioAction::WifiUp,false,false));
    CHECK(radio_manager_stats().last_failure==RadioFailure::Suspended);
    CHECK(radio_action_allowed(RadioAction::BleDown,false,true));
    radio_manager_suspend(false);
    CHECK(radio_job_begin(RadioJob::TimeSync));
    radio_job_end(RadioJob::TimeSync);
    radio_action_record(RadioAction::WifiUp,true,100);
    radio_action_record(RadioAction::WifiDown,false,125);
    radio_action_record(RadioAction::BleUp,true,200);
    auto s=radio_manager_stats();
    CHECK(s.job==RadioJob::None && s.completed==2 && s.lock_timeouts==1);
    CHECK(s.rejected>=9 && s.wifi_calls==2 && s.ble_calls==1 && s.failures==1);
    CHECK(s.wifi_max_us==125 && s.ble_max_us==200);
    radio_note_failure(RadioFailure::LowMemory,"controller init",0x101);
    s=radio_manager_stats();
    CHECK(s.last_failure==RadioFailure::LowMemory && s.last_error==0x101);
    CHECK(std::strcmp(s.last_stage,"controller init")==0);
    radio_clear_failure();
    s=radio_manager_stats();
    CHECK(s.last_failure==RadioFailure::None && s.last_error==0 && s.failures==1);


    CHECK(radio_mode(RadioKind::Wifi)==RadioMode::Auto);
    CHECK(radio_mode(RadioKind::Bluetooth)==RadioMode::Auto);
    CHECK(radio_mode(RadioKind::LoRa)==RadioMode::Auto);
    radio_set_mode_policy(RadioKind::Wifi,RadioMode::Off);
    CHECK(!radio_job_begin(RadioJob::TimeSync));
    CHECK(!radio_session_begin(RadioSession::ESPNow));
    CHECK(!radio_action_allowed(RadioAction::WifiUp,false,false));
    CHECK(!radio_action_allowed(RadioAction::WifiChange,true,false));
    CHECK(radio_manager_stats().last_failure==RadioFailure::Disabled);
    CHECK(radio_action_allowed(RadioAction::WifiDown,true,false));
    CHECK(radio_action_allowed(RadioAction::BleUp,false,false));
    radio_set_mode_policy(RadioKind::Bluetooth,RadioMode::Off);
    CHECK(!radio_action_allowed(RadioAction::BleUp,false,false));
    CHECK(radio_action_allowed(RadioAction::BleDown,false,true));
    radio_set_mode_policy(RadioKind::LoRa,RadioMode::Off);
    CHECK(!radio_mode_allows(RadioKind::LoRa));
    radio_set_mode_policy(RadioKind::Wifi,RadioMode::Auto);
    CHECK(radio_job_begin(RadioJob::TimeSync));
    radio_job_end(RadioJob::TimeSync);
    CHECK(radio_action_allowed(RadioAction::WifiUp,false,false));
    radio_set_mode_policy(RadioKind::Bluetooth,RadioMode::On);
    CHECK(radio_action_allowed(RadioAction::BleUp,false,false));
    CHECK(!strcmp(radio_mode_name(RadioMode::Auto),"Auto"));
    radio_set_mode_policy(RadioKind::LoRa,RadioMode::On);
    radio_set_mode_policy(RadioKind::Nfc,RadioMode::Auto);
    radio_set_usb_spi_paused(true);
    CHECK(radio_usb_spi_paused());
    CHECK(!radio_mode_allows(RadioKind::LoRa));
    CHECK(!radio_mode_allows(RadioKind::Nfc));
    CHECK(radio_mode_allows(RadioKind::Wifi));
    CHECK(radio_mode_allows(RadioKind::Bluetooth));
    CHECK(radio_mode_allows(RadioKind::Gps));
    CHECK(radio_mode(RadioKind::LoRa)==RadioMode::On);
    radio_set_usb_spi_paused(false);
    CHECK(radio_mode_allows(RadioKind::LoRa));
    CHECK(radio_mode_allows(RadioKind::Nfc));
}
