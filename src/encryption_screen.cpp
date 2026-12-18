#include "screen_owner.h"
#include "encryption_screen.h"
#include "encryption_sd.h"
#include "storage_manager.h"
#include "power_manager.h"
#include "sd_manager_screen.h"
#include "tools_screen.h"
#include "tool_policy.h"
#include "keyboard_manager.h"
#include <lvgl.h>
#include <cstring>
#include <string>

namespace {
lv_obj_t *screen=nullptr,*field=nullptr,*keyboard=nullptr,*status=nullptr;
lv_timer_t* timer=nullptr;
std::string source,destination,message;
uint32_t generation=0;
bool from_sd=false,decrypting=false,secret_entry=false,raw_mode=false,confirming=false,vault_confirm=false;
encryption::SessionKey first_key;
void render();
void clear_field(){
    if(secret_entry&&field){
        // LVGL password mode hides the passphrase. Clear the widget before
        // unloading; the UI allocator is not a secure-memory enclave.
        lv_textarea_set_text(field,"");
    }
}
lv_obj_t* label(const char* t){
    auto* l=lv_label_create(screen);lv_obj_set_width(l,352);lv_label_set_long_mode(l,LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_color(l,lv_color_white(),0);lv_label_set_text(l,t);return l;
}
void button(const char* t,lv_event_cb_t f){
    auto* b=lv_button_create(screen);lv_obj_set_size(b,350,46);auto* l=lv_label_create(b);lv_label_set_text(l,t);lv_obj_center(l);lv_obj_add_event_cb(b,f,LV_EVENT_CLICKED,nullptr);
}
void begin(bool decrypt){
    source=lv_textarea_get_text(field);if(source.empty()||source[0]!='/'){lv_label_set_text(status,"Enter an absolute SD path.");return;}
    decrypting=decrypt;
    destination=source+(decrypt?".decrypted":".tenc");
    generation=from_sd?generation:storage_stats().media_generation;
    secret_entry=true;confirming=false;raw_mode=false;first_key.reset();message.clear();render();
}
int hex_digit(char c){if(c>='0'&&c<='9')return c-'0';if(c>='a'&&c<='f')return c-'a'+10;if(c>='A'&&c<='F')return c-'A'+10;return -1;}
void submit(){
    const char* text=lv_textarea_get_text(field);size_t n=strlen(text);
    uint8_t raw[16]{};
    encryption::KeyView key{encryption::KeyMode::Passphrase,reinterpret_cast<const uint8_t*>(text),n};
    if(raw_mode){
        if(n!=32){lv_label_set_text(status,"Enter exactly 32 hexadecimal digits.");return;}
        for(size_t i=0;i<16;++i){int a=hex_digit(text[2*i]),b=hex_digit(text[2*i+1]);if(a<0||b<0){encryption::clear(raw,sizeof(raw));lv_label_set_text(status,"Invalid hexadecimal key.");return;}raw[i]=uint8_t((a<<4)|b);}
        key={encryption::KeyMode::Raw,raw,sizeof(raw)};
    }
    if(!encryption::valid_key(key)){encryption::clear(raw,sizeof(raw));lv_label_set_text(status,"Use a passphrase of at least 12 bytes.");return;}
    if(!decrypting&&!confirming){
        first_key.set(key);encryption::clear(raw,sizeof(raw));clear_field();confirming=true;render();return;
    }
    if(!decrypting){
        auto first=first_key.view();
        if(first.size!=key.size||memcmp(first.data,key.data,key.size)){
            encryption::clear(raw,sizeof(raw));clear_field();first_key.reset();confirming=false;render();lv_label_set_text(status,"Keys did not match. Try again.");return;
        }
    }
    bool accepted=encryption::start_sd_conversion(source.c_str(),destination.c_str(),key,decrypting,generation);
    encryption::clear(raw,sizeof(raw));clear_field();first_key.reset();confirming=false;
    if(!accepted){render();lv_label_set_text(status,"SD busy, card changed or invalid path.");return;}
    secret_entry=false;message="Working. Do not remove the SD card.";render();
}
void key_input(bool password){
    field=lv_textarea_create(screen);lv_obj_set_size(field,350,50);lv_textarea_set_one_line(field,true);lv_textarea_set_max_length(field,password?128:240);
    lv_textarea_set_password_mode(field,password);if(password)lv_textarea_set_password_show_time(field,0);
    lv_textarea_set_placeholder_text(field,password?(raw_mode?"Raw key (32 hex digits)":"Passphrase (12+ bytes)"):"/Folder/file.txt");
    if(!password)lv_textarea_set_text(field,source.c_str());
    if(!password&&from_sd){lv_obj_add_state(field,LV_STATE_DISABLED);return;}
    keyboard=watch_keyboard_create(screen,KeyboardProfile::Standard);
    lv_obj_add_event_cb(field,[](lv_event_t*){watch_keyboard_show(keyboard,field);},LV_EVENT_CLICKED,nullptr);
    lv_obj_add_event_cb(keyboard,[](lv_event_t*){watch_keyboard_hide(keyboard);},LV_EVENT_READY,nullptr);
    lv_obj_add_event_cb(keyboard,[](lv_event_t*){watch_keyboard_hide(keyboard);},LV_EVENT_CANCEL,nullptr);
}
void render(){
    field=nullptr;keyboard=nullptr;status=nullptr;lv_obj_clean(screen);lv_obj_scroll_to_y(screen,0,LV_ANIM_OFF);
    auto* title=label("FILE PROTECTION");lv_obj_set_style_text_font(title,&lv_font_montserrat_24,0);
    if(encryption::sd_conversion_pending()){label("Working. Do not remove the SD card.");return;}
    if(!message.empty())label(message.c_str());
    if(vault_confirm){
        label("Export a PLAINTEXT copy using the file's Vault key. The SD Manager grant is required. Original remains encrypted.");
        label(destination.c_str());
        button("Confirm plaintext export",[](lv_event_t*){
            vault_confirm=false;if(!encryption::start_sd_vault_decryption(source.c_str(),destination.c_str(),generation)){message="SD busy or unavailable.";render();return;}
            message="Working. Do not remove the SD card.";render();
        });
        button("Cancel",[](lv_event_t*){vault_confirm=false;render();});
    }else if(secret_entry){
        label(decrypting?"Decrypt a copy":"Encrypt a copy");label(destination.c_str());
        label("Keep your key safe. No recovery key is saved.");
        if(confirming)label("Confirm the same key again.");
        else button(raw_mode?"Key type: Raw (hex)":"Key type: Passphrase",[](lv_event_t*){clear_field();raw_mode=!raw_mode;render();});
        key_input(true);status=label("");
        button(decrypting?"Decrypt":confirming?"Encrypt":"Continue",[](lv_event_t*){submit();});
        button("Cancel",[](lv_event_t*){clear_field();first_key.reset();confirming=false;secret_entry=false;render();});
    }else{
        label("AES-128-GCM. Creates a new file; never overwrites or deletes the original.");
        key_input(false);status=label("");
        button("Encrypt file",[](lv_event_t*){begin(false);});
        button("Decrypt file",[](lv_event_t*){begin(true);});
        button("Decrypt Vault copy",[](lv_event_t*){
            source=lv_textarea_get_text(field);if(source.empty()||source[0]!='/'){lv_label_set_text(status,"Enter an absolute SD path.");return;}
            destination=source+".decrypted";generation=from_sd?generation:storage_stats().media_generation;vault_confirm=true;render();
        });
        if(tool_policy_enabled("SD Manager"))button("Browse SD files",[](lv_event_t*){sd_manager_screen_resume_files();});
    }
}
void tick(lv_timer_t*){
    if((secret_entry||vault_confirm)&&(power_screen_off()||power_screen_locked())){clear_field();first_key.reset();confirming=false;secret_entry=false;vault_confirm=false;if(encryption_screen_is_active())render();}
    encryption::Result result;
    if(encryption::poll_sd_conversion(result)){
        message=encryption::result_text(result);
        if(result==encryption::Result::Ok)message+=": "+destination;
        if(encryption_screen_is_active())render();
    }
    if(!encryption::sd_conversion_pending()&&!encryption_screen_is_active())lv_timer_pause(timer);
}
}
void encryption_screen_create(){
    if(screen)return;
    screen=owned_screen_create("SD Manager","encryption");lv_obj_set_style_bg_color(screen,lv_color_black(),0);
    lv_obj_set_style_pad_top(screen,32,0);lv_obj_set_style_pad_bottom(screen,55,0);lv_obj_set_style_pad_row(screen,10,0);
    lv_obj_set_flex_flow(screen,LV_FLEX_FLOW_COLUMN);lv_obj_set_flex_align(screen,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
    lv_obj_add_event_cb(screen,[](lv_event_t*){clear_field();first_key.reset();confirming=false;secret_entry=false;vault_confirm=false;if(!encryption::sd_conversion_pending())lv_timer_pause(timer);},LV_EVENT_SCREEN_UNLOADED,nullptr);
    timer=lv_timer_create(tick,200,nullptr);lv_timer_pause(timer);
}
void encryption_screen_show(){
    if(!tool_policy_enabled("SD Manager"))return;
    encryption_screen_create();if(!encryption::sd_conversion_pending()){source.clear();message.clear();from_sd=false;secret_entry=false;vault_confirm=false;}
    render();lv_screen_load(screen);lv_timer_resume(timer);
}
void encryption_screen_show_file(const char* path,uint32_t gen){
    if(!tool_policy_enabled("SD Manager"))return;
    encryption_screen_create();
    if(!encryption::sd_conversion_pending()){source=path;generation=gen;from_sd=true;secret_entry=false;vault_confirm=false;message.clear();}
    render();lv_screen_load(screen);lv_timer_resume(timer);
}
bool encryption_screen_is_active(){return screen&&lv_screen_active()==screen;}
bool encryption_screen_back(){
    if(!encryption_screen_is_active())return false;
    if(vault_confirm){vault_confirm=false;render();return true;}
    if(secret_entry){clear_field();first_key.reset();confirming=false;secret_entry=false;render();return true;}
    if(from_sd&&tool_policy_enabled("SD Manager"))sd_manager_screen_resume_files();else tools_screen_show();
    return true;
}
void encryption_screen_stop(){if(encryption_screen_is_active()){clear_field();first_key.reset();confirming=false;secret_entry=false;tools_screen_show();}}
