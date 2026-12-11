#include "lvgl_renderer.h"
#include "keyboard_manager.h"
#include "event_manager.h"
#include "watch_display_geometry.h"
#include "map_service.h"
#include "power_manager.h"
#include <cstring>
namespace twatch::sdk {
namespace {
bool editing(tw_widget_kind k){return k>=TW_WIDGET_TEXT&&k<=TW_WIDGET_PASSWORD;}
void flow(lv_obj_t* o) {
    lv_obj_set_flex_flow(o,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(o,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_row(o,10,0);
}
void sized(lv_obj_t* o,int h=LV_SIZE_CONTENT){lv_obj_set_size(o,lv_pct(100),h);}
}
LvglRenderer::Entry* LvglRenderer::find(tw_owner o,tw_handle h){
    if(!h.slot||h.slot>entries_.size())return nullptr;
    auto& e=entries_[h.slot-1];
    return e.obj&&same(e.owner,o)&&same(e.handle,h)?&e:nullptr;
}
LvglRenderer::Entry* LvglRenderer::root(lv_obj_t* obj){
    for(auto& e:entries_)if(e.obj==obj&&e.kind==TW_WIDGET_SCREEN)return &e;
    return nullptr;
}
bool LvglRenderer::scene_active()const{return active_&&lv_screen_active()==active_;}
tw_status LvglRenderer::create(const tw_ui_command& c){
    if(!c.subject.slot||c.subject.slot>entries_.size())return TW_INVALID;
    auto& e=entries_[c.subject.slot-1];
    if(e.obj)return TW_BUSY;
    const auto& s=c.spec;
    auto* parent=find(c.owner,s.parent);
    if(s.kind!=TW_WIDGET_SCREEN&&!parent)return TW_STALE;
    auto* p=parent?parent->obj:nullptr;
    e.host=this;e.owner=c.owner;e.handle=c.subject;e.kind=s.kind;e.limit=s.input_limit;
    switch(s.kind){
      case TW_WIDGET_SCREEN:
        e.obj=lv_obj_create(nullptr);if(!e.obj)return TW_IO_ERROR;
        e.root=e.obj;flow(e.obj);
        lv_obj_set_style_pad_left(e.obj,WATCH_KEYBOARD_SIDE_INSET+10,0);
        lv_obj_set_style_pad_right(e.obj,WATCH_KEYBOARD_SIDE_INSET+10,0);
        lv_obj_set_style_pad_top(e.obj,60,0);
        lv_obj_set_style_pad_bottom(e.obj,60,0);
        e.label=lv_label_create(e.obj);if(!e.label)return TW_LIMIT;sized(e.label);
        break;
      case TW_WIDGET_CONTAINER:
        e.obj=lv_obj_create(p);if(!e.obj)return TW_LIMIT;sized(e.obj);flow(e.obj);break;
      case TW_WIDGET_LABEL:
        e.obj=e.label=lv_label_create(p);if(!e.obj)return TW_LIMIT;sized(e.obj);break;
      case TW_WIDGET_BUTTON:
        e.obj=e.control=lv_button_create(p);if(!e.obj)return TW_LIMIT;sized(e.obj);lv_obj_set_style_min_height(e.obj,48,0);
        e.label=lv_label_create(e.obj);if(!e.label)return TW_LIMIT;sized(e.label);lv_obj_center(e.label);break;
      case TW_WIDGET_TOGGLE:
      case TW_WIDGET_SLIDER:
        e.obj=lv_obj_create(p);if(!e.obj)return TW_LIMIT;sized(e.obj);flow(e.obj);
        e.label=lv_label_create(e.obj);if(!e.label)return TW_LIMIT;sized(e.label);
        if(s.kind==TW_WIDGET_TOGGLE){
            e.control=lv_switch_create(e.obj);if(!e.control)return TW_LIMIT;
            if(s.value)lv_obj_add_state(e.control,LV_STATE_CHECKED);
        }else{
            e.control=lv_slider_create(e.obj);if(!e.control)return TW_LIMIT;sized(e.control,24);
            lv_slider_set_range(e.control,s.min_value,s.max_value);
            lv_slider_set_value(e.control,s.value,LV_ANIM_OFF);
        }break;
      case TW_WIDGET_TEXT:case TW_WIDGET_NUMBER:case TW_WIDGET_PASSWORD:
        e.obj=e.control=lv_textarea_create(p);if(!e.obj)return TW_LIMIT;sized(e.obj,48);
        lv_textarea_set_one_line(e.control,true);
        lv_textarea_set_max_length(e.control,s.input_limit);
        if(s.kind==TW_WIDGET_NUMBER)lv_textarea_set_accepted_chars(e.control,"-0123456789");
        if(s.kind==TW_WIDGET_PASSWORD)lv_textarea_set_password_mode(e.control,true);
        lv_textarea_set_text(e.control,s.text.bytes);
        break;
      default:e={};return TW_INVALID;
    }
    if(!e.root)e.root=parent->root;
    if(e.label)lv_label_set_text(e.label,s.text.bytes);
    if(e.control)lv_obj_add_event_cb(e.control,control_event,LV_EVENT_ALL,&e);
    return TW_OK;
}
bool LvglRenderer::dismiss_keyboard(){
    auto* r=root(active_);
    if(!r||!r->keyboard||lv_obj_has_flag(r->keyboard,LV_OBJ_FLAG_HIDDEN))return false;
    auto* field=lv_keyboard_get_textarea(r->keyboard);
    applying_=true;
    for(auto& e:entries_)if(e.control==field&&e.kind==TW_WIDGET_PASSWORD)lv_textarea_set_text(field,"");
    watch_keyboard_hide(r->keyboard);applying_=false;return true;
}
void LvglRenderer::conceal(){
    if(auto* r=root(active_);r&&r->keyboard)watch_keyboard_hide(r->keyboard);
    applying_=true;
    for(auto& e:entries_)if(e.obj&&e.kind==TW_WIDGET_PASSWORD)lv_textarea_set_text(e.control,"");
    applying_=false;
}
bool LvglRenderer::return_from_maps(){
    if(!maps_handoff_)return false;maps_handoff_=false;
    if(!active_||transport_.host_exit_requested()||transport_.shutdown_requested()||!transport_.foreground_active())return false;
    lv_screen_load(active_);transport_.ui_visibility(true);return true;
}
tw_status LvglRenderer::apply(const tw_ui_command& c){
    if(!ui_task_is_owner())return TW_DENIED;
    applying_=true;
    tw_status rc=TW_OK;
    auto* e=find(c.owner,c.subject);
    if(c.op==TW_UI_CREATE)rc=create(c);
    else if(c.op==TW_UI_MAPS){
        if(!scene_active()||!e||e->obj!=active_||epoch_!=c.scene_epoch)rc=TW_STALE;
        else{
            maps::MapNavigationRequest q;q.launch.caller=maps::MapCaller::Addon;
            unsigned flags=unsigned(c.spec.value),action=flags&255;
            q.launch.intent=action==TW_MAP_OPEN?maps::MapIntent::Open:action==TW_MAP_SHOW_LOCATION?maps::MapIntent::ShowLocation:maps::MapIntent::Navigate;
            q.launch.location={c.spec.min_value,c.spec.max_value,false};q.profile=maps::TravelProfile((flags>>8)&255);
            q.avoid_highways=flags&(1u<<16);q.prefer_trails=flags&(1u<<17);
            q.mode=action==TW_MAP_NAVIGATE_OFFLINE?maps::MapNavigationMode::CalculateOffline:maps::MapNavigationMode::Direct;
            conceal();auto st=q.launch.intent==maps::MapIntent::Navigate?maps::maps_navigate(q):maps::maps_open(q.launch);
            if(st==maps::MapServiceStatus::Ready){maps_handoff_=true;transport_.ui_visibility(false);}
        }
    }
    else if(c.op==TW_UI_EXIT){
        if(scene_active()&&home_)home_();
        if(scene_active())rc=TW_IO_ERROR;
    }else if(!e)rc=TW_STALE;
    else switch(c.op){
        case TW_UI_SHOW:
            if(e->kind!=TW_WIDGET_SCREEN){rc=TW_INVALID;break;}
            conceal();applying_=true;active_=e->obj;epoch_=c.scene_epoch;lv_screen_load(active_);break;
        case TW_UI_SET_TEXT:
            if(e->label)lv_label_set_text(e->label,c.spec.text.bytes);
            else if(editing(e->kind)&&e->kind!=TW_WIDGET_PASSWORD)lv_textarea_set_text(e->control,c.spec.text.bytes);
            else rc=TW_INVALID;
            break;
        case TW_UI_SET_VALUE:
            if(e->kind==TW_WIDGET_SLIDER)lv_slider_set_value(e->control,c.spec.value,LV_ANIM_OFF);
            else if(e->kind==TW_WIDGET_TOGGLE){
                if(c.spec.value)lv_obj_add_state(e->control,LV_STATE_CHECKED);
                else lv_obj_clear_state(e->control,LV_STATE_CHECKED);
            }else rc=TW_INVALID;
            break;
        case TW_UI_DESTROY:
            if(e->obj==active_){rc=TW_BUSY;break;}
            lv_obj_delete(e->obj);*e={};break;
        default:rc=TW_INVALID;
    }
    applying_=false;return rc;
}
tw_status LvglRenderer::clear(tw_owner o){
    if(!ui_task_is_owner())return TW_DENIED;
    conceal();maps_handoff_=false;
    if(auto* r=root(active_);r&&same(r->owner,o)){
        if(scene_active()&&home_)home_();
        if(scene_active())return TW_BUSY;
        active_=nullptr;epoch_=0;
    }
    applying_=true;
    // LVGL recursively deletes descendants; metadata remains valid in delete callbacks.
    for(auto& e:entries_)if(e.obj&&same(e.owner,o)&&e.kind==TW_WIDGET_SCREEN)lv_obj_delete(e.obj);
    for(auto& e:entries_)if(same(e.owner,o))e={};
    applying_=false;return TW_OK;
}
void LvglRenderer::emit(Entry& e,tw_event_kind kind,int32_t value){
    if(applying_||!scene_active()||e.root!=active_)return;
    InputPacket p{};p.owner=e.owner;p.widget=e.handle;p.scene_epoch=epoch_;
    p.kind=kind;p.value=value;p.now=now_;
    if(editing(e.kind)){
        auto* t=lv_textarea_get_text(e.control);auto n=std::strlen(t);
        if(n>e.limit||n>TW_TEXT_MAX)return;
        p.text.length=uint16_t(n);std::memcpy(p.text.bytes,t,n);
    }
    if(transport_.post_input(p)&&e.kind==TW_WIDGET_PASSWORD){
        applying_=true;lv_textarea_set_text(e.control,"");applying_=false;
    }
}
void LvglRenderer::control_event(lv_event_t* ev){
    auto& e=*static_cast<Entry*>(lv_event_get_user_data(ev));
    auto& h=*e.host;
    auto code=lv_event_get_code(ev);
    if(h.applying_||!h.scene_active()||e.root!=h.active_)return;
    if(e.kind==TW_WIDGET_BUTTON&&code==LV_EVENT_CLICKED)h.emit(e,TW_EVENT_CLICK);
    else if(e.kind==TW_WIDGET_TOGGLE&&code==LV_EVENT_VALUE_CHANGED)h.emit(e,TW_EVENT_CHANGE,lv_obj_has_state(e.control,LV_STATE_CHECKED));
    else if(e.kind==TW_WIDGET_SLIDER&&code==LV_EVENT_VALUE_CHANGED)h.emit(e,TW_EVENT_CHANGE,lv_slider_get_value(e.control));
    else if(editing(e.kind)){
        if(code==LV_EVENT_CLICKED){
            auto* r=h.root(e.root);if(!r)return;
            if(!r->keyboard){
                r->keyboard=watch_keyboard_create(r->obj);
                lv_obj_add_event_cb(r->keyboard,keyboard_event,LV_EVENT_ALL,r);
            }
            lv_keyboard_set_mode(r->keyboard,e.kind==TW_WIDGET_NUMBER?LV_KEYBOARD_MODE_NUMBER:LV_KEYBOARD_MODE_TEXT_LOWER);
            watch_keyboard_show(r->keyboard,e.control);
        }else if(code==LV_EVENT_VALUE_CHANGED&&e.kind!=TW_WIDGET_PASSWORD)h.emit(e,TW_EVENT_CHANGE);

    }
}
void LvglRenderer::keyboard_event(lv_event_t* ev){
    auto& r=*static_cast<Entry*>(lv_event_get_user_data(ev));
    auto code=lv_event_get_code(ev);
    // Handle keyboard READY once, irrespective of LVGL textarea forwarding.
    if(code==LV_EVENT_READY||code==LV_EVENT_CANCEL){
        auto* field=lv_keyboard_get_textarea(r.keyboard);
        for(auto& e:r.host->entries_)if(field&&e.control==field){
            if(code==LV_EVENT_READY)r.host->emit(e,TW_EVENT_SUBMIT);
            else if(e.kind==TW_WIDGET_PASSWORD)lv_textarea_set_text(field,"");
            break;
        }
        watch_keyboard_hide(r.keyboard);
    }
}
}
