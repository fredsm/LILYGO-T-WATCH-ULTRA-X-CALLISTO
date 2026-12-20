#include "keyboard_manager.h"
#include "memory_manager.h"
#include "watch_display_geometry.h"
#include <src/core/lv_obj_event_private.h>
#include <new>
#include <cstring>

namespace {
struct Session {
    lv_obj_t* keyboard=nullptr;
    lv_obj_t* screen=nullptr;
    lv_obj_t* field=nullptr;
    lv_align_t align=LV_ALIGN_DEFAULT;
    int32_t x=0,y=0,w=0,h=0,index=0;
    bool moved=false,was_floating=false;
    lv_keyboard_mode_t text_mode=LV_KEYBOARD_MODE_TEXT_LOWER;
    Session* next=nullptr;
};
// User mode is dedicated to a large, digit-only keypad. Keep LVGL's
// native numeric mode for fields requiring a decimal point or sign.
constexpr auto digit_mode=LV_KEYBOARD_MODE_USER_1;
// Keep the LVGL button matrix (one widget, no per-key objects). Numeric and
// symbol modes retain hidden spacers. QWERTY uses the curved display itself
// to clip the outer Hide/Done keys, as on the physical AMOLED and simulator.
constexpr lv_buttonmatrix_ctrl_t key_ctrl(unsigned value){
    return static_cast<lv_buttonmatrix_ctrl_t>(value);
}
constexpr auto key(unsigned width=4){return key_ctrl(width);}
constexpr auto action(unsigned width=4){return key_ctrl(LV_KEYBOARD_CTRL_BUTTON_FLAGS|width);}
constexpr auto edit(unsigned width=4){return key_ctrl(LV_BUTTONMATRIX_CTRL_CHECKED|width);}
constexpr auto spacer(unsigned width){return key_ctrl(LV_BUTTONMATRIX_CTRL_HIDDEN|LV_BUTTONMATRIX_CTRL_DISABLED|width);}
constexpr char gap[]=" "; // hidden; never passed to the insertion callback
static const char* const lower_map[]={
    "1#","_","-",".",":",",",";","@","/","\n",
    "q","w","e","r","t","y","u","i","o","p","\n",
    "a","s","d","f","g","h","j","k","l",LV_SYMBOL_NEW_LINE,"\n",
    "ABC","z","x","c","v","b","n","m",LV_SYMBOL_BACKSPACE,"\n",
    LV_SYMBOL_KEYBOARD,LV_SYMBOL_LEFT," ",LV_SYMBOL_RIGHT,LV_SYMBOL_OK,""
};
static const char* const upper_map[]={
    "1#","_","-",".",":",",",";","@","/","\n",
    "Q","W","E","R","T","Y","U","I","O","P","\n",
    "A","S","D","F","G","H","J","K","L",LV_SYMBOL_NEW_LINE,"\n",
    "abc","Z","X","C","V","B","N","M",LV_SYMBOL_BACKSPACE,"\n",
    LV_SYMBOL_KEYBOARD,LV_SYMBOL_LEFT," ",LV_SYMBOL_RIGHT,LV_SYMBOL_OK,""
};
static const lv_buttonmatrix_ctrl_t letter_ctrl[]={
    action(8),key(),key(),key(),key(),key(),key(),key(),key(),
    key(),key(),key(),key(),key(),key(),key(),key(),key(),key(),
    key(),key(),key(),key(),key(),key(),key(),key(),key(),edit(),
    action(6),key(),key(),key(),key(),key(),key(),key(),edit(5),
    // Full-width bottom row, measured on 410x502: 115/39/69/39/116.
    // The outer keys' visible/clickable portions are clipped by the panel.
    action(15),edit(5),key(9),edit(5),action(15)
};
static const char* const symbol_map[]={
    "!","@","#","$","%","^","&","*","(",")","\n",
    "-","_","+","=","/","\\","|",":",";","?","\n",
    ".",",","'","\"","<",">","[","]","{","}","\n",
    gap,LV_SYMBOL_KEYBOARD,"ABC","123","`","~",LV_SYMBOL_BACKSPACE,LV_SYMBOL_OK,gap,""
};
static const lv_buttonmatrix_ctrl_t symbol_ctrl[]={
    key(),key(),key(),key(),key(),key(),key(),key(),key(),key(),
    key(),key(),key(),key(),key(),key(),key(),key(),key(),key(),
    key(),key(),key(),key(),key(),key(),key(),key(),key(),key(),
    spacer(3),action(4),action(4),action(4),key(2),key(2),edit(3),action(4),spacer(3)
};
static const char* const digit_map[]={
    "1","2","3",LV_SYMBOL_BACKSPACE,"\n",
    "4","5","6","ABC","\n",
    "7","8","9","#+=","\n",
    gap,LV_SYMBOL_KEYBOARD,"0",LV_SYMBOL_OK,gap,""
};
static const lv_buttonmatrix_ctrl_t digit_ctrl[]={
    key(),key(),key(),edit(),
    key(),key(),key(),action(),
    key(),key(),key(),action(),
    spacer(2),action(3),key(4),action(3),spacer(2)
};
// Preserve the signed/decimal numeric fields (frequency, port range, etc.).
static const char* const number_map[]={
    "1","2","3",LV_SYMBOL_KEYBOARD,"\n",
    "4","5","6",LV_SYMBOL_OK,"\n",
    "7","8","9",LV_SYMBOL_BACKSPACE,"\n",
    gap,"+/-","0",".",LV_SYMBOL_LEFT,LV_SYMBOL_RIGHT,gap,""
};
static const lv_buttonmatrix_ctrl_t number_ctrl[]={
    key(),key(),key(),action(5),key(),key(),key(),action(5),key(),key(),key(),edit(5),
    spacer(3),edit(3),key(4),key(3),edit(2),edit(2),spacer(3)
};
Session* sessions=nullptr;
Session* find(lv_obj_t* kb){
    for(auto* s=sessions;s;s=s->next)if(s->keyboard==kb)return s;
    return nullptr;
}
bool text_mode(lv_keyboard_mode_t mode){return mode==LV_KEYBOARD_MODE_TEXT_LOWER||mode==LV_KEYBOARD_MODE_TEXT_UPPER;}
void mode_font(lv_obj_t* kb){
    const auto mode=lv_keyboard_get_mode(kb);
    lv_obj_set_style_text_font(kb,mode==digit_mode||mode==LV_KEYBOARD_MODE_NUMBER?&lv_font_montserrat_24:&lv_font_montserrat_22,LV_PART_ITEMS);
}
void set_mode(lv_obj_t* kb,lv_keyboard_mode_t mode){
    lv_keyboard_set_mode(kb,mode);
    mode_font(kb);
}
void reset_aux_mode(lv_obj_t* kb){
    const auto mode=lv_keyboard_get_mode(kb);
    if(mode==digit_mode||mode==LV_KEYBOARD_MODE_SPECIAL){auto* s=find(kb);set_mode(kb,s?s->text_mode:LV_KEYBOARD_MODE_TEXT_LOWER);}
}
void keyboard_value(lv_event_t* e){
    auto* kb=static_cast<lv_obj_t*>(lv_event_get_current_target(e));
    const auto id=lv_keyboard_get_selected_button(kb);
    if(id==LV_BUTTONMATRIX_BUTTON_NONE||lv_buttonmatrix_has_button_ctrl(kb,id,LV_BUTTONMATRIX_CTRL_HIDDEN))return;
    const char* key=lv_keyboard_get_button_text(kb,id);
    if(!key)return;
    // A contact may begin inside an outer key and slide into the masked
    // corner before release. Never turn that release into Hide or Done.
    if(!strcmp(key,LV_SYMBOL_KEYBOARD)||!strcmp(key,LV_SYMBOL_OK)){
        auto* indev=lv_indev_active();
        if(indev&&lv_indev_get_type(indev)==LV_INDEV_TYPE_POINTER){
            lv_point_t point;lv_indev_get_point(indev,&point);
            if(!watch_display_contains(point.x,point.y))return;
        }
    }
    const auto mode=lv_keyboard_get_mode(kb);
    auto* s=find(kb);
    if(!strcmp(key,"1#")&&text_mode(mode)){
        if(s)s->text_mode=mode;set_mode(kb,digit_mode);return;
    }
    if(mode==digit_mode||mode==LV_KEYBOARD_MODE_SPECIAL){
        if(!strcmp(key,"ABC")){reset_aux_mode(kb);return;}
        if(mode==digit_mode&&!strcmp(key,"#+=")){set_mode(kb,LV_KEYBOARD_MODE_SPECIAL);return;}
        if(mode==LV_KEYBOARD_MODE_SPECIAL&&!strcmp(key,"123")){set_mode(kb,digit_mode);return;}
    }
    // Preserve ordinary character insertion, cursor movement, ready/cancel
    // and the native number/decimal input behavior.
    lv_keyboard_def_event_cb(e);
}
void keyboard_hit_test(lv_event_t* e){
    // LVGL's key cells are rectangular. Reject invisible corner pixels at
    // object admission instead of relying on the physical touch controller.
    // The simulator and remote Panel already use this same display mask.
    auto* hit=lv_event_get_hit_test_info(e);
    if(hit&&hit->point&&!watch_display_contains(hit->point->x,hit->point->y))hit->res=false;
}
int32_t clamp(int32_t value,int32_t lo,int32_t hi){
    return value<lo?lo:value>hi?hi:value;
}
void on_field_delete(lv_event_t* e){
    auto* s=static_cast<Session*>(lv_event_get_user_data(e));
    // The textarea is still live during DELETE; detach before it is freed.
    s->field=nullptr;s->moved=false;
    lv_obj_add_flag(s->keyboard,LV_OBJ_FLAG_HIDDEN);
    lv_keyboard_set_textarea(s->keyboard,nullptr);
    reset_aux_mode(s->keyboard);
}
void restore(Session* s){
    if(!s||!s->field)return;
    auto* field=s->field;
    s->field=nullptr;
    if(!lv_obj_is_valid(field)){s->moved=false;return;}
    lv_obj_remove_event_cb_with_user_data(field,on_field_delete,s);
    if(s->moved){
        if(!s->was_floating)lv_obj_clear_flag(field,LV_OBJ_FLAG_FLOATING);
        lv_obj_set_size(field,s->w,s->h);
        lv_obj_align(field,s->align,s->x,s->y);
        lv_obj_move_to_index(field,s->index);
    }
    s->moved=false;
}
void on_unload(lv_event_t* e){
    auto* s=static_cast<Session*>(lv_event_get_user_data(e));
    watch_keyboard_hide(s->keyboard);
}
void on_delete(lv_event_t* e){
    auto* s=static_cast<Session*>(lv_event_get_user_data(e));
    if(lv_obj_is_valid(s->screen))lv_obj_remove_event_cb_with_user_data(s->screen,on_unload,s);
    if(s->field&&lv_obj_is_valid(s->field))lv_obj_clear_state(s->field,LV_STATE_FOCUSED);
    restore(s);
    Session** link=&sessions;
    while(*link&&*link!=s)link=&(*link)->next;
    if(*link)*link=s->next;
    s->~Session();tw_memory::release(MemoryOwner::Keyboard,s,sizeof(Session));
}
void keep_field_visible(Session* s,lv_obj_t* field){
    if(!s||!field)return;
    lv_obj_update_layout(s->screen);
    lv_area_t area,kb,parent;
    lv_obj_get_coords(field,&area);
    lv_obj_get_coords(s->keyboard,&kb);
    lv_obj_get_content_coords(lv_obj_get_parent(field),&parent);
    const int32_t left=parent.x1>WATCH_KEYBOARD_FIELD_SIDE_INSET?parent.x1:WATCH_KEYBOARD_FIELD_SIDE_INSET;
    const int32_t right=parent.x2<WATCH_DISPLAY_WIDTH-WATCH_KEYBOARD_FIELD_SIDE_INSET-1?
        parent.x2:WATCH_DISPLAY_WIDTH-WATCH_KEYBOARD_FIELD_SIDE_INSET-1;
    const int32_t top=parent.y1>WATCH_KEYBOARD_TOP_INSET?parent.y1:WATCH_KEYBOARD_TOP_INSET;
    const int32_t bottom=parent.y2<kb.y1-10?parent.y2:kb.y1-10;
    if(right<left||bottom<top)return; // field's own container has no usable area
    int32_t w=lv_area_get_width(&area),h=lv_area_get_height(&area);
    if(w>right-left+1)w=right-left+1;
    if(h>bottom-top+1)h=bottom-top+1;
    const int32_t x=clamp(area.x1,left,right-w+1);
    const int32_t y=clamp(area.y1,top,bottom-h+1);
    if(x==area.x1&&y==area.y1&&w==lv_area_get_width(&area)&&h==lv_area_get_height(&area))return;
    s->align=lv_obj_get_style_align(field,LV_PART_MAIN);
    s->x=lv_obj_get_style_x(field,LV_PART_MAIN);
    s->y=lv_obj_get_style_y(field,LV_PART_MAIN);
    s->w=lv_obj_get_style_width(field,LV_PART_MAIN);
    s->h=lv_obj_get_style_height(field,LV_PART_MAIN);
    s->index=lv_obj_get_index(field);
    s->moved=true;
    s->was_floating=lv_obj_has_flag(field,LV_OBJ_FLAG_FLOATING);
    // A flex layout would otherwise put the textarea back under the keyboard.
    // Float the original field temporarily; restore its layout/position on hide.
    lv_obj_add_flag(field,LV_OBJ_FLAG_FLOATING);
    lv_obj_set_size(field,w,h);
    lv_obj_align(field,LV_ALIGN_TOP_LEFT,x-parent.x1,y-parent.y1);
    lv_obj_move_foreground(field);
}
void place_keyboard(lv_obj_t* kb){
    // Use the parent's actual bounds, not its content padding. Full-screen
    // Vault pages have a large scroll padding; small Maps dialogs stay clipped
    // to their own owner instead of changing their layout or lifetime.
    auto* parent=lv_obj_get_parent(kb);
    lv_obj_update_layout(parent);
    lv_area_t bounds,content;
    lv_obj_get_coords(parent,&bounds);lv_obj_get_content_coords(parent,&content);
    const int32_t left=clamp(bounds.x1+WATCH_KEYBOARD_SIDE_INSET,WATCH_KEYBOARD_SIDE_INSET,WATCH_DISPLAY_WIDTH-1);
    const int32_t right=clamp(bounds.x2-WATCH_KEYBOARD_SIDE_INSET,0,WATCH_DISPLAY_WIDTH-WATCH_KEYBOARD_SIDE_INSET-1);
    const int32_t bottom=clamp(bounds.y2-WATCH_KEYBOARD_BOTTOM_INSET,0,WATCH_DISPLAY_HEIGHT-WATCH_KEYBOARD_BOTTOM_INSET-1);
    if(right<=left||bottom<=bounds.y1)return;
    const int32_t height=clamp(249,1,bottom-bounds.y1+1);
    lv_obj_set_size(kb,right-left+1,height);
    lv_obj_align(kb,LV_ALIGN_TOP_LEFT,left-content.x1,bottom-height+1-content.y1);
}
}
lv_obj_t* watch_keyboard_create(lv_obj_t* parent,KeyboardProfile profile){
    auto* kb=lv_keyboard_create(parent);
    // All profiles now have the same comfortable row height; caller contracts
    // and screen ownership remain unchanged.
    (void)profile;
    lv_obj_add_flag(kb,LV_OBJ_FLAG_FLOATING);
    lv_obj_add_flag(kb,LV_OBJ_FLAG_ADV_HITTEST);
    lv_obj_clear_flag(kb,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_all(kb,4,LV_PART_MAIN);
    lv_obj_set_style_pad_row(kb,4,LV_PART_MAIN);
    lv_obj_set_style_pad_column(kb,3,LV_PART_MAIN);
    lv_obj_set_style_radius(kb,10,LV_PART_MAIN);
    lv_obj_set_style_border_width(kb,0,LV_PART_MAIN);
    lv_obj_set_style_bg_color(kb,lv_color_hex(0x090D12),LV_PART_MAIN);
    lv_obj_set_style_bg_opa(kb,LV_OPA_COVER,LV_PART_MAIN);
    lv_obj_set_style_bg_color(kb,lv_color_hex(0x303842),LV_PART_ITEMS);
    lv_obj_set_style_bg_opa(kb,LV_OPA_COVER,LV_PART_ITEMS);
    lv_obj_set_style_bg_color(kb,lv_color_hex(0x224F65),LV_PART_ITEMS|LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(kb,lv_color_hex(0x397B9B),LV_PART_ITEMS|LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(kb,lv_color_hex(0x397B9B),LV_PART_ITEMS|LV_STATE_PRESSED|LV_STATE_CHECKED);
    lv_obj_set_style_text_color(kb,lv_color_white(),LV_PART_ITEMS);
    lv_obj_set_style_text_color(kb,lv_color_white(),LV_PART_ITEMS|LV_STATE_CHECKED);
    lv_obj_set_style_text_color(kb,lv_color_white(),LV_PART_ITEMS|LV_STATE_PRESSED);
    lv_obj_set_style_pad_all(kb,1,LV_PART_ITEMS);
    lv_obj_set_style_radius(kb,5,LV_PART_ITEMS);
    lv_keyboard_set_popovers(kb,false);
    lv_keyboard_set_map(kb,LV_KEYBOARD_MODE_TEXT_LOWER,lower_map,letter_ctrl);
    lv_keyboard_set_map(kb,LV_KEYBOARD_MODE_TEXT_UPPER,upper_map,letter_ctrl);
    lv_keyboard_set_map(kb,LV_KEYBOARD_MODE_SPECIAL,symbol_map,symbol_ctrl);
    lv_keyboard_set_map(kb,LV_KEYBOARD_MODE_NUMBER,number_map,number_ctrl);
    lv_keyboard_set_map(kb,digit_mode,digit_map,digit_ctrl);
    mode_font(kb);
    place_keyboard(kb);
    lv_obj_remove_event_cb_with_user_data(kb,lv_keyboard_def_event_cb,nullptr);
    lv_obj_add_event_cb(kb,keyboard_value,LV_EVENT_VALUE_CHANGED,nullptr);
    lv_obj_add_event_cb(kb,keyboard_hit_test,LV_EVENT_HIT_TEST,nullptr);
    lv_obj_add_flag(kb,LV_OBJ_FLAG_HIDDEN);
    auto* mem=tw_memory::allocate(MemoryOwner::Keyboard,sizeof(Session));
    auto* s=mem?new(mem) Session{}:nullptr;
    if(s){
        s->keyboard=kb;s->screen=lv_obj_get_screen(kb);
        s->next=sessions;sessions=s;
        lv_obj_add_event_cb(kb,on_delete,LV_EVENT_DELETE,s);
        lv_obj_add_event_cb(s->screen,on_unload,LV_EVENT_SCREEN_UNLOADED,s);
    }
    return kb;
}
void watch_keyboard_show(lv_obj_t* kb,lv_obj_t* field){
    if(!kb||!field)return;
    auto* s=find(kb);
    mode_font(kb);
    place_keyboard(kb);
    if(s&&s->field!=field){
        restore(s);s->field=field;
        lv_obj_add_event_cb(field,on_field_delete,LV_EVENT_DELETE,s);
        lv_keyboard_set_textarea(kb,field);
        lv_obj_clear_flag(kb,LV_OBJ_FLAG_HIDDEN);
        keep_field_visible(s,field);
    }else{
        lv_keyboard_set_textarea(kb,field);
        lv_obj_clear_flag(kb,LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_move_foreground(kb);
}
void watch_keyboard_hide(lv_obj_t* kb){
    if(!kb)return;
    lv_obj_add_flag(kb,LV_OBJ_FLAG_HIDDEN);
    lv_keyboard_set_textarea(kb,nullptr);
    reset_aux_mode(kb);
    restore(find(kb));
}
