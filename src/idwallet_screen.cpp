#include "screen_owner.h"
#include "idwallet_screen.h"
#include "idwallet.h"
#include "idwallet_pdf417.h"
#include "idwallet_matrix.h"
#include "pin_lock_screen.h"
#include "power_manager.h"
#include "tool_policy.h"
#include "tools_screen.h"
#include "keyboard_manager.h"
#include "storage_manager.h"
#include "record_mirror.h"
#include <lvgl.h>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <cstdio>

namespace {
using namespace idwallet;
enum class Page { List, Detail, Edit, Barcode, Delete, Image, Import };
lv_obj_t *screen=nullptr,*body=nullptr,*keyboard=nullptr,*fields[7]{},*type_drop=nullptr,*sensitive=nullptr,*favorite=nullptr,*mirror_status=nullptr;
lv_timer_t* timer=nullptr;
lv_draw_buf_t* scan_buffer=nullptr;
lv_obj_t* managed_canvas=nullptr;
bool barcode_changed=false,number_changed=false;
Page page=Page::List;
Card card;
Entry pending;
std::vector<Entry> entries;
bool verified=false,auth_pending=false,bright=false;
uint32_t touched=0,visible_revision=0;
bool index_valid=false;
std::string notice,side;
const char* types[]={"NONE","CODE_128","QR_CODE","EAN_13","EAN_8","UPC_A","CODE_39","ITF","UPC_E","CODABAR","CODE_93","DATA_MATRIX","PDF_417","AZTEC"};
void render();
void touch(){touched=lv_tick_get();}
void scan_brightness(bool on){if(bright!=on){bright=on;power_idwallet_brightness(on);}}
void wipe_string(std::string& s){if(!s.empty()){volatile char* p=&s[0];for(size_t i=0;i<s.size();++i)p[i]=0;}s.clear();}
void clear_card(){
    wipe_string(card.number);wipe_string(card.barcode);wipe_string(card.note);wipe_string(card.expiry);
    card=Card{};verified=false;side.clear();scan_brightness(false);
}
void clear_widgets(){
    record_mirror::authorize_image("");mirror_status=nullptr;
    if(keyboard){watch_keyboard_hide(keyboard);lv_obj_delete(keyboard);keyboard=nullptr;}
    for(auto*& f:fields){if(f&&lv_obj_is_valid(f))lv_textarea_set_text(f,"");f=nullptr;}
    // QR and Code128 own their buffers; zero them before their destructors.
    if(managed_canvas&&lv_obj_is_valid(managed_canvas)){
        auto* buf=lv_canvas_get_draw_buf(managed_canvas);
        if(buf){volatile uint8_t* p=buf->data;for(uint32_t i=0;i<buf->data_size;++i)p[i]=0;}
    }
    managed_canvas=nullptr;
    if(body){lv_obj_delete(body);body=nullptr;}
    type_drop=sensitive=favorite=nullptr;
    storage_release_image_cache();
    if(scan_buffer){
        // Sensitive symbols must not survive a card session.
        volatile uint8_t* pixels=scan_buffer->data;
        for(uint32_t i=0;i<scan_buffer->data_size;++i)pixels[i]=0;
        lv_draw_buf_destroy(scan_buffer);scan_buffer=nullptr;
    }
}
void home(const char* msg=""){clear_widgets();clear_card();page=Page::List;notice=msg;render();}
void go(Page p){notice.clear();page=p;touch();render();}
lv_obj_t* text(const char* value,uint32_t color=0xffffff){
    auto* l=lv_label_create(body);lv_obj_set_width(l,336);lv_label_set_long_mode(l,LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_color(l,lv_color_hex(color),0);lv_label_set_text(l,value);return l;
}
void button(const char* value,lv_event_cb_t cb,uintptr_t data=0,uint32_t color=0x173044){
    auto* b=lv_button_create(body);lv_obj_set_size(b,336,49);lv_obj_set_style_bg_color(b,lv_color_hex(color),0);
    auto* l=lv_label_create(b);lv_obj_set_width(l,312);lv_label_set_long_mode(l,LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(l,LV_TEXT_ALIGN_CENTER,0);lv_obj_set_style_text_color(l,lv_color_white(),0);
    lv_label_set_text(l,value);lv_obj_center(l);
    lv_obj_add_event_cb(b,[](lv_event_t*){touch();},LV_EVENT_CLICKED,nullptr);
    lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,reinterpret_cast<void*>(data));
}
void open_entry(const Entry& e){
    clear_card();pending=e;
    auto open=[](bool ok){
        auth_pending=false;
        if(!ok||!tool_policy_enabled("IDWallet")||pin_lock_active()||power_screen_off()){
            pending=Entry{};if(!pin_lock_active()&&!power_screen_off()){if(tool_policy_enabled("IDWallet")){idwallet_screen_create();home();lv_screen_load(screen);}else tools_screen_show();}return;
        }
        verified=true;
        if(!read(pending,card,true)){pending=Entry{};idwallet_screen_create();home("Card unavailable.");lv_screen_load(screen);return;}
        pending=Entry{};idwallet_screen_create();go(Page::Detail);lv_screen_load(screen);
    };
    if(e.sensitive){
        if(!pin_settings_configured()){home("Set your own Watch PIN in Settings first.");return;}
        auth_pending=true;
        if(!pin_challenge_show("SENSITIVE CARD",open)){auth_pending=false;pending=Entry{};home("PIN verification unavailable.");}
    }else{
        visible_revision=index_revision();
        if(!read(e,card,false)){home("Card unavailable.");return;}
        pending=Entry{};go(Page::Detail);
    }
}
void input(unsigned i,const char* label,const std::string& value,unsigned maximum,bool multiline=false){
    text(label,0x91abb9);
    auto* f=lv_textarea_create(body);fields[i]=f;lv_obj_set_size(f,336,multiline?100:46);
    lv_textarea_set_one_line(f,!multiline);lv_textarea_set_max_length(f,maximum);lv_textarea_set_text(f,value.c_str());
    lv_obj_add_event_cb(f,[](lv_event_t* e){touch();watch_keyboard_show(keyboard,static_cast<lv_obj_t*>(lv_event_get_target(e)));},LV_EVENT_CLICKED,nullptr);
    lv_obj_add_event_cb(f,[](lv_event_t*){touch();},LV_EVENT_VALUE_CHANGED,nullptr);
}
const char* field(unsigned i){return lv_textarea_get_text(fields[i]);}
void save_form(lv_event_t*){
    bool flag=lv_obj_has_state(sensitive,LV_STATE_CHECKED);
    if(flag&&!pin_settings_configured()){notice="Set your own Watch PIN in Settings first.";text(notice.c_str(),0xffaa44);return;}
    char* end=nullptr;const char* str=field(6);unsigned long color=strtoul(str,&end,16);
    if(strlen(str)!=6||*end||color>0xffffff){text("Color must be six hex digits.",0xffaa44);return;}
    card.entry.name=field(0);card.category=field(1);if(number_changed||card.entry.id.empty())card.number=field(2);if(barcode_changed||card.entry.id.empty())card.barcode=field(3);card.note=field(4);card.expiry=field(5);
    card.entry.color=uint32_t(color);card.entry.sensitive=flag;card.entry.favorite=lv_obj_has_state(favorite,LV_STATE_CHECKED);
    card.type=types[lv_dropdown_get_selected(type_drop)];
    if(!save(card,verified)){text("Save failed: check fields, storage and card limit.",0xffaa44);return;}
    home("Card saved.");
}
void show_photo(){
    auto path=image_path(card.entry,side.c_str(),verified);
    record_mirror::authorize_image(path);
    lv_image_header_t info{};
    if(path.empty()||lv_image_decoder_get_info(path.c_str(),&info)!=LV_RESULT_OK||!info.w||!info.h||info.w>1600||info.h>1600||uint32_t(info.w)*info.h>900000){
        text("No compatible image. See SD import instructions.",0xffaa44);return;
    }
    auto* image=lv_image_create(body);lv_image_set_src(image,path.c_str());
    unsigned scale=std::min(256u,std::min(330u*256/info.w,330u*256/info.h));
    lv_obj_set_size(image,std::min(330u,unsigned(info.w)*scale/256),std::min(330u,unsigned(info.h)*scale/256));
    lv_image_set_inner_align(image,LV_IMAGE_ALIGN_CONTAIN);
}
lv_obj_t* scan_canvas(lv_obj_t* white,unsigned w,unsigned h){
    scan_buffer=lv_draw_buf_create(w,h,LV_COLOR_FORMAT_I1,LV_STRIDE_AUTO);
    if(!scan_buffer)return nullptr;
    std::memset(scan_buffer->data,0,scan_buffer->data_size);
    auto* canvas=lv_canvas_create(white);lv_canvas_set_draw_buf(canvas,scan_buffer);
    lv_canvas_set_palette(canvas,0,lv_color_to_32(lv_color_white(),LV_OPA_COVER));
    lv_canvas_set_palette(canvas,1,lv_color_to_32(lv_color_black(),LV_OPA_COVER));
    return canvas;
}
void dark_module(uint8_t* line,unsigned x,unsigned scale){
    for(unsigned dx=0;dx<scale;++dx){unsigned pixel=x+dx;line[pixel/8]|=uint8_t(0x80u>>(pixel%8));}
}
void repeat_row(uint8_t* line,unsigned y,unsigned height){
    for(unsigned dy=1;dy<height;++dy){
        auto* dest=static_cast<uint8_t*>(lv_draw_buf_goto_xy(scan_buffer,0,y+dy));
        std::memcpy(dest,line,scan_buffer->header.stride);
    }
}
bool pdf417_canvas(lv_obj_t* white){
    Pdf417Symbol symbol;
    if(!pdf417_encode(card.barcode,card.encoding,336,310,symbol))return false;
    const unsigned scale=symbol.scale,w=symbol.width()*scale,h=symbol.height()*scale;
    auto* canvas=scan_canvas(white,w,h);if(!canvas)return false;
    for(unsigned y=0;y<symbol.rows;++y){
        auto modules=pdf417_row(symbol,y);unsigned py=(2+3*y)*scale;
        auto* first=static_cast<uint8_t*>(lv_draw_buf_goto_xy(scan_buffer,0,py));
        for(unsigned x=0;x<modules.size();++x)if(modules[x]=='1')dark_module(first,x*scale,scale);
        repeat_row(first,py,3*scale);wipe_string(modules);
    }
    lv_obj_center(canvas);lv_obj_invalidate(canvas);return true;
}
bool matrix_canvas(lv_obj_t* white){
    MatrixSymbol symbol;
    bool ok=card.type=="AZTEC"?aztec_encode(card.barcode,card.encoding,symbol):
        datamatrix_encode(card.barcode,card.encoding,symbol);
    if(!ok||!symbol.size)return false;
    // Four extra modules = two quiet modules on each side; square symbols
    // fit the available 310-pixel height with integral pixel modules.
    unsigned scale=310/(symbol.size+4);if(!scale)return false;
    unsigned size=(symbol.size+4)*scale;
    auto* canvas=scan_canvas(white,size,size);if(!canvas)return false;
    for(unsigned y=0;y<symbol.size;++y){
        unsigned py=(y+2)*scale;auto* first=static_cast<uint8_t*>(lv_draw_buf_goto_xy(scan_buffer,0,py));
        for(unsigned x=0;x<symbol.size;++x)if(symbol.dark(x,y))dark_module(first,(x+2)*scale,scale);
        repeat_row(first,py,scale);
    }
    lv_obj_center(canvas);lv_obj_invalidate(canvas);return true;
}
void scan(){
    auto* white=lv_obj_create(body);lv_obj_remove_style_all(white);lv_obj_set_size(white,336,310);
    lv_obj_clear_flag(white,LV_OBJ_FLAG_SCROLLABLE);lv_obj_set_style_bg_color(white,lv_color_white(),0);lv_obj_set_style_bg_opa(white,LV_OPA_COVER,0);
    bool ok=false;
    if(!card.barcode.empty()&&card.type=="QR_CODE"){
        if(card.encoding!="UTF-8"&&card.encoding!="US-ASCII"&&std::any_of(card.barcode.begin(),card.barcode.end(),[](unsigned char c){return c>=128;})){lv_obj_delete(white);text("This imported barcode uses a character encoding not supported by the watch.",0xffaa44);return;}
#if LV_USE_QRCODE
        auto* q=lv_qrcode_create(white);lv_qrcode_set_size(q,288);lv_qrcode_set_dark_color(q,lv_color_black());lv_qrcode_set_light_color(q,lv_color_white());
        lv_qrcode_set_quiet_zone(q,true);ok=lv_qrcode_update(q,card.barcode.data(),card.barcode.size())==LV_RESULT_OK;lv_obj_center(q);if(ok)managed_canvas=q;
#endif
    }else if(card.type=="PDF_417"){
        ok=pdf417_canvas(white);
    }else if(card.type=="AZTEC"||card.type=="DATA_MATRIX"){
        ok=matrix_canvas(white);
    }else if(!card.barcode.empty()&&card.type=="CODE_128"){
#if LV_USE_BARCODE
        // RAW preserves spaces, unlike the default GS1 encoder.
        if(card.barcode.size()<=80&&std::all_of(card.barcode.begin(),card.barcode.end(),[](unsigned char c){return c>=32&&c<=126;})){
            auto* b=lv_barcode_create(white);lv_barcode_set_encoding(b,LV_BARCODE_ENCODING_CODE128_RAW);
            lv_barcode_set_dark_color(b,lv_color_black());lv_barcode_set_light_color(b,lv_color_white());lv_obj_set_size(b,LV_SIZE_CONTENT,150);
            lv_barcode_set_scale(b,1);
            if(lv_barcode_update(b,card.barcode.c_str())==LV_RESULT_OK){
                lv_obj_update_layout(b);int w=lv_canvas_get_draw_buf(b)->header.w;
                if(w>0&&w<=336){int scale=336/w;if(scale>1){lv_barcode_set_scale(b,scale);ok=lv_barcode_update(b,card.barcode.c_str())==LV_RESULT_OK;}else ok=true;
                    lv_obj_update_layout(b);if(ok&&lv_canvas_get_draw_buf(b)->header.w>336)ok=false;
                }lv_obj_center(b);if(ok)managed_canvas=b;
            }
        }
#endif
    }else{
        auto modules=linear_modules(card.type,card.barcode);
        if(!modules.empty()&&modules.size()<=336){
            // Integral pixel modules and mandatory white quiet zones.
            int scale=336/modules.size(),left=(336-modules.size()*scale)/2;
            for(size_t i=0;i<modules.size();){
                if(modules[i]=='0'){++i;continue;}
                size_t j=i;while(j<modules.size()&&modules[j]=='1')++j;
                auto* bar=lv_obj_create(white);lv_obj_remove_style_all(bar);
                lv_obj_set_style_bg_color(bar,lv_color_black(),0);lv_obj_set_style_bg_opa(bar,LV_OPA_COVER,0);
                lv_obj_set_size(bar,(j-i)*scale,150);lv_obj_set_pos(bar,left+i*scale,80);lv_obj_clear_flag(bar,LV_OBJ_FLAG_CLICKABLE);i=j;
            }ok=true;
        }
    }
    if(!ok){lv_obj_delete(white);text("Unsupported type, invalid value, or too wide for the watch. Original data is unchanged.",0xffaa44);}
    else scan_brightness(true);
}
void render(){
    clear_widgets();if(page!=Page::Barcode)scan_brightness(false);
    body=lv_obj_create(screen);lv_obj_remove_style_all(body);lv_obj_set_size(body,lv_pct(100),lv_pct(100));lv_obj_set_style_pad_top(body,26,0);lv_obj_set_style_pad_bottom(body,45,0);
    lv_obj_set_style_pad_row(body,9,0);lv_obj_set_flex_flow(body,LV_FLEX_FLOW_COLUMN);lv_obj_set_flex_align(body,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scroll_dir(body,LV_DIR_VER);
    lv_obj_add_event_cb(body,[](lv_event_t*){touch();},LV_EVENT_SCROLL,nullptr);
    auto* heading=text(page==Page::List?"IDWALLET":page==Page::Edit?"EDIT CARD":page==Page::Barcode?"SCAN CARD":page==Page::Import?"IMPORT CATIMA":card.entry.name.c_str(),0x00dfb1);
    lv_obj_set_style_text_font(heading,&lv_font_montserrat_24,0);lv_obj_set_style_text_align(heading,LV_TEXT_ALIGN_CENTER,0);
    if(!notice.empty())text(notice.c_str(),0xffcc77);
    if(page==Page::List){
        if(import_running()){text("Importing Catima cards and images...");return;}
        mirror_status=text(record_mirror::wallet_store().status(),0x91abb9);
        button("Sync to SD",[](lv_event_t*){record_mirror::wallet_store().request(true);if(mirror_status)lv_label_set_text(mirror_status,record_mirror::wallet_store().status());});
        button("+ Add card",[](lv_event_t*){clear_card();go(Page::Edit);});
        button("Import Catima",[](lv_event_t*){go(Page::Import);});
        entries.clear();visible_revision=index_revision();index_valid=list(entries);if(!index_valid){text("Storage busy, unavailable or index needs recovery.",0xffaa44);return;}
        std::stable_sort(entries.begin(),entries.end(),[](const Entry& a,const Entry& b){return a.favorite&&!b.favorite;});
        if(entries.empty())text("No cards yet. Add one or import a Catima backup.",0x91abb9);
        for(size_t i=0;i<entries.size();++i){
            const auto& e=entries[i];std::string name=(e.sensitive?LV_SYMBOL_EYE_CLOSE " ":"")+(e.favorite?std::string(LV_SYMBOL_OK " "):"")+e.name;
            // Keep labels legible even for an imported pure-white header.
            uint32_t c=((e.color&0xfefefe)>>1)&0x7f7f7f;
            button(name.c_str(),[](lv_event_t* ev){auto i=reinterpret_cast<uintptr_t>(lv_event_get_user_data(ev));if(i<entries.size())open_entry(entries[i]);},i,c);
        }
    }else if(page==Page::Detail){
        text(card.category.c_str(),0x91abb9);text(card.number.c_str());
        if(!card.expiry.empty())text(("Expiry: "+card.expiry).c_str(),0x91abb9);
        if(!card.note.empty())text(card.note.c_str());
        if(card.type!="NONE")button("Show barcode",[](lv_event_t*){go(Page::Barcode);});
        for(uintptr_t i=0;i<3;++i){const char* names[]={"front","back","logo"};if(!image_path(card.entry,names[i],verified).empty())button(i==0?"Front image":i==1?"Back image":"Logo",[](lv_event_t* e){const char* sides[]={"front","back","logo"};side=sides[reinterpret_cast<uintptr_t>(lv_event_get_user_data(e))];go(Page::Image);},i);}
        text(("Image file ID: "+card.entry.id).c_str(),0x91abb9);
        button("Edit card",[](lv_event_t*){go(Page::Edit);});button("Delete card",[](lv_event_t*){go(Page::Delete);},0,0x672b38);
        button("Back to cards",[](lv_event_t*){home();});
    }else if(page==Page::Edit){
        input(0,"Name",card.entry.name,100);input(1,"Category",card.category,100);input(2,"Card number",card.number,2048,(card.type=="PDF_417"||card.type=="AZTEC"||card.type=="DATA_MATRIX"));
        number_changed=false;
        lv_obj_add_event_cb(fields[2],[](lv_event_t*){number_changed=true;},LV_EVENT_VALUE_CHANGED,nullptr);
        text("Barcode type",0x91abb9);type_drop=lv_dropdown_create(body);lv_obj_set_width(type_drop,336);
        std::string choices;unsigned selected=0;for(unsigned i=0;i<sizeof(types)/sizeof(*types);++i){if(i)choices+='\n';choices+=types[i];if(card.type==types[i])selected=i;}
        lv_dropdown_set_options(type_drop,choices.c_str());lv_dropdown_set_selected(type_drop,selected);
        input(3,"Exact barcode value",card.barcode,2048,true);
        // Preserve a previously imported multiline/control-character payload
        // byte-for-byte if the user is only editing card metadata.
        barcode_changed=false;
        lv_obj_add_event_cb(fields[3],[](lv_event_t*){barcode_changed=true;},LV_EVENT_VALUE_CHANGED,nullptr);
        input(4,"Notes",card.note,2048,true);input(5,"Expiry",card.expiry,100);
        char color[7];snprintf(color,sizeof(color),"%06lx",(unsigned long)card.entry.color);input(6,"Card color (hex)",color,6);
        sensitive=lv_checkbox_create(body);lv_checkbox_set_text(sensitive,"Sensitive - require Watch PIN");if(card.entry.sensitive)lv_obj_add_state(sensitive,LV_STATE_CHECKED);
        favorite=lv_checkbox_create(body);lv_checkbox_set_text(favorite,"Favorite");if(card.entry.favorite)lv_obj_add_state(favorite,LV_STATE_CHECKED);
        button("Save",save_form);button("Cancel",[](lv_event_t*){home();});
        keyboard=watch_keyboard_create(screen);
    }else if(page==Page::Barcode){
        scan();text(card.type.c_str(),0x91abb9);button("Back to card",[](lv_event_t*){go(Page::Detail);});
    }else if(page==Page::Image){show_photo();button("Back to card",[](lv_event_t*){go(Page::Detail);});}
    else if(page==Page::Delete){text("Permanently remove this card and its images?");button("Delete permanently",[](lv_event_t*){bool ok=remove(card.entry,verified);home(ok?"Card deleted.":"Delete failed.");},0,0x672b38);button("Cancel",[](lv_event_t*){go(Page::Detail);});}
    else if(page==Page::Import){
        text("Extract the Catima backup ZIP locally. Copy catima.csv and card_*.png into /IDWallet/import/ on the SD card.");
        text("Imported cards are ordinary cards. Mark private cards Sensitive afterward.",0xffcc77);
        button("Import CSV",[](lv_event_t*){if(import_request())home("Import started.");else home("SD busy. Try again.");});
        button("Cancel",[](lv_event_t*){home();});
    }
    lv_obj_scroll_to_y(body,0,LV_ANIM_OFF);
}
}
void idwallet_screen_create(){
    if(screen)return;
    screen=owned_screen_create("IDWallet","idwallet");lv_obj_set_style_bg_color(screen,lv_color_black(),0);lv_obj_set_style_text_color(screen,lv_color_white(),0);
    lv_obj_clear_flag(screen,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(screen,[](lv_event_t* e){
        auto* old=static_cast<lv_obj_t*>(lv_event_get_target(e));
        clear_widgets();clear_card();std::vector<Entry>().swap(entries);
        std::string().swap(notice);std::string().swap(side);
        if(!auth_pending)pending=Entry{};
        import_cancel();
        if(timer){lv_timer_delete(timer);timer=nullptr;}
        page=Page::List;screen=nullptr;lv_obj_delete_async(old);
    },LV_EVENT_SCREEN_UNLOADED,nullptr);
    timer=lv_timer_create([](lv_timer_t*){
        if(!idwallet_screen_is_active())return;
        if(mirror_status){const auto* s=record_mirror::wallet_store().status();if(strcmp(lv_label_get_text(mirror_status),s))lv_label_set_text(mirror_status,s);}
        ImportResult r;
        if(import_take_result(r)){
            char msg[120];snprintf(msg,sizeof(msg),"%s: %u added, %u skipped; %u images skipped.",r.ok?"Import complete":"Import stopped",r.added,r.skipped,r.images_skipped);
            home(msg);
        }else if(page!=Page::List&&uint32_t(lv_tick_get()-touched)>=60000)home("Card closed after idle timeout.");
    },1000,nullptr);
}
void idwallet_screen_show(){
    if(!tool_policy_enabled("IDWallet"))return;idwallet_screen_create();pending=Entry{};auth_pending=false;home();touch();lv_screen_load(screen);
}
bool idwallet_screen_is_active(){return screen&&lv_screen_active()==screen;}
bool idwallet_screen_capture_allowed(){
    if(!idwallet_screen_is_active()||auth_pending)return false;
    // Fail closed if a background edit has changed the sensitive flag.
    if((visible_revision&1)||visible_revision!=index_revision())return false;
    // The local list shows sensitive card titles; do not mirror those titles.
    if(page==Page::List)return index_valid&&std::none_of(entries.begin(),entries.end(),[](const Entry& e){return e.sensitive;});
    if(page!=Page::Detail&&page!=Page::Barcode&&page!=Page::Image)return false;
    return !card.entry.id.empty()&&!card.entry.sensitive&&!verified;
}
bool idwallet_screen_back(){
    if(!idwallet_screen_is_active())return false;
    if(page==Page::List)tools_screen_show();
    else if(page==Page::Barcode||page==Page::Image||page==Page::Delete)go(Page::Detail);
    else home();return true;
}
void idwallet_screen_stop(){if(idwallet_screen_is_active())tools_screen_show();if(auth_pending){auth_pending=false;pending=Entry{};pin_challenge_back();}}
void idwallet_screen_power_hidden(){import_cancel();if(idwallet_screen_is_active()){clear_widgets();clear_card();page=Page::List;notice.clear();render();}if(auth_pending){auth_pending=false;pending=Entry{};pin_challenge_back();}}

