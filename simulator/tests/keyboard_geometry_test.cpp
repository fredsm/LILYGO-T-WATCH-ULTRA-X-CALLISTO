#include "../../src/keyboard_manager.h"
#include "../../src/layout_manager_screen.h"
#include "../../src/settings_screen.h"
#include "../../src/watch_display_geometry.h"
#include "../../src/sim/clock.hpp"
#include "../../src/sim/screens.hpp"
#include "../../src/sim/pointer.hpp"
#include "../../src/onboarding.h"
#include <src/widgets/buttonmatrix/lv_buttonmatrix_private.h>
#include <array>
#include <cstdio>
#include <cstring>
#include <initializer_list>

#define CHECK(x) do { if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;} } while(0)
namespace {
std::array<uint16_t,410*32> pixels{};
lv_indev_t* input=nullptr;
lv_point_t pointer{};
bool pressed=false;
void pump(int ms=100){for(int i=0;i<ms;i+=20){lv_tick_inc(20);sim::tick();lv_timer_handler();}}
lv_obj_t* find(lv_obj_t* root,const lv_obj_class_t* type,const char* text=nullptr){
    if(lv_obj_has_flag(root,LV_OBJ_FLAG_HIDDEN))return nullptr;
    if(lv_obj_check_type(root,type)){
        if(!text)return root;
        if(type==&lv_label_class&&!strcmp(lv_label_get_text(root),text))return root;
        if(type==&lv_textarea_class&&!strcmp(lv_textarea_get_placeholder_text(root),text))return root;
    }
    for(unsigned i=0;i<lv_obj_get_child_count(root);++i)if(auto* child=find(lv_obj_get_child(root,i),type,text))return child;
    return nullptr;
}
bool click(const char* label){
    auto* l=find(lv_screen_active(),&lv_label_class,label);if(!l)return false;
    lv_obj_send_event(lv_obj_get_parent(l),LV_EVENT_CLICKED,nullptr);pump();return true;
}
bool open(const char* name){
    sim::show_home();size_t n=0;const auto* screens=sim::screens(n);
    for(size_t i=0;i<n;++i)if(!strcmp(screens[i].name,name)){screens[i].show();pump();return true;}
    return false;
}
lv_obj_t* field(const char* placeholder=nullptr){return find(lv_screen_active(),&lv_textarea_class,placeholder);}
lv_obj_t* keyboard(){return find(lv_screen_active(),&lv_keyboard_class);}
void focus(lv_obj_t* ta){if(ta){lv_obj_send_event(ta,LV_EVENT_FOCUSED,nullptr);pump();}}
bool inside(const lv_area_t& a){
    return watch_display_contains(a.x1,a.y1)&&watch_display_contains(a.x2,a.y1)&&
        watch_display_contains(a.x1,a.y2)&&watch_display_contains(a.x2,a.y2);
}
bool same(lv_area_t a,lv_area_t b){return a.x1==b.x1&&a.x2==b.x2&&a.y1==b.y1&&a.y2==b.y2;}
bool safe(const char* name,lv_keyboard_mode_t mode){
    auto* kb=keyboard();
    if(!kb||lv_keyboard_get_mode(kb)!=mode){std::fprintf(stderr,"%s: missing keyboard or wrong mode\n",name);return false;}
    auto* ta=lv_keyboard_get_textarea(kb);
    if(!ta||!lv_obj_is_visible(ta))return false;
    lv_obj_update_layout(lv_screen_active());
    lv_area_t k,a;lv_obj_get_coords(kb,&k);lv_obj_get_coords(ta,&a);
    // Only the outer QWERTY bottom-row keys intentionally cross the panel
    // mask. Their inner edges and labels must still be fully visible.
    if(!inside(a)||k.x1<WATCH_KEYBOARD_SIDE_INSET||k.x2>=WATCH_DISPLAY_WIDTH-WATCH_KEYBOARD_SIDE_INSET||
       k.y2>=WATCH_DISPLAY_HEIGHT-WATCH_KEYBOARD_BOTTOM_INSET||a.y2>=k.y1){
        std::fprintf(stderr,"%s: unsafe keyboard (%d,%d)-(%d,%d), field (%d,%d)-(%d,%d)\n",
            name,int(k.x1),int(k.y1),int(k.x2),int(k.y2),int(a.x1),int(a.y1),int(a.x2),int(a.y2));return false;
    }
    auto* matrix=reinterpret_cast<lv_buttonmatrix_t*>(kb);
    unsigned hidden=0,visible=0;
    int32_t bottom_left=WATCH_DISPLAY_WIDTH,bottom_right=0;
    int32_t hide_width=0,done_width=0,space_width=0,mode_width=0,letter_width=0;
    const bool letters=mode==LV_KEYBOARD_MODE_TEXT_LOWER||mode==LV_KEYBOARD_MODE_TEXT_UPPER;
    for(unsigned i=0;i<matrix->btn_cnt;++i){
        if(lv_buttonmatrix_has_button_ctrl(kb,i,LV_BUTTONMATRIX_CTRL_HIDDEN)){
            if(!lv_buttonmatrix_has_button_ctrl(kb,i,LV_BUTTONMATRIX_CTRL_DISABLED))return false;
            ++hidden;continue;
        }
        ++visible;
        auto b=matrix->button_areas[i];b.x1+=k.x1;b.x2+=k.x1;b.y1+=k.y1;b.y2+=k.y1;
        const char* key=lv_buttonmatrix_get_button_text(kb,i);
        const int32_t width=lv_area_get_width(&b);
        const bool bottom=b.y2>=k.y2-5;
        const bool hide=bottom&&!strcmp(key,LV_SYMBOL_KEYBOARD),done=bottom&&!strcmp(key,LV_SYMBOL_OK);
        const bool curve_key=letters&&(hide||done);
        if(letters&&!strcmp(key,"="))return false;
        if(letters&&!strcmp(key,"1#"))mode_width=width;
        if(letters&&(!strcmp(key,"q")||!strcmp(key,"Q")))letter_width=width;
        if(letters&&key&&strlen(key)==1&&((key[0]>='a'&&key[0]<='z')||(key[0]>='A'&&key[0]<='Z'))&&width<32)return false;
        if(mode==LV_KEYBOARD_MODE_USER_1&&key&&strlen(key)==1&&key[0]>='0'&&key[0]<='9'&&lv_area_get_width(&b)<60)return false;
        bool fits=inside(b);
        if(curve_key){
            const int32_t inner=hide?b.x2:b.x1,outer=hide?b.x1:b.x2;
            const lv_point_t center{(b.x1+b.x2)/2,(b.y1+b.y2)/2},corner{outer,b.y2};
            fits=watch_display_contains(inner,b.y1)&&watch_display_contains(inner,b.y2)&&
                watch_display_contains(center.x,center.y)&&lv_obj_hit_test(kb,&center);
            if(!watch_display_contains(corner.x,corner.y)&&lv_obj_hit_test(kb,&corner))return false;
        }
        if(!fits||lv_area_get_width(&b)<20||lv_area_get_height(&b)<35){
            std::fprintf(stderr,"%s: clipped or tiny key %s\n",name,lv_buttonmatrix_get_button_text(kb,i));return false;
        }
        if(bottom){
            if(b.x1<bottom_left)bottom_left=b.x1;if(b.x2>bottom_right)bottom_right=b.x2;
            if(!strcmp(key,LV_SYMBOL_KEYBOARD))hide_width=width;
            if(!strcmp(key,LV_SYMBOL_OK))done_width=width;
            if(!strcmp(key," "))space_width=width;
        }
    }
    if(letters){
        const int32_t width=lv_area_get_width(&k);
        if(hidden||matrix->row_cnt!=5||bottom_left>k.x1+5||bottom_right<k.x2-5||
           hide_width<space_width||done_width<space_width||space_width*100<width*16||
           space_width*100>width*20||mode_width*10<letter_width*18)return false;
    }else if(hidden!=2||bottom_left<=k.x1+30||bottom_right>=k.x2-30||matrix->row_cnt!=4)return false;
    std::printf("%s safe (%u visible keys)\n",name,visible);
    return true;
}
bool tap_key(const char* text,bool curve_extension=false){
    auto* kb=keyboard();if(!kb)return false;
    auto* matrix=reinterpret_cast<lv_buttonmatrix_t*>(kb);
    lv_area_t k;lv_obj_get_coords(kb,&k);
    for(unsigned i=0;i<matrix->btn_cnt;++i){
        if(lv_buttonmatrix_has_button_ctrl(kb,i,LV_BUTTONMATRIX_CTRL_HIDDEN))continue;
        if(strcmp(lv_buttonmatrix_get_button_text(kb,i),text))continue;
        auto b=matrix->button_areas[i];
        pointer={k.x1+(b.x1+b.x2)/2,k.y1+(b.y1+b.y2)/2};
        if(curve_extension){
            // Tap inside the formerly unused side area, not the old key.
            pointer.x=!strcmp(text,LV_SYMBOL_KEYBOARD)?45:WATCH_DISPLAY_WIDTH-46;
            if(pointer.x<k.x1+b.x1||pointer.x>k.x1+b.x2)return false;
        }
        if(!watch_display_contains(pointer.x,pointer.y))return false;
        pressed=true;lv_tick_inc(30);sim::dispatch_pointer(input,true);
        pressed=false;lv_tick_inc(30);sim::dispatch_pointer(input,false);pump();return true;
    }
    return false;
}
bool tap_spacer(){
    auto* kb=keyboard();if(!kb)return false;
    auto* matrix=reinterpret_cast<lv_buttonmatrix_t*>(kb);
    lv_area_t k;lv_obj_get_coords(kb,&k);
    for(unsigned i=0;i<matrix->btn_cnt;++i){
        if(!lv_buttonmatrix_has_button_ctrl(kb,i,LV_BUTTONMATRIX_CTRL_HIDDEN))continue;
        auto b=matrix->button_areas[i];
        pointer={k.x1+(b.x1+b.x2)/2,k.y1+(b.y1+b.y2)/2};
        if(!watch_display_contains(pointer.x,pointer.y))continue;
        pressed=true;lv_tick_inc(30);sim::dispatch_pointer(input,true);
        pressed=false;lv_tick_inc(30);sim::dispatch_pointer(input,false);pump();return true;
    }
    return false;
}
}
int main(){
    lv_init();auto* d=lv_display_create(410,502);
    lv_display_set_color_format(d,LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d,pixels.data(),nullptr,sizeof(pixels),LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d,[](lv_display_t* disp,const lv_area_t*,uint8_t*){lv_display_flush_ready(disp);});
    input=lv_indev_create();lv_indev_set_type(input,LV_INDEV_TYPE_POINTER);lv_indev_set_mode(input,LV_INDEV_MODE_EVENT);
    lv_indev_set_read_cb(input,[](lv_indev_t*,lv_indev_data_t* data){data->point=pointer;data->state=pressed?LV_INDEV_STATE_PRESSED:LV_INDEV_STATE_RELEASED;});
    sim::initialize_screens(sim::create_clock());pump();
    CHECK(!watch_display_contains(0,0)&&!watch_display_contains(409,501)&&watch_display_contains(205,501));
    CHECK(open("send_message"));CHECK(click("+ Compose..."));CHECK(safe("Compose",LV_KEYBOARD_MODE_TEXT_LOWER));
    CHECK(tap_key("q")&&tap_key("p"));CHECK(!strcmp(lv_textarea_get_text(field()),"qp"));
    CHECK(tap_key(LV_SYMBOL_BACKSPACE));CHECK(!strcmp(lv_textarea_get_text(field()),"q"));
    CHECK(tap_key("ABC"));CHECK(safe("Uppercase",LV_KEYBOARD_MODE_TEXT_UPPER));
    CHECK(tap_key("A"));
    CHECK(tap_key("1#"));CHECK(safe("Large numeric keypad",LV_KEYBOARD_MODE_USER_1));
    CHECK(tap_key("1")&&tap_key("0")&&tap_key(LV_SYMBOL_BACKSPACE));
    CHECK(!strcmp(lv_textarea_get_text(field()),"qA1"));
    CHECK(tap_key("ABC"));CHECK(safe("Return to uppercase",LV_KEYBOARD_MODE_TEXT_UPPER));
    CHECK(tap_key(LV_SYMBOL_BACKSPACE));
    CHECK(tap_key("1#")&&tap_key("#+="));CHECK(safe("Symbols",LV_KEYBOARD_MODE_SPECIAL));
    CHECK(tap_key("/")&&tap_key("@"));CHECK(!strcmp(lv_textarea_get_text(field()),"qA/@"));
    CHECK(tap_key("123"));CHECK(safe("Symbols to numbers",LV_KEYBOARD_MODE_USER_1));
    CHECK(tap_key("#+="));CHECK(tap_key("ABC"));CHECK(safe("Symbols to uppercase",LV_KEYBOARD_MODE_TEXT_UPPER));
    CHECK(tap_key("_")&&tap_key("-")&&tap_key(".")&&tap_key(":")&&tap_key(",")&&tap_key(";")&&tap_key("@")&&tap_key("/"));
    CHECK(!strcmp(lv_textarea_get_text(field()),"qA/@_-.:,;@/"));
    CHECK(tap_key(" ")&&tap_key(LV_SYMBOL_LEFT)&&tap_key("X")&&tap_key(LV_SYMBOL_RIGHT));
    CHECK(!strcmp(lv_textarea_get_text(field()),"qA/@_-.:,;@/X "));
    CHECK(tap_key("1#")&&tap_key("#+="));
    CHECK(tap_spacer());CHECK(!strcmp(lv_textarea_get_text(field()),"qA/@_-.:,;@/X "));
    CHECK(tap_key("=")&&tap_key("`")&&tap_key("~"));
    CHECK(tap_key(LV_SYMBOL_KEYBOARD));CHECK(!keyboard());
    CHECK(open("wifi"));CHECK(click("SCAN"));pump(1200);CHECK(click("SIM"));
    CHECK(safe("Wi-Fi password",LV_KEYBOARD_MODE_TEXT_LOWER));
    CHECK(lv_textarea_get_password_mode(field()));
    CHECK(tap_key(LV_SYMBOL_KEYBOARD));CHECK(!keyboard());
    CHECK(open("vault"));CHECK(click("Create Vault"));
    auto* pass=field("Master passphrase");CHECK(pass);lv_obj_send_event(pass,LV_EVENT_CLICKED,nullptr);pump();
    CHECK(safe("Vault passphrase",LV_KEYBOARD_MODE_TEXT_LOWER));
    CHECK(tap_key("1#"));CHECK(safe("Vault numeric keypad",LV_KEYBOARD_MODE_USER_1));
    for(const char* digit:{"0","7","3","2","5","1"})CHECK(tap_key(digit));
    CHECK(!strcmp(lv_textarea_get_text(pass),"073251"));
    CHECK(tap_key("ABC"));CHECK(safe("Vault return to letters",LV_KEYBOARD_MODE_TEXT_LOWER));
    // A touch in the clipped corner, or a drag from the visible extension
    // into it, must not close the keyboard.
    pointer={10,487};pressed=true;lv_tick_inc(30);sim::dispatch_pointer(input,true);
    pressed=false;lv_tick_inc(30);sim::dispatch_pointer(input,false);pump();CHECK(keyboard());
    pointer={45,465};pressed=true;lv_tick_inc(30);sim::dispatch_pointer(input,true);
    pointer={10,487};lv_tick_inc(30);sim::dispatch_pointer(input,true);
    pressed=false;lv_tick_inc(30);sim::dispatch_pointer(input,false);pump();CHECK(keyboard());
    CHECK(tap_key(LV_SYMBOL_KEYBOARD,true));CHECK(!keyboard());
    lv_obj_send_event(pass,LV_EVENT_CLICKED,nullptr);pump();
    CHECK(safe("Vault reopened",LV_KEYBOARD_MODE_TEXT_LOWER));
    CHECK(tap_key(LV_SYMBOL_OK,true));CHECK(!keyboard());
    CHECK(open("configuration"));focus(field());CHECK(safe("Mesh configuration",LV_KEYBOARD_MODE_TEXT_LOWER));
    CHECK(tap_key(LV_SYMBOL_OK));CHECK(!keyboard());
    CHECK(open("nfc_write"));focus(field());CHECK(safe("NFC text",LV_KEYBOARD_MODE_TEXT_LOWER));
    CHECK(tap_key(LV_SYMBOL_OK));CHECK(!keyboard());
    CHECK(open("lora_radio"));CHECK(click("Settings"));focus(field("915"));
    CHECK(safe("Radio frequency",LV_KEYBOARD_MODE_NUMBER));CHECK(tap_key(LV_SYMBOL_OK));CHECK(!keyboard());
    CHECK(open("lora_radio"));CHECK(click("LoRa TX"));focus(field());
    CHECK(safe("LoRa payload",LV_KEYBOARD_MODE_TEXT_LOWER));CHECK(tap_key(LV_SYMBOL_OK));CHECK(!keyboard());
    CHECK(open("portscan"));CHECK(click("Range"));focus(field());
    CHECK(safe("Port range",LV_KEYBOARD_MODE_NUMBER));CHECK(tap_key(LV_SYMBOL_OK));CHECK(!keyboard());
    CHECK(open("pager"));focus(field("152.240"));CHECK(safe("Pager RX",LV_KEYBOARD_MODE_NUMBER));
    CHECK(tap_key(LV_SYMBOL_OK));CHECK(!keyboard());CHECK(click("TX"));
    auto* tx_msg=field("Page text (leave empty for tone-only)");CHECK(tx_msg);
    lv_area_t before,after;lv_obj_get_coords(tx_msg,&before);
    focus(tx_msg);CHECK(safe("Pager TX text",LV_KEYBOARD_MODE_TEXT_LOWER));
    CHECK(tap_key(LV_SYMBOL_OK));lv_obj_update_layout(lv_screen_active());lv_obj_get_coords(tx_msg,&after);CHECK(same(before,after));
    focus(field("1234567"));CHECK(safe("Pager TX number",LV_KEYBOARD_MODE_NUMBER));CHECK(tap_key(LV_SYMBOL_OK));
    CHECK(open("ble_spoof"));CHECK(click("TEST PROFILES"));focus(field());CHECK(safe("Test beacon name",LV_KEYBOARD_MODE_TEXT_LOWER));
    CHECK(tap_key(LV_SYMBOL_KEYBOARD));CHECK(!keyboard());
    CHECK(open("settings"));
    CHECK(!find(lv_screen_active(),&lv_label_class,"Layout Manager"));
    CHECK(!find(lv_screen_active(),&lv_label_class,"Add-on Manager"));
    CHECK(open("tools"));CHECK(click("Layout Manager"));CHECK(layout_manager_screen_is_active());
    auto* url=find(lv_screen_active(),&lv_label_class,"Layout Source URL");CHECK(url);
    lv_obj_scroll_to_view_recursive(lv_obj_get_parent(url),LV_ANIM_OFF);pump();
    CHECK(click("Layout Source URL"));CHECK(safe("Source URL",LV_KEYBOARD_MODE_TEXT_LOWER));
    CHECK(tap_key(LV_SYMBOL_KEYBOARD));CHECK(!keyboard());
    CHECK(layout_manager_screen_back());CHECK(!layout_manager_screen_is_active());
    // Also open the tool directly, proving its editor is independent of Settings.
    CHECK(open("layout_manager"));CHECK(layout_manager_screen_is_active());
    CHECK(click("Layout Source URL"));CHECK(safe("Source URL reopened",LV_KEYBOARD_MODE_TEXT_LOWER));
    CHECK(layout_manager_screen_back());CHECK(!keyboard()&&layout_manager_screen_is_active());
#ifdef TWATCH_ADDON_SDK
    CHECK(open("tools"));CHECK(click("Add-on Manager"));
    auto* source=find(lv_screen_active(),&lv_label_class,"Change source URL");CHECK(source);
    lv_obj_scroll_to_view_recursive(lv_obj_get_parent(source),LV_ANIM_OFF);pump();
    CHECK(click("Change source URL"));CHECK(safe("Add-on source URL",LV_KEYBOARD_MODE_TEXT_LOWER));
    CHECK(tap_key(LV_SYMBOL_KEYBOARD));CHECK(!keyboard());
#endif
    onboarding_screen_create();onboarding_screen_show();pump();
    CHECK(!field()&&!keyboard()); // local-only disclaimer requests no input
    sim::show_home();pump();onboarding_screen_show();pump();
    CHECK(!field()&&!keyboard());
    // Dynamically removed fields/keyboards (future tools) must not leave a
    // stale textarea pointer or a moved field behind.
    auto* temporary=lv_obj_create(nullptr);lv_screen_load(temporary);
    auto* low=lv_textarea_create(temporary);lv_obj_set_size(low,380,44);lv_obj_align(low,LV_ALIGN_BOTTOM_MID,0,-50);
    auto* kb=watch_keyboard_create(temporary);lv_obj_update_layout(temporary);lv_obj_get_coords(low,&before);
    watch_keyboard_show(kb,low);pump();CHECK(safe("Dynamic editor",LV_KEYBOARD_MODE_TEXT_LOWER));
    lv_obj_delete(kb);lv_obj_update_layout(temporary);lv_obj_get_coords(low,&after);CHECK(same(before,after));
    kb=watch_keyboard_create(temporary);watch_keyboard_show(kb,low);pump();
    CHECK(tap_key("a")&&tap_key(LV_SYMBOL_NEW_LINE)&&tap_key("b"));
    CHECK(!strcmp(lv_textarea_get_text(low),"a\nb"));
    CHECK(tap_key("1#")&&tap_key("#+="));
    for(const char* key:{"!","@","#","$","%","^","&","*","(",")","-","_","+","=","/","\\","|",":",";","?",".",",","'","\"","<",">","[","]","{","}","`","~"})CHECK(tap_key(key));
    CHECK(!strcmp(lv_textarea_get_text(low),"a\nb!@#$%^&*()-_+=/\\|:;?.,'\"<>[]{}`~"));
    lv_obj_delete(low);CHECK(lv_obj_has_flag(kb,LV_OBJ_FLAG_HIDDEN)&&!lv_keyboard_get_textarea(kb));
    sim::show_home();lv_obj_delete(temporary);lv_deinit();
    return 0;
}
