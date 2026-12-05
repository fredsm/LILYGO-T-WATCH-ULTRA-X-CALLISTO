#include "../../../../../src/encryption_manager.h"
// Isolated target probe. Never flash over a production watch installation.
#include "esp_backend.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <cstdio>
#include <cstring>
#include <new>
extern const uint8_t probe_start[] asm("_binary_probe_elf_start");
extern const uint8_t probe_end[] asm("_binary_probe_elf_end");
using namespace twatch::sdk;
using namespace twatch::addons::native;
namespace {
uint64_t now(){return uint64_t(esp_timer_get_time()/1000);}
struct RendererProbe:Renderer {
    tw_handle button{},label{};uint32_t epoch=0;bool changed=false,cleared=false;
    tw_status apply(const tw_ui_command& c)override{
        if(c.op==TW_UI_CREATE&&c.spec.kind==TW_WIDGET_BUTTON)button=c.subject;
        if(c.op==TW_UI_CREATE&&c.spec.kind==TW_WIDGET_LABEL)label=c.subject;
        if(c.op==TW_UI_SHOW)epoch=c.scene_epoch;
        if(c.op==TW_UI_SET_TEXT&&same(c.subject,label)&&!std::strcmp(c.spec.text.bytes,"Count: 1"))changed=true;
        return TW_OK;
    }
    tw_status clear(tw_owner)override{cleared=true;return TW_OK;}
};
void memory(const char* stage){
    printf("%s internal=%u largest=%u min=%u psram=%u stack=%u\n",stage,
        unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)),
        unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)),
        unsigned(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)),
        unsigned(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)),unsigned(uxTaskGetStackHighWaterMark(nullptr)));
}
bool cycle(Transport& t,EspBackend& b){
    if(b.load(probe_start,probe_end-probe_start,max_image_bytes)!=TW_OK)return false;
    Engine e(t,b,now);RendererProbe r;t.ui_visibility(true);
    if(e.start("net.example.probe","hello",0,0)!=TW_OK)return false;
    for(unsigned i=0;i<32;++i){e.tick(now());t.ui_poll(r);}
    bool ok=e.active()&&r.epoch&&!empty(r.button);
    InputPacket input{};input.owner=e.owner();input.widget=r.button;input.scene_epoch=r.epoch;input.kind=TW_EVENT_CLICK;
    if(ok)ok=t.post_input(input);
    for(unsigned i=0;i<32;++i){e.tick(now());t.ui_poll(r);}
    ok=ok&&r.changed;
    t.request_exit();
    for(unsigned i=0;i<32&&e.active();++i){e.tick(now());t.ui_poll(r);}
    if(e.active()){
        printf("FAIL: owner did not retire; retain native image and stop probe\n");
        for(;;)vTaskDelay(pdMS_TO_TICKS(1000)); // never unload while live
    }
    return ok&&r.cleared&&t.quiescent()&&e.status()==TW_OK;
}
void run(void*){
    memory("baseline");
    ImageInfo info{};auto rc=validate(probe_start,probe_end-probe_start,max_image_bytes,info);
    printf("native preflight: %s entry=0x%08x flags=0x%08x image=%u relocs=%u\n",message(rc),unsigned(info.entry),unsigned(info.flags),unsigned(info.loaded_bytes),unsigned(info.relocations));
    if(rc!=ImageResult::Ok){vTaskDelete(nullptr);return;}
    auto* mem=heap_caps_malloc(sizeof(Transport),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!mem){printf("FAIL: PSRAM allocation\n");vTaskDelete(nullptr);return;}
    auto* t=new(mem) Transport;
    EspBackend b;
    for(unsigned i=0;i<1000;++i){
        if(!cycle(*t,b)){printf("FAIL: native cycle %u\n",i);t->~Transport();heap_caps_free(mem);vTaskDelete(nullptr);return;}
        if(i%100==0)memory("cycle");
        vTaskDelay(1);
    }
    t->~Transport();heap_caps_free(mem);memory("unloaded");printf("PASS: 1000 native SDK lifecycle cycles\n");
    vTaskDelete(nullptr);
}
}
extern "C" void app_main(){
    encryption::init();
    if(xTaskCreatePinnedToCore(run,"native_probe",12*1024,nullptr,2,nullptr,0)!=pdPASS)printf("FAIL: task allocation\n");
}
