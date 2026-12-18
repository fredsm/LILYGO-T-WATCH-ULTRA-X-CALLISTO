#include "../alarm.h"
#include "../scan_radio.h"
#include "../wardriver_screen.h"
#include "../threat_radar.h"
#define SDL_MAIN_HANDLED
#include <SDL.h>
#include <lvgl.h>
#include "mock/hardware.hpp"
#include "mock/SD.h"
#include "map_playback.hpp"
#include "map_demo.hpp"
#include "../map_gpx.h"
#include "../map_screen.h"
#include <cmath>
#include <cstdlib>
#include "../layout_config.h"
#include "../watch_display_geometry.h"
#include <fstream>
#include "panel.hpp"
#include "startup.hpp"
#include "desktop_test.hpp"
#include <memory>
#include "screens.hpp"
#ifdef TWATCH_ADDON_SDK
#include "json_session.h"
#include "platform_hooks.h"
#endif
#include "clock.hpp"
#include "pointer.hpp"
#include "keyboard.hpp"
#include "../power_manager.h"
#include "../navigation_buttons.h"
#include "../diagnostics_manager.h"
#include "../pin_lock_screen.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
namespace {
constexpr int W=WATCH_DISPLAY_WIDTH,H=WATCH_DISPLAY_HEIGHT;
constexpr int BAR=60;
std::array<uint16_t,W*(H+BAR)> pixels{};
std::array<uint16_t,W*32> buffer{};
std::array<uint16_t,W*20> controls_buffer{};
lv_display_t* controls_display=nullptr;
lv_obj_t* watch_buttons[2]{};
SDL_Texture* texture=nullptr;
SDL_Renderer* renderer=nullptr;
sim::Watch& watch=sim::hardware.watch;
lv_point_t pointer{};
bool pressed=false;
lv_obj_t* screen_catalog=nullptr;
void flush(lv_display_t* d,const lv_area_t* a,uint8_t* data) {
    auto* src=reinterpret_cast<const uint16_t*>(data);
    const int width=a->x2-a->x1+1;
    for(int y=a->y1;y<=a->y2;++y)
        for(int x=a->x1;x<=a->x2;++x)
            if(x>=0 && x<W && y>=0 && y<H)
                pixels[(y+(d==controls_display?H:0))*W+x]=
                    d==controls_display||watch_display_contains(x,y)?src[(y-a->y1)*width+x-a->x1]:0;
    lv_display_flush_ready(d);
}
void read_pointer(lv_indev_t*,lv_indev_data_t* d) {
    d->point=pointer;
    d->state=pressed?LV_INDEV_STATE_PRESSED:LV_INDEV_STATE_RELEASED;
}
void preview() {
    auto* screen=lv_screen_active();
    lv_obj_set_flex_flow(screen,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(screen,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
    auto* title=lv_label_create(screen);
    lv_label_set_text(title,"T-Watch Ultra | SIMULATED DATA");
    auto* help=lv_label_create(screen);
    lv_label_set_text(help,"F2: power | F3: back | F6: hardware");
    std::size_t count=0;
    const auto* entries=sim::screens(count);
    for(std::size_t i=0;i<count;++i){
        auto* btn=lv_button_create(screen);
        lv_label_set_text(lv_label_create(btn),entries[i].name);
        lv_obj_add_event_cb(btn,[](lv_event_t* e){
            sim::leave_screen();
            static_cast<const sim::Screen*>(lv_event_get_user_data(e))->show();
        },LV_EVENT_CLICKED,const_cast<sim::Screen*>(&entries[i]));
    }
}
void create_button_bar(lv_display_t* main_display){
    controls_display=lv_display_create(W,BAR);
    lv_display_set_color_format(controls_display,LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(controls_display,controls_buffer.data(),nullptr,sizeof(controls_buffer),LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(controls_display,flush);
    auto* root=lv_display_get_screen_active(controls_display);
    lv_obj_set_style_pad_all(root,0,0);lv_obj_clear_flag(root,LV_OBJ_FLAG_SCROLLABLE);
    for(int i=0;i<2;++i){
        auto* button=lv_button_create(root);watch_buttons[i]=button;
        lv_obj_set_pos(button,10+i*205,8);lv_obj_set_size(button,185,44);
        auto* label=lv_label_create(button);
        lv_label_set_text(label,i==0?"Power (F2)":"Back (F3)");lv_obj_center(label);
    }
    lv_display_set_default(main_display);
}
uint32_t editing_key(SDL_Keycode key){
    switch(key){
    case SDLK_BACKSPACE:return LV_KEY_BACKSPACE;case SDLK_DELETE:return LV_KEY_DEL;
    case SDLK_LEFT:return LV_KEY_LEFT;case SDLK_RIGHT:return LV_KEY_RIGHT;
    case SDLK_UP:return LV_KEY_UP;case SDLK_DOWN:return LV_KEY_DOWN;
    case SDLK_HOME:return LV_KEY_HOME;case SDLK_END:return LV_KEY_END;
    case SDLK_RETURN:case SDLK_KP_ENTER:return LV_KEY_ENTER;case SDLK_ESCAPE:return LV_KEY_ESC;
    default:return 0;
    }
}
}
int main(int argc,char** argv) {
    bool smoke=false,self_test=false,skip_boot=false,onboarding=false;
    const char* layout_path=nullptr,*sd_root=nullptr,*gpx_path=nullptr;
    bool open_maps=false,has_coordinates=false,demo=false;double latitude=35,longitude=-80;
    for(int i=1;i<argc;++i){
        if(!std::strcmp(argv[i],"--smoke"))smoke=true;
        else if(!std::strcmp(argv[i],"--self-test"))self_test=true;
        else if(!std::strcmp(argv[i],"--skip-boot"))skip_boot=true;
        else if(!std::strcmp(argv[i],"--onboarding"))onboarding=true;
        else if(!std::strcmp(argv[i],"--layout")&&i+1<argc)layout_path=argv[++i];
        else if(!std::strcmp(argv[i],"--sd-root")&&i+1<argc)sd_root=argv[++i];
        else if(!std::strcmp(argv[i],"--gpx")&&i+1<argc)gpx_path=argv[++i];
        else if(!std::strcmp(argv[i],"--maps"))open_maps=true;
        else if(!std::strcmp(argv[i],"--maps-demo")){demo=true;open_maps=true;}
        else if(!std::strcmp(argv[i],"--gps")&&i+2<argc){
            char *a=nullptr,*b=nullptr;const char* la=argv[++i];const char* lo=argv[++i];
            latitude=std::strtod(la,&a);longitude=std::strtod(lo,&b);
            if(a==la||b==lo||*a||*b||!std::isfinite(latitude)||!std::isfinite(longitude)||std::abs(latitude)>90||std::abs(longitude)>180){std::fprintf(stderr,"Invalid GPS coordinates\n");return 1;}has_coordinates=true;
        }
        else {std::fprintf(stderr,"Unknown option: %s\n",argv[i]);return 1;}
    }
    if(sd_root){
        if(!sim_sd_prepare_root(sd_root)||!sim_sd_host_mount(sd_root)){
            std::fprintf(stderr,"Cannot initialize map fixture folder: %s\n",sd_root);return 1;
        }
        std::printf("Map fixture folder ready: %s (original files read-only; generated map state persistent)\n",sd_root);
    }
    if(has_coordinates){sim::hardware.gps_lat=latitude;sim::hardware.gps_lon=longitude;}
    SDL_SetMainReady();
    // Native touch is handled below; disable duplicate synthesized mouse events.
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS,"0");
    SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS,"0");
    if(SDL_Init(SDL_INIT_VIDEO)!=0) { std::fprintf(stderr,"%s\n",SDL_GetError()); return 1; }
    auto* window=SDL_CreateWindow("T-Watch Ultra | SIMULATED DATA | F1: catalog | Ctrl+Q: quit",SDL_WINDOWPOS_CENTERED,SDL_WINDOWPOS_CENTERED,W,H+BAR,0);
    if(window) renderer=SDL_CreateRenderer(window,-1,SDL_RENDERER_SOFTWARE);
    if(renderer) texture=SDL_CreateTexture(renderer,SDL_PIXELFORMAT_RGB565,SDL_TEXTUREACCESS_STREAMING,W,H+BAR);
    if(!texture) { std::fprintf(stderr,"%s\n",SDL_GetError()); if(renderer) SDL_DestroyRenderer(renderer); if(window) SDL_DestroyWindow(window); SDL_Quit(); return 1; }
    lv_init();
    auto* display=lv_display_create(W,H);
    lv_display_set_color_format(display,LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(display,buffer.data(),nullptr,sizeof(buffer),LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(display,flush);
    auto* input=lv_indev_create();
    lv_indev_set_type(input,LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(input,read_pointer);
    // SDL supplies event samples. Timer polling between those samples would
    // inject zero-motion reads and repeatedly reset LVGL's gesture distance.
    lv_indev_set_mode(input,LV_INDEV_MODE_EVENT);
    lv_indev_set_scroll_limit(input,35); // Same tap/drag threshold as firmware setup.
    preview();
    screen_catalog=lv_screen_active();
    sim::initialize_screens(sim::create_clock());
    if(demo&&!sim::seed_map_demo()){std::fprintf(stderr,"Cannot seed synthetic map fixtures. Use an empty simulator SD folder.\n");return 1;}
    if(gpx_path){
        std::ifstream f(gpx_path,std::ios::binary);
        std::vector<maps::RoutePoint> points(maps::route_point_limit);auto data=std::make_unique<maps::GpxData>();
        data->points=points.data();data->capacity=unsigned(points.size());
        auto reader=[](void* ctx,uint8_t* out,size_t n)->size_t{auto& in=*static_cast<std::ifstream*>(ctx);in.read(reinterpret_cast<char*>(out),std::streamsize(n));return size_t(in.gcount());};
        if(!f||maps::parse_gpx(reader,&f,*data)!=maps::GpxStatus::Ready||!data->line_count||
           !sim::map_playback.load(points.data()+data->lines[0].first,data->lines[0].count)){
            std::fprintf(stderr,"GPX playback requires a valid continuous first track or route.\n");return 1;
        }
        std::printf("GPX loaded: %u points. F8 starts or pauses playback.\n",data->lines[0].count);
    }
    if(layout_path){
        // Explicit desktop fixture: use the same validated internal-save path.
        std::ifstream f(layout_path,std::ios::binary);
        char bytes[LAYOUT_MAX_BYTES+1];
        if(!f){std::fprintf(stderr,"Cannot open layout: %s\n",layout_path);return 1;}
        f.read(bytes,sizeof(bytes));
        const auto result=f.bad()?LayoutResult::InvalidFile:layout_save_text(bytes,size_t(f.gcount()));
        if(result!=LayoutResult::Ok)std::fprintf(stderr,"Layout: %s\n",layout_result_message(result));
    }
    create_button_bar(display);
    sim::HardwarePanel panel;
    if(!panel.open(display)){std::fprintf(stderr,"Panel: %s\n",SDL_GetError());return 1;}
    // Place the panel beside the watch when desktop space permits.
    int wx=0,wy=0;SDL_GetWindowPosition(window,&wx,&wy);
    SDL_Rect bounds{};
    if(SDL_GetDisplayUsableBounds(SDL_GetWindowDisplayIndex(window),&bounds)==0 && wx+W+20+panel.width<=bounds.x+bounds.w)
        SDL_SetWindowPosition(panel.window,wx+W+20,wy);
    SDL_RaiseWindow(window);
    if(!smoke&&!skip_boot&&!open_maps)sim::start_boot(onboarding&&!self_test);
    SDL_StartTextInput();
    std::size_t screen_count=0;const auto* screens=sim::screens(screen_count);
    unsigned frame=0;bool smoke_ok=true;
    bool running=true;
    uint32_t last=SDL_GetTicks();
    SDL_FingerID finger=0;bool touching=false;
    uint32_t pointer_event_at=last,held_read_at=last;
    auto dispatch_pointer=[&](){pointer_event_at=SDL_GetTicks();sim::dispatch_pointer(input,pressed);};
    bool contact=false;int captured_button=-1;
    bool power_contact=false;
    power_init();
    if(open_maps)map_screen_show_gps();
#ifdef TWATCH_ADDON_SDK
    json_autostart_begin();
#endif
    auto input_blocked=[](){return power_screen_locked() || power_screen_off();};
    auto power_down=[&](){
        if(power_contact || sim::startup_active())return;
        power_contact=true;power_button_down(lv_tick_get());
    };
    auto power_up=[&](bool clicked){
        if(!power_contact)return;
        power_contact=false;
        if(clicked){power_button_up(lv_tick_get());if(power_allow_click() && !sim::startup_active())sim::power_button_click();}
        else power_cancel_press();
    };
    bool back_contact=false,back_fired=false,back_home_allowed=false;uint32_t back_at=0;
    auto back_down=[&](){
        if(back_contact||sim::startup_active())return;
        back_contact=true;back_at=lv_tick_get();
        const bool deep_wake=power_mode()==PowerMode::DeepSleep||power_shutting_down();
        back_fired=power_back_button_down(back_at);
        back_home_allowed=!deep_wake&&!input_blocked()&&!pin_lock_active();
        if(!input_blocked())power_note_activity(back_at);
    };
    auto back_up=[&](bool clicked){
        if(back_contact&&clicked&&!back_fired&&!input_blocked()){power_note_activity(lv_tick_get());sim::back_button_click();}
        if(back_contact){if(clicked)power_back_button_up(lv_tick_get());else power_back_cancel_press();}
        back_contact=false;
    };
    auto route_pointer=[&](int x,int y,bool down){
        int hit=(y>=H+8 && y<H+52 && x>=10 && x<400)?(x<195?0:(x>=215?1:-1)):-1;
        if(down && !contact){contact=true;captured_button=y>=H?(hit>=0?hit:-2):(watch_display_contains(x,y)?-1:-2);if(captured_button==0)power_down();else if(captured_button==1)back_down();}
        // Taps in the control-bar margin or masked display corners are ignored.
        if(captured_button==-2){if(!down){contact=false;captured_button=-1;}return;}
        if(captured_button>=0){
            auto* button=watch_buttons[captured_button];
            if(down && hit==captured_button)lv_obj_add_state(button,LV_STATE_PRESSED);
            else lv_obj_remove_state(button,LV_STATE_PRESSED);
            if(!down){
                if(captured_button==0)power_up(hit==0);
                else back_up(hit==1);
                captured_button=-1;contact=false;
            }
            return;
        }
        if(!contact && y>=H)return;
        if(input_blocked()){
            if(down && power_touch_wake(lv_tick_get()))captured_button=-2; // consume through release
            pressed=false;if(!down)contact=false;return;
        }
        pointer.x=std::clamp(x,0,W-1);pointer.y=std::clamp(y,0,H-1);
        if(down || pressed)power_note_activity(lv_tick_get());
        pressed=down;dispatch_pointer();if(!down)contact=false;
    };
    std::unique_ptr<sim::DesktopTest> scenario;
    if(self_test)scenario=std::make_unique<sim::DesktopTest>(window,panel);
    while(running) {
        if(scenario && !sim::startup_active() && !scenario->tick()){smoke_ok=scenario->ok;break;}
        if(smoke && frame%5==0){
            const auto index=frame/5;
            sim::show_home();
            if(index>=screen_count)break;
            screens[index].show();
            if(!screens[index].active()){smoke_ok=false;break;}
        }
        ++frame;
        SDL_Event e;
        while(SDL_PollEvent(&e)) {
            if(e.type==SDL_QUIT) running=false;
            if(e.type==SDL_KEYDOWN && e.key.keysym.sym==SDLK_q && (e.key.keysym.mod&KMOD_CTRL)){running=false;continue;}
            if(panel.event(e))continue;
            if(e.type==SDL_WINDOWEVENT && e.window.windowID==SDL_GetWindowID(window) && e.window.event==SDL_WINDOWEVENT_CLOSE)running=false;
            if(e.type==SDL_MOUSEMOTION && e.motion.which!=SDL_TOUCH_MOUSEID && !touching) {
                route_pointer(e.motion.x,e.motion.y,contact);
            }
            if((e.type==SDL_MOUSEBUTTONDOWN || e.type==SDL_MOUSEBUTTONUP) && e.button.button==SDL_BUTTON_LEFT && e.button.which!=SDL_TOUCH_MOUSEID && !touching) {
                route_pointer(e.button.x,e.button.y,e.type==SDL_MOUSEBUTTONDOWN);
            }
            if(e.type==SDL_FINGERDOWN && !touching){finger=e.tfinger.fingerId;touching=true;}
            if(touching && (e.type==SDL_FINGERDOWN || e.type==SDL_FINGERMOTION || e.type==SDL_FINGERUP) && e.tfinger.fingerId==finger){
                route_pointer(static_cast<int>(e.tfinger.x*(W-1)),static_cast<int>(e.tfinger.y*(H+BAR-1)),e.type!=SDL_FINGERUP);
                if(e.type==SDL_FINGERUP)touching=false;
            }
            if(e.type==SDL_WINDOWEVENT && e.window.event==SDL_WINDOWEVENT_FOCUS_LOST) {
                power_up(false);back_up(false);
                pressed=false;touching=false;contact=false;captured_button=-1;
                for(auto* b:watch_buttons)lv_obj_remove_state(b,LV_STATE_PRESSED);if(!input_blocked())dispatch_pointer();
            }
            if(e.type==SDL_KEYUP && (e.key.keysym.sym==SDLK_F2 || e.key.keysym.sym==SDLK_p))power_up(true);
            if(e.type==SDL_KEYUP && (e.key.keysym.sym==SDLK_F3 || e.key.keysym.sym==SDLK_b || e.key.keysym.sym==SDLK_ESCAPE))back_up(true);
            if(e.type==SDL_TEXTINPUT && !input_blocked()){power_note_activity(lv_tick_get());sim::text_input(e.text.text);}
            if(e.type==SDL_KEYDOWN) {
                const auto key=e.key.keysym.sym;const bool ctrl=(e.key.keysym.mod&KMOD_CTRL)!=0;
                if(ctrl && key==SDLK_q){running=false;continue;}
                if(!input_blocked() && sim::text_input_active()){
                    power_note_activity(lv_tick_get());
                    if(ctrl && key==SDLK_v){char* text=SDL_GetClipboardText();if(text){sim::text_input(text);SDL_free(text);}continue;}
                    if(auto edit=editing_key(key)){sim::edit_key(edit);continue;}
                }
                if(e.key.repeat)continue;
                if(key==SDLK_F10){if(!sim::startup_active())power_motion_wake(lv_tick_get());continue;}
                if(key==SDLK_F6){panel.show();continue;}
                if(key==SDLK_F7){sim::hardware.gps_fix=!sim::hardware.gps_fix;continue;}
                if(key==SDLK_F8){sim::map_playback.toggle();continue;}
                if(key==SDLK_F9){sim::map_playback.reset();continue;}
                if(ctrl&&(key==SDLK_UP||key==SDLK_DOWN||key==SDLK_LEFT||key==SDLK_RIGHT)){sim::move_gps(key==SDLK_UP?25:key==SDLK_DOWN?-25:0,key==SDLK_RIGHT?25:key==SDLK_LEFT?-25:0);continue;}
                if(sim::startup_active())continue;
                const bool editing=!input_blocked() && sim::text_input_active();
                if(key==SDLK_F2 || (!editing && key==SDLK_p)){power_down();continue;}
                if(key==SDLK_F3 || (!editing && (key==SDLK_b || key==SDLK_ESCAPE))){back_down();continue;}
                if(input_blocked())continue;
                power_note_activity(lv_tick_get());
                if(pin_lock_active())continue;
                if(key==SDLK_F4)sim::show_home();
                if(key==SDLK_F5)watch.set_display_on(!watch.display_on());
                if(key==SDLK_F1) { sim::leave_screen(); lv_screen_load(screen_catalog); }

            }
        }
        auto now=SDL_GetTicks(); auto delta=(smoke||self_test)?20u:now-last; last=now;
        watch.advance(delta); lv_tick_inc(delta);sim::map_playback.tick(std::min(delta,1000u));
        if(sim::startup_active() || ((pressed || back_contact) && !input_blocked()))power_note_activity(lv_tick_get());
        power_tick(lv_tick_get());
        if(!power_is_asleep() && !power_shutting_down())alarm_tick();
        if(back_contact&&back_home_allowed&&lv_tick_get()-back_at>=BACK_HOME_HOLD_MS){
            back_home_allowed=false;back_fired=true;if(!input_blocked()&&!power_shutting_down())sim::back_button_hold();
        }
        if(!power_screen_locked()){sim::tick();sim::tick_boot();}else{
            scan_radio_tick();wardriver_bg_tick();threatradar_bg_tick();
#ifdef TWATCH_ADDON_SDK
            addon_sdk_ui_tick(); // service ticks and shutdown ACKs continue during PIN lock
#endif
        }
        // Stationary holds still need reads for original long-press callbacks.
        if(!input_blocked() && pressed && now-pointer_event_at>=100 && now-held_read_at>=30){
            sim::dispatch_pointer(input,pressed);held_read_at=now;
        }
        if(!sim::startup_active())pin_lock_enforce();
        diagnostics_ui_handler();
        diagnostics_sim_tick();
        if(!sim::startup_active())pin_lock_enforce();
        sim::ButtonEvent event{};
        while(watch.pop_button(event)) std::printf("button %d %s\n",static_cast<int>(event.button),event.pressed?"down":"up");
        SDL_UpdateTexture(texture,nullptr,pixels.data(),W*sizeof(uint16_t));
        SDL_SetRenderDrawColor(renderer,0,0,0,255); SDL_RenderClear(renderer);
        if(watch.display_on() && !power_screen_off()) {
            auto level=static_cast<uint8_t>(watch.brightness());
            SDL_SetTextureColorMod(texture,level,level,level);
            SDL_Rect face{0,0,W,H};SDL_RenderCopy(renderer,texture,&face,&face);
        }
        // Physical buttons stay visible and usable even when the watch is dim/off.
        SDL_SetTextureColorMod(texture,255,255,255);
        SDL_Rect bar{0,H,W,BAR};SDL_RenderCopy(renderer,texture,&bar,&bar);
        SDL_RenderPresent(renderer);panel.render(); SDL_Delay(10);
    }
    if(scenario&&!scenario->complete())smoke_ok=false;
#ifdef TWATCH_ADDON_SDK
    addon_sdk_set_enabled(false);
    // Drain SDK sessions while their LVGL display and mock I/O remain alive.
    while(!addon_sdk_shutdown_poll()){lv_tick_inc(20);addon_sdk_ui_tick();lv_timer_handler();}
#endif
    SDL_StopTextInput();panel.close();lv_indev_delete(input);lv_display_delete(controls_display);lv_display_delete(display);lv_deinit();
    SDL_DestroyTexture(texture); SDL_DestroyRenderer(renderer); SDL_DestroyWindow(window); SDL_Quit();
    return smoke_ok?0:2;
}
