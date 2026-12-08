#include "../../src/ui_scroll_tuning.h"
#include <array>
#include <cstdio>
#include <cstdlib>

#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);std::abort();}}while(0)
namespace {
std::array<uint16_t,410*32> pixels{};
lv_point_t point{};
bool pressed=false;
unsigned clicks=0;
void flush(lv_display_t* d,const lv_area_t*,uint8_t*){lv_display_flush_ready(d);}
void read(lv_indev_t*,lv_indev_data_t* data){
    data->point=point;data->state=pressed?LV_INDEV_STATE_PRESSED:LV_INDEV_STATE_RELEASED;
}
void sample(lv_indev_t* input,int y,bool down){
    point={205,y};pressed=down;lv_tick_inc(20);lv_indev_read(input);lv_timer_handler();
}
struct Travel {int drag,final;};
Travel flick(lv_indev_t* input,lv_obj_t* list,bool tuned){
    lv_obj_scroll_to_y(list,0,LV_ANIM_OFF);
    if(tuned)watch_scroll_tune(input);else lv_indev_set_scroll_throw(input,10);
    sample(input,370,true);
    for(int i=1;i<=6;++i)sample(input,370-42*i,true);
    const int drag=lv_obj_get_scroll_top(list);
    sample(input,118,false);
    for(int i=0;i<200;++i){lv_tick_inc(20);lv_timer_handler();}
    return {drag,lv_obj_get_scroll_top(list)};
}
}
int main(){
    lv_init();
    auto* d=lv_display_create(410,502);
    lv_display_set_color_format(d,LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d,pixels.data(),nullptr,sizeof(pixels),LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d,flush);
    auto* list=lv_obj_create(lv_screen_active());lv_obj_set_size(list,380,430);lv_obj_center(list);
    lv_obj_set_scroll_dir(list,LV_DIR_VER);
    lv_obj_clear_flag(list,LV_OBJ_FLAG_SCROLL_ELASTIC);
    lv_obj_add_flag(list,LV_OBJ_FLAG_SCROLL_MOMENTUM);
    for(int i=0;i<30;++i){
        auto* tile=lv_obj_create(list);lv_obj_set_size(tile,300,120);lv_obj_set_pos(tile,10,i*136);
        lv_obj_add_event_cb(tile,[](lv_event_t*){++clicks;},LV_EVENT_CLICKED,nullptr);
    }
    lv_obj_update_layout(list);
    auto* input=lv_indev_create();lv_indev_set_type(input,LV_INDEV_TYPE_POINTER);
    lv_indev_set_display(input,d);lv_indev_set_read_cb(input,read);
    lv_indev_set_scroll_limit(input,35);lv_indev_set_mode(input,LV_INDEV_MODE_EVENT);
    const auto standard=flick(input,list,false);
    const auto tuned=flick(input,list,true);
    std::printf("Default drag / total: %d / %d px; tuned: %d / %d px\n",standard.drag,standard.final,tuned.drag,tuned.final);
    CHECK(standard.drag>0&&standard.final>standard.drag);
    CHECK(tuned.drag==standard.drag);
    CHECK(tuned.final>standard.final&&tuned.final<standard.final*2);
    CHECK(lv_obj_get_scroll_bottom(list)>=0);
    CHECK(clicks==0); // Flicks must not activate a tile.
    lv_obj_scroll_to_y(list,0,LV_ANIM_OFF);
    sample(input,100,true);sample(input,100,false);
    CHECK(clicks==1&&lv_obj_get_scroll_top(list)==0);
    lv_deinit();
}
