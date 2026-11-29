#include "engine.h"
#include "vm.h"
#include <new>
#include <cstdio>
namespace twatch::addons::ui {
Engine::Engine(sdk::Transport& t):transport_(t){}
Engine::~Engine()=default;
tw_status Engine::start(Launch&& launch,bool headless){
    if(headless&&(launch.script.empty()||!(launch.granted&TW_PERM_BACKGROUND)))return TW_DENIED;
    if(active()||launch.document.nodes.empty()||launch.document.nodes.size()>max_nodes||launch.document.start>=launch.document.nodes.size())return TW_INVALID;
    // JSON actions have no privileged services. Use persisted consent as
    // metadata, but never issue SDK network/hardware/background operations.
    auto rc=transport_.runtime.owners.activate(launch.package,launch.tool,launch.requested,launch.granted,owner_);
    if(rc!=TW_OK)return rc;
    rc=transport_.start(owner_,!headless);
    if(rc!=TW_OK){
        transport_.runtime.begin_stop(owner_);
        transport_.runtime.finish_stop(owner_,true);owner_={};return rc;
    }
    document_=std::move(launch.document);handles_={};built_=0;shown_=headless;headless_=headless;status_=TW_OK;
    script_=std::move(launch.script);lua_quota_=size_t(launch.heap_kib)*1024;lua_started_=false;error_=nullptr;
    return TW_OK;
}
void Engine::fail(tw_status rc){status_=rc;transport_.request_exit();}
tw_status Engine::act(const Action& a,const tw_event& e){
    auto& ui=transport_.runtime.ui;
    switch(a.op){
      case Op::None:return TW_OK;
      case Op::Back:return ui.back(owner_);
      case Op::Exit:transport_.request_exit();return TW_OK;
      default:break;
    }
    if(a.target>=document_.nodes.size())return TW_INVALID;
    const auto h=handles_[a.target];
    switch(a.op){
      case Op::SetText:return ui.set_text(owner_,h,a.text);
      case Op::SetValue:return ui.set_value(owner_,h,a.value);
      case Op::CopyText:return ui.set_text(owner_,h,e.text);
      case Op::ShowValue:{
        tw_text t{};auto n=std::snprintf(t.bytes,sizeof(t.bytes),"%ld",long(e.value));
        if(n<0||n>int(TW_TEXT_MAX))return TW_INVALID;
        t.length=uint16_t(n);return ui.set_text(owner_,h,t);
      }
      case Op::ReadBattery:case Op::ReadCpu:case Op::ReadUtc:{
        tw_text text{};int n=0;tw_status rc;
        if(a.op==Op::ReadUtc){
            tw_time_snapshot v{};rc=transport_.runtime.snapshots.time(owner_,now_,5000,v);
            if(rc==TW_OK&&v.utc_seconds>=0){
                auto secs=unsigned(v.utc_seconds%86400);
                n=std::snprintf(text.bytes,sizeof(text.bytes),"%02u:%02u:%02u UTC",secs/3600,secs/60%60,secs%60);
            }else if(rc==TW_OK)rc=TW_UNAVAILABLE;
        }else{
            tw_power_snapshot v{};rc=transport_.runtime.snapshots.power(owner_,now_,5000,v);
            if(rc==TW_OK){
                if(a.op==Op::ReadBattery&&v.battery_percent>=0)n=std::snprintf(text.bytes,sizeof(text.bytes),"%ld%%",long(v.battery_percent));
                else if(a.op==Op::ReadCpu&&v.cpu_mhz)n=std::snprintf(text.bytes,sizeof(text.bytes),"%lu MHz",(unsigned long)v.cpu_mhz);
                else rc=TW_UNAVAILABLE;
            }
        }
        if(rc!=TW_OK)n=std::snprintf(text.bytes,sizeof(text.bytes),"%s",rc==TW_DENIED?"Permission denied":"Unavailable");
        if(n<0||n>int(TW_TEXT_MAX))return TW_INVALID;
        text.length=uint16_t(n);return ui.set_text(owner_,h,text);
      }
      case Op::Navigate:return ui.show(owner_,h);
      default:return TW_INVALID;
    }
}
void Engine::step(){
    auto& runtime=transport_.runtime;
    if(!active()||!transport_.callbacks_allowed())return;
    const bool foreground=runtime.foreground(owner_);
    if(!foreground&&((!headless_&&(!lua_started_||!vm_))||runtime.owners.authorize(owner_,TW_PERM_BACKGROUND)!=TW_OK))return;
    // At most two ordinary creation commands per turn. Never build all
    // LVGL objects synchronously or overflow the SDK command mailbox.
    if(!shown_){
        for(unsigned i=0;i<2&&built_<document_.nodes.size();++i){
            auto& n=document_.nodes[built_];auto spec=n.spec;
            if(n.parent!=no_node){if(n.parent>=built_){fail(TW_INVALID);return;}spec.parent=handles_[n.parent];}
            auto rc=runtime.ui.create(owner_,spec,handles_[built_]);
            if(rc==TW_BUSY||rc==TW_UNAVAILABLE)return;
            if(rc!=TW_OK){fail(rc);return;}
            ++built_;
        }
        if(built_==document_.nodes.size()){
            auto rc=runtime.ui.show(owner_,handles_[document_.start]);
            if(rc==TW_OK)shown_=true;
            else if(rc!=TW_BUSY&&rc!=TW_UNAVAILABLE)fail(rc);
        }
        return;
    }
    // Start Lua only after the renderer has acknowledged the initial scene.
    if(!script_.empty()&&!lua_started_){
        if(runtime.ui.pending()||transport_.activity_pending())return;
        vm_.reset(new(std::nothrow) lua::Vm);
        if(!vm_||!vm_->start(script_,lua_quota_,transport_,owner_,document_,handles_,now_,headless_)){
            error_="Lua startup failed (script, resource or execution budget)";fail(TW_INVALID);return;
        }
        lua_started_=true;std::string{}.swap(script_);return;
    }
    // One event per turn. If queue is saturated keep the SDK event queued.
    if(foreground&&runtime.ui.pending()>=sdk::Ui::queue_capacity-1)return;
    tw_event e{};if(runtime.take_event(owner_,e)!=TW_OK)return;
    unsigned index=e.kind==TW_EVENT_CLICK?0:e.kind==TW_EVENT_CHANGE?1:e.kind==TW_EVENT_SUBMIT?2:3;
    if(foreground&&index<3)for(unsigned i=0;i<document_.nodes.size();++i)if(sdk::same(handles_[i],e.subject)){
        auto rc=act(document_.nodes[i].actions[index],e);
        // Back-stack duplicate navigation is safely ignored; no arbitrary
        // loops or repeated callbacks. Other failures stop the scene.
        if(rc!=TW_OK&&rc!=TW_BUSY&&rc!=TW_UNAVAILABLE&&rc!=TW_CANCELLED){fail(rc);return;}
        break;
    }
    if(vm_&&transport_.callbacks_allowed()&&
       (runtime.foreground(owner_)||(!foreground&&(e.flags&TW_EVENT_BACKGROUND)))&&!vm_->event(e,now_)){
        error_="Lua callback failed (script, resource or execution budget)";fail(TW_INVALID);
    }
}
void Engine::tick(uint64_t now){
    if(!active())return;
    now_=now;transport_.dispatch(now);
    auto auth=transport_.runtime.owners.authorize(owner_,0);
    if(auth==TW_CANCELLED){
        vm_.reset();std::string{}.swap(script_);
        if(transport_.retire(owner_,true)==TW_OK){owner_={};document_={};handles_={};}
        return;
    }
    if(auth!=TW_OK){fail(auth);return;}
    step();
}
}
