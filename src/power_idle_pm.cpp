#ifdef TWATCH_HARDWARE_PM
#include "power_manager.h"
#include <esp_sleep.h>
#include <esp_timer.h>
#include <esp_attr.h>
#include <freertos/FreeRTOS.h>

#if !CONFIG_PM_ENABLE || !CONFIG_FREERTOS_USE_TICKLESS_IDLE || !CONFIG_IDF_TARGET_ESP32S3
#error "twatch_ultra_pm requires the rebuilt ESP32-S3 tickless SDK"
#endif

// Called with the PM spinlock held. No allocation, logging or UI calls.
// Explicit standby bypasses this wrapper so only automatic calls count.
namespace {
portMUX_TYPE counters_lock=portMUX_INITIALIZER_UNLOCKED;
uint64_t total_us=0;
uint32_t entries=0, failures=0, last_wake=0;
}
extern "C" esp_err_t __real_esp_light_sleep_start();
extern "C" esp_err_t IRAM_ATTR __wrap_esp_light_sleep_start(){
    const int64_t start=esp_timer_get_time();
    const auto result=__real_esp_light_sleep_start();
    const auto elapsed=esp_timer_get_time()-start;
    const auto wake=result==ESP_OK?esp_sleep_get_wakeup_cause():ESP_SLEEP_WAKEUP_UNDEFINED;
    portENTER_CRITICAL(&counters_lock);
    if(result==ESP_OK){
        ++entries;
        total_us+=elapsed;
        last_wake=wake;
    }else ++failures;
    portEXIT_CRITICAL(&counters_lock);
    return result;
}
void power_auto_measurements(PowerLifecycleStats& stats){
    portENTER_CRITICAL(&counters_lock);
    stats.auto_entries=entries;
    stats.auto_failures=failures;
    stats.auto_wake=last_wake==ESP_SLEEP_WAKEUP_TIMER?"timer":
                    last_wake==ESP_SLEEP_WAKEUP_WIFI?"Wi-Fi":entries?"other":"none";
    const uint64_t us=total_us;
    portEXIT_CRITICAL(&counters_lock);
    stats.auto_ms=us/1000;
}
#endif
