#include "audio_manager.h"
#include <cstring>
#ifdef TWATCH_SIMULATOR
#include <mutex>
#else
#include <freertos/FreeRTOS.h>
#include <LilyGoLib.h>
#include <driver/i2s.h>
#include <esp_timer.h>
#include "i2c_bus_manager.h"
#endif
namespace {
#ifdef TWATCH_SIMULATOR
std::mutex mux;
struct Guard{std::lock_guard<std::mutex> lock{mux};};
#else
portMUX_TYPE mux=portMUX_INITIALIZER_UNLOCKED;
struct Guard{Guard(){portENTER_CRITICAL(&mux);}~Guard(){portEXIT_CRITICAL(&mux);}};
#endif
AudioStats stats;
uint32_t serial=0,mic_token=0,speaker_token=0;
bool amp_powered=false;
bool is_mic(AudioClient c){return c==AudioClient::Recorder || c==AudioClient::WakeWord||c==AudioClient::Assist;}
bool is_speaker(AudioClient c){return c==AudioClient::Chime||c==AudioClient::Playback;}
}
uint32_t audio_acquire(AudioClient c){
    Guard g;
    auto& owner=is_mic(c)?stats.mic:stats.speaker;
    auto& token=is_mic(c)?mic_token:speaker_token;
    if((!is_mic(c)&&!is_speaker(c))||stats.suspended||owner!=AudioClient::None||(!is_mic(c)&&amp_powered)){
        ++stats.rejected;return 0;
    }
    if(++serial==0)++serial;
    owner=c;token=serial;++stats.sessions;return token;
}
void audio_release(AudioClient c,uint32_t t){
    Guard g;
    auto& owner=is_mic(c)?stats.mic:stats.speaker;
    auto& token=is_mic(c)?mic_token:speaker_token;
    if(t && owner==c && t==token){owner=AudioClient::None;token=0;++stats.completed;}
}
void audio_suspend(bool suspend){Guard g;stats.suspended=suspend;}
bool audio_idle(){Guard g;return stats.mic==AudioClient::None && stats.speaker==AudioClient::None&&!amp_powered;}
AudioStats audio_stats(){Guard g;return stats;}
const char* audio_client_name(AudioClient c){
    switch(c){case AudioClient::Recorder:return "Recorder";case AudioClient::WakeWord:return "Wake word";case AudioClient::Chime:return "Chime";case AudioClient::Assist:return "Assist";case AudioClient::Playback:return "Playback";default:return "Idle";}
}
void audio_note_io(bool read,bool ok,uint32_t us){
    Guard g;
    auto& maximum=read?stats.max_read_us:stats.max_write_us;
    if(us>maximum)maximum=us;
    if(!ok)++(read?stats.read_errors:stats.write_errors);
}
void audio_note_buffer(uint32_t queued,uint32_t dropped){
    Guard g;if(queued>stats.buffer_peak)stats.buffer_peak=queued;stats.dropped_bytes+=dropped;
}
void audio_note_sd(uint32_t us){Guard g;if(us>stats.max_sd_us)stats.max_sd_us=us;}

bool audio_owns(AudioClient c,uint32_t t){
    Guard g;
    return t&&((is_mic(c)&&stats.mic==c&&mic_token==t)||(is_speaker(c)&&stats.speaker==c&&speaker_token==t));
}
bool audio_read_pcm(AudioClient c,uint32_t t,void* data,size_t bytes,size_t* read,uint32_t timeout){
    if(read)*read=0;
    if(!read||!data||!bytes||bytes%2||!is_mic(c)||!audio_owns(c,t)||audio_stats().suspended)return false;
#ifdef TWATCH_SIMULATOR
    memset(data,0,bytes);*read=bytes;audio_note_io(true,true,0);return true;
#else
    auto start=esp_timer_get_time();
    bool ok=instance.mic.read(static_cast<uint8_t*>(data),bytes,read,pdMS_TO_TICKS(timeout>100?100:timeout));
    if(!ok||*read>bytes)*read=0;
    *read &= ~size_t(1);
    audio_note_io(true,ok&&*read>0,uint32_t(esp_timer_get_time()-start));
    return ok&&*read>0;
#endif
}
bool audio_write_pcm(AudioClient c,uint32_t t,const void* data,size_t bytes,size_t* written,uint32_t timeout){
    if(written)*written=0;
    if(!written||!data||!bytes||bytes%2||!is_speaker(c)||!audio_owns(c,t)||audio_stats().suspended)return false;
#ifdef TWATCH_SIMULATOR
    *written=bytes;audio_note_io(false,true,0);return true;
#else
    auto start=esp_timer_get_time();
    bool ok=i2s_write(I2S_NUM_1,data,bytes,written,pdMS_TO_TICKS(timeout>100?100:timeout))==ESP_OK&&*written==bytes;
    audio_note_io(false,ok,uint32_t(esp_timer_get_time()-start));return ok;
#endif
}
bool audio_configure_speaker(AudioClient c,uint32_t t,uint32_t rate){
    if(!is_speaker(c)||!audio_owns(c,t)||rate<8000||rate>48000)return false;
#ifdef TWATCH_SIMULATOR
    return true;
#else
    bool ok=i2s_set_clk(I2S_NUM_1,rate,I2S_BITS_PER_SAMPLE_16BIT,I2S_CHANNEL_MONO)==ESP_OK;
    if(!ok)audio_note_io(false,false,0);return ok;
#endif
}
bool audio_enable_speaker(AudioClient c,uint32_t t){
    if(!is_speaker(c)||!audio_owns(c,t)||audio_stats().suspended)return false;
#ifndef TWATCH_SIMULATOR
    if(!i2c_bus_ready(0x34))return false;
    auto before=i2c_bus_failures();instance.powerControl(POWER_SPEAK,true);
    {Guard g;amp_powered=true;} // even a partial write needs cleanup
    return i2c_bus_failures()==before;
#else
    {Guard g;amp_powered=true;}return true;
#endif
}
void audio_service(){
    {Guard g;if(!amp_powered||stats.speaker!=AudioClient::None)return;}
#ifndef TWATCH_SIMULATOR
    if(!i2c_bus_ready(0x34))return;
    auto before=i2c_bus_failures();instance.powerControl(POWER_SPEAK,false);
    if(i2c_bus_failures()!=before)return;
#endif
    Guard g;amp_powered=false;
}
